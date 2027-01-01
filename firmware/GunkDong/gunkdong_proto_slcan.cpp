/*
 * GunkDong(TM) v1.0 - Clean-Room SLCAN (Lawicel ASCII) + Just4Trionic Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_proto_slcan.h"
#include "gd_blkx_c6.h"
#include "gunkdong_attest.h"
#include "gunkdong_led.h"
#include "gunkdong_pins.h"
#include <string.h>
#include <stdio.h>

namespace {

char     s_line[64];
size_t   s_line_len    = 0;
uint8_t  s_active_bus  = CAN_BUS_PBUS;
uint32_t s_pending_br  = PBUS_DEFAULT_BITRATE;
bool     s_channel_open = false;
bool     s_timestamps  = false;
bool     s_prev_e7     = false;

int hex_val(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

bool parse_hex_u32(const char *s, size_t digits, uint32_t &out_v) {
  uint32_t v = 0;
  for (size_t i = 0; i < digits; ++i) {
    const int h = hex_val(s[i]);
    if (h < 0) return false;
    v = (v << 4) | (uint32_t)h;
  }
  out_v = v;
  return true;
}

void reply_ok()   { Serial.write('\r'); }
void reply_bell() { Serial.write('\a'); }

} // namespace

void gunkdong_slcan_init() {
  gunkdong_slcan_reset();
}

void gunkdong_slcan_reset() {
  s_line_len = 0;
  s_active_bus = CAN_BUS_PBUS;
  s_pending_br = PBUS_DEFAULT_BITRATE;
  s_channel_open = false;
  s_timestamps = false;
  s_prev_e7 = false;
}

void gunkdong_slcan_process_line(const char *line) {
  if (line == nullptr || line[0] == '\0') {
    reply_ok();
    return;
  }

  const char cmd = line[0];
  const size_t len = strlen(line);

  switch (cmd) {
    case 'S': {
      if (len < 2U) {
        reply_bell();
        return;
      }
      switch (line[1]) {
        case '0': s_active_bus = CAN_BUS_PBUS; s_pending_br = 10000UL;   break;
        case '1': s_active_bus = CAN_BUS_PBUS; s_pending_br = 20000UL;   break;
        case '2': s_active_bus = CAN_BUS_PBUS; s_pending_br = 50000UL;   break;
        case '3': // Mapped to TWAI1 83.333 kbps High-Speed SW-CAN I-Bus
          if (gdBlkxC6OwnsBus(CAN_BUS_IBUS)) { reply_bell(); return; }
          s_active_bus = CAN_BUS_IBUS;
          s_pending_br = IBUS_HISPEED_BITRATE;
          gunkdong_swcan_set_mode(SWCAN_MODE_HS_83K, true);
          break;
        case '4': s_active_bus = CAN_BUS_PBUS; s_pending_br = 125000UL;  break;
        case '5': s_active_bus = CAN_BUS_PBUS; s_pending_br = 250000UL;  break;
        case '6': // Mapped to TWAI0 500 kbps HS-CAN P-Bus
          s_active_bus = CAN_BUS_PBUS;
          s_pending_br = PBUS_DEFAULT_BITRATE;
          break;
        case '7': s_active_bus = CAN_BUS_PBUS; s_pending_br = 800000UL;  break;
        case '8': s_active_bus = CAN_BUS_PBUS; s_pending_br = 1000000UL; break;
        case '9': // Mapped to TWAI1 33.333 kbps Normal SW-CAN I-Bus
          if (gdBlkxC6OwnsBus(CAN_BUS_IBUS)) { reply_bell(); return; }
          s_active_bus = CAN_BUS_IBUS;
          s_pending_br = IBUS_NORMAL_BITRATE;
          gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, true);
          break;
        default:
          reply_bell();
          return;
      }
      if (s_channel_open) {
        if (gdBlkxC6OwnsBus(s_active_bus)) { reply_bell(); return; }
        gunkdong_twai_reconfig(s_active_bus, s_pending_br,
                               gunkdong_twai_is_listen_only(s_active_bus), true);
      }
      reply_ok();
      break;
    }

    case 'O': { // Open CAN channel (normal TX/RX)
      if (gdBlkxC6OwnsBus(s_active_bus)) { reply_bell(); return; }
      const bool ok = gunkdong_twai_reconfig(s_active_bus, s_pending_br, false, true);
      s_channel_open = ok;
      ok ? reply_ok() : reply_bell();
      break;
    }

    case 'L': { // Open CAN channel (listen-only)
      if (gdBlkxC6OwnsBus(s_active_bus)) { reply_bell(); return; }
      const bool ok = gunkdong_twai_reconfig(s_active_bus, s_pending_br, true, true);
      s_channel_open = ok;
      ok ? reply_ok() : reply_bell();
      break;
    }

    case 'C': { // Close CAN channel stream
      s_channel_open = false;
      reply_ok();
      break;
    }

    case 'w': { // Just4Trionic / GMLAN 12V HVWU SW-CAN wake-up pulse
      if (gdBlkxC6OwnsBus(CAN_BUS_IBUS)) { reply_bell(); return; }
      gunkdong_swcan_hvwu_pulse(0x100U, 5U, 150U);
      reply_ok();
      break;
    }

    case 'V': { // Lawicel version string
      Serial.write("V1010\r", 6);
      break;
    }

    case 'v': { // Detailed firmware string
      Serial.write("vGunkDong-1.0\r", 14);
      break;
    }

    case 'N': { // 4-hex-digit serial number
      char nbuf[8];
      snprintf(nbuf, sizeof(nbuf), "N%04X\r", (unsigned)gunkdong_get_serial());
      Serial.write(nbuf, strlen(nbuf));
      break;
    }

    case 'F': { // Status / error flags
      char fbuf[8];
      snprintf(fbuf, sizeof(fbuf), "F%02X\r", (unsigned)gunkdong_twai_get_error_flags(s_active_bus));
      Serial.write(fbuf, strlen(fbuf));
      break;
    }

    case 'Z': { // Timestamps off/on (Z0 / Z1)
      if (len >= 2U && (line[1] == '0' || line[1] == '1')) {
        s_timestamps = (line[1] == '1');
        reply_ok();
      } else {
        reply_bell();
      }
      break;
    }

    case 'M':
    case 'm': { // Acceptance code / mask stub (accept OK)
      reply_ok();
      break;
    }

    case 't':
    case 'T':
    case 'r':
    case 'R': {
      const bool extd = (cmd == 'T' || cmd == 'R');
      const bool rtr  = (cmd == 'r' || cmd == 'R');
      const size_t id_chars = extd ? 8U : 3U;
      if (len < (1U + id_chars + 1U)) {
        reply_bell();
        return;
      }
      uint32_t can_id = 0;
      if (!parse_hex_u32(&line[1], id_chars, can_id)) {
        reply_bell();
        return;
      }
      const int dlc_val = hex_val(line[1U + id_chars]);
      if (dlc_val < 0 || dlc_val > 8) {
        reply_bell();
        return;
      }
      const uint8_t dlc = (uint8_t)dlc_val;
      uint8_t data[8] = {0};
      if (!rtr) {
        if (len < (2U + id_chars + (size_t)dlc * 2U)) {
          reply_bell();
          return;
        }
        for (uint8_t i = 0; i < dlc; ++i) {
          uint32_t byte_v = 0;
          if (!parse_hex_u32(&line[2U + id_chars + (size_t)i * 2U], 2U, byte_v)) {
            reply_bell();
            return;
          }
          data[i] = (uint8_t)byte_v;
        }
      }
      if (gdBlkxC6OwnsBus(s_active_bus)) {
        reply_bell();
        return;
      }
      if (!s_channel_open) {
        gunkdong_twai_reconfig(s_active_bus, s_pending_br, false, true);
        s_channel_open = true;
      }
      gunkdong_led_pulse_tx();
      if (gunkdong_twai_tx(s_active_bus, can_id, extd, rtr, data, dlc, 25)) {
        Serial.write(extd ? "Z\r" : "z\r", 2);
      } else {
        reply_bell();
      }
      break;
    }

    default:
      reply_bell();
      break;
  }
}

SlcanEscape gunkdong_slcan_feed_byte(uint8_t b, char *out_elm_line, size_t max_elm_len) {
  if (b == 0xE7U) {
    if (s_prev_e7) {
      s_prev_e7 = false;
      s_line_len = 0;
      return SLCAN_ESC_GVRET;
    }
    s_prev_e7 = true;
    return SLCAN_ESC_NONE;
  }
  s_prev_e7 = false;

  if (b == '\n') {
    return SLCAN_ESC_NONE;
  }

  if (b == '\r') {
    s_line[s_line_len] = '\0';
    // Hot-switch to ELM327/STN if user/app sends AT... or ST...
    if (s_line_len >= 2U) {
      const char c0 = (s_line[0] >= 'a' && s_line[0] <= 'z') ? (char)(s_line[0] - 32) : s_line[0];
      const char c1 = (s_line[1] >= 'a' && s_line[1] <= 'z') ? (char)(s_line[1] - 32) : s_line[1];
      if ((c0 == 'A' && c1 == 'T') || (c0 == 'S' && c1 == 'T')) {
        if (out_elm_line != nullptr && max_elm_len > 0) {
          strncpy(out_elm_line, s_line, max_elm_len - 1U);
          out_elm_line[max_elm_len - 1U] = '\0';
        }
        s_line_len = 0;
        return SLCAN_ESC_ELM327;
      }
    }
    gunkdong_slcan_process_line(s_line);
    s_line_len = 0;
    return SLCAN_ESC_NONE;
  }

  if (b >= 0x20U && b <= 0x7EU && s_line_len + 1U < sizeof(s_line)) {
    s_line[s_line_len++] = (char)b;
  }
  return SLCAN_ESC_NONE;
}

void gunkdong_slcan_on_can_rx(const GunkCanMsg &msg) {
  if (!s_channel_open || msg.bus != s_active_bus) {
    return;
  }
  char out[40];
  int pos = 0;
  if (msg.extd) {
    pos = snprintf(out, sizeof(out), "%c%08lX%1X",
                   msg.rtr ? 'R' : 'T', (unsigned long)msg.id, (unsigned)msg.dlc);
  } else {
    pos = snprintf(out, sizeof(out), "%c%03lX%1X",
                   msg.rtr ? 'r' : 't', (unsigned long)msg.id, (unsigned)msg.dlc);
  }
  if (!msg.rtr) {
    for (uint8_t i = 0; i < msg.dlc && (pos + 2) < (int)sizeof(out); ++i) {
      pos += snprintf(&out[pos], sizeof(out) - (size_t)pos, "%02X", msg.data[i]);
    }
  }
  if (s_timestamps && (pos + 5) < (int)sizeof(out)) {
    const uint16_t ts_ms = (uint16_t)((msg.timestamp_us / 1000UL) % 60000UL);
    pos += snprintf(&out[pos], sizeof(out) - (size_t)pos, "%04X", (unsigned)ts_ms);
  }
  out[pos++] = '\r';
  Serial.write((const uint8_t *)out, (size_t)pos);
  gunkdong_led_pulse_rx();
}

bool gunkdong_slcan_is_open() {
  return s_channel_open;
}
