/*
 * GunkDong(TM) ESP32-C6 - BLKX Buffered Block-Transfer Engine (drop-in module)
 * Matches gunkdong_blkx_proto.h v0x01, gunkdong_cobs_proto.h v2.0, and gd_blkx_c6.h
 */
#include "gd_blkx_c6.h"
#include "gunkdong_led.h"
#include "gunkdong_proto_cobs.h"
#include "gunkdong_stage_partition.h"
#include "gunkdong_twai.h"
#include "gunkdong_vehicle.h"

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
static constexpr size_t   kHostCmdQueueLen = 16U;    // >= 8-chunk BLE sliding window + control margin
static constexpr size_t   kCanIsoQueueLen  = 48U;
static constexpr size_t   kBurstMaxRecs    = 264U;   // 264 * 16 = 4,224 B (covers 80 & 148-frame bursts)
static constexpr size_t   kBufSlotCount    = 2U;
static constexpr size_t   kBufSlotCap      = 4224U;  // 4 * 4,224 = 16,896 B reserved for BUF_READ
static constexpr size_t   kIsotpMaxPdu     = 4095U;  // Classic ISO 15765-2 12-bit FF max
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
static uint8_t              s_strmActiveTxBuf[GD_BLKX_STRM_PDU_MAX];
static bool                 s_strmTxInFlight = false;
static uint8_t              s_cmdTxBuf[1400];
static uint8_t              s_execTxBuf[1400];

static struct {
  GdBlkxJobState  state;
  uint8_t         jobId;
  uint8_t         kind;
  bool            inStageFlash;
  bool            benchOverrideOk;
  uint16_t        minVbatMv;
  uint32_t        totalLen32;
  uint32_t        stagedBytes32;
  uint32_t        totalUploadBytes32;
  uint32_t        doneUploadBytes32;
  uint32_t        expectedCrc32;
  uint8_t         expectedSha256[32];
  uint16_t        keyTimeoutMs;
  volatile bool   abortReq;
  GdBlkxJobRsp    lastRsp;
  GdBlkxJobKeyReq keyReply;
  bool            keyReceived;
  uint8_t         img[GD_BLKX_JOB_MAX_BYTES];
} s_job = {};

static int64_t s_blkxLastRxDoneUs[2] = {0, 0};

static void promoteActiveBusAndSwcan() {
  uint16_t mv = (s_hal.vbatMv != nullptr) ? s_hal.vbatMv() : 0U;
  if (mv == 0U || mv >= 8000U || s_job.benchOverrideOk) {
    if (!gunkdong_twai_is_host_active()) {
      gunkdong_twai_set_host_active(true);
    }
    if (gunkdong_swcan_get_mode() == SWCAN_MODE_SLEEP) {
      gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, false);
    }
  }
}

static void saveJobMetaV2(uint8_t bus, uint16_t txId, uint16_t rxId, bool committed) {
  if (!s_job.inStageFlash) return;
  GdBlkxStageMetaV2 meta = {};
  meta.magic              = GD_BLKX_STAGE_META_MAGIC;
  meta.version            = 0x0002U;
  meta.job_id             = s_job.jobId;
  meta.kind               = s_job.kind;
  meta.state              = static_cast<uint8_t>(s_job.state);
  meta.bus                = bus;
  meta.committed          = committed ? 1U : 0U;
  meta.last_nrc           = s_job.lastRsp.nrc;
  meta.tx_id              = txId;
  meta.rx_id              = rxId;
  meta.total_len          = s_job.totalLen32;
  meta.image_crc32        = s_job.expectedCrc32;
  memcpy(meta.image_sha256, s_job.expectedSha256, 32U);
  meta.progress_bytes     = s_job.lastRsp.progress_bytes32;
  meta.total_upload_bytes = s_job.lastRsp.total_bytes32;
  meta.last_step          = s_job.lastRsp.step;
  meta.last_status        = s_job.lastRsp.status;
  meta.meta_crc32         = gunkdong_crc32_ieee(reinterpret_cast<const uint8_t*>(&meta),
                                                sizeof(meta) - sizeof(uint32_t));
  (void)gdStageWriteMetaSector0(&meta, sizeof(meta));
}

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

static uint32_t parseStminUs(uint8_t stmin, uint8_t bus, uint8_t floorX100us) {
  uint32_t us = 0;
  if (stmin <= 0x7FU) {
    us = (uint32_t)stmin * 1000UL;
  } else if (stmin >= 0xF1U && stmin <= 0xF9U) {
    us = (uint32_t)(stmin - 0xF0U) * 100UL;
  } else {
    us = 127000UL;
  }
  const uint32_t minBusUs = (bus == 1U) ? 5000UL : 1500UL; // >= 1,200 us P-Bus, >= 5,000 us I-Bus
  uint32_t floorUs = (uint32_t)floorX100us * 100UL;
  if (floorUs < minBusUs) floorUs = minBusUs;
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

static void enforceBlkxP3Turnaround(uint8_t bus) {
  if (bus > 1U || s_blkxLastRxDoneUs[bus] == 0) return;
  const int64_t p3MinUs = (bus == 1U) ? 20000LL : 12000LL; // >= 12 ms P-Bus, >= 20 ms I-Bus
  while (true) {
    const int64_t dt = esp_timer_get_time() - s_blkxLastRxDoneUs[bus];
    if (dt >= p3MinUs) break;
    const int64_t rem = p3MinUs - dt;
    if (rem >= 2000LL) vTaskDelay(pdMS_TO_TICKS((uint32_t)(rem / 1000LL)));
    else if (rem > 0LL) esp_rom_delay_us((uint32_t)rem);
  }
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
  if (pduLen == 0 || pduLen > kIsotpMaxPdu || pdu == nullptr) return GD_BLKX_ERR_BAD_ARG;
  if (((flags & GD_BLKX_RQF_FUNCTIONAL) == 0U) && !gunkdong_is_safe_sdm_isotp_tx(txId, pdu, pduLen)) {
    return GD_BLKX_ERR_BAD_ARG;
  }

  const bool isFunc   = (flags & GD_BLKX_RQF_FUNCTIONAL) != 0;
  const bool noResp   = (flags & GD_BLKX_RQF_NO_RESPONSE) != 0;
  const bool no78Wait = (flags & GD_BLKX_RQF_NO_78_WAIT) != 0;
  const bool anySid   = (flags & GD_BLKX_RQF_ANY_SID) != 0;

  if (isFunc && pduLen > 6U) return GD_BLKX_ERR_BAD_ARG;

  uint16_t effP2     = (p2Ms == 0) ? 250U : p2Ms;
  uint32_t effP2Star = (p2StarMs < effP2) ? 5000UL : p2StarMs;

  enforceBlkxP3Turnaround(bus);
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
    uint32_t stminUs   = parseStminUs(0, bus, stminFloorX100us);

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
                stminUs   = parseStminUs(rx.data[2], bus, stminFloorX100us);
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
      if (bus <= 1U) s_blkxLastRxDoneUs[bus] = esp_timer_get_time();
      if (outRespLen)    *outRespLen    = rxTotal;
      if (outNrc)        *outNrc        = nrc;
      if (outPendingCnt) *outPendingCnt = pendingCnt;
      return GD_BLKX_ERR_NRC;
    }

    isoUnbindRx();
    if (bus <= 1U) s_blkxLastRxDoneUs[bus] = esp_timer_get_time();
    if (outRespLen)    *outRespLen    = rxTotal;
    if (outPendingCnt) *outPendingCnt = pendingCnt;

    if (!anySid) {
      uint8_t wantSid = (explicitExpectSid != 0) ? explicitExpectSid : (uint8_t)(pdu[0] + 0x40U);
      if (outRxBuf[0] != wantSid) return GD_BLKX_ERR_PROTOCOL;
    }
    return GD_BLKX_OK;
  }
}

