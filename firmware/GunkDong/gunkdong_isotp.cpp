/*
 * GunkDong(TM) v1.0 - On-Dongle Hardware-Timed ISO-TP (ISO 15765-2) Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_isotp.h"
#include "gunkdong_cobs_proto.h"
#include "esp_timer.h"
#include <string.h>

namespace {

enum TxState : uint8_t {
  TX_IDLE = 0,
  TX_WAIT_FC,
  TX_SEND_CF,
};

enum RxState : uint8_t {
  RX_IDLE = 0,
  RX_COLLECT_CF,
};

IsotpConfig s_cfg;

// TX State Machine
TxState  s_tx_state      = TX_IDLE;
uint8_t  s_tx_buf[ISOTP_MAX_PDU_SIZE];
uint16_t s_tx_total_len  = 0;
uint16_t s_tx_offset     = 0;
uint8_t  s_tx_seq        = 1;
uint8_t  s_tx_bs_limit   = 0;
uint8_t  s_tx_bs_count   = 0;
uint32_t s_tx_stmin_us   = 1500;
int64_t  s_tx_next_cf_us = 0;
uint32_t s_tx_fc_wait_ms = 0;
uint8_t      s_tx_fc_wft_cnt   = 0;
bool         s_tx_done_latched = false;
bool         s_tx_last_ok      = false;
IsotpTxError s_tx_last_err     = ISOTP_TX_ERR_NONE;

// RX Reassembly State Machine
RxState    s_rx_state      = RX_IDLE;
IsotpRxPdu s_rx_pdu;
uint16_t   s_rx_offset     = 0;
uint8_t    s_rx_expect_seq = 1;
uint8_t    s_rx_bs_count   = 0;
uint32_t   s_rx_last_cf_ms = 0;
bool       s_rx_ready      = false;

// 4-slot Single-Frame RX FIFO so back-to-back 7F <sid> 78 + positive SF replies never overwrite s_rx_pdu
struct IsotpSfSlot {
  uint8_t  bus;
  bool     is_ext;
  uint32_t rx_id;
  uint8_t  len;
  uint8_t  data[8];
};
static constexpr uint8_t kSfQueueCap = 4U;
IsotpSfSlot s_sf_q[kSfQueueCap];
uint8_t     s_sf_head  = 0U;
uint8_t     s_sf_tail  = 0U;
uint8_t     s_sf_count = 0U;
IsotpRxPdu  s_pop_sf_pdu;
uint8_t     s_pop_kind = 0U; // 0=none, 1=s_sf_q, 2=s_rx_pdu

// P3_client turnaround tracker (>= 12 ms P-Bus, >= 20 ms I-Bus) & in-flight response suppression for $3E
int64_t  s_last_rx_done_us[CAN_BUS_COUNT] = {0, 0};
bool     s_awaiting_final_rsp             = false;
uint32_t s_awaiting_rsp_ms                = 0U;

// TesterPresent Keepalive Timer
uint32_t s_last_tp_ms = 0;

void note_completed_rx_pdu(uint8_t bus, const uint8_t *data, uint16_t len) {
  const bool is_nrc78 = (len >= 3U && data[0] == 0x7FU && data[2] == 0x78U);
  if (is_nrc78) {
    s_awaiting_final_rsp = true;
    s_awaiting_rsp_ms    = millis();
    s_last_tp_ms         = s_awaiting_rsp_ms;
  } else {
    s_awaiting_final_rsp = false;
    if (bus < CAN_BUS_COUNT) {
      s_last_rx_done_us[bus] = esp_timer_get_time();
    }
  }
}

void enforce_p3_client_turnaround(uint8_t bus) {
  if (bus >= CAN_BUS_COUNT || s_last_rx_done_us[bus] == 0) {
    return;
  }
  const int64_t p3_min_us = (bus == CAN_BUS_IBUS) ? 20000LL : 12000LL;
  while (true) {
    const int64_t elapsed = esp_timer_get_time() - s_last_rx_done_us[bus];
    if (elapsed >= p3_min_us) {
      break;
    }
    const int64_t rem = p3_min_us - elapsed;
    if (rem >= 1500LL) {
      delay(1);
    } else if (rem > 0LL) {
      delayMicroseconds((uint32_t)rem);
    }
  }
}

uint32_t decode_stmin_us(uint8_t stmin_raw, uint8_t bus, uint16_t custom_floor_us) {
  uint32_t us = 0;
  if (stmin_raw <= 0x7FU) {
    us = (uint32_t)stmin_raw * 1000UL;
  } else if (stmin_raw >= 0xF1U && stmin_raw <= 0xF9U) {
    us = (uint32_t)(stmin_raw - 0xF0U) * 100UL;
  } else {
    us = 127000UL;
  }

  // Hard minimum floor: >= 1,500 us (>= 1,200 us) on 500 kbps P-Bus and >= 5,000 us on 33.333 kbps I-Bus
  const uint32_t min_bus_floor = (bus == CAN_BUS_IBUS) ? ISOTP_IBUS_DEFAULT_FLOOR_US : ISOTP_PBUS_DEFAULT_FLOOR_US;
  const uint32_t floor_us = (custom_floor_us > min_bus_floor) ? (uint32_t)custom_floor_us : min_bus_floor;
  if (us < floor_us) {
    us = floor_us;
  }
  return us;
}

GdTwaiTxStatus send_isotp_frame_ex(uint32_t id, const uint8_t *raw, uint8_t used_len) {
  uint8_t frame[8];
  memset(frame, s_cfg.pad_byte, sizeof(frame));
  memcpy(frame, raw, used_len);
  const uint8_t dlc = s_cfg.pad_enable ? 8U : used_len;
  s_last_tp_ms = millis();
  return gunkdong_twai_tx_ex(s_cfg.bus, id, s_cfg.is_ext, false, frame, dlc, 30);
}

bool send_flow_control(uint8_t fs_nibble, uint32_t reply_tx_id) {
  uint8_t fc[8];
  memset(fc, s_cfg.pad_byte, sizeof(fc));
  uint8_t used = 3;
  if (s_cfg.fc_custom_len > 0 && s_cfg.fc_custom_len <= 8) {
    memcpy(fc, s_cfg.fc_custom, s_cfg.fc_custom_len);
    used = s_cfg.fc_custom_len;
  } else {
    fc[0] = (uint8_t)(0x30U | (fs_nibble & 0x0FU));
    fc[1] = s_cfg.fc_bs;
    fc[2] = s_cfg.fc_stmin;
    used = 3;
  }
  const uint8_t dlc = s_cfg.pad_enable ? 8U : used;
  return gunkdong_twai_tx(s_cfg.bus, reply_tx_id, s_cfg.is_ext, false, fc, dlc, 25);
}

uint32_t compute_fc_tx_id(uint32_t incoming_rx_id) {
  if (s_cfg.fc_tx_id != 0) {
    return s_cfg.fc_tx_id;
  }
  if (s_cfg.tx_id != 0 && s_cfg.tx_id != 0x7DFUL && s_cfg.tx_id != 0x101UL) {
    return s_cfg.tx_id;
  }
  // Standard OBD-II 0x7E8..0x7EF -> 0x7E0..0x7E7 fallback
  if (!s_cfg.is_ext && incoming_rx_id >= 0x7E8U && incoming_rx_id <= 0x7EFU) {
    return incoming_rx_id - 8U;
  }
  // Saab / GMLAN 0x640..0x65F -> 0x240..0x25F fallback
  if (!s_cfg.is_ext && incoming_rx_id >= 0x640U && incoming_rx_id <= 0x65FU) {
    return incoming_rx_id - 0x400U;
  }
  return s_cfg.tx_id;
}

} // namespace

void gunkdong_isotp_init() {
  memset(&s_cfg, 0, sizeof(s_cfg));
  s_cfg.enabled = false;
  s_cfg.bus = CAN_BUS_PBUS;
  s_cfg.is_ext = false;
  s_cfg.tx_id = 0x7E0U;
  s_cfg.rx_id = 0x7E8U;
  s_cfg.rx_mask = 0x7FFU;
  s_cfg.pad_enable = true;
  s_cfg.pad_byte = 0x00U;
  s_cfg.fc_bs = 0x00U;
  s_cfg.fc_stmin = 0x00U;
  s_cfg.fc_tx_id = 0x7E0U;
  s_cfg.stmin_floor_us = ISOTP_PBUS_DEFAULT_FLOOR_US;
  s_cfg.tp_enable = false;
  s_cfg.tp_interval_ms = 2000U;
  s_cfg.tp_len = 8U;
  s_cfg.tp_data[0] = 0x02U;
  s_cfg.tp_data[1] = 0x3EU;
  s_cfg.tp_data[2] = 0x80U;
  gunkdong_isotp_reset();
}

void gunkdong_isotp_reset() {
  s_tx_state = TX_IDLE;
  s_tx_total_len = 0;
  s_tx_offset = 0;
  s_tx_done_latched = false;
  s_tx_last_ok = false;
  s_tx_last_err = ISOTP_TX_ERR_NONE;

  s_rx_state = RX_IDLE;
  s_rx_offset = 0;
  s_rx_ready = false;
  s_sf_head = 0U;
  s_sf_tail = 0U;
  s_sf_count = 0U;
  s_pop_kind = 0U;
  s_awaiting_final_rsp = false;
}

void gunkdong_isotp_configure(const IsotpConfig &cfg) {
  s_cfg = cfg;
  if (s_cfg.rx_mask == 0 && s_cfg.rx_id != 0) {
    s_cfg.rx_mask = s_cfg.is_ext ? 0x1FFFFFFFUL : 0x7FFUL;
  }
  if (s_cfg.fc_tx_id == 0) {
    s_cfg.fc_tx_id = s_cfg.tx_id;
  }
  s_last_tp_ms = millis();
}

const IsotpConfig &gunkdong_isotp_get_config() {
  return s_cfg;
}

bool gunkdong_isotp_start_tx(const uint8_t *pdu, uint16_t len) {
  if (!s_cfg.enabled || pdu == nullptr || len == 0 || len > ISOTP_CLASSIC_MAX_PDU_LEN) {
    return false;
  }
  if (!s_cfg.is_ext && !gunkdong_is_safe_sdm_isotp_tx(s_cfg.tx_id, pdu, len)) {
    s_tx_last_err = ISOTP_TX_ERR_NONE;
    return false;
  }
  if (s_tx_state != TX_IDLE) {
    return false;
  }

  s_tx_done_latched = false;
  s_tx_last_ok = false;
  s_tx_last_err = ISOTP_TX_ERR_NONE;

  enforce_p3_client_turnaround(s_cfg.bus);

  const bool expects_rsp = !(pdu[0] == 0x20U ||
                             (pdu[0] == 0x3EU && len >= 2U && (pdu[1] & 0x80U) != 0U) ||
                             (pdu[0] == 0xA5U && len >= 2U && pdu[1] == 0x03U));

  if (len <= 7U) {
    uint8_t sf[8];
    sf[0] = (uint8_t)(len & 0x0FU);
    memcpy(&sf[1], pdu, len);
    const GdTwaiTxStatus tw_st = send_isotp_frame_ex(s_cfg.tx_id, sf, (uint8_t)(1U + len));
    if (tw_st != GD_TWAI_TX_OK) {
      s_tx_last_err = (tw_st == GD_TWAI_TX_BUS_OFF) ? ISOTP_TX_ERR_BUS_OFF : ISOTP_TX_ERR_NO_ACK;
      return false;
    }
    s_awaiting_final_rsp = expects_rsp;
    s_awaiting_rsp_ms    = millis();
    s_tx_done_latched = true;
    s_tx_last_ok = true;
    return true;
  }

  // Multi-frame First Frame (FF: 0x1N LL + first 6 bytes)
  memcpy(s_tx_buf, pdu, len);
  s_tx_total_len = len;
  s_tx_offset = 6U;
  s_tx_seq = 1U;
  s_tx_fc_wft_cnt = 0U;

  uint8_t ff[8];
  ff[0] = (uint8_t)(0x10U | ((len >> 8) & 0x0FU));
  ff[1] = (uint8_t)(len & 0xFFU);
  memcpy(&ff[2], s_tx_buf, 6U);

  const GdTwaiTxStatus ff_st = send_isotp_frame_ex(s_cfg.tx_id, ff, 8U);
  if (ff_st != GD_TWAI_TX_OK) {
    s_tx_state = TX_IDLE;
    s_tx_last_ok = false;
    s_tx_last_err = (ff_st == GD_TWAI_TX_BUS_OFF) ? ISOTP_TX_ERR_BUS_OFF : ISOTP_TX_ERR_NO_ACK;
    return false;
  }

  s_awaiting_final_rsp = expects_rsp;
  s_awaiting_rsp_ms    = millis();
  s_tx_state = TX_WAIT_FC;
  s_tx_fc_wait_ms = s_awaiting_rsp_ms;
  return true;
}

bool gunkdong_isotp_tx_busy() {
  return (s_tx_state != TX_IDLE);
}

void gunkdong_isotp_abort_tx_clean() {
  // Let any single CAN frame already in TWAI TX FIFO finish on-wire,
  // while immediately halting remaining multi-frame Consecutive Frames.
  s_tx_state = TX_IDLE;
  s_tx_total_len = 0;
  s_tx_offset = 0;
  s_tx_done_latched = false;
  s_tx_last_ok = false;
}

bool gunkdong_isotp_tx_succeeded(bool *out_done_event) {
  if (out_done_event != nullptr) {
    *out_done_event = s_tx_done_latched;
  }
  s_tx_done_latched = false;
  return s_tx_last_ok;
}

IsotpTxError gunkdong_isotp_get_last_tx_error() {
  return s_tx_last_err;
}

bool gunkdong_isotp_on_can_rx(const GunkCanMsg &msg) {
  if (!s_cfg.enabled || msg.bus != s_cfg.bus || msg.rtr || msg.extd != s_cfg.is_ext || msg.dlc == 0) {
    return false;
  }

  if (s_cfg.rx_mask != 0) {
    if ((msg.id & s_cfg.rx_mask) != (s_cfg.rx_id & s_cfg.rx_mask)) {
      return false;
    }
  }

  const uint8_t pci_type = (uint8_t)(msg.data[0] >> 4);

  // 1. FlowControl Frame (0x30..0x32) for active multi-frame TX
  if (pci_type == 0x03U) {
    if (s_tx_state != TX_WAIT_FC || msg.dlc < 3U) {
      return false;
    }
    const uint8_t fs = (uint8_t)(msg.data[0] & 0x0FU);
    if (fs == 0x00U) { // ClearToSend (CTS)
      s_tx_bs_limit = msg.data[1];
      s_tx_bs_count = 0U;
      s_tx_stmin_us = decode_stmin_us(msg.data[2], s_cfg.bus, s_cfg.stmin_floor_us);
      s_tx_next_cf_us = esp_timer_get_time() + (int64_t)s_tx_stmin_us;
      s_tx_state = TX_SEND_CF;
    } else if (fs == 0x01U) { // Wait
      s_tx_fc_wait_ms = millis();
      if (++s_tx_fc_wft_cnt > 16U) {
        s_tx_state = TX_IDLE;
        s_tx_done_latched = true;
        s_tx_last_ok = false;
        s_tx_last_err = ISOTP_TX_ERR_FC_WFT_MAX;
      }
    } else { // Overflow (0x32) / Invalid FS -> abort immediately
      s_tx_state = TX_IDLE;
      s_tx_done_latched = true;
      s_tx_last_ok = false;
      s_tx_last_err = ISOTP_TX_ERR_FC_OVFLW;
    }
    return true;
  }

  // 2. Single Frame (0x0N) - queued in 4-slot FIFO so 7F <sid> 78 + 01 74 bursts stay armed & lossless
  if (pci_type == 0x00U) {
    const uint8_t sf_len = (uint8_t)(msg.data[0] & 0x0FU);
    if (sf_len == 0 || (uint8_t)(sf_len + 1U) > msg.dlc) {
      return false;
    }
    s_rx_state = RX_IDLE;
    note_completed_rx_pdu(msg.bus, &msg.data[1], sf_len);
    if (s_sf_count < kSfQueueCap) {
      IsotpSfSlot &sl = s_sf_q[s_sf_tail];
      sl.bus    = msg.bus;
      sl.is_ext = msg.extd;
      sl.rx_id  = msg.id;
      sl.len    = sf_len;
      memcpy(sl.data, &msg.data[1], sf_len);
      s_sf_tail = (uint8_t)((s_sf_tail + 1U) % kSfQueueCap);
      s_sf_count++;
    } else {
      s_rx_pdu.bus    = msg.bus;
      s_rx_pdu.is_ext = msg.extd;
      s_rx_pdu.rx_id  = msg.id;
      s_rx_pdu.len    = sf_len;
      memcpy(s_rx_pdu.data, &msg.data[1], sf_len);
      s_rx_ready = true;
    }
    return true;
  }

  // 3. First Frame (0x1N LL)
  if (pci_type == 0x01U) {
    if (msg.dlc < 8U) {
      return false;
    }
    const uint16_t ff_len = (uint16_t)(((uint16_t)(msg.data[0] & 0x0FU) << 8) | msg.data[1]);
    if (ff_len < 8U || ff_len > ISOTP_CLASSIC_MAX_PDU_LEN) {
      send_flow_control(0x02U, compute_fc_tx_id(msg.id)); // Overflow
      s_rx_state = RX_IDLE;
      return true;
    }
    s_rx_ready = false;
    s_rx_pdu.bus = msg.bus;
    s_rx_pdu.is_ext = msg.extd;
    s_rx_pdu.rx_id = msg.id;
    s_rx_pdu.len = ff_len;
    memcpy(s_rx_pdu.data, &msg.data[2], 6U);
    s_rx_offset = 6U;
    s_rx_expect_seq = 1U;
    s_rx_bs_count = 0U;
    s_rx_last_cf_ms = millis();
    s_rx_state = RX_COLLECT_CF;

    send_flow_control(0x00U, compute_fc_tx_id(msg.id)); // CTS (0x30)
    return true;
  }

  // 4. Consecutive Frame (0x2N)
  if (pci_type == 0x02U) {
    if (s_rx_state != RX_COLLECT_CF) {
      return false;
    }
    const uint8_t seq = (uint8_t)(msg.data[0] & 0x0FU);
    if (seq != s_rx_expect_seq) {
      s_rx_state = RX_IDLE;
      return true;
    }
    s_rx_expect_seq = (uint8_t)((s_rx_expect_seq + 1U) & 0x0FU);
    s_rx_last_cf_ms = millis();

    const uint16_t rem = (uint16_t)(s_rx_pdu.len - s_rx_offset);
    const uint8_t avail = (uint8_t)(msg.dlc - 1U);
    const uint8_t copy_n = (rem < avail) ? (uint8_t)rem : avail;
    memcpy(&s_rx_pdu.data[s_rx_offset], &msg.data[1], copy_n);
    s_rx_offset = (uint16_t)(s_rx_offset + copy_n);

    if (s_rx_offset >= s_rx_pdu.len) {
      s_rx_state = RX_IDLE;
      note_completed_rx_pdu(s_rx_pdu.bus, s_rx_pdu.data, s_rx_pdu.len);
      s_rx_ready = true;
    } else if (s_cfg.fc_bs != 0) {
      if (++s_rx_bs_count >= s_cfg.fc_bs) {
        s_rx_bs_count = 0U;
        send_flow_control(0x00U, compute_fc_tx_id(msg.id));
      }
    }
    return true;
  }

  return false;
}

void gunkdong_isotp_service() {
  if (!s_cfg.enabled) {
    return;
  }

  const uint32_t now_ms = millis();

  // Check strict ISO 15765-2 N_Bs FlowControl wait timeout (1,000 ms)
  if (s_tx_state == TX_WAIT_FC) {
    if ((uint32_t)(now_ms - s_tx_fc_wait_ms) >= 1000UL) {
      s_tx_state = TX_IDLE;
      s_tx_done_latched = true;
      s_tx_last_ok = false;
      s_tx_last_err = ISOTP_TX_ERR_FC_TIMEOUT;
    }
  }

  // Microsecond-scheduled Consecutive Frame transmission
  if (s_tx_state == TX_SEND_CF) {
    const int64_t now_us = esp_timer_get_time();
    if (now_us >= s_tx_next_cf_us) {
      uint8_t cf[8];
      cf[0] = (uint8_t)(0x20U | (s_tx_seq & 0x0FU));
      const uint16_t rem = (uint16_t)(s_tx_total_len - s_tx_offset);
      const uint8_t chunk = (rem > 7U) ? 7U : (uint8_t)rem;
      memcpy(&cf[1], &s_tx_buf[s_tx_offset], chunk);

      const GdTwaiTxStatus cf_st = send_isotp_frame_ex(s_cfg.tx_id, cf, (uint8_t)(1U + chunk));
      if (cf_st != GD_TWAI_TX_OK) {
        // Any unacknowledged or failed Consecutive Frame immediately aborts the transfer!
        s_tx_state = TX_IDLE;
        s_tx_done_latched = true;
        s_tx_last_ok = false;
        s_tx_last_err = (cf_st == GD_TWAI_TX_BUS_OFF) ? ISOTP_TX_ERR_BUS_OFF : ISOTP_TX_ERR_CF_NO_ACK;
      } else {
        s_tx_offset = (uint16_t)(s_tx_offset + chunk);
        s_tx_seq = (uint8_t)((s_tx_seq + 1U) & 0x0FU);
        s_tx_bs_count++;

        if (s_tx_offset >= s_tx_total_len) {
          s_tx_state = TX_IDLE;
          s_tx_done_latched = true;
          s_tx_last_ok = true;
          s_tx_last_err = ISOTP_TX_ERR_NONE;
          s_awaiting_rsp_ms = now_ms;
        } else if (s_tx_bs_limit != 0 && s_tx_bs_count >= s_tx_bs_limit) {
          s_tx_state = TX_WAIT_FC;
          s_tx_fc_wait_ms = now_ms;
        } else {
          s_tx_next_cf_us = now_us + (int64_t)s_tx_stmin_us;
        }
      }
    }
  }

  // Check ISO 15765-2 N_Cr Consecutive Frame RX timeout (1,000 ms)
  if (s_rx_state == RX_COLLECT_CF) {
    if ((uint32_t)(now_ms - s_rx_last_cf_ms) >= 1000UL) {
      s_rx_state = RX_IDLE;
    }
  }

  if (s_awaiting_final_rsp && (uint32_t)(now_ms - s_awaiting_rsp_ms) >= 5500UL) {
    s_awaiting_final_rsp = false;
  }

  // Periodic $3E TesterPresent keepalive strictly when idle (suppressed during $34 erase / $36 transfer)
  if (s_cfg.tp_enable && s_cfg.tp_interval_ms >= 250U &&
      s_tx_state == TX_IDLE && s_rx_state == RX_IDLE && !s_awaiting_final_rsp) {
    if ((uint32_t)(now_ms - s_last_tp_ms) >= s_cfg.tp_interval_ms) {
      s_last_tp_ms = now_ms;
      const uint8_t dlc = (s_cfg.tp_len >= 1U && s_cfg.tp_len <= 8U) ? s_cfg.tp_len : 8U;
      gunkdong_twai_tx(s_cfg.bus, s_cfg.tx_id, s_cfg.is_ext, false, s_cfg.tp_data, dlc, 10);
    }
  }
}

bool gunkdong_isotp_pop_rx(IsotpRxPdu *&out_pdu_ptr) {
  if (s_sf_count > 0U) {
    const IsotpSfSlot &sl = s_sf_q[s_sf_head];
    s_pop_sf_pdu.bus    = sl.bus;
    s_pop_sf_pdu.is_ext = sl.is_ext;
    s_pop_sf_pdu.rx_id  = sl.rx_id;
    s_pop_sf_pdu.len    = sl.len;
    memcpy(s_pop_sf_pdu.data, sl.data, sl.len);
    s_pop_kind  = 1U;
    out_pdu_ptr = &s_pop_sf_pdu;
    return true;
  }
  if (!s_rx_ready) {
    s_pop_kind  = 0U;
    out_pdu_ptr = nullptr;
    return false;
  }
  s_pop_kind  = 2U;
  out_pdu_ptr = &s_rx_pdu;
  return true;
}

void gunkdong_isotp_release_rx() {
  if (s_pop_kind == 1U && s_sf_count > 0U) {
    s_sf_head = (uint8_t)((s_sf_head + 1U) % kSfQueueCap);
    s_sf_count--;
  } else if (s_pop_kind == 2U) {
    s_rx_ready = false;
  }
  s_pop_kind = 0U;
}
