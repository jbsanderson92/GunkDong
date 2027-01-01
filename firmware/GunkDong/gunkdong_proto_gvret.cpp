/*
 * GunkDong(TM) v1.0 - Clean-Room GVRET Binary Protocol Handler (SavvyCAN)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_proto_gvret.h"
#include "gd_blkx_c6.h"
#include "gunkdong_led.h"
#include "esp_timer.h"
#include <string.h>

namespace {

enum GvretCmd : uint8_t {
  GV_BUILD_CAN_FRAME   = 0,
  GV_TIME_SYNC         = 1,
  GV_DIG_INPUTS        = 2,
  GV_ANA_INPUTS        = 3,
  GV_SET_DIG_OUT       = 4,
  GV_SETUP_CANBUS      = 5,
  GV_GET_CANBUS_PARAMS = 6,
  GV_GET_DEV_INFO      = 7,
  GV_SET_SW_MODE       = 8,
  GV_KEEPALIVE         = 9,
  GV_SET_SYSTYPE       = 10,
  GV_ECHO_CAN_FRAME    = 11,
  GV_GET_NUMBUSES      = 12,
  GV_GET_EXT_BUSES     = 13,
  GV_SET_EXT_BUSES     = 14,
};

enum GvretState : uint8_t {
  ST_IDLE = 0,
  ST_GOT_F1,
  ST_TX_FRAME,
  ST_SETUP_BUSES,
  ST_ONE_ARG,
  ST_EXT_BUSES,
};

GvretState s_state   = ST_IDLE;
uint8_t    s_sub_cmd = 0;
uint8_t    s_buf[32];
uint8_t    s_pos     = 0;
uint8_t    s_tx_expected_dlc = 0;
uint8_t    s_atz_esc = 0;

void write_u32_le(uint8_t *dst, uint32_t v) {
  dst[0] = (uint8_t)(v & 0xFFU);
  dst[1] = (uint8_t)((v >> 8) & 0xFFU);
  dst[2] = (uint8_t)((v >> 16) & 0xFFU);
  dst[3] = (uint8_t)((v >> 24) & 0xFFU);
}

uint32_t read_u32_le(const uint8_t *src) {
  return (uint32_t)src[0] |
         ((uint32_t)src[1] << 8) |
         ((uint32_t)src[2] << 16) |
         ((uint32_t)src[3] << 24);
}

void apply_gvret_bus_word(uint8_t bus, uint32_t cfg_word) {
  if (gdBlkxC6OwnsBus(bus)) {
    return;
  }
  if ((cfg_word & 0x80000000UL) != 0) {
    const bool en     = (cfg_word & 0x40000000UL) != 0;
    const bool listen = (cfg_word & 0x20000000UL) != 0;
    const uint32_t br = (cfg_word & 0x1FFFFFFFUL);
    gunkdong_twai_reconfig(bus, (br > 0) ? br : gunkdong_twai_get_bitrate(bus), listen, en);
  } else if (cfg_word >= 5000UL && cfg_word <= 1000000UL) {
    gunkdong_twai_reconfig(bus, cfg_word, false, true);
  }
}

} // namespace

void gunkdong_gvret_init() {
  gunkdong_gvret_reset();
}

void gunkdong_gvret_reset() {
  s_state = ST_IDLE;
  s_pos = 0;
  s_atz_esc = 0;
}

bool gunkdong_gvret_feed_byte(uint8_t b) {
  // Only allow "\rATZ\r" escape when GVRET parser is between binary packets
  if (s_state == ST_IDLE) {
    static const char kAtz[5] = {'\r', 'A', 'T', 'Z', '\r'};
    const char up = (b >= 'a' && b <= 'z') ? (char)(b - 32) : (char)b;
    if (up == kAtz[s_atz_esc]) {
      if (++s_atz_esc == 5U) {
        s_atz_esc = 0;
        return true;
      }
    } else {
      s_atz_esc = (up == '\r') ? 1U : 0U;
    }
  } else {
    s_atz_esc = 0;
  }

  switch (s_state) {
    case ST_IDLE: {
      if (b == 0xF1U) {
        s_state = ST_GOT_F1;
      }
      // 0xE7 binary-enable bytes are silently accepted
      break;
    }

    case ST_GOT_F1: {
      s_sub_cmd = b;
      s_pos = 0;
      switch (b) {
        case GV_KEEPALIVE: {
          const uint8_t rsp[4] = {0xF1U, GV_KEEPALIVE, 0xDEU, 0xADU};
          Serial.write(rsp, sizeof(rsp));
          s_state = ST_IDLE;
          break;
        }

        case GV_TIME_SYNC: {
          uint8_t rsp[6] = {0xF1U, GV_TIME_SYNC, 0, 0, 0, 0};
          write_u32_le(&rsp[2], (uint32_t)esp_timer_get_time());
          Serial.write(rsp, sizeof(rsp));
          s_state = ST_IDLE;
          break;
        }

        case GV_GET_DEV_INFO: {
          const uint8_t sw_active = (gunkdong_swcan_get_mode() != SWCAN_MODE_SLEEP) ? 1U : 0U;
          const uint8_t rsp[8] = {
              0xF1U, GV_GET_DEV_INFO,
              100U, 0x00U, // Build number 100 (v1.0.0)
              0x20U,       // Config version
              0x00U,       // File output off
              0x00U,       // Auto-start logging off
              sw_active    // Single-wire CAN hardware present
          };
          Serial.write(rsp, sizeof(rsp));
          s_state = ST_IDLE;
          break;
        }

        case GV_GET_NUMBUSES: {
          const uint8_t rsp[3] = {0xF1U, GV_GET_NUMBUSES, 2U};
          Serial.write(rsp, sizeof(rsp));
          s_state = ST_IDLE;
          break;
        }

        case GV_GET_CANBUS_PARAMS: {
          uint8_t rsp[12];
          rsp[0] = 0xF1U;
          rsp[1] = GV_GET_CANBUS_PARAMS;
          rsp[2] = (uint8_t)((gunkdong_twai_is_enabled(CAN_BUS_PBUS) ? 0x01U : 0x00U) |
                             (gunkdong_twai_is_listen_only(CAN_BUS_PBUS) ? 0x10U : 0x00U));
          write_u32_le(&rsp[3], gunkdong_twai_get_bitrate(CAN_BUS_PBUS));
          rsp[7] = (uint8_t)((gunkdong_twai_is_enabled(CAN_BUS_IBUS) ? 0x01U : 0x00U) |
                             (gunkdong_twai_is_listen_only(CAN_BUS_IBUS) ? 0x10U : 0x00U));
          write_u32_le(&rsp[8], gunkdong_twai_get_bitrate(CAN_BUS_IBUS));
          Serial.write(rsp, sizeof(rsp));
          s_state = ST_IDLE;
          break;
        }

        case GV_GET_EXT_BUSES: {
          uint8_t rsp[17];
          memset(rsp, 0, sizeof(rsp));
          rsp[0] = 0xF1U;
          rsp[1] = GV_GET_EXT_BUSES;
          Serial.write(rsp, sizeof(rsp));
          s_state = ST_IDLE;
          break;
        }

        case GV_DIG_INPUTS: {
          const uint8_t rsp[4] = {0xF1U, GV_DIG_INPUTS, 0x00U, 0x00U};
          Serial.write(rsp, sizeof(rsp));
          s_state = ST_IDLE;
          break;
        }

        case GV_ANA_INPUTS: {
          uint8_t rsp[11];
          memset(rsp, 0, sizeof(rsp));
          rsp[0] = 0xF1U;
          rsp[1] = GV_ANA_INPUTS;
          const uint16_t vbat = gunkdong_read_vbat_mv(nullptr);
          rsp[2] = (uint8_t)(vbat & 0xFFU);
          rsp[3] = (uint8_t)((vbat >> 8) & 0xFFU);
          Serial.write(rsp, sizeof(rsp));
          s_state = ST_IDLE;
          break;
        }

        case GV_BUILD_CAN_FRAME:
        case GV_ECHO_CAN_FRAME:
          s_state = ST_TX_FRAME;
          break;

        case GV_SETUP_CANBUS:
          s_state = ST_SETUP_BUSES;
          break;

        case GV_SET_DIG_OUT:
        case GV_SET_SW_MODE:
        case GV_SET_SYSTYPE:
          s_state = ST_ONE_ARG;
          break;

        case GV_SET_EXT_BUSES:
          s_state = ST_EXT_BUSES;
          break;

        default:
          s_state = ST_IDLE;
          break;
      }
      break;
    }

    case ST_TX_FRAME: {
      // Layout: id_le[4], bus[1], dlc[1], data[dlc], term[1]
      s_buf[s_pos++] = b;
      if (s_pos == 6U) {
        s_tx_expected_dlc = (s_buf[5] <= 8U) ? s_buf[5] : 8U;
      }
      if (s_pos >= 6U && s_pos == (uint8_t)(6U + s_tx_expected_dlc + 1U)) {
        const uint32_t raw_id = read_u32_le(&s_buf[0]);
        const bool extd = (raw_id & 0x80000000UL) != 0;
        const uint32_t can_id = raw_id & (extd ? 0x1FFFFFFFUL : 0x7FFUL);
        const uint8_t bus = (s_buf[4] == 1U) ? CAN_BUS_IBUS : CAN_BUS_PBUS;
        if (s_sub_cmd == GV_BUILD_CAN_FRAME && !gdBlkxC6OwnsBus(bus)) {
          gunkdong_led_pulse_tx();
          gunkdong_twai_tx(bus, can_id, extd, false, &s_buf[6], s_tx_expected_dlc, 15);
        }
        s_state = ST_IDLE;
      }
      break;
    }

    case ST_SETUP_BUSES: {
      s_buf[s_pos++] = b;
      if (s_pos == 8U) {
        apply_gvret_bus_word(CAN_BUS_PBUS, read_u32_le(&s_buf[0]));
        apply_gvret_bus_word(CAN_BUS_IBUS, read_u32_le(&s_buf[4]));
        s_state = ST_IDLE;
      }
      break;
    }

    case ST_ONE_ARG: {
      if (s_sub_cmd == GV_SET_SW_MODE && !gdBlkxC6OwnsBus(CAN_BUS_IBUS)) {
        if (b == 0x10U || b == 0x02U) {
          gunkdong_swcan_hvwu_pulse(0x100U, 5U, 150U);
        } else if (b != 0U) {
          gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, true);
        }
      }
      s_state = ST_IDLE;
      break;
    }

    case ST_EXT_BUSES: {
      if (++s_pos >= 12U) {
        s_state = ST_IDLE;
      }
      break;
    }
  }

  return false;
}

void gunkdong_gvret_on_can_rx(const GunkCanMsg &msg) {
  if (msg.bus >= CAN_BUS_COUNT) {
    return;
  }
  const uint8_t dlc = (msg.dlc <= 8U) ? msg.dlc : 8U;
  uint8_t pkt[20];
  pkt[0] = 0xF1U;
  pkt[1] = GV_BUILD_CAN_FRAME;
  write_u32_le(&pkt[2], msg.timestamp_us);
  const uint32_t wire_id = msg.id | (msg.extd ? 0x80000000UL : 0UL);
  write_u32_le(&pkt[6], wire_id);
  pkt[10] = (uint8_t)(((msg.bus & 0x0FU) << 4) | (dlc & 0x0FU));
  if (dlc > 0U) {
    memcpy(&pkt[11], msg.data, dlc);
  }
  pkt[11U + dlc] = 0x00U; // Trailing terminator / zero checksum
  if ((size_t)Serial.availableForWrite() >= (size_t)(12U + dlc)) {
    Serial.write(pkt, (size_t)(12U + dlc));
  }
  gunkdong_led_pulse_rx();
}