static GdBlkxStatus validateScriptBytes(const uint8_t* sc, uint32_t scriptLen, uint32_t blobLen,
                                        uint32_t* outTotalUploadBytes) {
  if (outTotalUploadBytes) *outTotalUploadBytes = 0U;
  uint32_t pos    = 0U;
  bool     pastCp = false;
  bool     sawEnd = false;

  while (pos < scriptLen) {
    if (pos + 3U > scriptLen) return GD_BLKX_ERR_SCRIPT;
    uint8_t  op   = sc[pos];
    uint16_t alen = rdU16LE(&sc[pos + 1]);
    pos += 3U;
    if (pos + alen > scriptLen) return GD_BLKX_ERR_SCRIPT;
    const uint8_t* a = &sc[pos];

    switch (op) {
      case GDJ_OP_END:
        if (alen != 0) return GD_BLKX_ERR_SCRIPT;
        sawEnd = true;
        pos = scriptLen;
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
        if ((alen != 4U && alen != 6U) || pastCp) return GD_BLKX_ERR_SCRIPT;
        break;
      case GDJ_OP_UPLOAD: {
        if (alen != 18U) return GD_BLKX_ERR_SCRIPT;
        uint16_t chunk   = rdU16LE(&a[1]);
        uint16_t blobOff = rdU16LE(&a[7]);
        uint16_t ulen    = rdU16LE(&a[9]);
        if (chunk == 0 || chunk > 4088U) return GD_BLKX_ERR_SCRIPT;
        if ((uint64_t)blobOff + ulen > blobLen) return GD_BLKX_ERR_SCRIPT;
        if (outTotalUploadBytes) *outTotalUploadBytes += ulen;
        break;
      }
      case GDJ_OP_UPLOAD32: {
        if (alen != 22U) return GD_BLKX_ERR_SCRIPT;
        uint16_t chunk   = rdU16LE(&a[1]);
        uint32_t blobOff = rdU32LE(&a[7]);
        uint32_t ulen    = rdU32LE(&a[11]);
        if (chunk == 0 || chunk > 4088U || ulen == 0U) return GD_BLKX_ERR_SCRIPT;
        if ((uint64_t)blobOff + ulen > blobLen) return GD_BLKX_ERR_SCRIPT;
        if (outTotalUploadBytes) *outTotalUploadBytes += ulen;
        break;
      }
      case GDJ_OP_UPLOAD32_NOADDR: {
        if (alen != 18U) return GD_BLKX_ERR_SCRIPT;
        uint16_t chunk   = rdU16LE(&a[1]);
        uint32_t blobOff = rdU32LE(&a[3]);
        uint32_t ulen    = rdU32LE(&a[7]);
        if (chunk == 0 || chunk > 4092U || ulen == 0U) return GD_BLKX_ERR_SCRIPT;
        if ((uint64_t)blobOff + ulen > blobLen) return GD_BLKX_ERR_SCRIPT;
        if (outTotalUploadBytes) *outTotalUploadBytes += ulen;
        break;
      }
      case GDJ_OP_UPLOAD32_GBF_STREAM: {
        if (alen != 22U) return GD_BLKX_ERR_SCRIPT;
        uint16_t chunk   = rdU16LE(&a[1]);
        uint32_t blobOff = rdU32LE(&a[7]);
        uint32_t ulen    = rdU32LE(&a[11]);
        if (chunk == 0 || chunk > 4088U || ulen == 0U) return GD_BLKX_ERR_SCRIPT;
        if ((uint64_t)blobOff + ulen > blobLen) return GD_BLKX_ERR_SCRIPT;
        if (outTotalUploadBytes) *outTotalUploadBytes += ulen;
        break;
      }
      case GDJ_OP_VERIFY_A2:
        if (alen != 6U) return GD_BLKX_ERR_SCRIPT;
        break;
      case GDJ_OP_HVWU:
        if (alen != 4U) return GD_BLKX_ERR_SCRIPT;
        break;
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
    pos += alen;
  }
  return sawEnd ? GD_BLKX_OK : GD_BLKX_ERR_SCRIPT;
}

static GdBlkxStatus validateStagedJob(const uint8_t* img, uint16_t totalLen, uint32_t* outTotalUploadBytes = nullptr) {
  if (totalLen < sizeof(GdBlkxJobImgHdr)) return GD_BLKX_ERR_SCRIPT;
  GdBlkxJobImgHdr hdr;
  memcpy(&hdr, img, sizeof(hdr));
  if (hdr.magic != GD_BLKX_JOB_MAGIC || hdr.bus > 1U || gunkdong_is_sdm_airbag_tx_id(hdr.tx_id)) return GD_BLKX_ERR_SCRIPT;
  uint32_t calcSize = (uint32_t)sizeof(GdBlkxJobImgHdr) + hdr.script_len + hdr.blob_len;
  if (calcSize != totalLen) return GD_BLKX_ERR_SCRIPT;
  return validateScriptBytes(img + sizeof(GdBlkxJobImgHdr), hdr.script_len, hdr.blob_len, outTotalUploadBytes);
}

static GdBlkxStatus validateStagedJobV2(uint32_t totalLen, GdBlkxJobImgHdrV2* outHdr, uint32_t* outTotalUploadBytes) {
  const uint32_t stageCap = gdStageInitPartitions() ? gdStageCapacityBytes() : 0UL;
  if (totalLen < sizeof(GdBlkxJobImgHdrV2) || totalLen > stageCap) return GD_BLKX_ERR_SCRIPT;
  GdBlkxJobImgHdrV2 hdr = {};
  if (!gdStageReadChunk(0U, &hdr, sizeof(hdr))) return GD_BLKX_ERR_NO_MEM;
  if (hdr.magic != GD_BLKX_JOB_MAGIC_V2 || hdr.bus > 1U || gunkdong_is_sdm_airbag_tx_id(hdr.tx_id) ||
      hdr.script_len == 0U || hdr.script_len > 16384UL) {
    return GD_BLKX_ERR_SCRIPT;
  }
  const uint64_t calcSize = (uint64_t)sizeof(GdBlkxJobImgHdrV2) + hdr.script_len + hdr.blob_len;
  if (calcSize != totalLen) return GD_BLKX_ERR_SCRIPT;
  uint8_t* scBuf = static_cast<uint8_t*>(malloc(hdr.script_len));
  if (!scBuf) return GD_BLKX_ERR_NO_MEM;
  if (!gdStageReadChunk(sizeof(GdBlkxJobImgHdrV2), scBuf, hdr.script_len)) {
    free(scBuf);
    return GD_BLKX_ERR_NO_MEM;
  }
  const GdBlkxStatus st = validateScriptBytes(scBuf, hdr.script_len, hdr.blob_len, outTotalUploadBytes);
  free(scBuf);
  if (st == GD_BLKX_OK && outHdr) *outHdr = hdr;
  return st;
}

static void runJobRestoreSequenceCommon(uint8_t bus, uint16_t txId, uint16_t rxId, uint16_t funcId,
                                        uint8_t padByte, uint16_t settleMs) {
  if (bus == 1U) {
    gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, false);
    if (!gunkdong_twai_is_enabled(1U) || gunkdong_twai_is_listen_only(1U) ||
        gunkdong_twai_get_bitrate(1U) != 33333UL) {
      (void)gunkdong_twai_reconfig(1U, 33333UL, false, true);
    }
  }
  if (settleMs > 0) vTaskDelay(pdMS_TO_TICKS(settleMs));
  uint8_t frame[8];
  for (int i = 0; i < 3; ++i) {
    memset(frame, padByte, 8);
    frame[0] = 0xFEU;
    frame[1] = 0x01U;
    frame[2] = 0x20U;
    canSendRetry(bus, funcId, frame, 8);
    vTaskDelay(pdMS_TO_TICKS(60));
  }
  uint8_t  pdu20 = 0x20U;
  uint16_t rlen  = 0;
  runIsotpTransaction(bus, 0, txId, rxId, funcId,
                      150U, 300UL, padByte, 0, &pdu20, 1, 0x60U,
                      s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, nullptr, nullptr);
}

