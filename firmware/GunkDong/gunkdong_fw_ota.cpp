/*
 * GunkDong(TM) v3.0.0 - Brick-Proof Dual-OTA Firmware Update Engine (USB-C & BLE 5.0)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Dual-OTA Safety Invariants on 4 MB ESP32-C6 (app0=0x010000 1.3125MB, app1=0x160000 1.3125MB):
 *   1. Refuses BEGIN and COMMIT (GD_OTA_ERR_CAN_BUSY) whenever any CAN/ISO-TP/BLKX/K-Line/J2534
 *      or Black-Box Power-Loss session is active.
 *   2. Validates ESP-IDF image header on chunk 0 (magic == 0xE9, segment_count 1..16,
 *      chip_id == 0x000D [ESP32-C6]) before writing to the inactive OTA slot.
 *   3. Uses OTA_WITH_SEQUENTIAL_WRITES so 4 KB flash sectors erase incrementally without stalling
 *      BLE 5.0 supervision timers (~20-24s full ~916 KB wireless update on 2M PHY / 517 MTU).
 *   4. Performs full physical NOR-flash readback IEEE CRC-32 + mbedtls SHA-256 verification AND
 *      esp_ota_end() validation BEFORE calling esp_ota_set_boot_partition().
 *   5. Marks newly booted slot valid via esp_ota_mark_app_valid_cancel_rollback() at end of setup().
 */
#include "gunkdong_fw_ota.h"

#include <Arduino.h>
#include <esp_ota_ops.h>
#include <esp_partition.h>
#include <mbedtls/sha256.h>
#include <stdio.h>
#include <string.h>

#include "gd_blkx_c6.h"
#include "gunkdong_isotp.h"
#include "gunkdong_kline.h"
#include "gunkdong_powerloss.h"

extern GdActiveMode gunkdong_get_effective_mode();

