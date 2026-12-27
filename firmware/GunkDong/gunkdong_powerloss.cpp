/*
 * GunkDong(TM) v2.0 - Black-Box Power-Loss & Autonomous $3E Session-Hold Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_powerloss.h"
#include "gunkdong_isotp.h"
#include "gunkdong_led.h"
#include <Preferences.h>
#include <string.h>

namespace {

static constexpr uint32_t HOST_SILENCE_HOLD_MS = 1200UL;
static constexpr uint32_t TP_KEEPALIVE_PERIOD_MS = 2000UL;
static constexpr uint32_t TP_S3_TIMEOUT_MS = 5200UL;
static constexpr uint32_t NVS_JOB_MAGIC = 0x47444A33UL; // "GDJ2"

struct PersistedJobBlob {
  uint32_t           magic;
  GdJobRecoveryState state;
  uint32_t           crc32;
};

GdJobRecoveryState s_state;
GdJobProgressTag   s_pending_tag;
bool               s_has_pending_tag = false;
bool               s_holding_session = false;
uint32_t           s_last_host_pkt_ms = 0;
uint32_t           s_last_tp_tx_ms = 0;
uint32_t           s_last_tp_ack_ms = 0;

void commit_state_to_nvs() {
  PersistedJobBlob blob;
  blob.magic = NVS_JOB_MAGIC;
  blob.state = s_state;
  blob.crc32 = gunkdong_crc32_ieee((const uint8_t *)&blob, sizeof(blob) - sizeof(uint32_t));

  Preferences prefs;
  if (prefs.begin("gd_job", false)) {
    prefs.putBytes("blob", &blob, sizeof(blob));
    prefs.end();
  }
}

void clear_nvs_job() {
  Preferences prefs;
  if (prefs.begin("gd_job", false)) {
    prefs.remove("blob");
    prefs.end();
  }
}

bool matches_target_ecu_rx(uint8_t bus, uint32_t rx_id) {
  if (!s_state.job_armed || bus != s_state.checkpoint.bus) {
    return false;
  }
  if (s_state.checkpoint.ecu_can_id != 0) {
    return (rx_id == s_state.checkpoint.ecu_can_id);
  }
  const uint32_t tx_id = s_state.checkpoint.tester_can_id;
  if (tx_id >= 0x7E0U && tx_id <= 0x7E7U) {
    return (rx_id == (tx_id + 8U));
  }
  if (tx_id >= 0x240U && tx_id <= 0x25FU) {
    return (rx_id == (tx_id + 0x400U));
  }
  return false;
}

bool is_positive_ack_sid(uint8_t sid) {
  return (sid == 0x76U || // TransferData positive response ($36 -> $76)
          sid == 0x74U || // RequestDownload positive response ($34 -> $74)
          sid == 0x7BU || // WriteDataByIdentifier/LocalId positive ($3B -> $7B)
          sid == 0x71U || // RoutineControl positive ($31 -> $71)
          sid == 0xEEU);  // GMLAN KWP/Actuator positive ($AE -> $EE)
}

void handle_ecu_service_payload(const uint8_t *pdu, uint16_t len) {
  if (pdu == nullptr || len == 0 || !s_state.job_armed) {
    return;
  }
  const uint8_t sid = pdu[0];

  // Track $3E -> 0x7E TesterPresent positive responses while holding session
  if (sid == 0x7EU) {
    s_last_tp_ack_ms = millis();
    if (s_holding_session) {
      s_state.tp_keepalive_acked++;
      s_state.ecu_session_held_alive = 1U;
    }
    return;
  }

  // Only advance committed block/offset/step progress on positive ECU responses!
  if (s_has_pending_tag) {
    const bool match_expected = (s_pending_tag.expect_pos_sid != 0)
                                    ? (sid == s_pending_tag.expect_pos_sid)
                                    : is_positive_ack_sid(sid);
    if (match_expected) {
      if (s_pending_tag.block_seq16 != 0) {
        s_state.last_acked_block_seq16 = s_pending_tag.block_seq16;
      }
      if (s_pending_tag.byte_offset != 0 || s_pending_tag.block_seq16 != 0) {
        s_state.last_ecu_acked_offset = s_pending_tag.byte_offset;
      }
      s_state.completed_seg_mask |= s_pending_tag.completed_seg_mask;
      s_state.current_step_idx = s_pending_tag.step_idx;
      s_state.current_segment_idx = s_pending_tag.segment_idx;
      s_state.checkpoint.completed_seg_mask = s_state.completed_seg_mask;
      s_state.checkpoint.step_idx = s_state.current_step_idx;
      s_state.checkpoint.segment_idx = s_state.current_segment_idx;

      const bool do_nvs = (s_pending_tag.commit_nvs_now != 0);
      s_has_pending_tag = false;
      if (do_nvs) {
        commit_state_to_nvs();
      }
    }
  } else if (sid == 0x76U && len >= 2U) {
    // Fallback automatic $76 <blockSeq8> tracking even without explicit tag
    const uint8_t echo_seq8 = pdu[1];
    const uint16_t next_seq16 = (uint16_t)(s_state.last_acked_block_seq16 + 1U);
    if ((uint8_t)(next_seq16 & 0xFFU) == echo_seq8) {
      s_state.last_acked_block_seq16 = next_seq16;
    }
  }
}

void send_autonomous_tester_present() {
  if (!s_state.job_armed || s_state.checkpoint.tester_can_id == 0) {
    return;
  }
  uint8_t tp_frame[8] = {0x02U, 0x3EU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};
  if (gunkdong_twai_tx(s_state.checkpoint.bus, s_state.checkpoint.tester_can_id,
                       false, false, tp_frame, 8U, 15)) {
    s_state.tp_keepalive_sent++;
    gunkdong_led_pulse_can();
  }
}

void enter_session_hold_mode() {
  if (!s_state.job_armed || s_holding_session) {
    return;
  }

  // 1. Flush any single frame mid-flight, halt partial multi-frame CF queue cleanly
  gunkdong_isotp_abort_tx_clean();

  // 2. Latch recovery pending & commit exact last ECU-ACKed progress ONCE to C6 NVS
  s_holding_session = true;
  s_has_pending_tag = false;
  s_state.recovery_pending = 1U;
  commit_state_to_nvs();

  // 3. Switch RGB LED to alternating Cobalt/Amber "SESSION HELD — REPLUG HANDHELD" beacon
  gunkdong_led_set_powerloss_hold(true);

  // 4. Immediately transmit first autonomous $3E 00 keepalive (with reply expected)
  const uint32_t now_ms = millis();
  s_last_tp_tx_ms = now_ms;
  s_last_tp_ack_ms = now_ms;
  send_autonomous_tester_present();
}

} // namespace

void gunkdong_powerloss_init() {
  memset(&s_state, 0, sizeof(s_state));
  memset(&s_pending_tag, 0, sizeof(s_pending_tag));
  s_has_pending_tag = false;
  s_holding_session = false;
  s_last_host_pkt_ms = millis();

  Preferences prefs;
  if (prefs.begin("gd_job", true)) {
    PersistedJobBlob blob;
    if (prefs.getBytesLength("blob") == sizeof(blob) &&
        prefs.getBytes("blob", &blob, sizeof(blob)) == sizeof(blob)) {
      const uint32_t calc = gunkdong_crc32_ieee((const uint8_t *)&blob, sizeof(blob) - sizeof(uint32_t));
      if (blob.magic == NVS_JOB_MAGIC && blob.crc32 == calc && blob.state.job_armed) {
        s_state = blob.state;
        s_state.recovery_pending = 1U;
        // On cold C6 power-up, ECU S3 session is cold -> Case B recovery
        s_state.ecu_session_held_alive = 0U;
        gunkdong_led_set_powerloss_hold(true);
      }
    }
    prefs.end();
  }
}

void gunkdong_powerloss_arm(const GdJobCheckpoint &cp) {
  memset(&s_state, 0, sizeof(s_state));
  s_state.job_armed = 1U;
  s_state.recovery_pending = 0U;
  s_state.ecu_session_held_alive = 0U;
  s_state.current_step_idx = cp.step_idx;
  s_state.current_segment_idx = cp.segment_idx;
  s_state.completed_seg_mask = cp.completed_seg_mask;
  s_state.checkpoint = cp;

  s_has_pending_tag = false;
  s_holding_session = false;
  s_last_host_pkt_ms = millis();
  gunkdong_led_set_powerloss_hold(false);
  commit_state_to_nvs();
}

void gunkdong_powerloss_tag_progress(const GdJobProgressTag &tag) {
  if (!s_state.job_armed) {
    return;
  }
  s_last_host_pkt_ms = millis();

  if (tag.expect_pos_sid == 0) {
    if (tag.block_seq16 != 0) s_state.last_acked_block_seq16 = tag.block_seq16;
    if (tag.byte_offset != 0 || tag.block_seq16 != 0) s_state.last_ecu_acked_offset = tag.byte_offset;
    s_state.completed_seg_mask |= tag.completed_seg_mask;
    s_state.current_step_idx = tag.step_idx;
    s_state.current_segment_idx = tag.segment_idx;
    s_state.checkpoint.completed_seg_mask = s_state.completed_seg_mask;
    s_state.checkpoint.step_idx = s_state.current_step_idx;
    s_state.checkpoint.segment_idx = s_state.current_segment_idx;
    s_has_pending_tag = false;
    if (tag.commit_nvs_now != 0) {
      commit_state_to_nvs();
    }
  } else {
    s_pending_tag = tag;
    s_has_pending_tag = true;
  }
}

void gunkdong_powerloss_resume() {
  s_holding_session = false;
  s_has_pending_tag = false;
  s_state.recovery_pending = 0U;
  s_last_host_pkt_ms = millis();
  gunkdong_led_set_powerloss_hold(false);
  commit_state_to_nvs();
}

void gunkdong_powerloss_disarm() {
  memset(&s_state, 0, sizeof(s_state));
  memset(&s_pending_tag, 0, sizeof(s_pending_tag));
  s_has_pending_tag = false;
  s_holding_session = false;
  gunkdong_led_set_powerloss_hold(false);
  clear_nvs_job();
}

void gunkdong_powerloss_notify_host_packet() {
  s_last_host_pkt_ms = millis();
}

void gunkdong_powerloss_on_host_disconnect() {
  if (s_state.job_armed && !s_holding_session) {
    enter_session_hold_mode();
  }
}

void gunkdong_powerloss_on_can_rx(const GunkCanMsg &msg) {
  if (!s_state.job_armed || msg.rtr || msg.extd || msg.dlc < 2U) {
    return;
  }
  if (!matches_target_ecu_rx(msg.bus, msg.id)) {
    return;
  }
  // Inspect ISO-TP Single Frame (0x01..0x07) directly at CAN layer
  const uint8_t pci_type = (uint8_t)(msg.data[0] >> 4);
  if (pci_type == 0x00U) {
    const uint8_t sf_len = (uint8_t)(msg.data[0] & 0x0FU);
    if (sf_len >= 1U && (uint8_t)(sf_len + 1U) <= msg.dlc) {
      handle_ecu_service_payload(&msg.data[1], sf_len);
    }
  }
}

void gunkdong_powerloss_on_isotp_rx(uint8_t bus, uint32_t rx_id, const uint8_t *pdu, uint16_t len) {
  if (matches_target_ecu_rx(bus, rx_id)) {
    handle_ecu_service_payload(pdu, len);
  }
}

void gunkdong_powerloss_service() {
  if (!s_state.job_armed) {
    return;
  }

  const uint32_t now_ms = millis();

  // Catch host silence >= 1,200 ms while a flash/write job is actively armed
  if (!s_holding_session && s_state.recovery_pending == 0U) {
    if ((uint32_t)(now_ms - s_last_host_pkt_ms) >= HOST_SILENCE_HOLD_MS) {
      enter_session_hold_mode();
    }
  }

  // Autonomous $3E 00 TesterPresent session keeper every 2,000 ms
  if (s_holding_session) {
    if ((uint32_t)(now_ms - s_last_tp_tx_ms) >= TP_KEEPALIVE_PERIOD_MS) {
      s_last_tp_tx_ms = now_ms;
      send_autonomous_tester_present();
    }
    if (s_state.ecu_session_held_alive &&
        (uint32_t)(now_ms - s_last_tp_ack_ms) > TP_S3_TIMEOUT_MS) {
      s_state.ecu_session_held_alive = 0U;
    }
  }
}

bool gunkdong_powerloss_is_armed() {
  return (s_state.job_armed != 0);
}

bool gunkdong_powerloss_is_recovery_pending() {
  return (s_state.recovery_pending != 0);
}

bool gunkdong_powerloss_is_session_held_alive() {
  return (s_state.ecu_session_held_alive != 0);
}

void gunkdong_powerloss_get_state(GdJobRecoveryState &out_state) {
  out_state = s_state;
}
