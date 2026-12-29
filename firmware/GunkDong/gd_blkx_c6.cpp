/*
 * GunkDong(TM) ESP32-C6 - BLKX Buffered Block-Transfer Engine (drop-in module)
 * Matches gunkdong_blkx_proto.h v0x01, gunkdong_cobs_proto.h v2.0, and gd_blkx_c6.h
 */
#include "gd_blkx_c6.h"
#include "gunkdong_led.h"

#include <esp_rom_sys.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <stdlib.h>
#include <string.h>

namespace {

static constexpr size_t   kHostCmdMaxLen   = 4132U;  // StrmDataHdr (8) + 4100 B PDU + margin
static constexpr size_t   kHostCmdQueueLen = 6U;
static constexpr size_t   kCanIsoQueueLen  = 48U;
static constexpr size_t   kBurstMaxRecs    = 264U;   // 264 * 16 = 4,224 B (covers 80 & 148-frame bursts)
static constexpr size_t   kBufSlotCount    = 2U;
static constexpr size_t   kBufSlotCap      = 4224U;  // 4 * 4,224 = 16,896 B reserved for BUF_READ
static constexpr size_t   kIsotpMaxPdu     = 4112U;
static constexpr uint16_t kMinVbatValidMv  = 7200U;  // If ADC fitted (>0 mV), <7.2V counts as +12V lost

struct HostFrameMsg {
  uint8_t  cmd;
  uint8_t  seq;
  uint16_t len;
  uint8_t* heapBuf;
};

struct CanIsoFrame {
  uint8_t  bus;
  uint8_t  dlc;
  uint16_t canId;
  uint32_t tsUs;
  uint8_t  data[8];
};

struct BufSlot {
  bool     used;
  uint8_t  bufId;
  uint32_t len;
  uint32_t crc32;
  uint8_t* data;
};

struct StrmSlot {
  bool     occupied;
  uint16_t seq;
  uint16_t pduLen;
  uint8_t* pdu;
};

enum ExecReqType : uint8_t {
  EXEC_NONE      = 0,
  EXEC_ISOTP_REQ = 1,
  EXEC_JOB_RUN   = 2,
};

struct ExecIsotpJob {
  uint8_t        seq;
  GdBlkxIsotpReq req;
  uint8_t        pdu[kIsotpMaxPdu];
};

static GdBlkxC6Hal       s_hal           = {};
static bool              s_started       = false;
static portMUX_TYPE      s_mux           = portMUX_INITIALIZER_UNLOCKED;
static SemaphoreHandle_t s_hostTxMtx     = nullptr;
static SemaphoreHandle_t s_stateMtx      = nullptr;
static QueueHandle_t     s_hostCmdQ      = nullptr;
static QueueHandle_t     s_canIsoQ      = nullptr;
static SemaphoreHandle_t s_execWakeSem   = nullptr;
static SemaphoreHandle_t s_keySem        = nullptr;

static uint8_t*          s_arena         = nullptr;
static uint32_t          s_arenaBytes    = 0;
static BufSlot           s_bufSlots[kBufSlotCount] = {};
static uint8_t           s_nextBufId     = 1;

static uint8_t           s_linkType      = 0;
static uint16_t          s_linkMtu       = 0;
static volatile uint32_t s_lastHostRxMs  = 0;
static volatile bool     s_linkDownEdge  = false;

static volatile bool     s_isoActive     = false;
static volatile uint8_t  s_isoBus        = 0;
static volatile uint16_t s_isoRxId       = 0;
static volatile uint8_t  s_ownedBusMask  = 0;

static volatile bool     s_burstArmed    = false;
static volatile uint8_t  s_burstBus      = 0;
static volatile uint16_t s_burstCanId    = 0;
static volatile uint16_t s_burstExpect   = 0;
static volatile uint16_t s_burstMax      = 0;
static volatile uint16_t s_burstCount    = 0;
static volatile uint8_t  s_burstFlags    = 0;
static volatile uint32_t s_burstLastMs   = 0;
static uint32_t          s_burstMissBase = 0;
static GdBlkxCanRec      s_burstRecs[kBurstMaxRecs];

static volatile ExecReqType s_execPending = EXEC_NONE;
static ExecIsotpJob         s_execIsoJob;
static uint8_t              s_isotpRxBuf[kIsotpMaxPdu];
static uint8_t              s_cmdTxBuf[1400];
static uint8_t              s_execTxBuf[1400];

static struct {
  GdBlkxJobState  state;
  uint8_t         jobId;
  uint8_t         kind;
  uint16_t        totalLen;
  uint16_t        stagedBytes;
  uint32_t        expectedCrc32;
  uint16_t        keyTimeoutMs;
  volatile bool   abortReq;
  GdBlkxJobRsp    lastRsp;
  GdBlkxJobKeyReq keyReply;
  bool            keyReceived;
  uint8_t         img[GD_BLKX_JOB_MAX_BYTES];
} s_job = {};

static struct {
  GdBlkxStrmState   state;
  GdBlkxStrmOpenReq cfg;
  uint8_t           maxSlots;
  uint8_t           grantedWindow;
  uint8_t           head;
  uint8_t           count;
  uint16_t          nextExpectedSeq;
  uint16_t          lastEcuAckedSeq;
  uint16_t          failedSeq;
  uint8_t           nrc;
  uint8_t           lastResult;
  uint8_t           linkDrops;
  uint32_t          tpSent;
  uint32_t          tpAcked;
  uint32_t          holdStartMs;
  uint32_t          holdAccumMs;
  uint32_t          lastCanTxMs;
  StrmSlot          slots[GD_BLKX_STRM_WINDOW_MAX];
} s_strm = {};

static inline uint32_t nowMs() {
  return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

static uint16_t readVbatMv(bool* outPresent) {
  uint16_t mv = (s_hal.vbatMv != nullptr) ? s_hal.vbatMv() : 0U;
  bool present = (mv == 0U) || (mv >= kMinVbatValidMv);
  if (outPresent) *outPresent = present;
  return mv;
}

static bool hostSendSafe(uint8_t cmd, uint8_t seq, const void* payload, uint16_t len) {
  if (!s_hal.hostSend) return false;
  bool ok = false;
  for (uint8_t attempt = 0; attempt < 12; ++attempt) {
    if (xSemaphoreTake(s_hostTxMtx, pdMS_TO_TICKS(100)) == pdTRUE) {
      ok = s_hal.hostSend(cmd, seq, payload, len);
      xSemaphoreGive(s_hostTxMtx);
    }
    if (ok) return true;
    if (s_hal.hostLinkUp && !s_hal.hostLinkUp()) return false;
    vTaskDelay(pdMS_TO_TICKS(4));
  }
  return false;
}

static bool canSendRetry(uint8_t bus, uint32_t canId, const uint8_t* data, uint8_t dlc) {
  if (!s_hal.canSend) return false;
  for (uint8_t tries = 0; tries < 40; ++tries) {
    if (s_hal.canSend(bus, canId, data, dlc)) return true;
    esp_rom_delay_us(300);
  }
  return false;
}

static inline uint16_t rdU16LE(const uint8_t* p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t rdU32LE(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint8_t allocPoolBuf(const uint8_t* src, uint32_t len, uint32_t* outCrc32) {
  if (len == 0 || len > kBufSlotCap) return 0;
  uint32_t crc = gunkdong_crc32_ieee(src, len);
  if (outCrc32) *outCrc32 = crc;

  xSemaphoreTake(s_stateMtx, portMAX_DELAY);
  int chosen = -1;
  for (size_t i = 0; i < kBufSlotCount; ++i) {
    if (!s_bufSlots[i].used) { chosen = (int)i; break; }
  }
  if (chosen < 0) chosen = 0;

  uint8_t id = s_nextBufId++;
  if (s_nextBufId == 0 || s_nextBufId == 0xFFU) s_nextBufId = 1;

  BufSlot& sl = s_bufSlots[chosen];
  sl.used  = true;
  sl.bufId = id;
  sl.len   = len;
  sl.crc32 = crc;
  memcpy(sl.data, src, len);
  xSemaphoreGive(s_stateMtx);
  return id;
}

static BufSlot* findPoolBufLocked(uint8_t bufId) {
  if (bufId == 0 || bufId == 0xFFU) return nullptr;
  for (size_t i = 0; i < kBufSlotCount; ++i) {
    if (s_bufSlots[i].used && s_bufSlots[i].bufId == bufId) return &s_bufSlots[i];
  }
  return nullptr;
}

static void freePoolBuf(uint8_t bufId) {
  xSemaphoreTake(s_stateMtx, portMAX_DELAY);
  for (size_t i = 0; i < kBufSlotCount; ++i) {
    if (bufId == 0xFFU || (s_bufSlots[i].used && s_bufSlots[i].bufId == bufId)) {
      s_bufSlots[i].used  = false;
      s_bufSlots[i].bufId = 0;
      s_bufSlots[i].len   = 0;
    }
  }
  xSemaphoreGive(s_stateMtx);
}

static void burstArm(uint8_t bus, uint16_t canId, uint16_t expectFrames, uint16_t maxFrames) {
  uint16_t cap = (maxFrames == 0 || maxFrames > kBurstMaxRecs) ? (uint16_t)kBurstMaxRecs : maxFrames;
  uint32_t missBase = (s_hal.twaiRxMissed != nullptr) ? s_hal.twaiRxMissed(bus) : 0U;

  portENTER_CRITICAL(&s_mux);
  s_burstBus      = bus;
  s_burstCanId    = canId;
  s_burstExpect   = expectFrames;
  s_burstMax      = cap;
  s_burstCount    = 0;
  s_burstFlags    = 0;
  s_burstLastMs   = nowMs();
  s_burstMissBase = missBase;
  s_burstArmed    = true;
  portEXIT_CRITICAL(&s_mux);
}

static uint8_t burstFinalize(uint16_t quietMs, uint32_t maxWaitMs,
                             uint16_t* outFrames, uint8_t* outFlags, uint32_t* outCrc32) {
  uint16_t qMs = (quietMs == 0) ? 30U : quietMs;
  uint32_t startWait = nowMs();

  while (true) {
    uint16_t cnt;
    uint16_t exp;
    uint8_t  fl;
    uint32_t lastRx;
    portENTER_CRITICAL(&s_mux);
    cnt    = s_burstCount;
    exp    = s_burstExpect;
    fl     = s_burstFlags;
    lastRx = s_burstLastMs;
    portEXIT_CRITICAL(&s_mux);

    uint32_t now = nowMs();
    if (exp > 0 && cnt >= exp) break;
    if ((fl & GD_BLKX_BF_TRUNCATED) != 0) break;
    if (cnt > 0 && (now - lastRx) >= qMs) break;
    if ((now - startWait) >= maxWaitMs) break;
    vTaskDelay(pdMS_TO_TICKS(2));
  }

  uint8_t  bus;
  uint16_t cnt;
  uint16_t exp;
  uint8_t  fl;
  portENTER_CRITICAL(&s_mux);
  s_burstArmed = false;
  bus          = s_burstBus;
  cnt          = s_burstCount;
  exp          = s_burstExpect;
  fl           = s_burstFlags;
  portEXIT_CRITICAL(&s_mux);

  if (s_hal.twaiRxMissed != nullptr) {
    if (s_hal.twaiRxMissed(bus) != s_burstMissBase) {
      fl |= GD_BLKX_BF_OVERRUN;
    }
  }
  if ((fl & (GD_BLKX_BF_OVERRUN | GD_BLKX_BF_TRUNCATED)) == 0) {
    if ((exp > 0 && cnt >= exp) || (exp == 0 && cnt > 0)) {
      fl |= GD_BLKX_BF_COMPLETE;
    }
  }

  if (outFrames) *outFrames = cnt;
  if (outFlags)  *outFlags  = fl;
  if (cnt == 0) {
    if (outCrc32) *outCrc32 = 0;
    return 0;
  }
  return allocPoolBuf(reinterpret_cast<const uint8_t*>(s_burstRecs),
                      (uint32_t)cnt * sizeof(GdBlkxCanRec), outCrc32);
}

static void isoBindRx(uint8_t bus, uint16_t rxId) {
  xQueueReset(s_canIsoQ);
  portENTER_CRITICAL(&s_mux);
  s_isoBus    = bus;
  s_isoRxId   = rxId;
  s_isoActive = true;
  portEXIT_CRITICAL(&s_mux);
}

static void isoUnbindRx() {
  portENTER_CRITICAL(&s_mux);
  s_isoActive = false;
  portEXIT_CRITICAL(&s_mux);
}

static uint32_t parseStminUs(uint8_t stmin, uint8_t floorX100us) {
  uint32_t us = 0;
  if (stmin <= 0x7FU) {
    us = (uint32_t)stmin * 1000UL;
  } else if (stmin >= 0xF1U && stmin <= 0xF9U) {
    us = (uint32_t)(stmin - 0xF0U) * 100UL;
  } else {
    us = 127000UL;
  }
  uint32_t floorUs = (uint32_t)floorX100us * 100UL;
  return (us < floorUs) ? floorUs : us;
}

static void delayUsCooperative(uint32_t us) {
  if (us == 0) return;
  if (us >= 2000UL) {
    vTaskDelay(pdMS_TO_TICKS(us / 1000UL));
    us %= 1000UL;
  }
  if (us > 0) esp_rom_delay_us(us);
}

static GdBlkxStatus runIsotpTransaction(
    uint8_t bus, uint8_t flags, uint16_t txId, uint16_t rxId, uint16_t funcId,
    uint16_t p2Ms, uint32_t p2StarMs, uint8_t padByte, uint8_t stminFloorX100us,
    const uint8_t* pdu, uint16_t pduLen, uint8_t explicitExpectSid,
    uint8_t* outRxBuf, uint16_t outRxCap, uint16_t* outRespLen,
    uint8_t* outNrc, uint16_t* outPendingCnt,
    void (*idlePumpCb)() = nullptr)
{
  if (outRespLen)    *outRespLen    = 0;
  if (outNrc)        *outNrc        = 0;
  if (outPendingCnt) *outPendingCnt = 0;
  if (pduLen == 0 || pdu == nullptr) return GD_BLKX_ERR_BAD_ARG;

  const bool isFunc   = (flags & GD_BLKX_RQF_FUNCTIONAL) != 0;
  const bool noResp   = (flags & GD_BLKX_RQF_NO_RESPONSE) != 0;
  const bool no78Wait = (flags & GD_BLKX_RQF_NO_78_WAIT) != 0;
  const bool anySid   = (flags & GD_BLKX_RQF_ANY_SID) != 0;

  if (isFunc && pduLen > 6U) return GD_BLKX_ERR_BAD_ARG;

  uint16_t effP2     = (p2Ms == 0) ? 250U : p2Ms;
  uint32_t effP2Star = (p2StarMs < effP2) ? 5000UL : p2StarMs;

  if (!noResp) isoBindRx(bus, rxId);

  uint8_t frame[8];
  if (isFunc) {
    memset(frame, padByte, 8);
    frame[0] = 0xFEU;
    frame[1] = (uint8_t)pduLen;
    memcpy(&frame[2], pdu, pduLen);
    if (!canSendRetry(bus, funcId, frame, 8)) {
      isoUnbindRx();
      return GD_BLKX_ERR_CAN_TX;
    }
  } else if (pduLen <= 7U) {
    memset(frame, padByte, 8);
    frame[0] = (uint8_t)pduLen;
    memcpy(&frame[1], pdu, pduLen);
    if (!canSendRetry(bus, txId, frame, 8)) {
      isoUnbindRx();
      return GD_BLKX_ERR_CAN_TX;
    }
  } else {
    frame[0] = (uint8_t)(0x10U | ((pduLen >> 8) & 0x0FU));
    frame[1] = (uint8_t)(pduLen & 0xFFU);
    memcpy(&frame[2], pdu, 6);
    if (!canSendRetry(bus, txId, frame, 8)) {
      isoUnbindRx();
      return GD_BLKX_ERR_CAN_TX;
    }

    uint16_t sent      = 6;
    uint8_t  sn        = 1;
    uint8_t  bsRem     = 0;
    bool     needFc    = true;
    uint8_t  fcBurstBs = 0;
    uint32_t stminUs   = parseStminUs(0, stminFloorX100us);

    while (sent < pduLen) {
      if (needFc) {
        uint32_t fcDeadline = nowMs() + 1000UL;
        bool gotCts = false;
        while (nowMs() < fcDeadline) {
          CanIsoFrame rx;
          if (xQueueReceive(s_canIsoQ, &rx, pdMS_TO_TICKS(10)) == pdTRUE) {
            if (rx.dlc >= 3 && (rx.data[0] & 0xF0U) == 0x30U) {
              uint8_t fs = rx.data[0] & 0x0FU;
              if (fs == 0U) {
                fcBurstBs = rx.data[1];
                bsRem     = fcBurstBs;
                stminUs   = parseStminUs(rx.data[2], stminFloorX100us);
                gotCts    = true;
                needFc    = false;
                break;
              } else if (fs == 1U) {
                fcDeadline = nowMs() + 1000UL;
              } else {
                isoUnbindRx();
                return GD_BLKX_ERR_PROTOCOL;
              }
            }
          }
          if (idlePumpCb) idlePumpCb();
        }
        if (!gotCts) {
          isoUnbindRx();
          return GD_BLKX_ERR_TIMEOUT;
        }
      }

      delayUsCooperative(stminUs);

      uint16_t chunk = pduLen - sent;
      if (chunk > 7U) chunk = 7U;
      memset(frame, padByte, 8);
      frame[0] = (uint8_t)(0x20U | (sn & 0x0FU));
      memcpy(&frame[1], &pdu[sent], chunk);
      if (!canSendRetry(bus, txId, frame, 8)) {
        isoUnbindRx();
        return GD_BLKX_ERR_CAN_TX;
      }
      sent = (uint16_t)(sent + chunk);
      sn   = (uint8_t)((sn + 1U) & 0x0FU);

      if (fcBurstBs > 0 && sent < pduLen) {
        if (--bsRem == 0) needFc = true;
      }
    }
  }

  if (noResp) {
    isoUnbindRx();
    return GD_BLKX_OK;
  }

  const uint32_t txDoneMs    = nowMs();
  uint32_t       pduDeadline = txDoneMs + effP2;
  const uint32_t maxDeadline = txDoneMs + effP2Star;
  uint16_t       pendingCnt  = 0;

  while (true) {
    uint16_t rxTotal    = 0;
    uint16_t rxGot      = 0;
    uint8_t  expSn      = 1;
    bool     inMulti    = false;
    uint32_t cfDeadline = 0;

    while (true) {
      uint32_t now = nowMs();
      uint32_t lim = inMulti ? cfDeadline : pduDeadline;
      if (now >= lim) {
        isoUnbindRx();
        if (outPendingCnt) *outPendingCnt = pendingCnt;
        return GD_BLKX_ERR_TIMEOUT;
      }

      CanIsoFrame rx;
      if (xQueueReceive(s_canIsoQ, &rx, pdMS_TO_TICKS(5)) != pdTRUE) {
        if (idlePumpCb) idlePumpCb();
        continue;
      }
      if (rx.dlc == 0) continue;

      uint8_t pciType = rx.data[0] & 0xF0U;
      if (!inMulti && pciType == 0x00U) {
        uint8_t sfLen = rx.data[0] & 0x0FU;
        if (sfLen == 0 || sfLen > 7U || sfLen + 1U > rx.dlc) continue;
        if (sfLen > outRxCap) {
          isoUnbindRx();
          return GD_BLKX_ERR_NO_MEM;
        }
        memcpy(outRxBuf, &rx.data[1], sfLen);
        rxTotal = sfLen;
        rxGot   = sfLen;
        break;
      } else if (!inMulti && pciType == 0x10U) {
        if (rx.dlc < 8U) continue;
        rxTotal = (uint16_t)(((rx.data[0] & 0x0FU) << 8) | rx.data[1]);
        if (rxTotal < 8U || rxTotal > outRxCap) {
          isoUnbindRx();
          return (rxTotal > outRxCap) ? GD_BLKX_ERR_NO_MEM : GD_BLKX_ERR_PROTOCOL;
        }
        memcpy(outRxBuf, &rx.data[2], 6);
        rxGot      = 6;
        expSn      = 1;
        inMulti    = true;
        cfDeadline = nowMs() + 1000UL;

        uint8_t fc[8];
        memset(fc, padByte, 8);
        fc[0] = 0x30U;
        fc[1] = 0x00U;
        fc[2] = 0x00U;
        if (!canSendRetry(bus, txId, fc, 8)) {
          isoUnbindRx();
          return GD_BLKX_ERR_CAN_TX;
        }
      } else if (inMulti && pciType == 0x20U) {
        uint8_t sn = rx.data[0] & 0x0FU;
        if (sn != expSn) {
          isoUnbindRx();
          return GD_BLKX_ERR_PROTOCOL;
        }
        uint16_t take = rxTotal - rxGot;
        if (take > 7U) take = 7U;
        if (1U + take > rx.dlc) {
          isoUnbindRx();
          return GD_BLKX_ERR_PROTOCOL;
        }
        memcpy(&outRxBuf[rxGot], &rx.data[1], take);
        rxGot      = (uint16_t)(rxGot + take);
        expSn      = (uint8_t)((expSn + 1U) & 0x0FU);
        cfDeadline = nowMs() + 1000UL;
        if (rxGot >= rxTotal) break;
      }
    }

    if (rxTotal >= 3U && outRxBuf[0] == 0x7FU) {
      uint8_t nrc = outRxBuf[2];
      if (nrc == 0x78U && !no78Wait) {
        ++pendingCnt;
        uint32_t now = nowMs();
        if (now >= maxDeadline) {
          isoUnbindRx();
          if (outPendingCnt) *outPendingCnt = pendingCnt;
          return GD_BLKX_ERR_TIMEOUT;
        }
        uint32_t stepWait = maxDeadline - now;
        if (stepWait > 5000UL) stepWait = 5000UL;
        pduDeadline = now + stepWait;
        continue;
      }
      isoUnbindRx();
      if (outRespLen)    *outRespLen    = rxTotal;
      if (outNrc)        *outNrc        = nrc;
      if (outPendingCnt) *outPendingCnt = pendingCnt;
      return GD_BLKX_ERR_NRC;
    }

    isoUnbindRx();
    if (outRespLen)    *outRespLen    = rxTotal;
    if (outPendingCnt) *outPendingCnt = pendingCnt;

    if (!anySid) {
      uint8_t wantSid = (explicitExpectSid != 0) ? explicitExpectSid : (uint8_t)(pdu[0] + 0x40U);
      if (outRxBuf[0] != wantSid) return GD_BLKX_ERR_PROTOCOL;
    }
    return GD_BLKX_OK;
  }
}

static GdBlkxStatus validateStagedJob(const uint8_t* img, uint16_t totalLen) {
  if (totalLen < sizeof(GdBlkxJobImgHdr)) return GD_BLKX_ERR_SCRIPT;
  GdBlkxJobImgHdr hdr;
  memcpy(&hdr, img, sizeof(hdr));
  if (hdr.magic != GD_BLKX_JOB_MAGIC || hdr.bus > 1U) return GD_BLKX_ERR_SCRIPT;
  uint32_t calcSize = (uint32_t)sizeof(GdBlkxJobImgHdr) + hdr.script_len + hdr.blob_len;
  if (calcSize != totalLen) return GD_BLKX_ERR_SCRIPT;

  const uint8_t* sc     = img + sizeof(GdBlkxJobImgHdr);
  uint16_t       pos    = 0;
  bool           pastCp = false;
  bool           sawEnd = false;

  while (pos < hdr.script_len) {
    if (pos + 3U > hdr.script_len) return GD_BLKX_ERR_SCRIPT;
    uint8_t  op   = sc[pos];
    uint16_t alen = rdU16LE(&sc[pos + 1]);
    pos = (uint16_t)(pos + 3U);
    if (pos + alen > hdr.script_len) return GD_BLKX_ERR_SCRIPT;
    const uint8_t* a = &sc[pos];

    switch (op) {
      case GDJ_OP_END:
        if (alen != 0) return GD_BLKX_ERR_SCRIPT;
        sawEnd = true;
        pos = hdr.script_len;
        continue;
      case GDJ_OP_ISOTP:
        if (alen < 9U) return GD_BLKX_ERR_SCRIPT;
        if ((a[0] & GDJ_IF_FUNCTIONAL) && (alen - 8U) > 6U) return GD_BLKX_ERR_SCRIPT;
        break;
      case GDJ_OP_FUNC_SF:
        if (alen == 0 || alen > 6U) return GD_BLKX_ERR_SCRIPT;
        break;
      case GDJ_OP_DRAIN:
      case GDJ_OP_A5_PROG:
      case GDJ_OP_RESTORE:
        if (alen != 2U) return GD_BLKX_ERR_SCRIPT;
        break;
      case GDJ_OP_TP:
        if (alen != 1U) return GD_BLKX_ERR_SCRIPT;
        break;
      case GDJ_OP_SEC27:
        if (alen != 4U || pastCp) return GD_BLKX_ERR_SCRIPT;
        break;
      case GDJ_OP_UPLOAD: {
        if (alen != 18U) return GD_BLKX_ERR_SCRIPT;
        uint16_t chunk   = rdU16LE(&a[1]);
        uint16_t blobOff = rdU16LE(&a[7]);
        uint16_t ulen    = rdU16LE(&a[9]);
        if (chunk == 0 || chunk > 4088U) return GD_BLKX_ERR_SCRIPT;
        if ((uint32_t)blobOff + ulen > hdr.blob_len) return GD_BLKX_ERR_SCRIPT;
        break;
      }
      case GDJ_OP_COMMIT_POINT:
        if (alen != 0) return GD_BLKX_ERR_SCRIPT;
        pastCp = true;
        break;
      case GDJ_OP_BURST_ARM:
        if (alen != 6U) return GD_BLKX_ERR_SCRIPT;
        break;
      case GDJ_OP_BURST_WAIT:
        if (alen != 4U) return GD_BLKX_ERR_SCRIPT;
        break;
      default:
        return GD_BLKX_ERR_SCRIPT;
    }
    pos = (uint16_t)(pos + alen);
  }
  return sawEnd ? GD_BLKX_OK : GD_BLKX_ERR_SCRIPT;
}

static void runJobRestoreSequence(const GdBlkxJobImgHdr& hdr, uint16_t settleMs) {
  if (settleMs > 0) vTaskDelay(pdMS_TO_TICKS(settleMs));
  uint8_t frame[8];
  for (int i = 0; i < 3; ++i) {
    memset(frame, hdr.pad_byte, 8);
    frame[0] = 0xFEU;
    frame[1] = 0x01U;
    frame[2] = 0x20U;
    canSendRetry(hdr.bus, hdr.func_id, frame, 8);
    vTaskDelay(pdMS_TO_TICKS(25));
  }
  uint8_t  pdu20 = 0x20U;
  uint16_t rlen  = 0;
  runIsotpTransaction(hdr.bus, 0, hdr.tx_id, hdr.rx_id, hdr.func_id,
                      150U, 300UL, hdr.pad_byte, 0, &pdu20, 1, 0x60U,
                      s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, nullptr, nullptr);
}

static void executeStagedJob() {
  GdBlkxJobImgHdr hdr;
  memcpy(&hdr, s_job.img, sizeof(hdr));
  const uint8_t* sc   = s_job.img + sizeof(GdBlkxJobImgHdr);
  const uint8_t* blob = sc + hdr.script_len;

  portENTER_CRITICAL(&s_mux);
  s_ownedBusMask |= (uint8_t)(1U << hdr.bus);
  portEXIT_CRITICAL(&s_mux);

  const uint32_t startMs   = nowMs();
  bool           tpOn      = false;
  uint32_t       lastTpMs  = startMs;
  bool           committed = false;
  uint8_t        stepIdx   = 0;
  uint16_t       pos       = 0;

  auto serviceJobTp = [&]() {
    if (!tpOn || hdr.tp_interval_ms == 0) return;
    uint32_t now = nowMs();
    if ((now - lastTpMs) >= hdr.tp_interval_ms) {
      uint8_t tp[8];
      memset(tp, hdr.pad_byte, 8);
      tp[0] = 0x01U;
      tp[1] = 0x3EU;
      canSendRetry(hdr.bus, hdr.tx_id, tp, 8);
      lastTpMs = now;
    }
  };

  auto failJob = [&](GdBlkxStatus st, uint8_t failOp, uint8_t nrc, const char* msg) {
    if ((hdr.flags & GDJ_HF_RESTORE_ON_FAIL) != 0) {
      runJobRestoreSequence(hdr, hdr.abort_settle_ms);
    }
    xSemaphoreTake(s_stateMtx, portMAX_DELAY);
    s_job.state              = GD_BLKX_JS_FAILED;
    s_job.lastRsp.status     = st;
    s_job.lastRsp.state      = GD_BLKX_JS_FAILED;
    s_job.lastRsp.step       = stepIdx;
    s_job.lastRsp.nrc        = nrc;
    s_job.lastRsp.fail_op    = failOp;
    s_job.lastRsp.elapsed_ms = nowMs() - startMs;
    strncpy(s_job.lastRsp.msg, msg ? msg : "job_failed", sizeof(s_job.lastRsp.msg) - 1);
    GdBlkxJobRsp evt = s_job.lastRsp;
    xSemaphoreGive(s_stateMtx);
    hostSendSafe(GD_EVT_BLKX_JOB_DONE, 0, &evt, sizeof(evt));
  };

  while (pos < hdr.script_len) {
    bool vbatOk = true;
    readVbatMv(&vbatOk);
    if (!vbatOk) {
      failJob(GD_BLKX_ERR_NO_VBAT, sc[pos], 0, "vbat_lost");
      goto cleanup;
    }
    if (!committed && s_job.abortReq) {
      failJob(GD_BLKX_ERR_ABORTED, sc[pos], 0, "aborted");
      goto cleanup;
    }

    serviceJobTp();

    uint8_t        op   = sc[pos];
    uint16_t       alen = rdU16LE(&sc[pos + 1]);
    const uint8_t* a    = &sc[pos + 3];
    pos = (uint16_t)(pos + 3U + alen);

    xSemaphoreTake(s_stateMtx, portMAX_DELAY);
    s_job.lastRsp.step       = stepIdx;
    s_job.lastRsp.elapsed_ms = nowMs() - startMs;
    xSemaphoreGive(s_stateMtx);

    if (op == GDJ_OP_END) {
      break;
    } else if (op == GDJ_OP_COMMIT_POINT) {
      committed = true;
      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      s_job.lastRsp.flags |= 0x01U;
      xSemaphoreGive(s_stateMtx);
    } else if (op == GDJ_OP_TP) {
      tpOn     = (a[0] != 0);
      lastTpMs = nowMs();
    } else if (op == GDJ_OP_DRAIN) {
      uint16_t ms = rdU16LE(&a[0]);
      uint32_t dl = nowMs() + ms;
      while (nowMs() < dl) {
        serviceJobTp();
        vTaskDelay(pdMS_TO_TICKS(5));
      }
    } else if (op == GDJ_OP_FUNC_SF) {
      uint8_t frame[8];
      memset(frame, hdr.pad_byte, 8);
      frame[0] = 0xFEU;
      frame[1] = (uint8_t)alen;
      memcpy(&frame[2], a, alen);
      if (!canSendRetry(hdr.bus, hdr.func_id, frame, 8)) {
        failJob(GD_BLKX_ERR_CAN_TX, op, 0, "func_sf_tx");
        goto cleanup;
      }
      lastTpMs = nowMs();
    } else if (op == GDJ_OP_ISOTP) {
      uint8_t        iflags = a[0];
      uint8_t        expSid = a[1];
      uint16_t       p2     = rdU16LE(&a[2]);
      uint32_t       p2s    = rdU32LE(&a[4]);
      const uint8_t* pdu    = &a[8];
      uint16_t       plen   = (uint16_t)(alen - 8U);

      uint8_t rqf = 0;
      if (iflags & GDJ_IF_FUNCTIONAL) rqf |= GD_BLKX_RQF_FUNCTIONAL;
      if (iflags & GDJ_IF_SEND_ONLY)  rqf |= GD_BLKX_RQF_NO_RESPONSE;
      if (expSid == 0)                rqf |= GD_BLKX_RQF_ANY_SID;

      uint16_t rlen = 0;
      uint8_t  nrc  = 0;
      GdBlkxStatus st = runIsotpTransaction(
          hdr.bus, rqf, hdr.tx_id, hdr.rx_id, hdr.func_id,
          p2, p2s, hdr.pad_byte, 0, pdu, plen, expSid,
          s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
      lastTpMs = nowMs();

      if (st != GD_BLKX_OK && (iflags & GDJ_IF_FUNC_FALLBACK) && plen <= 6U) {
        st = runIsotpTransaction(
            hdr.bus, (uint8_t)(rqf | GD_BLKX_RQF_FUNCTIONAL), hdr.tx_id, hdr.rx_id, hdr.func_id,
            p2, p2s, hdr.pad_byte, 0, pdu, plen, expSid,
            s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
        lastTpMs = nowMs();
      }
      if (st != GD_BLKX_OK) {
        if (iflags & GDJ_IF_ALLOW_FAIL) {
          xSemaphoreTake(s_stateMtx, portMAX_DELAY);
          s_job.lastRsp.flags      |= 0x04U;
          s_job.lastRsp.soft_status = st;
          s_job.lastRsp.soft_nrc    = nrc;
          xSemaphoreGive(s_stateMtx);
        } else {
          failJob(st, op, nrc, "isotp_step");
          goto cleanup;
        }
      }
    } else if (op == GDJ_OP_SEC27) {
      uint8_t  level  = a[0];
      uint16_t algo   = rdU16LE(&a[1]);
      uint8_t  sflags = a[3];

      uint8_t  reqSeed[2] = { 0x27U, level };
      uint16_t rlen       = 0;
      uint8_t  nrc        = 0;
      GdBlkxStatus st = runIsotpTransaction(
          hdr.bus, 0, hdr.tx_id, hdr.rx_id, hdr.func_id,
          500U, 5000UL, hdr.pad_byte, 0, reqSeed, 2, 0x67U,
          s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
      lastTpMs = nowMs();

      if (st != GD_BLKX_OK || rlen < 3U || s_isotpRxBuf[1] != level) {
        if (st == GD_BLKX_OK) st = GD_BLKX_ERR_PROTOCOL;
        if (sflags & GDJ_SF_TOLERATE_FAIL) {
          xSemaphoreTake(s_stateMtx, portMAX_DELAY);
          s_job.lastRsp.flags      |= 0x04U;
          s_job.lastRsp.soft_status = st;
          s_job.lastRsp.soft_nrc    = nrc;
          xSemaphoreGive(s_stateMtx);
          ++stepIdx;
          continue;
        }
        failJob(st, op, nrc, "sec27_seed");
        goto cleanup;
      }

      uint8_t seedLen = (uint8_t)(rlen - 2U);
      if (seedLen > 6U) seedLen = 6U;
      bool allZero = true;
      for (uint8_t i = 0; i < seedLen; ++i) {
        if (s_isotpRxBuf[2U + i] != 0) { allZero = false; break; }
      }

      if (!allZero) {
        xSemaphoreTake(s_keySem, 0);
        xSemaphoreTake(s_stateMtx, portMAX_DELAY);
        s_job.keyReceived   = false;
        s_job.state         = GD_BLKX_JS_WAIT_KEY;
        s_job.lastRsp.state = GD_BLKX_JS_WAIT_KEY;
        xSemaphoreGive(s_stateMtx);

        GdBlkxJobSeedEvt seedEvt = {};
        seedEvt.job_id   = s_job.jobId;
        seedEvt.step     = stepIdx;
        seedEvt.level    = level;
        seedEvt.seed_len = seedLen;
        seedEvt.algo     = algo;
        memcpy(seedEvt.seed, &s_isotpRxBuf[2], seedLen);
        hostSendSafe(GD_EVT_BLKX_JOB_SEED, 0, &seedEvt, sizeof(seedEvt));

        uint16_t waitBudget = (s_job.keyTimeoutMs == 0) ? 4000U : s_job.keyTimeoutMs;
        uint32_t keyDl      = nowMs() + waitBudget;
        bool     gotKey     = false;
        while (nowMs() < keyDl) {
          if (s_job.abortReq) {
            failJob(GD_BLKX_ERR_ABORTED, op, 0, "aborted_key");
            goto cleanup;
          }
          if (xSemaphoreTake(s_keySem, pdMS_TO_TICKS(20)) == pdTRUE) {
            gotKey = true;
            break;
          }
          serviceJobTp();
        }

        GdBlkxJobKeyReq kr = {};
        xSemaphoreTake(s_stateMtx, portMAX_DELAY);
        gotKey              = gotKey && s_job.keyReceived;
        kr                  = s_job.keyReply;
        s_job.state         = GD_BLKX_JS_RUNNING;
        s_job.lastRsp.state = GD_BLKX_JS_RUNNING;
        xSemaphoreGive(s_stateMtx);

        if (!gotKey || kr.status != 0 || kr.key_len == 0 || kr.key_len > 6U) {
          failJob(GD_BLKX_ERR_NO_KEY, op, 0, "sec27_no_key");
          goto cleanup;
        }

        uint8_t keyPdu[8];
        keyPdu[0] = 0x27U;
        keyPdu[1] = (uint8_t)(level + 1U);
        memcpy(&keyPdu[2], kr.key, kr.key_len);

        st = runIsotpTransaction(
            hdr.bus, 0, hdr.tx_id, hdr.rx_id, hdr.func_id,
            500U, 5000UL, hdr.pad_byte, 0, keyPdu, (uint16_t)(2U + kr.key_len), 0x67U,
            s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
        lastTpMs = nowMs();

        if (st != GD_BLKX_OK) {
          if (sflags & GDJ_SF_TOLERATE_FAIL) {
            xSemaphoreTake(s_stateMtx, portMAX_DELAY);
            s_job.lastRsp.flags      |= 0x04U;
            s_job.lastRsp.soft_status = st;
            s_job.lastRsp.soft_nrc    = nrc;
            xSemaphoreGive(s_stateMtx);
          } else {
            failJob(st, op, nrc, "sec27_key_rej");
            goto cleanup;
          }
        }
      }
    } else if (op == GDJ_OP_A5_PROG) {
      uint16_t settleMs = rdU16LE(&a[0]);
      uint8_t  a501[2]  = { 0xA5U, 0x01U };
      uint16_t rlen     = 0;
      uint8_t  nrc      = 0;
      GdBlkxStatus st = runIsotpTransaction(
          hdr.bus, 0, hdr.tx_id, hdr.rx_id, hdr.func_id,
          500U, 5000UL, hdr.pad_byte, 0, a501, 2, 0xE5U,
          s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
      if (st != GD_BLKX_OK) {
        st = runIsotpTransaction(
            hdr.bus, GD_BLKX_RQF_FUNCTIONAL, hdr.tx_id, hdr.rx_id, hdr.func_id,
            500U, 5000UL, hdr.pad_byte, 0, a501, 2, 0xE5U,
            s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
      }
      if (st != GD_BLKX_OK) {
        failJob(st, op, nrc, "a5_01_fail");
        goto cleanup;
      }
      uint8_t a503[2] = { 0xA5U, 0x03U };
      st = runIsotpTransaction(
          hdr.bus, GD_BLKX_RQF_NO_RESPONSE, hdr.tx_id, hdr.rx_id, hdr.func_id,
          100U, 100UL, hdr.pad_byte, 0, a503, 2, 0,
          s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
      if (st != GD_BLKX_OK) {
        failJob(st, op, 0, "a5_03_tx");
        goto cleanup;
      }
      if (settleMs > 0) vTaskDelay(pdMS_TO_TICKS(settleMs));
      lastTpMs = nowMs();
    } else if (op == GDJ_OP_UPLOAD) {
      uint8_t  sub     = a[0];
      uint16_t chunk   = rdU16LE(&a[1]);
      uint32_t addr    = rdU32LE(&a[3]);
      uint16_t blobOff = rdU16LE(&a[7]);
      uint16_t ulen    = rdU16LE(&a[9]);
      uint8_t  expSid  = a[11];
      uint16_t p2      = rdU16LE(&a[12]);
      uint32_t p2s     = rdU32LE(&a[14]);

      uint16_t done = 0;
      do {
        uint16_t clen   = (ulen > done) ? (uint16_t)(ulen - done) : 0U;
        if (clen > chunk) clen = chunk;
        bool     isLast = (done + clen >= ulen);
        uint8_t  cSub   = isLast ? sub : (uint8_t)(sub & 0x7FU);
        uint32_t cAddr  = addr + done;

        uint8_t* txPdu = s_execIsoJob.pdu;
        txPdu[0] = 0x36U;
        txPdu[1] = cSub;
        txPdu[2] = (uint8_t)((cAddr >> 24) & 0xFFU);
        txPdu[3] = (uint8_t)((cAddr >> 16) & 0xFFU);
        txPdu[4] = (uint8_t)((cAddr >> 8) & 0xFFU);
        txPdu[5] = (uint8_t)(cAddr & 0xFFU);
        if (clen > 0) memcpy(&txPdu[6], &blob[blobOff + done], clen);

        uint16_t rlen = 0;
        uint8_t  nrc  = 0;
        GdBlkxStatus st = runIsotpTransaction(
            hdr.bus, (expSid == 0) ? GD_BLKX_RQF_ANY_SID : 0,
            hdr.tx_id, hdr.rx_id, hdr.func_id,
            p2, p2s, hdr.pad_byte, 0, txPdu, (uint16_t)(6U + clen), expSid,
            s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
        lastTpMs = nowMs();
        if (st != GD_BLKX_OK) {
          failJob(st, op, nrc, "upload_36");
          goto cleanup;
        }
        done = (uint16_t)(done + clen);
      } while (done < ulen);
    } else if (op == GDJ_OP_RESTORE) {
      tpOn = false;
      runJobRestoreSequence(hdr, rdU16LE(&a[0]));
      lastTpMs = nowMs();
    } else if (op == GDJ_OP_BURST_ARM) {
      burstArm(hdr.bus, rdU16LE(&a[0]), rdU16LE(&a[2]), rdU16LE(&a[4]));
    } else if (op == GDJ_OP_BURST_WAIT) {
      uint16_t bFrames = 0;
      uint8_t  bFlags  = 0;
      uint32_t bCrc    = 0;
      uint8_t  bufId   = burstFinalize(rdU16LE(&a[0]), rdU16LE(&a[2]), &bFrames, &bFlags, &bCrc);

      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      s_job.lastRsp.result_buf_id = bufId;
      s_job.lastRsp.result_frames = bFrames;
      s_job.lastRsp.result_len    = (uint16_t)(bFrames * sizeof(GdBlkxCanRec));
      s_job.lastRsp.crc32         = bCrc;
      if (bFlags & GD_BLKX_BF_COMPLETE) s_job.lastRsp.flags |= 0x02U;
      xSemaphoreGive(s_stateMtx);
    }
    ++stepIdx;
  }

  {
    xSemaphoreTake(s_stateMtx, portMAX_DELAY);
    s_job.state              = GD_BLKX_JS_DONE_OK;
    s_job.lastRsp.status     = GD_BLKX_OK;
    s_job.lastRsp.state      = GD_BLKX_JS_DONE_OK;
    s_job.lastRsp.step       = stepIdx;
    s_job.lastRsp.elapsed_ms = nowMs() - startMs;
    strncpy(s_job.lastRsp.msg, "ok", sizeof(s_job.lastRsp.msg) - 1);
    GdBlkxJobRsp doneEvt = s_job.lastRsp;
    xSemaphoreGive(s_stateMtx);
    hostSendSafe(GD_EVT_BLKX_JOB_DONE, 0, &doneEvt, sizeof(doneEvt));
  }

cleanup:
  portENTER_CRITICAL(&s_mux);
  s_burstArmed   = false;
  s_ownedBusMask &= (uint8_t)~(1U << hdr.bus);
  portEXIT_CRITICAL(&s_mux);
}

static void fillStrmRspLocked(GdBlkxStrmRsp& rsp, uint8_t status) {
  memset(&rsp, 0, sizeof(rsp));
  rsp.status             = status;
  rsp.sess_id            = s_strm.cfg.sess_id;
  rsp.state              = s_strm.state;
  rsp.nrc                = s_strm.nrc;
  rsp.next_expected_seq  = s_strm.nextExpectedSeq;
  rsp.last_ecu_acked_seq = s_strm.lastEcuAckedSeq;
  rsp.failed_seq         = s_strm.failedSeq;
  rsp.buffered           = s_strm.count;
  rsp.window             = s_strm.grantedWindow;
  rsp.tp_sent            = s_strm.tpSent;
  rsp.tp_acked           = s_strm.tpAcked;
  uint32_t extraHold     = (s_strm.state == GD_BLKX_SS_HOLD_ALIVE && s_strm.holdStartMs != 0)
                             ? (nowMs() - s_strm.holdStartMs) : 0U;
  rsp.hold_ms            = s_strm.holdAccumMs + extraHold;
  rsp.last_result        = s_strm.lastResult;
  rsp.link_drops         = s_strm.linkDrops;
  rsp.vbat_mv            = readVbatMv(nullptr);
}

static void strmClearQueueLocked() {
  for (uint8_t i = 0; i < s_strm.maxSlots; ++i) {
    s_strm.slots[i].occupied = false;
    s_strm.slots[i].pduLen   = 0;
  }
  s_strm.head  = 0;
  s_strm.count = 0;
}

static void strmSendAutonomousTp(const GdBlkxStrmOpenReq& cfg) {
  if (cfg.tp_mode == 0) return;
  uint8_t frame[8] = { 0 };
  if (cfg.tp_mode == 2U) {
    frame[0] = 0xFEU;
    frame[1] = 0x01U;
    frame[2] = 0x3EU;
    if (canSendRetry(cfg.bus, cfg.func_id, frame, 8)) {
      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      ++s_strm.tpSent;
      s_strm.lastCanTxMs = nowMs();
      xSemaphoreGive(s_stateMtx);
    }
  } else {
    uint8_t  pdu3e = 0x3EU;
    uint16_t rlen  = 0;
    GdBlkxStatus st = runIsotpTransaction(
        cfg.bus, 0, cfg.tx_id, cfg.rx_id, cfg.func_id,
        120U, 200UL, 0x00U, 0, &pdu3e, 1, 0x7EU,
        s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, nullptr, nullptr);
    xSemaphoreTake(s_stateMtx, portMAX_DELAY);
    ++s_strm.tpSent;
    if (st == GD_BLKX_OK) ++s_strm.tpAcked;
    s_strm.lastCanTxMs = nowMs();
    xSemaphoreGive(s_stateMtx);
  }
}

static void stepStreamEngine() {
  xSemaphoreTake(s_stateMtx, portMAX_DELAY);
  GdBlkxStrmState st = s_strm.state;
  if (st == GD_BLKX_SS_IDLE || st == GD_BLKX_SS_CLOSED) {
    xSemaphoreGive(s_stateMtx);
    return;
  }

  GdBlkxStrmOpenReq cfg = s_strm.cfg;
  bool hasBlock         = (st == GD_BLKX_SS_RUNNING && s_strm.count > 0);
  uint16_t blkSeq       = 0;
  uint16_t blkLen       = 0;
  const uint8_t* blkPtr = nullptr;

  if (hasBlock) {
    StrmSlot& sl = s_strm.slots[s_strm.head];
    blkSeq       = sl.seq;
    blkLen       = sl.pduLen;
    blkPtr       = sl.pdu;
  }
  xSemaphoreGive(s_stateMtx);

  bool vbatOk = true;
  readVbatMv(&vbatOk);
  if (!vbatOk) {
    xSemaphoreTake(s_stateMtx, portMAX_DELAY);
    strmClearQueueLocked();
    s_strm.state      = GD_BLKX_SS_CLOSED;
    s_strm.lastResult = GD_BLKX_ERR_NO_VBAT;
    portENTER_CRITICAL(&s_mux);
    s_ownedBusMask &= (uint8_t)~(1U << cfg.bus);
    portEXIT_CRITICAL(&s_mux);
    xSemaphoreGive(s_stateMtx);
    return;
  }

  if (hasBlock && blkPtr != nullptr) {
    GdBlkxStatus res      = GD_BLKX_ERR_TIMEOUT;
    uint8_t      nrc      = 0;
    uint8_t      tries    = 0;
    uint8_t      maxTries = (uint8_t)(1U + cfg.retries);

    while (tries < maxTries) {
      uint16_t rlen = 0;
      nrc = 0;
      res = runIsotpTransaction(
          cfg.bus, (cfg.expect_sid == 0) ? GD_BLKX_RQF_ANY_SID : 0,
          cfg.tx_id, cfg.rx_id, cfg.func_id,
          cfg.p2_ms, cfg.p2star_ms, 0x00U, 0,
          blkPtr, blkLen, cfg.expect_sid,
          s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
      if (res == GD_BLKX_OK || res == GD_BLKX_ERR_NRC || res == GD_BLKX_ERR_PROTOCOL) {
        break;
      }
      ++tries;
      if (tries < maxTries && cfg.retry_backoff_ms > 0) {
        vTaskDelay(pdMS_TO_TICKS(cfg.retry_backoff_ms));
      }
    }

    GdBlkxStrmRsp ackEvt;
    bool emitAck = false;
    xSemaphoreTake(s_stateMtx, portMAX_DELAY);
    s_strm.lastCanTxMs = nowMs();
    if (s_strm.state == GD_BLKX_SS_RUNNING && s_strm.count > 0 && s_strm.slots[s_strm.head].seq == blkSeq) {
      if (res == GD_BLKX_OK) {
        s_strm.slots[s_strm.head].occupied = false;
        s_strm.head = (uint8_t)((s_strm.head + 1U) % s_strm.maxSlots);
        --s_strm.count;
        s_strm.lastEcuAckedSeq = blkSeq;
        s_strm.lastResult      = GD_BLKX_OK;
        fillStrmRspLocked(ackEvt, GD_BLKX_OK);
        emitAck = true;
      } else {
        strmClearQueueLocked();
        s_strm.state           = GD_BLKX_SS_FAULT;
        s_strm.failedSeq       = blkSeq;
        s_strm.nextExpectedSeq = blkSeq;
        s_strm.nrc             = nrc;
        s_strm.lastResult      = res;
        fillStrmRspLocked(ackEvt, res);
        emitAck = true;
      }
    }
    xSemaphoreGive(s_stateMtx);

    if (emitAck && (!s_hal.hostLinkUp || s_hal.hostLinkUp())) {
      hostSendSafe(GD_EVT_BLKX_STRM_ACK, 0, &ackEvt, sizeof(ackEvt));
    }
    return;
  }

  uint32_t now      = nowMs();
  bool     linkUp   = (s_hal.hostLinkUp == nullptr) ? true : s_hal.hostLinkUp();
  bool     silenced = (now - s_lastHostRxMs) >= GD_BLKX_HOST_SILENCE_MS;
  bool     needTp   = false;

  xSemaphoreTake(s_stateMtx, portMAX_DELAY);
  if (s_strm.state == GD_BLKX_SS_RUNNING && (!linkUp || s_linkDownEdge || silenced)) {
    s_linkDownEdge     = false;
    s_strm.state       = GD_BLKX_SS_HOLD_ALIVE;
    s_strm.holdStartMs = now;
    ++s_strm.linkDrops;
  }

  if (s_strm.state == GD_BLKX_SS_HOLD_ALIVE && cfg.hold_alive_max_ms > 0) {
    uint32_t held = s_strm.holdAccumMs + (now - s_strm.holdStartMs);
    if (held >= cfg.hold_alive_max_ms) {
      s_strm.holdAccumMs = held;
      s_strm.holdStartMs = 0;
      s_strm.state       = GD_BLKX_SS_CLOSED;
      s_strm.lastResult  = GD_BLKX_ERR_LINK_LOST;
      portENTER_CRITICAL(&s_mux);
      s_ownedBusMask &= (uint8_t)~(1U << cfg.bus);
      portEXIT_CRITICAL(&s_mux);
      xSemaphoreGive(s_stateMtx);
      return;
    }
  }

  uint16_t tpInt = (cfg.tp_interval_ms == 0) ? GD_BLKX_HOLD_TP_MS : cfg.tp_interval_ms;
  if (cfg.tp_mode != 0 &&
      (s_strm.state == GD_BLKX_SS_HOLD_ALIVE || s_strm.state == GD_BLKX_SS_FAULT || s_strm.state == GD_BLKX_SS_RUNNING) &&
      (now - s_strm.lastCanTxMs) >= tpInt) {
    needTp = true;
  }
  xSemaphoreGive(s_stateMtx);

  if (needTp) {
    strmSendAutonomousTp(cfg);
  }
}

static void blkxExecTask(void*) {
  while (true) {
    xSemaphoreTake(s_execWakeSem, pdMS_TO_TICKS(25));

    ExecReqType reqType = s_execPending;
    if (reqType == EXEC_ISOTP_REQ) {
      const ExecIsotpJob& jb = s_execIsoJob;
      portENTER_CRITICAL(&s_mux);
      s_ownedBusMask |= (uint8_t)(1U << jb.req.bus);
      portEXIT_CRITICAL(&s_mux);

      const uint32_t t0 = nowMs();
      if ((jb.req.flags & GD_BLKX_RQF_BURST) != 0 && jb.req.burst_can_id != 0) {
        burstArm(jb.req.bus, jb.req.burst_can_id, jb.req.burst_expect_frames, jb.req.burst_max_frames);
      }

      uint16_t respLen    = 0;
      uint8_t  nrc        = 0;
      uint16_t pendingCnt = 0;
      GdBlkxStatus st = runIsotpTransaction(
          jb.req.bus, jb.req.flags, jb.req.tx_id, jb.req.rx_id, jb.req.func_id,
          jb.req.p2_ms, jb.req.p2star_ms, jb.req.pad_byte, jb.req.stmin_floor_x100us,
          jb.pdu, jb.req.pdu_len, 0,
          s_isotpRxBuf, sizeof(s_isotpRxBuf), &respLen, &nrc, &pendingCnt);

      GdBlkxIsotpRsp rsp = {};
      rsp.status        = st;
      rsp.nrc           = nrc;
      rsp.pending_count = pendingCnt;
      rsp.resp_len      = respLen;

      if ((jb.req.flags & GD_BLKX_RQF_BURST) != 0 && jb.req.burst_can_id != 0) {
        uint32_t maxBurstWait = (jb.req.p2_ms == 0) ? 500UL : jb.req.p2_ms;
        rsp.burst_buf_id = burstFinalize(jb.req.burst_quiet_ms, maxBurstWait,
                                         &rsp.burst_frames, &rsp.burst_flags, &rsp.burst_crc32);
      }

      if (respLen > 0) {
        if (respLen <= GD_BLKX_INLINE_MAX) {
          rsp.inline_len = respLen;
        } else {
          rsp.inline_len  = 0;
          rsp.resp_buf_id = allocPoolBuf(s_isotpRxBuf, respLen, nullptr);
          if (rsp.resp_buf_id == 0) rsp.status = GD_BLKX_ERR_NO_MEM;
        }
      }
      rsp.elapsed_ms = nowMs() - t0;

      memcpy(s_execTxBuf, &rsp, sizeof(rsp));
      if (rsp.inline_len > 0) {
        memcpy(s_execTxBuf + sizeof(rsp), s_isotpRxBuf, rsp.inline_len);
      }

      portENTER_CRITICAL(&s_mux);
      s_ownedBusMask &= (uint8_t)~(1U << jb.req.bus);
      portEXIT_CRITICAL(&s_mux);

      s_execPending = EXEC_NONE;
      hostSendSafe(GD_RSP_BLKX_ISOTP, jb.seq, s_execTxBuf, (uint16_t)(sizeof(rsp) + rsp.inline_len));
    } else if (reqType == EXEC_JOB_RUN) {
      executeStagedJob();
      s_execPending = EXEC_NONE;
    }

    stepStreamEngine();
  }
}

static void handleHostCommand(const HostFrameMsg& m) {
  const uint8_t* p   = m.heapBuf;
  const uint16_t len = m.len;

  switch (m.cmd) {
    case GD_CMD_BLKX_HELLO: {
      if (len >= sizeof(GdBlkxHelloReq)) {
        GdBlkxHelloReq req;
        memcpy(&req, p, sizeof(req));
        s_linkType = req.link;
        s_linkMtu  = req.link_mtu;
      }
      GdBlkxHelloRsp rsp = {};
      rsp.ver            = GD_BLKX_VERSION;
      rsp.features       = GD_BLKX_FEAT_ALL;
      if (s_linkType == 1U && s_linkMtu >= 64U) {
        uint16_t fit = (uint16_t)((s_linkMtu - 28U) & ~3U);
        rsp.max_chunk = (fit > 480U) ? 480U : fit;
      } else {
        rsp.max_chunk = 512U;
      }
      rsp.buf_pool_bytes  = s_arenaBytes;
      rsp.job_max_bytes   = GD_BLKX_JOB_MAX_BYTES;
      rsp.strm_pdu_max    = GD_BLKX_STRM_PDU_MAX;
      rsp.strm_window_max = s_strm.maxSlots;
      bool vbatOk         = true;
      rsp.vbat_mv         = readVbatMv(&vbatOk);
      rsp.vbat_present    = vbatOk ? 1U : 0U;
      rsp.hold_tp_ms      = GD_BLKX_HOLD_TP_MS;
      rsp.host_silence_ms = GD_BLKX_HOST_SILENCE_MS;
      hostSendSafe(GD_RSP_BLKX_HELLO, m.seq, &rsp, sizeof(rsp));
      break;
    }

    case GD_CMD_BLKX_HOST_ALIVE:
      break;

    case GD_CMD_BLKX_ISOTP_REQ: {
      GdBlkxIsotpRsp errRsp = {};
      if (len < sizeof(GdBlkxIsotpReq)) {
        errRsp.status = GD_BLKX_ERR_BAD_ARG;
        hostSendSafe(GD_RSP_BLKX_ISOTP, m.seq, &errRsp, sizeof(errRsp));
        break;
      }
      GdBlkxIsotpReq req;
      memcpy(&req, p, sizeof(req));
      if (req.bus > 1U || req.pdu_len == 0 || req.pdu_len > kIsotpMaxPdu ||
          len < sizeof(GdBlkxIsotpReq) + req.pdu_len) {
        errRsp.status = GD_BLKX_ERR_BAD_ARG;
        hostSendSafe(GD_RSP_BLKX_ISOTP, m.seq, &errRsp, sizeof(errRsp));
        break;
      }

      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      bool busy = (s_execPending != EXEC_NONE) ||
                  (s_job.state == GD_BLKX_JS_RUNNING || s_job.state == GD_BLKX_JS_WAIT_KEY) ||
                  (s_strm.state == GD_BLKX_SS_RUNNING && s_strm.count > 0);
      if (!busy) {
        s_execIsoJob.seq = m.seq;
        s_execIsoJob.req = req;
        memcpy(s_execIsoJob.pdu, p + sizeof(GdBlkxIsotpReq), req.pdu_len);
        s_execPending = EXEC_ISOTP_REQ;
      }
      xSemaphoreGive(s_stateMtx);

      if (busy) {
        errRsp.status = GD_BLKX_ERR_BUSY;
        hostSendSafe(GD_RSP_BLKX_ISOTP, m.seq, &errRsp, sizeof(errRsp));
      } else {
        xSemaphoreGive(s_execWakeSem);
      }
      break;
    }

    case GD_CMD_BLKX_BUF_READ: {
      GdBlkxBufReadRsp rsp = {};
      if (len < sizeof(GdBlkxBufReadReq)) {
        rsp.status = GD_BLKX_ERR_BAD_ARG;
        hostSendSafe(GD_RSP_BLKX_BUF_READ, m.seq, &rsp, sizeof(rsp));
        break;
      }
      GdBlkxBufReadReq req;
      memcpy(&req, p, sizeof(req));
      rsp.buf_id = req.buf_id;

      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      BufSlot* sl = findPoolBufLocked(req.buf_id);
      if (!sl || req.chunk == 0 || req.chunk > 1024U) {
        xSemaphoreGive(s_stateMtx);
        rsp.status = !sl ? GD_BLKX_ERR_STATE : GD_BLKX_ERR_BAD_ARG;
        hostSendSafe(GD_RSP_BLKX_BUF_READ, m.seq, &rsp, sizeof(rsp));
        break;
      }

      uint32_t totalLen = sl->len;
      uint32_t totalCrc = sl->crc32;
      uint8_t  win      = (req.window == 0) ? 1U :
                          ((req.window > GD_BLKX_PULL_WINDOW_MAX) ? GD_BLKX_PULL_WINDOW_MAX : req.window);
      uint32_t curOff   = req.offset;
      uint32_t rem      = (curOff < totalLen) ? (totalLen - curOff) : 0U;
      if (req.len > 0 && req.len < rem) rem = req.len;

      uint16_t sentChunks = 0;
      while (rem > 0 && sentChunks < win) {
        uint16_t clen = (rem > req.chunk) ? req.chunk : (uint16_t)rem;
        GdBlkxChunkHdr ch = {};
        ch.buf_id = req.buf_id;
        ch.seq    = sentChunks;
        ch.offset = curOff;
        ch.len    = clen;
        ch.crc16  = gunkdong_crc16_ccitt(sl->data + curOff, clen);

        memcpy(s_cmdTxBuf, &ch, sizeof(ch));
        memcpy(s_cmdTxBuf + sizeof(ch), sl->data + curOff, clen);
        xSemaphoreGive(s_stateMtx);

        hostSendSafe(GD_EVT_BLKX_CHUNK, m.seq, s_cmdTxBuf, (uint16_t)(sizeof(ch) + clen));

        xSemaphoreTake(s_stateMtx, portMAX_DELAY);
        sl = findPoolBufLocked(req.buf_id);
        if (!sl) break;
        curOff = (uint32_t)(curOff + clen);
        rem    = (uint32_t)(rem - clen);
        ++sentChunks;
      }
      xSemaphoreGive(s_stateMtx);

      rsp.status      = GD_BLKX_OK;
      rsp.chunks_sent = sentChunks;
      rsp.buf_len     = totalLen;
      rsp.buf_crc32   = totalCrc;
      hostSendSafe(GD_RSP_BLKX_BUF_READ, m.seq, &rsp, sizeof(rsp));
      break;
    }

    case GD_CMD_BLKX_BUF_FREE: {
      if (len >= sizeof(GdBlkxBufFreeReq)) {
        freePoolBuf(p[0]);
      }
      break;
    }

    case GD_CMD_BLKX_JOB_BEGIN: {
      GdBlkxJobRsp rsp = {};
      if (len < sizeof(GdBlkxJobBeginReq)) {
        rsp.status = GD_BLKX_ERR_BAD_ARG;
        hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
        break;
      }
      GdBlkxJobBeginReq req;
      memcpy(&req, p, sizeof(req));

      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      if (s_job.state == GD_BLKX_JS_RUNNING || s_job.state == GD_BLKX_JS_WAIT_KEY || s_execPending != EXEC_NONE) {
        rsp = s_job.lastRsp;
        rsp.status = GD_BLKX_ERR_BUSY;
      } else if (req.total_len == 0 || req.total_len > GD_BLKX_JOB_MAX_BYTES) {
        rsp.job_id = req.job_id;
        rsp.status = (req.total_len > GD_BLKX_JOB_MAX_BYTES) ? GD_BLKX_ERR_NO_MEM : GD_BLKX_ERR_BAD_ARG;
      } else {
        memset(&s_job, 0, sizeof(s_job));
        s_job.state              = GD_BLKX_JS_STAGING;
        s_job.jobId              = req.job_id;
        s_job.kind               = req.kind;
        s_job.totalLen           = req.total_len;
        s_job.expectedCrc32      = req.crc32;
        s_job.keyTimeoutMs       = (req.key_timeout_ms == 0) ? 4000U : req.key_timeout_ms;
        s_job.lastRsp.status     = GD_BLKX_OK;
        s_job.lastRsp.job_id     = req.job_id;
        s_job.lastRsp.state      = GD_BLKX_JS_STAGING;
        rsp                      = s_job.lastRsp;
      }
      xSemaphoreGive(s_stateMtx);
      hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
      break;
    }

    case GD_CMD_BLKX_JOB_DATA: {
      GdBlkxJobRsp rsp = {};
      if (len < sizeof(GdBlkxJobDataHdr)) {
        rsp.status = GD_BLKX_ERR_BAD_ARG;
        hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
        break;
      }
      GdBlkxJobDataHdr hdr;
      memcpy(&hdr, p, sizeof(hdr));
      const uint8_t* data = p + sizeof(hdr);

      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      if (s_job.state != GD_BLKX_JS_STAGING || hdr.job_id != s_job.jobId) {
        rsp = s_job.lastRsp;
        rsp.status = GD_BLKX_ERR_STATE;
      } else if (len < sizeof(hdr) + hdr.len || (uint32_t)hdr.offset + hdr.len > s_job.totalLen) {
        rsp = s_job.lastRsp;
        rsp.status = GD_BLKX_ERR_BAD_ARG;
      } else if (gunkdong_crc16_ccitt(data, hdr.len) != hdr.crc16) {
        rsp = s_job.lastRsp;
        rsp.status = GD_BLKX_ERR_CRC;
      } else {
        memcpy(&s_job.img[hdr.offset], data, hdr.len);
        uint16_t endPos = (uint16_t)(hdr.offset + hdr.len);
        if (endPos > s_job.stagedBytes) s_job.stagedBytes = endPos;
        s_job.lastRsp.staged_bytes = s_job.stagedBytes;
        s_job.lastRsp.status       = GD_BLKX_OK;
        rsp                        = s_job.lastRsp;
      }
      xSemaphoreGive(s_stateMtx);
      hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
      break;
    }

    case GD_CMD_BLKX_JOB_COMMIT: {
      GdBlkxJobRsp rsp = {};
      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      if (len < sizeof(GdBlkxJobCtlReq) || s_job.state != GD_BLKX_JS_STAGING || p[0] != s_job.jobId) {
        rsp = s_job.lastRsp;
        rsp.status = (len < sizeof(GdBlkxJobCtlReq)) ? GD_BLKX_ERR_BAD_ARG : GD_BLKX_ERR_STATE;
      } else if (s_job.stagedBytes != s_job.totalLen) {
        s_job.state          = GD_BLKX_JS_FAILED;
        s_job.lastRsp.state  = GD_BLKX_JS_FAILED;
        s_job.lastRsp.status = GD_BLKX_ERR_BAD_ARG;
        rsp                  = s_job.lastRsp;
      } else {
        uint32_t crc = gunkdong_crc32_ieee(s_job.img, s_job.totalLen);
        s_job.lastRsp.crc32 = crc;
        if (crc != s_job.expectedCrc32) {
          s_job.state          = GD_BLKX_JS_FAILED;
          s_job.lastRsp.state  = GD_BLKX_JS_FAILED;
          s_job.lastRsp.status = GD_BLKX_ERR_CRC;
        } else {
          GdBlkxStatus vst = validateStagedJob(s_job.img, s_job.totalLen);
          s_job.state          = (vst == GD_BLKX_OK) ? GD_BLKX_JS_VERIFIED : GD_BLKX_JS_FAILED;
          s_job.lastRsp.state  = s_job.state;
          s_job.lastRsp.status = vst;
        }
        rsp = s_job.lastRsp;
      }
      xSemaphoreGive(s_stateMtx);
      hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
      break;
    }

    case GD_CMD_BLKX_JOB_EXEC: {
      GdBlkxJobRsp rsp = {};
      bool wake = false;
      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      if (len < sizeof(GdBlkxJobCtlReq)) {
        rsp.status = GD_BLKX_ERR_BAD_ARG;
      } else if (s_execPending != EXEC_NONE || s_strm.state == GD_BLKX_SS_RUNNING) {
        rsp = s_job.lastRsp;
        rsp.status = GD_BLKX_ERR_BUSY;
      } else if (s_job.state != GD_BLKX_JS_VERIFIED || p[0] != s_job.jobId) {
        rsp = s_job.lastRsp;
        rsp.status = GD_BLKX_ERR_STATE;
      } else {
        bool vbatOk = true;
        readVbatMv(&vbatOk);
        if (!vbatOk) {
          rsp = s_job.lastRsp;
          rsp.status = GD_BLKX_ERR_NO_VBAT;
        } else {
          s_job.abortReq       = false;
          s_job.state          = GD_BLKX_JS_RUNNING;
          s_job.lastRsp.state  = GD_BLKX_JS_RUNNING;
          s_job.lastRsp.status = GD_BLKX_OK;
          s_execPending        = EXEC_JOB_RUN;
          rsp                  = s_job.lastRsp;
          wake                 = true;
        }
      }
      xSemaphoreGive(s_stateMtx);
      hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
      if (wake) xSemaphoreGive(s_execWakeSem);
      break;
    }

    case GD_CMD_BLKX_JOB_KEY: {
      if (len >= sizeof(GdBlkxJobKeyReq)) {
        GdBlkxJobKeyReq kr;
        memcpy(&kr, p, sizeof(kr));
        xSemaphoreTake(s_stateMtx, portMAX_DELAY);
        if (s_job.state == GD_BLKX_JS_WAIT_KEY && kr.job_id == s_job.jobId) {
          s_job.keyReply    = kr;
          s_job.keyReceived = true;
          xSemaphoreGive(s_keySem);
        }
        xSemaphoreGive(s_stateMtx);
      }
      break;
    }

    case GD_CMD_BLKX_JOB_QUERY: {
      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      GdBlkxJobRsp rsp = s_job.lastRsp;
      xSemaphoreGive(s_stateMtx);
      hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
      break;
    }

    case GD_CMD_BLKX_JOB_ABORT: {
      GdBlkxJobRsp rsp = {};
      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      if ((s_job.lastRsp.flags & 0x01U) != 0 &&
          (s_job.state == GD_BLKX_JS_RUNNING || s_job.state == GD_BLKX_JS_WAIT_KEY)) {
        rsp = s_job.lastRsp;
        rsp.status = GD_BLKX_ERR_STATE;
      } else {
        s_job.abortReq = true;
        if (s_job.state == GD_BLKX_JS_STAGING || s_job.state == GD_BLKX_JS_VERIFIED) {
          s_job.state          = GD_BLKX_JS_IDLE;
          s_job.lastRsp.state  = GD_BLKX_JS_IDLE;
          s_job.lastRsp.status = GD_BLKX_ERR_ABORTED;
        }
        xSemaphoreGive(s_keySem);
        rsp = s_job.lastRsp;
      }
      xSemaphoreGive(s_stateMtx);
      hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
      break;
    }

    case GD_CMD_BLKX_STRM_OPEN: {
      GdBlkxStrmRsp rsp = {};
      if (len < sizeof(GdBlkxStrmOpenReq)) {
        rsp.status = GD_BLKX_ERR_BAD_ARG;
        hostSendSafe(GD_RSP_BLKX_STRM, m.seq, &rsp, sizeof(rsp));
        break;
      }
      GdBlkxStrmOpenReq req;
      memcpy(&req, p, sizeof(req));

      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      if (req.bus > 1U || req.window == 0 || req.pdu_max > GD_BLKX_STRM_PDU_MAX) {
        rsp.status = GD_BLKX_ERR_BAD_ARG;
      } else if (s_execPending != EXEC_NONE || s_job.state == GD_BLKX_JS_RUNNING || s_job.state == GD_BLKX_JS_WAIT_KEY) {
        rsp.status = GD_BLKX_ERR_BUSY;
      } else {
        strmClearQueueLocked();
        s_strm.cfg             = req;
        s_strm.grantedWindow   = (req.window > s_strm.maxSlots) ? s_strm.maxSlots : req.window;
        s_strm.state           = GD_BLKX_SS_RUNNING;
        s_strm.nextExpectedSeq = 1;
        s_strm.lastEcuAckedSeq = 0;
        s_strm.failedSeq       = 0;
        s_strm.nrc             = 0;
        s_strm.lastResult      = GD_BLKX_OK;
        s_strm.linkDrops       = 0;
        s_strm.tpSent          = 0;
        s_strm.tpAcked         = 0;
        s_strm.holdStartMs     = 0;
        s_strm.holdAccumMs     = 0;
        s_strm.lastCanTxMs     = nowMs();
        s_linkDownEdge         = false;

        portENTER_CRITICAL(&s_mux);
        s_ownedBusMask |= (uint8_t)(1U << req.bus);
        portEXIT_CRITICAL(&s_mux);
        fillStrmRspLocked(rsp, GD_BLKX_OK);
      }
      xSemaphoreGive(s_stateMtx);
      hostSendSafe(GD_RSP_BLKX_STRM, m.seq, &rsp, sizeof(rsp));
      break;
    }

    case GD_CMD_BLKX_STRM_DATA: {
      GdBlkxStrmRsp rsp = {};
      if (len < sizeof(GdBlkxStrmDataHdr)) {
        rsp.status = GD_BLKX_ERR_BAD_ARG;
        hostSendSafe(GD_RSP_BLKX_STRM, m.seq, &rsp, sizeof(rsp));
        break;
      }
      GdBlkxStrmDataHdr hdr;
      memcpy(&hdr, p, sizeof(hdr));
      const uint8_t* pdu = p + sizeof(hdr);

      bool wake = false;
      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      if ((s_strm.state != GD_BLKX_SS_RUNNING && s_strm.state != GD_BLKX_SS_HOLD_ALIVE && s_strm.state != GD_BLKX_SS_FAULT) ||
          hdr.sess_id != s_strm.cfg.sess_id) {
        fillStrmRspLocked(rsp, GD_BLKX_ERR_STATE);
      } else if (s_strm.state == GD_BLKX_SS_FAULT) {
        fillStrmRspLocked(rsp, s_strm.lastResult);
      } else if (hdr.pdu_len == 0 || hdr.pdu_len > GD_BLKX_STRM_PDU_MAX || len < sizeof(hdr) + hdr.pdu_len) {
        fillStrmRspLocked(rsp, GD_BLKX_ERR_BAD_ARG);
      } else if (gunkdong_crc16_ccitt(pdu, hdr.pdu_len) != hdr.crc16) {
        fillStrmRspLocked(rsp, GD_BLKX_ERR_CRC);
      } else {
        if (s_strm.state == GD_BLKX_SS_HOLD_ALIVE) {
          if (s_strm.holdStartMs != 0) s_strm.holdAccumMs += (nowMs() - s_strm.holdStartMs);
          s_strm.holdStartMs = 0;
          s_strm.state       = GD_BLKX_SS_RUNNING;
        }
        if (hdr.seq != s_strm.nextExpectedSeq) {
          fillStrmRspLocked(rsp, GD_BLKX_ERR_SEQ);
        } else if (s_strm.count >= s_strm.grantedWindow) {
          fillStrmRspLocked(rsp, GD_BLKX_ERR_BUSY);
        } else {
          uint8_t tail = (uint8_t)((s_strm.head + s_strm.count) % s_strm.maxSlots);
          s_strm.slots[tail].occupied = true;
          s_strm.slots[tail].seq      = hdr.seq;
          s_strm.slots[tail].pduLen   = hdr.pdu_len;
          memcpy(s_strm.slots[tail].pdu, pdu, hdr.pdu_len);
          ++s_strm.count;
          s_strm.nextExpectedSeq = (hdr.seq == 0xFFFFU) ? 1U : (uint16_t)(hdr.seq + 1U);
          fillStrmRspLocked(rsp, GD_BLKX_OK);
          wake = true;
        }
      }
      xSemaphoreGive(s_stateMtx);
      hostSendSafe(GD_RSP_BLKX_STRM, m.seq, &rsp, sizeof(rsp));
      if (wake) xSemaphoreGive(s_execWakeSem);
      break;
    }

    case GD_CMD_BLKX_STRM_QUERY: {
      GdBlkxStrmRsp rsp = {};
      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      if (s_strm.state == GD_BLKX_SS_HOLD_ALIVE) {
        if (s_strm.holdStartMs != 0) s_strm.holdAccumMs += (nowMs() - s_strm.holdStartMs);
        s_strm.holdStartMs = 0;
        s_strm.state       = GD_BLKX_SS_RUNNING;
      }
      fillStrmRspLocked(rsp, (s_strm.state == GD_BLKX_SS_FAULT) ? s_strm.lastResult : GD_BLKX_OK);
      xSemaphoreGive(s_stateMtx);
      hostSendSafe(GD_RSP_BLKX_STRM, m.seq, &rsp, sizeof(rsp));
      break;
    }

    case GD_CMD_BLKX_STRM_CLOSE: {
      GdBlkxStrmRsp rsp = {};
      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      uint8_t bus = s_strm.cfg.bus;
      strmClearQueueLocked();
      if (s_strm.state == GD_BLKX_SS_HOLD_ALIVE && s_strm.holdStartMs != 0) {
        s_strm.holdAccumMs += (nowMs() - s_strm.holdStartMs);
        s_strm.holdStartMs = 0;
      }
      s_strm.state = GD_BLKX_SS_CLOSED;
      portENTER_CRITICAL(&s_mux);
      s_ownedBusMask &= (uint8_t)~(1U << bus);
      portEXIT_CRITICAL(&s_mux);
      fillStrmRspLocked(rsp, GD_BLKX_OK);
      xSemaphoreGive(s_stateMtx);
      hostSendSafe(GD_RSP_BLKX_STRM, m.seq, &rsp, sizeof(rsp));
      break;
    }

    default:
      break;
  }
}

static void blkxCmdTask(void*) {
  HostFrameMsg msg;
  while (true) {
    if (xQueueReceive(s_hostCmdQ, &msg, portMAX_DELAY) == pdTRUE) {
      handleHostCommand(msg);
      if (msg.heapBuf != nullptr) free(msg.heapBuf);
    }
  }
}

}  // namespace

bool gdBlkxC6Begin(const GdBlkxC6Hal& hal, uint32_t poolBytes, UBaseType_t prio, BaseType_t core) {
  if (s_started) return true;
  if (!hal.canSend || !hal.hostSend || !hal.hostLinkUp) return false;

  const uint32_t minArena  = (uint32_t)(kBufSlotCount * kBufSlotCap + 2U * GD_BLKX_STRM_PDU_MAX);
  const uint32_t idealMax  = (uint32_t)(kBufSlotCount * kBufSlotCap + GD_BLKX_STRM_WINDOW_MAX * GD_BLKX_STRM_PDU_MAX);
  uint32_t targetBytes     = (poolBytes > idealMax) ? idealMax : ((poolBytes < minArena) ? minArena : poolBytes);
  const uint32_t freeHeap  = esp_get_free_heap_size();
  const uint32_t reserve   = 40960U; // Keep >= 40 KB free for BLE GATT + task stacks
  if (freeHeap > (reserve + minArena) && (freeHeap - reserve) < targetBytes) {
    targetBytes = freeHeap - reserve;
  } else if (freeHeap <= (reserve + minArena)) {
    targetBytes = minArena;
  }
  uint32_t allocBytes = targetBytes;
  while (allocBytes >= minArena) {
    s_arena = static_cast<uint8_t*>(malloc(allocBytes));
    if (s_arena) break;
    allocBytes -= GD_BLKX_STRM_PDU_MAX;
  }
  if (!s_arena) return false;
  s_arenaBytes = allocBytes;

  uint32_t off = 0;
  for (size_t i = 0; i < kBufSlotCount; ++i) {
    s_bufSlots[i].used  = false;
    s_bufSlots[i].bufId = 0;
    s_bufSlots[i].len   = 0;
    s_bufSlots[i].data  = s_arena + off;
    off += kBufSlotCap;
  }

  uint8_t strmSlots = 0;
  while (strmSlots < GD_BLKX_STRM_WINDOW_MAX && (off + GD_BLKX_STRM_PDU_MAX) <= allocBytes) {
    s_strm.slots[strmSlots].occupied = false;
    s_strm.slots[strmSlots].pduLen   = 0;
    s_strm.slots[strmSlots].pdu      = s_arena + off;
    off += GD_BLKX_STRM_PDU_MAX;
    ++strmSlots;
  }
  s_strm.maxSlots = strmSlots;

  s_hal          = hal;
  s_lastHostRxMs = nowMs();
  s_hostTxMtx    = xSemaphoreCreateMutex();
  s_stateMtx     = xSemaphoreCreateMutex();
  s_execWakeSem  = xSemaphoreCreateBinary();
  s_keySem       = xSemaphoreCreateBinary();
  s_hostCmdQ     = xQueueCreate(kHostCmdQueueLen, sizeof(HostFrameMsg));
  s_canIsoQ      = xQueueCreate(kCanIsoQueueLen, sizeof(CanIsoFrame));

  if (!s_hostTxMtx || !s_stateMtx || !s_execWakeSem || !s_keySem || !s_hostCmdQ || !s_canIsoQ) {
    return false;
  }

  BaseType_t ok1 = xTaskCreatePinnedToCore(blkxCmdTask, "gd_blkx_cmd", 4096, nullptr, prio, nullptr, core);
  BaseType_t ok2 = xTaskCreatePinnedToCore(blkxExecTask, "gd_blkx_exec", 6144, nullptr, prio, nullptr, core);
  s_started = (ok1 == pdPASS && ok2 == pdPASS);
  return s_started;
}

bool gdBlkxC6OnHostFrame(uint8_t cmd, uint8_t seq, const uint8_t* payload, uint16_t len) {
  if (!s_started || cmd < GD_CMD_BLKX_HELLO || cmd > GD_CMD_BLKX_HOST_ALIVE) return false;

  s_lastHostRxMs = nowMs();
  s_linkDownEdge = false;
  if (cmd == GD_CMD_BLKX_HOST_ALIVE) return true;

  if (len > kHostCmdMaxLen) return true;
  uint8_t* copy = nullptr;
  if (len > 0 && payload != nullptr) {
    copy = static_cast<uint8_t*>(malloc(len));
    if (!copy) return true;
    memcpy(copy, payload, len);
  }

  HostFrameMsg msg = { cmd, seq, len, copy };
  if (xQueueSend(s_hostCmdQ, &msg, 0) != pdTRUE) {
    if (copy) free(copy);
  }
  return true;
}

bool gdBlkxC6OnCanRx(uint8_t bus, uint32_t canId, const uint8_t* data, uint8_t dlc, bool ext29) {
  if (!s_started || ext29 || dlc > 8U) return false;

  bool consumed = false;
  bool pushIso  = false;
  uint32_t tsUs = (uint32_t)esp_timer_get_time();

  portENTER_CRITICAL_SAFE(&s_mux);
  if (s_burstArmed && bus == s_burstBus && (uint16_t)canId == s_burstCanId) {
    if (s_burstCount < s_burstMax) {
      GdBlkxCanRec& r = s_burstRecs[s_burstCount++];
      r.dlc    = dlc;
      r.bus    = bus;
      r.can_id = (uint16_t)canId;
      r.ts_us  = tsUs;
      memset(r.data, 0, 8);
      if (data && dlc > 0) memcpy(r.data, data, dlc);
      s_burstLastMs = (uint32_t)(tsUs / 1000UL);
    } else {
      s_burstFlags |= GD_BLKX_BF_TRUNCATED;
    }
    consumed = true;
  }

  if (s_isoActive && bus == s_isoBus && (uint16_t)canId == s_isoRxId) {
    pushIso  = true;
    consumed = true;
  }
  portEXIT_CRITICAL_SAFE(&s_mux);

  if (consumed) {
    gunkdong_led_pulse_rx();
  }
  if (pushIso) {
    CanIsoFrame f = {};
    f.bus   = bus;
    f.dlc   = dlc;
    f.canId = (uint16_t)canId;
    f.tsUs  = tsUs;
    if (data && dlc > 0) memcpy(f.data, data, dlc);

    if (xPortInIsrContext()) {
      BaseType_t hpw = pdFALSE;
      xQueueSendFromISR(s_canIsoQ, &f, &hpw);
      if (hpw == pdTRUE) portYIELD_FROM_ISR();
    } else {
      xQueueSend(s_canIsoQ, &f, 0);
    }
  }
  return consumed;
}

void gdBlkxC6OnHostLinkChange(bool up) {
  if (!s_started) return;
  if (up) {
    s_lastHostRxMs = nowMs();
    s_linkDownEdge = false;
  } else {
    s_linkDownEdge = true;
    xSemaphoreGive(s_execWakeSem);
  }
}

bool gdBlkxC6OwnsBus(uint8_t bus) {
  if (bus > 1U) return false;
  return (s_ownedBusMask & (uint8_t)(1U << bus)) != 0;
}

uint32_t gdBlkxC6CapFlags() {
  return GD_CAP_BLKX;
}

uint8_t gdBlkxC6HbFlags() {
  uint8_t fl = 0;
  if (s_strm.state == GD_BLKX_SS_HOLD_ALIVE) {
    fl |= (GD_HB_FLG_SESSION_HELD_ALIVE | GD_HB_FLG_JOB_ARMED | GD_HB_FLG_DIAG_KILLSWITCH);
  } else if (s_ownedBusMask != 0 || s_strm.state == GD_BLKX_SS_RUNNING || s_strm.state == GD_BLKX_SS_FAULT) {
    fl |= (GD_HB_FLG_JOB_ARMED | GD_HB_FLG_DIAG_KILLSWITCH);
  }
  return fl;
}