namespace {

struct C6FwOtaSession {
  GdFwOtaState          state          = GD_OTA_STATE_IDLE;
  uint8_t               sessionId      = 0U;
  uint8_t               ownerSink      = 0xFFU;
  bool                  handleOpen     = false;
  esp_ota_handle_t      handle         = 0U;
  const esp_partition_t *targetPart    = nullptr;
  uint32_t              totalBytes     = 0UL;
  uint32_t              stagedBytes    = 0UL;
  uint32_t              expectedCrc32  = 0UL;
  uint8_t               expectedSha[32]{};
  uint32_t              runningCrc32   = 0UL;
  bool                  rebootPending  = false;
  uint32_t              rebootAtMs     = 0UL;
  char                  lastMsg[24]    = "idle";
};

C6FwOtaSession s_ota;

uint8_t partitionToSlotIndex(const esp_partition_t *p) {
  if (p == nullptr) return 0xFFU;
  if (p->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_0) return 0U;
  if (p->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) return 1U;
  return 0xFFU;
}

bool isCanSessionBusyForOta() {
  if (gunkdong_powerloss_is_armed() || gunkdong_powerloss_is_session_held_alive()) {
    return true;
  }
  if (gdBlkxC6IsBusyForOta() || gdBlkxC6OwnsBus(0U) || gdBlkxC6OwnsBus(1U)) {
    return true;
  }
  if (gunkdong_isotp_tx_busy() || gunkdong_isotp_get_config().tp_enable) {
    return true;
  }
  if (gunkdong_kline_get_active_pin() != 0U) {
    return true;
  }
  if (gunkdong_get_effective_mode() == GD_PROTO_J2534) {
    return true;
  }
  return false;
}

void setMsg(const char *m) {
  if (!m) {
    s_ota.lastMsg[0] = '\0';
    return;
  }
  strncpy(s_ota.lastMsg, m, sizeof(s_ota.lastMsg) - 1U);
  s_ota.lastMsg[sizeof(s_ota.lastMsg) - 1U] = '\0';
}

void cleanupOpenHandle() {
  if (s_ota.handleOpen) {
    (void)esp_ota_abort(s_ota.handle);
    s_ota.handleOpen = false;
    s_ota.handle     = 0U;
  }
}

void fillOtaRsp(GdFwOtaRsp &rsp, GdFwOtaStatus st) {
  memset(&rsp, 0, sizeof(rsp));
  const esp_partition_t *running = esp_ota_get_running_partition();
  const esp_partition_t *next    = s_ota.targetPart ? s_ota.targetPart : esp_ota_get_next_update_partition(nullptr);

  rsp.status         = static_cast<uint8_t>(st);
  rsp.state          = static_cast<uint8_t>(s_ota.state);
  rsp.session_id     = s_ota.sessionId;
  rsp.running_slot   = partitionToSlotIndex(running);
  rsp.target_slot    = partitionToSlotIndex(next);
  rsp.rollback_armed = (next != nullptr && running != nullptr && next != running) ? 1U : 0U;
  rsp.target_chip_id = GD_ESP_CHIP_ID_C6;
  rsp.slot_capacity  = (next != nullptr) ? static_cast<uint32_t>(next->size) : 0UL;
  rsp.staged_bytes   = s_ota.stagedBytes;
  rsp.total_bytes    = s_ota.totalBytes;
  rsp.running_crc32  = s_ota.runningCrc32;
  strncpy(rsp.msg, s_ota.lastMsg, sizeof(rsp.msg) - 1U);
}

bool validateEsp32C6Header24(const uint8_t *hdr, size_t len) {
  if (hdr == nullptr || len < 24U) return false;
  if (hdr[0] != GD_ESP_IMAGE_MAGIC) return false; // 0xE9
  const uint8_t segCount = hdr[1];
  if (segCount == 0U || segCount > 16U) return false;
  const uint16_t chipId = static_cast<uint16_t>(hdr[12]) |
                          (static_cast<uint16_t>(hdr[13]) << 8U);
  if (chipId != GD_ESP_CHIP_ID_C6) return false; // Must be ESP32-C6 (0x000D)
  if (hdr[23] > 1U) return false;                // hash_appended boolean (0 or 1)
  return true;
}

bool verifyPartitionDigests(const esp_partition_t *part,
                            uint32_t totalLen,
                            uint32_t &outCrc32,
                            uint8_t outSha256[32]) {
  if (!part || totalLen == 0UL || totalLen > part->size) return false;

  uint8_t buf[1024];
  uint32_t crc = 0UL;
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  if (mbedtls_sha256_starts(&sha, 0) != 0) {
    mbedtls_sha256_free(&sha);
    return false;
  }

  uint32_t off = 0UL;
  uint32_t sinceYield = 0UL;
  while (off < totalLen) {
    const uint32_t take = ((totalLen - off) > sizeof(buf))
                              ? static_cast<uint32_t>(sizeof(buf))
                              : (totalLen - off);
    if (esp_partition_read(part, off, buf, take) != ESP_OK) {
      mbedtls_sha256_free(&sha);
      return false;
    }
    crc = gunkdong_crc32_ieee(buf, take, crc);
    if (mbedtls_sha256_update(&sha, buf, take) != 0) {
      mbedtls_sha256_free(&sha);
      return false;
    }
    off += take;
    sinceYield += take;
    if (sinceYield >= 0x10000UL) {
      sinceYield = 0UL;
      delay(1);
    }
  }

  const int rc = mbedtls_sha256_finish(&sha, outSha256);
  mbedtls_sha256_free(&sha);
  if (rc != 0) return false;
  outCrc32 = crc;
  return true;
}

bool isNonZeroSha256(const uint8_t sha[32]) {
  for (size_t i = 0U; i < 32U; ++i) {
    if (sha[i] != 0U) return true;
  }
  return false;
}

} // namespace

void gunkdong_fw_ota_mark_boot_valid() {
  (void)esp_ota_mark_app_valid_cancel_rollback();
}

bool gunkdong_fw_ota_has_dual_slots() {
  const esp_partition_t *running = esp_ota_get_running_partition();
  const esp_partition_t *next    = esp_ota_get_next_update_partition(nullptr);
  return (running != nullptr) && (next != nullptr) && (next != running) &&
         (next->size >= 0x100000UL);
}

bool gunkdong_fw_ota_is_active() {
  return (s_ota.state == GD_OTA_STATE_RECEIVING) || s_ota.rebootPending;
}

void gunkdong_fw_ota_abort_active() {
  cleanupOpenHandle();
  s_ota.state         = GD_OTA_STATE_IDLE;
  s_ota.ownerSink     = 0xFFU;
  s_ota.targetPart    = nullptr;
  s_ota.totalBytes    = 0UL;
  s_ota.stagedBytes   = 0UL;
  s_ota.runningCrc32  = 0UL;
  s_ota.rebootPending = false;
  setMsg("aborted");
}