static void runJobRestoreSequence(const GdBlkxJobImgHdr& hdr, uint16_t settleMs) {
  runJobRestoreSequenceCommon(hdr.bus, hdr.tx_id, hdr.rx_id, hdr.func_id, hdr.pad_byte, settleMs);
}

static void executeStagedJob() {
  const bool isV2 = s_job.inStageFlash;
  GdBlkxJobImgHdr   hdr   = {};
  GdBlkxJobImgHdrV2 hdrV2 = {};
  uint8_t*          scHeap = nullptr;
  const uint8_t*    sc     = nullptr;
  const uint8_t*    blob   = nullptr;
  uint32_t          scriptLen = 0U;
  uint32_t          blobBaseOff = 0U;

  if (isV2) {
    if (!gdStageReadChunk(0U, &hdrV2, sizeof(hdrV2)) || hdrV2.magic != GD_BLKX_JOB_MAGIC_V2 ||
        hdrV2.script_len == 0U || hdrV2.script_len > 16384UL) {
      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      s_job.state          = GD_BLKX_JS_FAILED;
      s_job.lastRsp.state  = GD_BLKX_JS_FAILED;
      s_job.lastRsp.status = GD_BLKX_ERR_SCRIPT;
      strncpy(s_job.lastRsp.msg, "stage_hdr_err", sizeof(s_job.lastRsp.msg) - 1);
      GdBlkxJobRsp evt = s_job.lastRsp;
      xSemaphoreGive(s_stateMtx);
      hostSendSafe(GD_EVT_BLKX_JOB_DONE, 0, &evt, sizeof(evt));
      return;
    }
    // Live pre-flight VBAT >= 10,700 mV & RPM == 0 check BEFORE touching CAN!
    GunkDongTelemetryRsp vTelem = {};
    gunkdong_vehicle_fill_telemetry(vTelem);
    uint16_t adcMv = readVbatMv(nullptr);
    uint16_t effVbat = (adcMv > 0U) ? adcMv : vTelem.vbat_mv;
    const bool benchOk = (s_job.benchOverrideOk || ((hdrV2.flags & GDJ_HF_BENCH_OVERRIDE) != 0U)) &&
                         (vTelem.rpm == 0U) && (vTelem.speed_kph10 == 0U);
    const uint16_t reqMv = (hdrV2.min_vbat_mv != 0U) ? hdrV2.min_vbat_mv
                         : ((s_job.minVbatMv != 0U) ? s_job.minVbatMv : 10700U);
    if (vTelem.rpm > 0U || vTelem.speed_kph10 > 0U || (!benchOk && effVbat < reqMv)) {
      const GdBlkxStatus fst = (vTelem.rpm > 0U || vTelem.speed_kph10 > 0U) ? GD_BLKX_ERR_STATE : GD_BLKX_ERR_NO_VBAT;
      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      s_job.state          = GD_BLKX_JS_FAILED;
      s_job.lastRsp.state  = GD_BLKX_JS_FAILED;
      s_job.lastRsp.status = fst;
      strncpy(s_job.lastRsp.msg, (fst == GD_BLKX_ERR_STATE) ? "rpm_nonzero" : "vbat_lt_10v7",
              sizeof(s_job.lastRsp.msg) - 1);
      saveJobMetaV2(hdrV2.bus, hdrV2.tx_id, hdrV2.rx_id, false);
      GdBlkxJobRsp evt = s_job.lastRsp;
      xSemaphoreGive(s_stateMtx);
      hostSendSafe(GD_EVT_BLKX_JOB_DONE, 0, &evt, sizeof(evt));
      return;
    }

    scHeap = static_cast<uint8_t*>(malloc(hdrV2.script_len));
    if (!scHeap || !gdStageReadChunk(sizeof(GdBlkxJobImgHdrV2), scHeap, hdrV2.script_len)) {
      if (scHeap) free(scHeap);
      xSemaphoreTake(s_stateMtx, portMAX_DELAY);
      s_job.state          = GD_BLKX_JS_FAILED;
      s_job.lastRsp.state  = GD_BLKX_JS_FAILED;
      s_job.lastRsp.status = GD_BLKX_ERR_NO_MEM;
      strncpy(s_job.lastRsp.msg, "script_oom", sizeof(s_job.lastRsp.msg) - 1);
      GdBlkxJobRsp evt = s_job.lastRsp;
      xSemaphoreGive(s_stateMtx);
      hostSendSafe(GD_EVT_BLKX_JOB_DONE, 0, &evt, sizeof(evt));
      return;
    }
    hdr.magic           = GD_BLKX_JOB_MAGIC;
    hdr.bus             = hdrV2.bus;
    hdr.flags           = hdrV2.flags;
    hdr.tx_id           = hdrV2.tx_id;
    hdr.rx_id           = hdrV2.rx_id;
    hdr.func_id         = hdrV2.func_id;
    hdr.tp_interval_ms  = hdrV2.tp_interval_ms;
    hdr.abort_settle_ms = hdrV2.abort_settle_ms;
    hdr.pad_byte        = hdrV2.pad_byte;
    sc                  = scHeap;
    scriptLen           = hdrV2.script_len;
    blobBaseOff         = (uint32_t)sizeof(GdBlkxJobImgHdrV2) + hdrV2.script_len;
  } else {
    memcpy(&hdr, s_job.img, sizeof(hdr));
    sc        = s_job.img + sizeof(GdBlkxJobImgHdr);
    scriptLen = hdr.script_len;
    blob      = sc + hdr.script_len;
  }

  promoteActiveBusAndSwcan();

  portENTER_CRITICAL(&s_mux);
  s_ownedBusMask |= (uint8_t)(1U << hdr.bus);
  portEXIT_CRITICAL(&s_mux);

  const uint32_t startMs    = nowMs();
  bool           tpOn       = false;
  uint32_t       lastTpMs   = startMs;
  bool           committed  = false;
  bool           sentAnyCan = false;
  uint8_t        stepIdx    = 0;
  uint32_t       pos        = 0;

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
    if (sentAnyCan && (hdr.flags & GDJ_HF_RESTORE_ON_FAIL) != 0) {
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
    saveJobMetaV2(hdr.bus, hdr.tx_id, hdr.rx_id, committed);
    GdBlkxJobRsp evt = s_job.lastRsp;
    xSemaphoreGive(s_stateMtx);
    hostSendSafe(GD_EVT_BLKX_JOB_DONE, 0, &evt, sizeof(evt));
  };

  while (pos < scriptLen) {
    bool vbatOk = true;
    readVbatMv(&vbatOk);
    if (!vbatOk && !s_job.benchOverrideOk) {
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
    pos += (uint32_t)(3U + alen);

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
      saveJobMetaV2(hdr.bus, hdr.tx_id, hdr.rx_id, true);
      xSemaphoreGive(s_stateMtx);
    } else if (op == GDJ_OP_HVWU) {
      sentAnyCan = true;
      const uint16_t pulseMs  = rdU16LE(&a[0]);
      const uint16_t settleMs = rdU16LE(&a[2]);
      (void)gunkdong_swcan_hvwu_pulse(0x100U, pulseMs ? pulseMs : 5U, settleMs ? settleMs : 150U);
      lastTpMs = nowMs();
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
      sentAnyCan = true;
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
      sentAnyCan = true;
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

      if (st != GD_BLKX_OK && (iflags & GDJ_IF_FUNC_FALLBACK) && plen <= 6U && pdu[0] != 0xA5U) {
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
      sentAnyCan = true;
      uint8_t  level       = a[0];
      uint16_t primaryAlgo = rdU16LE(&a[1]);
      uint8_t  sflags      = a[3];
      uint16_t altAlgo     = (alen >= 6U) ? rdU16LE(&a[4]) : 0U;

      uint8_t      reqSeed[2] = { 0x27U, level };
      uint16_t     rlen       = 0;
      uint8_t      nrc        = 0;
      GdBlkxStatus st         = GD_BLKX_ERR_TIMEOUT;

      const uint8_t maxAlgoAttempts = (altAlgo != 0U && altAlgo != primaryAlgo) ? 2U : 1U;
      for (uint8_t algoTry = 0U; algoTry < maxAlgoAttempts; ++algoTry) {
        const uint16_t algo = (algoTry == 0U) ? primaryAlgo : altAlgo;

        for (uint8_t r37 = 0U; r37 < 4U; ++r37) {
          rlen = 0U;
          nrc  = 0U;
          st = runIsotpTransaction(
              hdr.bus, 0, hdr.tx_id, hdr.rx_id, hdr.func_id,
              700U, 5000UL, hdr.pad_byte, 0, reqSeed, 2, 0x67U,
              s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
          lastTpMs = nowMs();
          if (st == GD_BLKX_OK) break;
          if (st == GD_BLKX_ERR_NRC && (nrc == 0x37U || nrc == 0x21U) && r37 < 3U) {
            const uint32_t holdMs = (nrc == 0x37U) ? 10500UL : 1200UL;
            const uint32_t dl     = nowMs() + holdMs;
            xSemaphoreTake(s_stateMtx, portMAX_DELAY);
            s_job.lastRsp.nrc = nrc;
            strncpy(s_job.lastRsp.msg, (nrc == 0x37U) ? "sec_delay_0x37_10s5" : "sec_busy_0x21",
                    sizeof(s_job.lastRsp.msg) - 1);
            xSemaphoreGive(s_stateMtx);
            while (nowMs() < dl) {
              if (s_job.abortReq) {
                failJob(GD_BLKX_ERR_ABORTED, op, nrc, "aborted_37");
                goto cleanup;
              }
              serviceJobTp();
              vTaskDelay(pdMS_TO_TICKS(25));
            }
            continue;
          }
          break;
        }

        if (st != GD_BLKX_OK || rlen < 3U || s_isotpRxBuf[1] != level) {
          if (st == GD_BLKX_OK) st = GD_BLKX_ERR_PROTOCOL;
          if (sflags & GDJ_SF_TOLERATE_FAIL) {
            xSemaphoreTake(s_stateMtx, portMAX_DELAY);
            s_job.lastRsp.flags      |= 0x04U;
            s_job.lastRsp.soft_status = st;
            s_job.lastRsp.soft_nrc    = nrc;
            xSemaphoreGive(s_stateMtx);
            break;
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
        if (allZero) break;

        xSemaphoreTake(s_keySem, 0);
        xSemaphoreTake(s_stateMtx, portMAX_DELAY);
        s_job.keyReceived   = false;
        s_job.state         = GD_BLKX_JS_WAIT_KEY;
        s_job.lastRsp.state = GD_BLKX_JS_WAIT_KEY;
        strncpy(s_job.lastRsp.msg, "wait_key", sizeof(s_job.lastRsp.msg) - 1);
        xSemaphoreGive(s_stateMtx);

        GdBlkxJobSeedEvt seedEvt = {};
        seedEvt.job_id   = s_job.jobId;
        seedEvt.step     = stepIdx;
        seedEvt.level    = level;
        seedEvt.seed_len = seedLen;
        seedEvt.algo     = algo;
        memcpy(seedEvt.seed, &s_isotpRxBuf[2], seedLen);
        hostSendSafe(GD_EVT_BLKX_JOB_SEED, 0, &seedEvt, sizeof(seedEvt));
        uint32_t lastSeedEmitMs = nowMs();

        uint16_t waitBudget = (s_job.keyTimeoutMs == 0) ? 8000U : s_job.keyTimeoutMs;
        uint32_t keyDl      = lastSeedEmitMs + waitBudget;
        bool     gotKey     = false;
        while (nowMs() < keyDl) {
          if (s_job.abortReq) {
            failJob(GD_BLKX_ERR_ABORTED, op, 0, "aborted_key");
            goto cleanup;
          }
          if (xSemaphoreTake(s_keySem, pdMS_TO_TICKS(25)) == pdTRUE) {
            gotKey = true;
            break;
          }
          serviceJobTp();
          if ((nowMs() - lastSeedEmitMs) >= 900UL) {
            lastSeedEmitMs = nowMs();
            hostSendSafe(GD_EVT_BLKX_JOB_SEED, 0, &seedEvt, sizeof(seedEvt));
          }
        }

        GdBlkxJobKeyReq kr = {};
        xSemaphoreTake(s_stateMtx, portMAX_DELAY);
        gotKey              = gotKey && s_job.keyReceived;
        kr                  = s_job.keyReply;
        s_job.state         = GD_BLKX_JS_RUNNING;
        s_job.lastRsp.state = GD_BLKX_JS_RUNNING;
        xSemaphoreGive(s_stateMtx);

        bool keyAllZero = true;
        for (uint8_t ki = 0U; ki < kr.key_len && ki < 6U; ++ki) {
          if (kr.key[ki] != 0U) { keyAllZero = false; break; }
        }
        // NEVER transmit $27 02 00 00 on a non-zero seed!
        if (!gotKey || kr.status != 0 || kr.key_len == 0 || kr.key_len > 6U || keyAllZero) {
          failJob(GD_BLKX_ERR_NO_KEY, op, 0, "sec27_no_key");
          goto cleanup;
        }

        uint8_t keyPdu[8];
        keyPdu[0] = 0x27U;
        keyPdu[1] = (uint8_t)(level + 1U);
        memcpy(&keyPdu[2], kr.key, kr.key_len);

        st = runIsotpTransaction(
            hdr.bus, 0, hdr.tx_id, hdr.rx_id, hdr.func_id,
            700U, 5000UL, hdr.pad_byte, 0, keyPdu, (uint16_t)(2U + kr.key_len), 0x67U,
            s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
        lastTpMs = nowMs();

        if (st == GD_BLKX_OK) {
          break;
        }
        if ((algoTry + 1U) < maxAlgoAttempts && st == GD_BLKX_ERR_NRC && (nrc == 0x35U || nrc == 0x36U)) {
          continue; // Try distinct explicit altAlgo (e.g. UEC 0xFF00 -> 0x03FC) after fresh $27 01 seed
        }
        if (sflags & GDJ_SF_TOLERATE_FAIL) {
          xSemaphoreTake(s_stateMtx, portMAX_DELAY);
          s_job.lastRsp.flags      |= 0x04U;
          s_job.lastRsp.soft_status = st;
          s_job.lastRsp.soft_nrc    = nrc;
          xSemaphoreGive(s_stateMtx);
          break;
        }
        failJob(st, op, nrc, "sec27_key_rej");
        goto cleanup;
      }
    } else if (op == GDJ_OP_A5_PROG) {
      sentAnyCan = true;
      uint16_t settleMs = rdU16LE(&a[0]);
      uint8_t  a501[2]  = { 0xA5U, 0x01U };
      uint16_t rlen     = 0;
      uint8_t  nrc      = 0;
      // Physical $A5 01 -> 0xE5 -> physical [02 A5 03 00...] (NEVER broadcast $A5 03 on 0x101!)
      GdBlkxStatus st = runIsotpTransaction(
          hdr.bus, 0, hdr.tx_id, hdr.rx_id, hdr.func_id,
          900U, 5000UL, hdr.pad_byte, 0, a501, 2, 0xE5U,
          s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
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
      sentAnyCan = true;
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
        if (clen > 0) {
          if (isV2) {
            if (!gdStageReadChunk(blobBaseOff + blobOff + done, &txPdu[6], clen)) {
              failJob(GD_BLKX_ERR_NO_MEM, op, 0, "stage_rd_err");
              goto cleanup;
            }
          } else {
            memcpy(&txPdu[6], &blob[blobOff + done], clen);
          }
        }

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
        xSemaphoreTake(s_stateMtx, portMAX_DELAY);
        s_job.doneUploadBytes32 += clen;
        s_job.lastRsp.progress_bytes32 = s_job.doneUploadBytes32;
        xSemaphoreGive(s_stateMtx);
      } while (done < ulen);
    } else if (op == GDJ_OP_UPLOAD32 || op == GDJ_OP_UPLOAD32_NOADDR || op == GDJ_OP_UPLOAD32_GBF_STREAM) {
      sentAnyCan = true;
      const bool isGbfStream = (op == GDJ_OP_UPLOAD32_GBF_STREAM);
      const bool withAddr    = (op == GDJ_OP_UPLOAD32) || isGbfStream;
      uint8_t  sub     = a[0];
      uint16_t chunk   = rdU16LE(&a[1]);
      uint32_t addr    = withAddr ? rdU32LE(&a[3]) : 0U;
      uint32_t blobOff = withAddr ? rdU32LE(&a[7]) : rdU32LE(&a[3]);
      uint32_t ulen    = withAddr ? rdU32LE(&a[11]) : rdU32LE(&a[7]);
      uint8_t  expSid  = withAddr ? a[15] : a[11];
      uint16_t p2      = withAddr ? rdU16LE(&a[16]) : rdU16LE(&a[12]);
      uint32_t p2s     = withAddr ? rdU32LE(&a[18]) : rdU32LE(&a[14]);

      uint32_t done   = 0U;
      uint32_t blkCnt = 0U;
      while (done < ulen) {
        uint16_t clen   = ((ulen - done) > chunk) ? chunk : (uint16_t)(ulen - done);
        bool     isLast = (done + clen >= ulen);
        uint8_t  cSub   = isGbfStream ? sub : (isLast ? sub : (uint8_t)(sub & 0x7FU));
        uint8_t* txPdu  = s_execIsoJob.pdu;
        uint16_t hdrBytes = withAddr ? 6U : 2U;
        uint16_t wireChunkLen = isGbfStream ? chunk : clen;
        txPdu[0] = 0x36U;
        txPdu[1] = cSub;
        if (withAddr) {
          uint32_t cAddr = isGbfStream ? (addr + blkCnt * (uint32_t)chunk) : (addr + done);
          txPdu[2] = (uint8_t)((cAddr >> 24) & 0xFFU);
          txPdu[3] = (uint8_t)((cAddr >> 16) & 0xFFU);
          txPdu[4] = (uint8_t)((cAddr >> 8)  & 0xFFU);
          txPdu[5] = (uint8_t)(cAddr & 0xFFU);
        }
        if (isGbfStream && clen < chunk) {
          memset(&txPdu[hdrBytes], 0xFFU, chunk);
        }
        if (isV2) {
          if (!gdStageReadChunk(blobBaseOff + blobOff + done, &txPdu[hdrBytes], clen)) {
            failJob(GD_BLKX_ERR_NO_MEM, op, 0, "stage_rd32");
            goto cleanup;
          }
        } else if (blob != nullptr) {
          memcpy(&txPdu[hdrBytes], &blob[blobOff + done], clen);
        } else {
          failJob(GD_BLKX_ERR_STATE, op, 0, "no_blob32");
          goto cleanup;
        }

        uint16_t rlen = 0;
        uint8_t  nrc  = 0;
        GdBlkxStatus st = GD_BLKX_ERR_TIMEOUT;
        for (uint8_t attempt = 0U; attempt < 2U; ++attempt) {
          rlen = 0U;
          nrc  = 0U;
          st = runIsotpTransaction(
              hdr.bus, (expSid == 0) ? GD_BLKX_RQF_ANY_SID : 0,
              hdr.tx_id, hdr.rx_id, hdr.func_id,
              p2, p2s, hdr.pad_byte, 0, txPdu, (uint16_t)(hdrBytes + wireChunkLen), expSid,
              s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
          lastTpMs = nowMs();
          if (st == GD_BLKX_OK || st == GD_BLKX_ERR_NRC) break;
          vTaskDelay(pdMS_TO_TICKS(65));
        }
        if (st != GD_BLKX_OK) {
          failJob(st, op, nrc, "upload32_36");
          goto cleanup;
        }
        done += clen;
        blkCnt++;
        xSemaphoreTake(s_stateMtx, portMAX_DELAY);
        s_job.doneUploadBytes32 += clen;
        s_job.lastRsp.progress_bytes32 = s_job.doneUploadBytes32;
        s_job.lastRsp.elapsed_ms       = nowMs() - startMs;
        snprintf(s_job.lastRsp.msg, sizeof(s_job.lastRsp.msg), "flashing_%lu%%",
                 (unsigned long)((s_job.lastRsp.total_bytes32 > 0U)
                                     ? ((uint64_t)s_job.doneUploadBytes32 * 100ULL) / s_job.lastRsp.total_bytes32
                                     : 100ULL));
        if ((blkCnt & 63U) == 0U || isLast) {
          saveJobMetaV2(hdr.bus, hdr.tx_id, hdr.rx_id, committed);
        }
        xSemaphoreGive(s_stateMtx);
      }
    } else if (op == GDJ_OP_VERIFY_A2) {
      sentAnyCan = true;
      uint16_t p2  = rdU16LE(&a[0]);
      uint32_t p2s = rdU32LE(&a[2]);
      uint8_t  reqA2 = 0xA2U;
      uint16_t rlen  = 0U;
      uint8_t  nrc   = 0U;
      GdBlkxStatus st = runIsotpTransaction(
          hdr.bus, 0, hdr.tx_id, hdr.rx_id, hdr.func_id,
          p2 ? p2 : 1200U, p2s ? p2s : 5000UL, hdr.pad_byte, 0,
          &reqA2, 1U, 0xE2U,
          s_isotpRxBuf, sizeof(s_isotpRxBuf), &rlen, &nrc, nullptr);
      lastTpMs = nowMs();
      if (st != GD_BLKX_OK || rlen < 2U || s_isotpRxBuf[0] != 0xE2U || s_isotpRxBuf[1] != 0x00U) {
        failJob((st == GD_BLKX_OK) ? GD_BLKX_ERR_PROTOCOL : st, op,
                (rlen >= 2U) ? s_isotpRxBuf[1] : nrc, "stage_c_a2_fail");
        goto cleanup;
      }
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
    saveJobMetaV2(hdr.bus, hdr.tx_id, hdr.rx_id, committed);
    GdBlkxJobRsp doneEvt = s_job.lastRsp;
    xSemaphoreGive(s_stateMtx);
    hostSendSafe(GD_EVT_BLKX_JOB_DONE, 0, &doneEvt, sizeof(doneEvt));
  }

cleanup:
  if (scHeap) free(scHeap);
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

  if (hasBlock) {
    StrmSlot& sl = s_strm.slots[s_strm.head];
    if (sl.pdu != nullptr && sl.pduLen > 0U && sl.pduLen <= sizeof(s_strmActiveTxBuf)) {
      blkSeq = sl.seq;
      blkLen = sl.pduLen;
      memcpy(s_strmActiveTxBuf, sl.pdu, blkLen);
      s_strmTxInFlight = true;
    } else {
      hasBlock = false;
    }
  }
  xSemaphoreGive(s_stateMtx);

  bool vbatOk = true;
  readVbatMv(&vbatOk);
  if (!vbatOk) {
    xSemaphoreTake(s_stateMtx, portMAX_DELAY);
    s_strmTxInFlight   = false;
    strmClearQueueLocked();
    s_strm.state      = GD_BLKX_SS_CLOSED;
    s_strm.lastResult = GD_BLKX_ERR_NO_VBAT;
    portENTER_CRITICAL(&s_mux);
    s_ownedBusMask &= (uint8_t)~(1U << cfg.bus);
    portEXIT_CRITICAL(&s_mux);
    xSemaphoreGive(s_stateMtx);
    return;
  }

  if (hasBlock) {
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
          s_strmActiveTxBuf, blkLen, cfg.expect_sid,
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
    s_strmTxInFlight   = false;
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
        promoteActiveBusAndSwcan();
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
      promoteActiveBusAndSwcan();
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
      const uint32_t stageCap = gdStageInitPartitions() ? gdStageCapacityBytes() : 0UL;
      const bool hasStage = (stageCap >= GD_BLKX_MIN_CAPABLE_STAGE_BYTES);
      GdBlkxHelloRsp rsp = {};
      rsp.ver            = GD_BLKX_VERSION;
      rsp.features       = hasStage ? GD_BLKX_FEAT_ALL_V2 : GD_BLKX_FEAT_ALL;
      if (s_linkType == 1U && s_linkMtu >= 64U) {
        uint16_t fit = (uint16_t)((s_linkMtu - 28U) & ~3U);
        rsp.max_chunk = (fit > 480U) ? 480U : fit;
      } else {
        rsp.max_chunk = 1024U;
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
      rsp.stage_max_bytes = hasStage ? stageCap : 0UL;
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
      bool busy = (s_execPending != EXEC_NONE) || s_strmTxInFlight ||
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
      if (len >= sizeof(GdBlkxJobBeginV2Req)) {
        GdBlkxJobBeginV2Req req = {};
        memcpy(&req, p, sizeof(req));
        xSemaphoreTake(s_stateMtx, portMAX_DELAY);
        const bool busy = (s_job.state == GD_BLKX_JS_RUNNING || s_job.state == GD_BLKX_JS_WAIT_KEY || s_execPending != EXEC_NONE);
        if (busy) {
          rsp = s_job.lastRsp;
          rsp.status = GD_BLKX_ERR_BUSY;
          xSemaphoreGive(s_stateMtx);
          hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
          break;
        }
        const uint32_t stageCap = gdStageInitPartitions() ? gdStageCapacityBytes() : 0UL;
        if (req.total_len == 0U || stageCap < GD_BLKX_MIN_CAPABLE_STAGE_BYTES || req.total_len > stageCap) {
          rsp.job_id = req.job_id;
          rsp.status = (req.total_len == 0U) ? GD_BLKX_ERR_BAD_ARG : GD_BLKX_ERR_NO_MEM;
          xSemaphoreGive(s_stateMtx);
          hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
          break;
        }
        memset(&s_job, 0, sizeof(s_job));
        s_job.inStageFlash       = true;
        s_job.benchOverrideOk    = (req.flags & GD_BLKX_JBF_BENCH_OVERRIDE) != 0U;
        s_job.minVbatMv          = (req.min_vbat_mv != 0U) ? req.min_vbat_mv : 10700U;
        s_job.jobId              = req.job_id;
        s_job.kind               = req.kind;
        s_job.totalLen32         = req.total_len;
        s_job.expectedCrc32      = req.crc32;
        memcpy(s_job.expectedSha256, req.sha256, 32U);
        s_job.keyTimeoutMs       = (req.key_timeout_ms == 0U) ? 8000U : req.key_timeout_ms;
        s_job.state              = GD_BLKX_JS_STAGING;
        xSemaphoreGive(s_stateMtx);

        // Sector-aligned 64 KB chunked erase of blkx_stage with FreeRTOS yields
        const bool eraseOk = gdStageEraseForBytes(req.total_len);

        xSemaphoreTake(s_stateMtx, portMAX_DELAY);
        if (!eraseOk) {
          s_job.state          = GD_BLKX_JS_FAILED;
          s_job.lastRsp.state  = GD_BLKX_JS_FAILED;
          s_job.lastRsp.status = GD_BLKX_ERR_NO_MEM;
          strncpy(s_job.lastRsp.msg, "stage_erase_fail", sizeof(s_job.lastRsp.msg) - 1);
        } else {
          s_job.lastRsp.status = GD_BLKX_OK;
          s_job.lastRsp.state  = GD_BLKX_JS_STAGING;
        }
        s_job.lastRsp.job_id = req.job_id;
        rsp                  = s_job.lastRsp;
        xSemaphoreGive(s_stateMtx);
        hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
        break;
      }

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
        s_job.inStageFlash       = false;
        s_job.state              = GD_BLKX_JS_STAGING;
        s_job.jobId              = req.job_id;
        s_job.kind               = req.kind;
        s_job.totalLen32         = req.total_len;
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
      if (s_job.inStageFlash) {
        if (len < sizeof(GdBlkxJobDataV2Hdr)) {
          rsp.status = GD_BLKX_ERR_BAD_ARG;
          hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
          break;
        }
        GdBlkxJobDataV2Hdr hdr = {};
        memcpy(&hdr, p, sizeof(hdr));
        const uint8_t* data   = p + sizeof(hdr);
        const bool     ackNow = (hdr.flags & GD_BLKX_JDF_ACK_NOW) != 0U;

        xSemaphoreTake(s_stateMtx, portMAX_DELAY);
        if (s_job.state != GD_BLKX_JS_STAGING || hdr.job_id != s_job.jobId) {
          rsp = s_job.lastRsp;
          rsp.status = GD_BLKX_ERR_STATE;
          xSemaphoreGive(s_stateMtx);
          if (ackNow) hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
          break;
        }
        if (hdr.len == 0U || len < sizeof(hdr) + hdr.len ||
            (uint64_t)hdr.offset + hdr.len > s_job.totalLen32) {
          rsp = s_job.lastRsp;
          rsp.status = GD_BLKX_ERR_BAD_ARG;
          xSemaphoreGive(s_stateMtx);
          if (ackNow) hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
          break;
        }
        if (hdr.offset != s_job.stagedBytes32) {
          // Sliding-window drop recovery: report current staged_bytes32 so host rewinds cleanly
          rsp = s_job.lastRsp;
          rsp.status = (hdr.offset < s_job.stagedBytes32) ? GD_BLKX_OK : GD_BLKX_ERR_SEQ;
          xSemaphoreGive(s_stateMtx);
          if (ackNow) hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
          break;
        }
        if (gunkdong_crc16_ccitt(data, hdr.len) != hdr.crc16) {
          rsp = s_job.lastRsp;
          rsp.status = GD_BLKX_ERR_CRC;
          xSemaphoreGive(s_stateMtx);
          if (ackNow) hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
          break;
        }
        const bool wrOk = gdStageWriteChunk(hdr.offset, data, hdr.len);
        if (!wrOk) {
          rsp = s_job.lastRsp;
          rsp.status = GD_BLKX_ERR_NO_MEM;
        } else {
          s_job.stagedBytes32        = hdr.offset + hdr.len;
          s_job.lastRsp.staged_bytes = (s_job.stagedBytes32 > 0xFFFFUL) ? 0xFFFFU : (uint16_t)s_job.stagedBytes32;
          s_job.lastRsp.staged_bytes32 = s_job.stagedBytes32;
          s_job.lastRsp.status       = GD_BLKX_OK;
          rsp                        = s_job.lastRsp;
        }
        xSemaphoreGive(s_stateMtx);
        if (ackNow) {
          hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
        }
        break;
      }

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
      } else if (len < sizeof(hdr) + hdr.len || (uint32_t)hdr.offset + hdr.len > s_job.totalLen32) {
        rsp = s_job.lastRsp;
        rsp.status = GD_BLKX_ERR_BAD_ARG;
      } else if (gunkdong_crc16_ccitt(data, hdr.len) != hdr.crc16) {
        rsp = s_job.lastRsp;
        rsp.status = GD_BLKX_ERR_CRC;
      } else {
        memcpy(&s_job.img[hdr.offset], data, hdr.len);
        uint32_t endPos = (uint32_t)hdr.offset + hdr.len;
        if (endPos > s_job.stagedBytes32) s_job.stagedBytes32 = endPos;
        s_job.lastRsp.staged_bytes   = (uint16_t)s_job.stagedBytes32;
        s_job.lastRsp.staged_bytes32 = s_job.stagedBytes32;
        s_job.lastRsp.status         = GD_BLKX_OK;
        rsp                          = s_job.lastRsp;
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
        xSemaphoreGive(s_stateMtx);
        hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
        break;
      }
      if (s_job.stagedBytes32 != s_job.totalLen32) {
        s_job.state          = GD_BLKX_JS_FAILED;
        s_job.lastRsp.state  = GD_BLKX_JS_FAILED;
        s_job.lastRsp.status = GD_BLKX_ERR_BAD_ARG;
        strncpy(s_job.lastRsp.msg, "incomplete_stage", sizeof(s_job.lastRsp.msg) - 1);
        rsp = s_job.lastRsp;
        xSemaphoreGive(s_stateMtx);
        hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
        break;
      }
      if (s_job.inStageFlash) {
        const uint32_t totalLen = s_job.totalLen32;
        const uint32_t expCrc   = s_job.expectedCrc32;
        uint8_t expSha[32];
        memcpy(expSha, s_job.expectedSha256, 32U);
        xSemaphoreGive(s_stateMtx);

        // Full streaming IEEE CRC-32 + SHA-256 verification on blkx_stage BEFORE any CAN traffic!
        uint32_t actualCrc = 0U;
        uint8_t  actualSha[32]{};
        const bool digOk = gdStageVerifyDigests(totalLen, expCrc, expSha, &actualCrc, actualSha);
        GdBlkxJobImgHdrV2 v2Hdr = {};
        uint32_t totalUpload = 0U;
        const GdBlkxStatus vst = digOk ? validateStagedJobV2(totalLen, &v2Hdr, &totalUpload) : GD_BLKX_ERR_CRC;

        xSemaphoreTake(s_stateMtx, portMAX_DELAY);
        s_job.lastRsp.crc32          = actualCrc;
        s_job.totalUploadBytes32     = totalUpload;
        s_job.doneUploadBytes32      = 0U;
        s_job.lastRsp.total_bytes32  = totalUpload;
        s_job.lastRsp.progress_bytes32 = 0U;
        s_job.state                  = (vst == GD_BLKX_OK) ? GD_BLKX_JS_VERIFIED : GD_BLKX_JS_FAILED;
        s_job.lastRsp.state          = s_job.state;
        s_job.lastRsp.status         = vst;
        strncpy(s_job.lastRsp.msg, (vst == GD_BLKX_OK) ? "verified_sha256" : "verify_failed",
                sizeof(s_job.lastRsp.msg) - 1);
        if (vst == GD_BLKX_OK) {
          saveJobMetaV2(v2Hdr.bus, v2Hdr.tx_id, v2Hdr.rx_id, false);
        }
        rsp = s_job.lastRsp;
        xSemaphoreGive(s_stateMtx);
        hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
        break;
      }

      {
        uint32_t crc = gunkdong_crc32_ieee(s_job.img, s_job.totalLen32);
        s_job.lastRsp.crc32 = crc;
        if (crc != s_job.expectedCrc32) {
          s_job.state          = GD_BLKX_JS_FAILED;
          s_job.lastRsp.state  = GD_BLKX_JS_FAILED;
          s_job.lastRsp.status = GD_BLKX_ERR_CRC;
        } else {
          uint32_t totalUpload = 0U;
          GdBlkxStatus vst = validateStagedJob(s_job.img, (uint16_t)s_job.totalLen32, &totalUpload);
          s_job.totalUploadBytes32     = totalUpload;
          s_job.doneUploadBytes32      = 0U;
          s_job.lastRsp.total_bytes32  = totalUpload;
          s_job.lastRsp.progress_bytes32 = 0U;
          s_job.state                  = (vst == GD_BLKX_OK) ? GD_BLKX_JS_VERIFIED : GD_BLKX_JS_FAILED;
          s_job.lastRsp.state          = s_job.state;
          s_job.lastRsp.status         = vst;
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
      } else if (s_execPending != EXEC_NONE || s_strmTxInFlight || s_strm.state == GD_BLKX_SS_RUNNING) {
        rsp = s_job.lastRsp;
        rsp.status = GD_BLKX_ERR_BUSY;
      } else if (s_job.state != GD_BLKX_JS_VERIFIED || p[0] != s_job.jobId) {
        rsp = s_job.lastRsp;
        rsp.status = GD_BLKX_ERR_STATE;
      } else {
        GunkDongTelemetryRsp vTelem = {};
        gunkdong_vehicle_fill_telemetry(vTelem);
        bool vbatOk = true;
        uint16_t adcMv = readVbatMv(&vbatOk);
        uint16_t effVbat = (adcMv > 0U) ? adcMv : vTelem.vbat_mv;
        if (vTelem.rpm > 0U || vTelem.speed_kph10 > 0U) {
          rsp = s_job.lastRsp;
          rsp.status = GD_BLKX_ERR_STATE;
          strncpy(rsp.msg, "rpm_nonzero", sizeof(rsp.msg) - 1);
        } else if (s_job.inStageFlash && !s_job.benchOverrideOk && effVbat < ((s_job.minVbatMv != 0U) ? s_job.minVbatMv : 10700U)) {
          rsp = s_job.lastRsp;
          rsp.status = GD_BLKX_ERR_NO_VBAT;
          strncpy(rsp.msg, "vbat_lt_10v7", sizeof(rsp.msg) - 1);
        } else if (!vbatOk && !s_job.benchOverrideOk) {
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
      GdBlkxJobRsp rsp = {};
      if (len >= sizeof(GdBlkxJobKeyReq)) {
        GdBlkxJobKeyReq kr;
        memcpy(&kr, p, sizeof(kr));
        xSemaphoreTake(s_stateMtx, portMAX_DELAY);
        if (s_job.state == GD_BLKX_JS_WAIT_KEY && kr.job_id == s_job.jobId) {
          s_job.keyReply    = kr;
          s_job.keyReceived = true;
          xSemaphoreGive(s_keySem);
        }
        rsp = s_job.lastRsp;
        rsp.status = GD_BLKX_OK;
        xSemaphoreGive(s_stateMtx);
      } else {
        rsp.status = GD_BLKX_ERR_BAD_ARG;
      }
      hostSendSafe(GD_RSP_BLKX_JOB, m.seq, &rsp, sizeof(rsp));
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
        if (s_job.state != GD_BLKX_JS_RUNNING && s_job.state != GD_BLKX_JS_WAIT_KEY) {
          s_job.state          = GD_BLKX_JS_IDLE;
          s_job.lastRsp.state  = GD_BLKX_JS_IDLE;
          s_job.lastRsp.status = GD_BLKX_ERR_ABORTED;
          saveJobMetaV2(0U, 0U, 0U, false);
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
      } else if (s_strmTxInFlight || s_execPending != EXEC_NONE ||
                 s_job.state == GD_BLKX_JS_RUNNING || s_job.state == GD_BLKX_JS_WAIT_KEY) {
        rsp.status = GD_BLKX_ERR_BUSY;
      } else {
        promoteActiveBusAndSwcan();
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

  BaseType_t ok1 = xTaskCreatePinnedToCore(blkxCmdTask, "gd_blkx_cmd", 6144, nullptr, prio, nullptr, core);
  BaseType_t ok2 = xTaskCreatePinnedToCore(blkxExecTask, "gd_blkx_exec", 8192, nullptr, prio, nullptr, core);
  s_started = (ok1 == pdPASS && ok2 == pdPASS);
  return s_started;
}

bool gdBlkxC6OnHostFrame(uint8_t cmd, uint8_t seq, const uint8_t* payload, uint16_t len) {
  if (!s_started || cmd < GD_CMD_BLKX_HELLO || cmd > GD_CMD_BLKX_HOST_ALIVE) return false;

  s_lastHostRxMs = nowMs();
  s_linkDownEdge = false;
  if (cmd == GD_CMD_BLKX_JOB_BEGIN || cmd == GD_CMD_BLKX_JOB_EXEC || cmd == GD_CMD_BLKX_STRM_OPEN) {
    gunkdong_cobs_disable_raw_stream();
  }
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

bool gdBlkxC6IsBusyForOta() {
  if (!s_started) return false;
  if (s_ownedBusMask != 0U || s_execPending != EXEC_NONE) return true;
  if (s_job.state == GD_BLKX_JS_STAGING ||
      s_job.state == GD_BLKX_JS_VERIFIED ||
      s_job.state == GD_BLKX_JS_RUNNING ||
      s_job.state == GD_BLKX_JS_WAIT_KEY) {
    return true;
  }
  if (s_strm.state == GD_BLKX_SS_RUNNING ||
      s_strm.state == GD_BLKX_SS_FAULT ||
      s_strm.state == GD_BLKX_SS_HOLD_ALIVE) {
    return true;
  }
  return false;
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