void gunkdong_fw_ota_on_link_drop(uint8_t sink_id) {
  if (s_ota.state == GD_OTA_STATE_RECEIVING && s_ota.ownerSink == sink_id) {
    gunkdong_fw_ota_abort_active();
    setMsg("link_dropped");
  }
}

void gunkdong_fw_ota_service() {
  if (s_ota.rebootPending) {
    const uint32_t now = millis();
    if (static_cast<int32_t>(now - s_ota.rebootAtMs) >= 0) {
      s_ota.rebootPending = false;
      Serial.flush();
      delay(20);
      ESP.restart();
    }
  }
}

bool gunkdong_fw_ota_handle_cmd(uint8_t cmd,
                                uint8_t seq,
                                const uint8_t *payload,
                                uint16_t payload_len,
                                GdFwOtaSendFn send_fn,
                                uint8_t sink_id) {
  if (cmd < GD_CMD_FW_OTA_BEGIN || cmd > GD_CMD_FW_OTA_QUERY) {
    return false;
  }
  if (!send_fn) {
    return true;
  }
  if (cmd != GD_CMD_FW_OTA_QUERY &&
      (s_ota.state == GD_OTA_STATE_RECEIVING || s_ota.rebootPending) &&
      s_ota.ownerSink != 0xFFU && s_ota.ownerSink != sink_id) {
    GdFwOtaRsp rsp{};
    setMsg("ota_other_link_busy");
    fillOtaRsp(rsp, GD_OTA_ERR_STATE);
    (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
    return true;
  }

  switch (cmd) {
    case GD_CMD_FW_OTA_QUERY: {
      GdFwOtaRsp rsp{};
      fillOtaRsp(rsp, GD_OTA_OK);
      (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
      return true;
    }

    case GD_CMD_FW_OTA_ABORT: {
      gunkdong_fw_ota_abort_active();
      GdFwOtaRsp rsp{};
      fillOtaRsp(rsp, GD_OTA_OK);
      (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
      return true;
    }

    case GD_CMD_FW_OTA_BEGIN: {
      GdFwOtaRsp rsp{};
      if (payload == nullptr || payload_len < sizeof(GdFwOtaBeginReq)) {
        setMsg("bad_begin_arg");
        fillOtaRsp(rsp, GD_OTA_ERR_BAD_ARG);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }
      if (s_ota.rebootPending || isCanSessionBusyForOta()) {
        setMsg("can_session_busy");
        fillOtaRsp(rsp, GD_OTA_ERR_CAN_BUSY);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      GdFwOtaBeginReq req{};
      memcpy(&req, payload, sizeof(req));
      if (req.target_chip_id != GD_ESP_CHIP_ID_C6) {
        setMsg("wrong_mcu_chip_id");
        fillOtaRsp(rsp, GD_OTA_ERR_BAD_HDR);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      // Clean up any stale uncommitted session before opening the inactive slot
      cleanupOpenHandle();

      const esp_partition_t *running = esp_ota_get_running_partition();
      const esp_partition_t *next    = esp_ota_get_next_update_partition(nullptr);
      if (!next || !running || next == running || next->size < 0x100000UL) {
        s_ota.state = GD_OTA_STATE_FAILED;
        setMsg("no_dual_ota_part");
        fillOtaRsp(rsp, GD_OTA_ERR_NO_PART);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }
      if (req.total_bytes < 4096UL || req.total_bytes > next->size) {
        s_ota.state = GD_OTA_STATE_FAILED;
        setMsg("size_out_of_bounds");
        fillOtaRsp(rsp, (req.total_bytes < 4096UL) ? GD_OTA_ERR_BAD_ARG : GD_OTA_ERR_NO_PART);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      esp_ota_handle_t h = 0U;
      if (esp_ota_begin(next, OTA_WITH_SEQUENTIAL_WRITES, &h) != ESP_OK) {
        s_ota.state = GD_OTA_STATE_FAILED;
        setMsg("esp_ota_begin_fail");
        fillOtaRsp(rsp, GD_OTA_ERR_FLASH_IO);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      s_ota.state         = GD_OTA_STATE_RECEIVING;
      s_ota.sessionId     = (req.session_id != 0U) ? req.session_id : 1U;
      s_ota.ownerSink     = sink_id;
      s_ota.handleOpen    = true;
      s_ota.handle        = h;
      s_ota.targetPart    = next;
      s_ota.totalBytes    = req.total_bytes;
      s_ota.stagedBytes   = 0UL;
      s_ota.expectedCrc32 = req.image_crc32;
      memcpy(s_ota.expectedSha, req.image_sha256, 32U);
      s_ota.runningCrc32  = 0UL;
      s_ota.rebootPending = false;
      setMsg("ota_receiving");

      fillOtaRsp(rsp, GD_OTA_OK);
      (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
      return true;
    }

    case GD_CMD_FW_OTA_DATA: {
      GdFwOtaRsp rsp{};
      if (payload == nullptr || payload_len < sizeof(GdFwOtaDataHdr)) {
        setMsg("bad_data_hdr");
        fillOtaRsp(rsp, GD_OTA_ERR_BAD_ARG);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }
      GdFwOtaDataHdr hdr{};
      memcpy(&hdr, payload, sizeof(hdr));
      const bool ackNow = (hdr.flags & GD_OTA_DATA_FLG_ACK_NOW) != 0U;

      if (s_ota.state != GD_OTA_STATE_RECEIVING || !s_ota.handleOpen ||
          hdr.session_id != s_ota.sessionId) {
        setMsg("ota_bad_state");
        fillOtaRsp(rsp, GD_OTA_ERR_STATE);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }
      if (hdr.chunk_len == 0U || hdr.chunk_len > 1024U ||
          payload_len < (sizeof(GdFwOtaDataHdr) + hdr.chunk_len)) {
        setMsg("bad_chunk_len");
        fillOtaRsp(rsp, GD_OTA_ERR_BAD_ARG);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      const uint8_t *chunk = payload + sizeof(GdFwOtaDataHdr);
      const uint16_t calc16 = gunkdong_crc16_ccitt(chunk, hdr.chunk_len);
      if (calc16 != hdr.crc16) {
        setMsg("chunk_crc16_err");
        fillOtaRsp(rsp, GD_OTA_ERR_CRC);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      // Idempotent duplicate chunk check or rewind guidance on dropped window packet
      if (hdr.offset != s_ota.stagedBytes) {
        if (hdr.offset < s_ota.stagedBytes &&
            (hdr.offset + hdr.chunk_len) <= s_ota.stagedBytes) {
          if (ackNow) {
            fillOtaRsp(rsp, GD_OTA_OK);
            (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
          }
          return true;
        }
        setMsg("offset_rewind");
        fillOtaRsp(rsp, GD_OTA_ERR_SEQ_OFFSET);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      if ((static_cast<uint64_t>(hdr.offset) + hdr.chunk_len) > s_ota.totalBytes) {
        setMsg("chunk_overflow");
        fillOtaRsp(rsp, GD_OTA_ERR_BAD_ARG);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      // Chunk 0 mandatory ESP32-C6 binary header gate BEFORE touching NOR flash
      if (hdr.offset == 0UL) {
        if (!validateEsp32C6Header24(chunk, hdr.chunk_len)) {
          cleanupOpenHandle();
          s_ota.state = GD_OTA_STATE_FAILED;
          setMsg("bad_esp32c6_hdr");
          fillOtaRsp(rsp, GD_OTA_ERR_BAD_HDR);
          (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
          return true;
        }
      }

      if (esp_ota_write(s_ota.handle, chunk, hdr.chunk_len) != ESP_OK) {
        cleanupOpenHandle();
        s_ota.state = GD_OTA_STATE_FAILED;
        setMsg("esp_ota_write_err");
        fillOtaRsp(rsp, GD_OTA_ERR_FLASH_IO);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      s_ota.stagedBytes += hdr.chunk_len;
      s_ota.runningCrc32 = gunkdong_crc32_ieee(chunk, hdr.chunk_len, s_ota.runningCrc32);

      if (ackNow || s_ota.stagedBytes == s_ota.totalBytes) {
        fillOtaRsp(rsp, GD_OTA_OK);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
      }
      return true;
    }

    case GD_CMD_FW_OTA_COMMIT: {
      GdFwOtaRsp rsp{};
      if (payload == nullptr || payload_len < sizeof(GdFwOtaCommitReq)) {
        setMsg("bad_commit_arg");
        fillOtaRsp(rsp, GD_OTA_ERR_BAD_ARG);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }
      GdFwOtaCommitReq req{};
      memcpy(&req, payload, sizeof(req));

      if (s_ota.state != GD_OTA_STATE_RECEIVING || !s_ota.handleOpen ||
          !s_ota.targetPart || req.session_id != s_ota.sessionId) {
        setMsg("commit_bad_state");
        fillOtaRsp(rsp, GD_OTA_ERR_STATE);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }
      if (isCanSessionBusyForOta()) {
        cleanupOpenHandle();
        s_ota.state = GD_OTA_STATE_FAILED;
        setMsg("can_busy_at_commit");
        fillOtaRsp(rsp, GD_OTA_ERR_CAN_BUSY);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }
      if (s_ota.stagedBytes != s_ota.totalBytes) {
        setMsg("incomplete_image");
        fillOtaRsp(rsp, GD_OTA_ERR_SEQ_OFFSET);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      // Full physical NOR flash readback CRC-32 + SHA-256 verification BEFORE esp_ota_set_boot_partition
      uint32_t norCrc32 = 0UL;
      uint8_t  norSha[32]{};
      if (!verifyPartitionDigests(s_ota.targetPart, s_ota.totalBytes, norCrc32, norSha)) {
        cleanupOpenHandle();
        s_ota.state = GD_OTA_STATE_FAILED;
        setMsg("nor_readback_err");
        fillOtaRsp(rsp, GD_OTA_ERR_FLASH_IO);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      const uint32_t wantCrc = (req.expected_crc32 != 0UL) ? req.expected_crc32 : s_ota.expectedCrc32;
      if (wantCrc != 0UL && norCrc32 != wantCrc) {
        cleanupOpenHandle();
        s_ota.state = GD_OTA_STATE_FAILED;
        setMsg("nor_crc32_mismatch");
        fillOtaRsp(rsp, GD_OTA_ERR_CRC);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      const bool hasCommitSha = isNonZeroSha256(req.expected_sha256);
      const bool hasBeginSha  = isNonZeroSha256(s_ota.expectedSha);
      if ((hasCommitSha && memcmp(norSha, req.expected_sha256, 32U) != 0) ||
          (hasBeginSha  && memcmp(norSha, s_ota.expectedSha,   32U) != 0)) {
        cleanupOpenHandle();
        s_ota.state = GD_OTA_STATE_FAILED;
        setMsg("nor_sha256_mismatch");
        fillOtaRsp(rsp, GD_OTA_ERR_SHA256);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      // ESP-IDF image structure & appended SHA-256 verification
      const esp_err_t endErr = esp_ota_end(s_ota.handle);
      s_ota.handleOpen = false;
      s_ota.handle     = 0U;
      if (endErr != ESP_OK) {
        s_ota.state = GD_OTA_STATE_FAILED;
        setMsg("esp_ota_end_invalid");
        fillOtaRsp(rsp, (endErr == ESP_ERR_OTA_VALIDATE_FAILED) ? GD_OTA_ERR_BAD_HDR : GD_OTA_ERR_FLASH_IO);
        (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
        return true;
      }

      const bool dryRun   = (req.flags & GD_OTA_COMMIT_FLG_DRY_RUN) != 0U;
      const bool noReboot = (req.flags & GD_OTA_COMMIT_FLG_NO_REBOOT) != 0U;

      if (!dryRun) {
        if (esp_ota_set_boot_partition(s_ota.targetPart) != ESP_OK) {
          s_ota.state = GD_OTA_STATE_FAILED;
          setMsg("set_boot_part_fail");
          fillOtaRsp(rsp, GD_OTA_ERR_FLASH_IO);
          (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
          return true;
        }
      }

      if (dryRun) {
        s_ota.state = GD_OTA_STATE_VERIFIED;
        setMsg("verified_dry_run");
      } else if (noReboot) {
        s_ota.state = GD_OTA_STATE_VERIFIED;
        setMsg("verified_slot_armed");
      } else {
        s_ota.state         = GD_OTA_STATE_REBOOTING;
        s_ota.rebootPending = true;
        s_ota.rebootAtMs    = millis() + 280UL;
        setMsg("verified_rebooting");
      }

      fillOtaRsp(rsp, GD_OTA_OK);
      (void)send_fn(GD_RSP_FW_OTA, seq, &rsp, sizeof(rsp));
      return true;
    }

    default:
      return false;
  }
}
