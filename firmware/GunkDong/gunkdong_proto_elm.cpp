/*
 * GunkDong(TM) v1.0 - Clean-Room ELM327 v1.4b + STN1170 ASCII Interpreter
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_proto_elm.h"
#include "gd_blkx_c6.h"
#include "gunkdong_pins.h"
#include "gunkdong_attest.h"
#include "gunkdong_isotp.h"
#include "gunkdong_kline.h"
#include "gunkdong_vehicle.h"
#include "gunkdong_led.h"
#include "gunkdong_cobs_proto.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

namespace {
void elm_usb_write_all(const uint8_t *p, size_t n) {
  size_t off = 0U;
  const uint32_t t0 = millis();
  while (off < n) {
    const int avail = Serial.availableForWrite();
    if (avail > 0) {
      const size_t chunk = ((n - off) < (size_t)avail) ? (n - off) : (size_t)avail;
      const size_t wr = Serial.write(p + off, chunk);
      off += wr;
      if (wr > 0U) continue;
    }
    if ((uint32_t)(millis() - t0) >= 45UL) break;
    delayMicroseconds(120);
  }
}


// Buffer sized for 4,095-byte STPX burst flash payloads (8,192+ ASCII hex chars)
static constexpr size_t   ELM_LINE_BUF_SIZE      = 8400U;
static constexpr size_t   ELM_TX_BATCH_SIZE      = 512U;
static constexpr uint32_t ELM_SEARCH_CAN_CAP_MS  = 265UL; // >= 250 ms TWAI self-recovery, <= 600 ms total

enum ElmProto : uint8_t {
  EP_AUTO         = 0,
  EP_ISO9141_5B   = 3,
  EP_KWP_5B       = 4,
  EP_KWP_FAST     = 5,
  EP_CAN11_500K   = 6,
  EP_CAN29_500K   = 7,
  EP_CAN11_250K   = 8,
  EP_CAN29_250K   = 9,
  EP_SWCAN11_33K  = 11, // ATSP B / STP 61 / STP 63
  EP_SWCAN29_33K  = 12, // STP 62 / STP 64
};

struct StpxPending {
  bool     awaiting_data;
  bool     has_hdr;
  uint32_t hdr_id;
  bool     hdr_ext;
  uint16_t expected_len;
  uint32_t timeout_ms;
  int      resp_limit; // -1 = default, 0 = no wait, >=1 = exact response count
};

char     s_line[ELM_LINE_BUF_SIZE];
size_t   s_line_len = 0;
char     s_last_cmd[128] = {0};
bool     s_prev_was_cr = false;

// Cross-protocol escape trackers
bool     s_prev_e7 = false;
uint8_t  s_cobs_probe[128];
size_t   s_cobs_probe_len = 0;
bool     s_in_cobs_probe  = false;

// ELM / STN formatting & bus state
bool     s_echo              = true;
bool     s_linefeed          = false;
bool     s_spaces            = true;
bool     s_headers           = false;
bool     s_caf               = true;
bool     s_cfc               = true;
bool     s_dlc_show          = false;
bool     s_wait_resp         = true;
bool     s_monitor_all       = false;
uint8_t  s_adaptive_tm       = 1;
uint32_t s_timeout_ms        = 200;

ElmProto s_proto             = EP_CAN11_500K;
bool     s_proto_auto        = false;
bool     s_auto_proto_locked = false;
uint8_t  s_can_bus           = CAN_BUS_PBUS;
bool     s_can_ext           = false;
bool     s_raw_can_stn       = false; // STP 31 / 32 / 61 / 62 ISO 11898 raw mode

uint32_t s_tx_id             = 0x7DFU;
bool     s_tx_id_custom      = false;
uint32_t s_rx_id             = 0x7E8U;
uint32_t s_rx_mask           = 0x7F8U;
bool     s_rx_custom         = false;

uint32_t s_fc_id             = 0;
uint8_t  s_fc_mode           = 0;
uint8_t  s_fc_data[8]        = {0x30, 0x00, 0x00, 0, 0, 0, 0, 0};
uint8_t  s_fc_data_len       = 0;

// K-Line ELM state
uint8_t  s_kline_pin         = 7U;      // Default OBD Pin 7; ATKL 8 selects Saab Pin 8; ATKL 0 disables
uint32_t s_kline_baud        = 10400UL;
uint8_t  s_kline_iia         = 0x33U;
uint8_t  s_kline_hdr[3]      = {0x68U, 0x6AU, 0xF1U};
bool     s_kline_hdr_custom  = false;
uint8_t  s_kline_wm[16]      = {0};
uint8_t  s_kline_wm_len      = 0;
bool     s_kline_inited      = false;

StpxPending s_stpx = {false, false, 0, false, 0, 0, -1};

// Pending STBR software baud handshake confirmation state
bool     s_stbr_wait_cr = false;

// Local RX queue for synchronous ELM queries & monitor mode
static constexpr uint8_t LOCAL_CAN_Q = 64;
GunkCanMsg s_can_q[LOCAL_CAN_Q];
uint8_t    s_can_q_head = 0;
uint8_t    s_can_q_tail = 0;

void push_local_can(const GunkCanMsg &m) {
  const uint8_t next = (uint8_t)((s_can_q_head + 1U) % LOCAL_CAN_Q);
  if (next == s_can_q_tail) {
    s_can_q_tail = (uint8_t)((s_can_q_tail + 1U) % LOCAL_CAN_Q);
  }
  s_can_q[s_can_q_head] = m;
  s_can_q_head = next;
}

bool pop_local_can(GunkCanMsg &out) {
  if (s_can_q_tail == s_can_q_head) {
    return false;
  }
  out = s_can_q[s_can_q_tail];
  s_can_q_tail = (uint8_t)((s_can_q_tail + 1U) % LOCAL_CAN_Q);
  return true;
}

void clear_local_can() {
  s_can_q_tail = s_can_q_head;
}

void (*s_tx_sink)(const uint8_t *data, size_t len) = nullptr;
uint8_t s_tx_batch[ELM_TX_BATCH_SIZE];
size_t  s_tx_batch_len = 0U;

void elm_flush_tx() {
  if (s_tx_batch_len == 0U) return;
  const size_t n = s_tx_batch_len;
  s_tx_batch_len = 0U;
  if (s_tx_sink != nullptr) {
    s_tx_sink(s_tx_batch, n);
  } else {
    elm_usb_write_all((const uint8_t *)(s_tx_batch), (size_t)(n));
  }
}

void elm_raw_write(const uint8_t *buf, size_t len) {
  if (buf == nullptr || len == 0U) return;
  if (s_tx_sink == nullptr) {
    Serial.write(buf, len);
    return;
  }
  // Batch BLE ELM327 characters into contiguous GATT notifications so responses
  // including the trailing "\r>" prompt are never dropped by rapid 1-byte notifies.
  size_t off = 0U;
  while (off < len) {
    const size_t space = ELM_TX_BATCH_SIZE - s_tx_batch_len;
    const size_t chunk = ((len - off) < space) ? (len - off) : space;
    memcpy(&s_tx_batch[s_tx_batch_len], &buf[off], chunk);
    s_tx_batch_len += chunk;
    off += chunk;
    if (s_tx_batch_len >= ELM_TX_BATCH_SIZE) {
      elm_flush_tx();
    }
  }
}

void elm_raw_putc(char c) {
  const uint8_t b = (uint8_t)c;
  elm_raw_write(&b, 1U);
}

void write_eol() {
  elm_raw_putc('\r');
  if (s_linefeed) {
    elm_raw_putc('\n');
  }
}

void write_str(const char *s) {
  elm_raw_write((const uint8_t *)s, strlen(s));
}

void write_line(const char *s) {
  write_str(s);
  write_eol();
}

void write_prompt() {
  write_eol();
  elm_raw_putc('>');
  elm_flush_tx();
}

int hex_nibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

bool is_all_hex_chars(const char *s, size_t expected_len) {
  if (s == nullptr || strlen(s) != expected_len) return false;
  for (size_t i = 0; i < expected_len; ++i) {
    if (hex_nibble(s[i]) < 0) return false;
  }
  return true;
}

size_t parse_hex_bytes(const char *src, uint8_t *dst, size_t max_bytes) {
  size_t count = 0;
  int hi = -1;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    const char c = src[i];
    if (c == ' ' || c == '\t') continue;
    const int nib = hex_nibble(c);
    if (nib < 0) return 0;
    if (hi < 0) {
      hi = nib;
    } else {
      if (count >= max_bytes) return 0;
      dst[count++] = (uint8_t)((hi << 4) | nib);
      hi = -1;
    }
  }
  if (hi >= 0) return 0; // Odd number of hex digits
  return count;
}

// Parses standard ELM327 hex requests AND ELM327 v1.3+ trailing single-digit response-count
// optimization used by Car Scanner (e.g. "01001", "01 0C 1", "2212341" -> resp_limit = 1).
size_t parse_obd_hex_with_resp_limit(const char *src, uint8_t *dst, size_t max_bytes,
                                     bool allow_odd_resp_digit, int &out_resp_limit) {
  out_resp_limit = -1;
  size_t nib_cnt = 0;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    const char c = src[i];
    if (c == ' ' || c == '\t') continue;
    if (hex_nibble(c) < 0) return 0;
    nib_cnt++;
  }
  if (nib_cnt < 2U) return 0;

  const bool has_resp_digit = ((nib_cnt & 1U) != 0U);
  if (has_resp_digit && (!allow_odd_resp_digit || nib_cnt > 17U)) {
    return 0;
  }
  const size_t data_nibs = has_resp_digit ? (nib_cnt - 1U) : nib_cnt;
  if ((data_nibs / 2U) > max_bytes) return 0;

  size_t seen_nibs = 0;
  size_t count     = 0;
  int hi           = -1;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    const char c = src[i];
    if (c == ' ' || c == '\t') continue;
    const int nib = hex_nibble(c);
    seen_nibs++;
    if (has_resp_digit && seen_nibs == nib_cnt) {
      out_resp_limit = nib;
      break;
    }
    if (hi < 0) {
      hi = nib;
    } else {
      dst[count++] = (uint8_t)((hi << 4) | nib);
      hi = -1;
    }
  }
  return count;
}

bool parse_cra_pattern(const char *s, bool &out_ext, uint32_t &out_id, uint32_t &out_mask) {
  char clean[16];
  size_t n = 0;
  for (size_t i = 0; s[i] != '\0' && n < 12U; ++i) {
    if (s[i] == ' ' || s[i] == '\t') continue;
    clean[n++] = s[i];
  }
  clean[n] = '\0';
  if (n != 3U && n != 8U) return false;

  uint32_t id = 0;
  uint32_t mask = 0;
  for (size_t i = 0; i < n; ++i) {
    id <<= 4;
    mask <<= 4;
    if (clean[i] == 'X' || clean[i] == 'x') {
      continue;
    }
    const int nib = hex_nibble(clean[i]);
    if (nib < 0) return false;
    id |= (uint32_t)nib;
    mask |= 0x0FU;
  }
  out_ext = (n == 8U);
  out_id = id;
  out_mask = mask;
  return true;
}

bool is_kline_protocol(ElmProto p) {
  return (p == EP_ISO9141_5B || p == EP_KWP_5B || p == EP_KWP_FAST);
}

bool is_ble_elm_session() {
  return s_tx_sink != nullptr;
}

bool is_ble_elm_allowed_can_id(uint32_t id, bool is_ext, bool is_fc_id = false) {
  if (!is_ext) {
    if (is_fc_id) {
      return (id >= 0x7E0U && id <= 0x7E7U);
    }
    return (id == 0x7DFU) || (id >= 0x7E0U && id <= 0x7E7U);
  }
  if (is_fc_id) {
    return ((id & 0xFFFF00FFUL) == 0x18DA00F1UL);
  }
  return (id == 0x18DB33F1UL) || ((id & 0xFFFF00FFUL) == 0x18DA00F1UL);
}

bool is_ble_elm_blocked_uds_sid(uint8_t sid, bool has_sub, uint8_t sub) {
  switch (sid) {
    case 0x27U: // SecurityAccess
    case 0x2EU: // WriteDataByIdentifier
    case 0x31U: // RoutineControl
    case 0x34U: // RequestDownload
    case 0x35U: // RequestUpload
    case 0x36U: // TransferData
    case 0x37U: // RequestTransferExit
    case 0x3DU: // WriteMemoryByAddress
      return true;
    case 0x3EU: // TesterPresent 0x3E 0x80 tester-lock
      return has_sub && (sub == 0x80U);
    default:
      return false;
  }
}

bool is_ble_elm_blocked_payload(const uint8_t *buf, size_t len, bool caf_enabled) {
  if (buf == nullptr || len == 0U) return true;
  if (caf_enabled) {
    const uint8_t sid = buf[0];
    const bool has_sub = (len >= 2U);
    const uint8_t sub = has_sub ? buf[1] : 0U;
    return is_ble_elm_blocked_uds_sid(sid, has_sub, sub);
  }
  // ATCAF0 raw CAN frame: only allow standard ISO-TP Single-Frame or First-Frame carrying allowed SIDs
  const uint8_t pci = (uint8_t)(buf[0] >> 4);
  if (pci == 0x00U) {
    const uint8_t sf_len = (uint8_t)(buf[0] & 0x0FU);
    if (sf_len == 0U || len < 2U) return true;
    const uint8_t sid = buf[1];
    const bool has_sub = (sf_len >= 2U && len >= 3U);
    const uint8_t sub = has_sub ? buf[2] : 0U;
    return is_ble_elm_blocked_uds_sid(sid, has_sub, sub);
  }
  if (pci == 0x01U) {
    if (len < 3U) return true;
    const uint8_t sid = buf[2];
    const bool has_sub = (len >= 4U);
    const uint8_t sub = has_sub ? buf[3] : 0U;
    return is_ble_elm_blocked_uds_sid(sid, has_sub, sub);
  }
  return true;
}

void sync_default_rx_for_tx() {
  if (s_rx_custom) return;
  if (s_can_ext) {
    s_rx_id = 0x18DAF100UL;
    s_rx_mask = 0x1FFFFF00UL;
  } else if (s_tx_id == 0x7DFU) {
    s_rx_id = 0x7E8U;
    s_rx_mask = 0x7F8U;
  } else if (s_tx_id >= 0x7E0U && s_tx_id <= 0x7E7U) {
    s_rx_id = s_tx_id + 8U;
    s_rx_mask = 0x7FFU;
  } else if (s_tx_id >= 0x240U && s_tx_id <= 0x25FU) {
    // Saab GMLAN / Trionic physical response pair (e.g. 0x240 -> 0x640, 0x241 -> 0x641)
    s_rx_id = s_tx_id + 0x400U;
    s_rx_mask = 0x7FFU;
  } else if (s_tx_id == 0x220U) {
    // Saab Trionic 7 bench/bus response ID
    s_rx_id = 0x238U;
    s_rx_mask = 0x7FFU;
  } else {
    s_rx_id = 0;
    s_rx_mask = 0;
  }
}

void apply_protocol_hardware(ElmProto p) {
  s_proto = p;
  if (p == EP_SWCAN11_33K || p == EP_SWCAN29_33K) {
    s_can_bus = CAN_BUS_IBUS;
    s_can_ext = (p == EP_SWCAN29_33K);
    if (!gdBlkxC6OwnsBus(CAN_BUS_IBUS)) {
      gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, true);
    }
  } else if (p == EP_CAN11_250K || p == EP_CAN29_250K) {
    s_can_bus = CAN_BUS_PBUS;
    s_can_ext = (p == EP_CAN29_250K);
    if (!gdBlkxC6OwnsBus(CAN_BUS_PBUS)) {
      gunkdong_twai_reconfig(CAN_BUS_PBUS, 250000UL, false, true);
    }
  } else if (p == EP_CAN11_500K || p == EP_CAN29_500K || p == EP_AUTO) {
    s_can_bus = CAN_BUS_PBUS;
    s_can_ext = (p == EP_CAN29_500K);
    if (!gdBlkxC6OwnsBus(CAN_BUS_PBUS)) {
      gunkdong_twai_reconfig(CAN_BUS_PBUS, 500000UL, false, true);
    }
  }

  if (!s_tx_id_custom) {
    s_tx_id = s_can_ext ? 0x18DB33F1UL : 0x7DFU;
    if (s_proto == EP_KWP_FAST && !s_kline_hdr_custom) {
      s_kline_hdr[0] = 0xC1U;
      s_kline_hdr[1] = 0x33U;
      s_kline_hdr[2] = 0xF1U;
    } else if ((s_proto == EP_ISO9141_5B || s_proto == EP_KWP_5B) && !s_kline_hdr_custom) {
      s_kline_hdr[0] = 0x68U;
      s_kline_hdr[1] = 0x6AU;
      s_kline_hdr[2] = 0xF1U;
    }
  }
  sync_default_rx_for_tx();
}

void format_and_print_pdu(uint32_t rx_id, bool is_ext, const uint8_t *data, uint16_t len,
                          int8_t raw_dlc = -1, bool show_can_hdr = true) {
  gunkdong_led_pulse_rx();
  char tmp[16];
  if (s_headers && show_can_hdr) {
    if (is_ext) {
      snprintf(tmp, sizeof(tmp), "%08lX", (unsigned long)rx_id);
    } else {
      snprintf(tmp, sizeof(tmp), "%03lX", (unsigned long)rx_id);
    }
    write_str(tmp);
    if (s_spaces) elm_raw_putc(' ');
    if (s_dlc_show && raw_dlc >= 0) {
      snprintf(tmp, sizeof(tmp), "%1X", (unsigned)raw_dlc);
      write_str(tmp);
      if (s_spaces) elm_raw_putc(' ');
    }
  }

  for (uint16_t i = 0; i < len; ++i) {
    snprintf(tmp, sizeof(tmp), "%02X", data[i]);
    write_str(tmp);
    if (s_spaces && (i + 1U < len)) {
      elm_raw_putc(' ');
    }
  }
  write_eol();
  if (s_monitor_all) {
    elm_flush_tx();
  }
}

bool matches_active_rx_filter(const GunkCanMsg &m) {
  if (m.bus != s_can_bus || m.rtr || m.extd != s_can_ext) {
    return false;
  }
  if (s_rx_mask != 0) {
    return ((m.id & s_rx_mask) == (s_rx_id & s_rx_mask));
  }
  return true;
}

void drain_twai_into_elm(bool feed_isotp) {
  GunkCanMsg m;
  while (gunkdong_twai_rx_pop(m)) {
    gunkdong_vehicle_on_can_rx(m);
    if (feed_isotp && gunkdong_isotp_on_can_rx(m)) {
      continue;
    }
    push_local_can(m);
  }
}

bool execute_can_exchange(uint32_t tx_id, bool is_ext, const uint8_t *payload,
                          uint16_t payload_len, uint32_t timeout_ms, int resp_limit,
                          bool suppress_err_output = false, bool *out_unacked_bus = nullptr) {
  if (out_unacked_bus != nullptr) {
    *out_unacked_bus = false;
  }
  if (gdBlkxC6OwnsBus(s_can_bus) || payload_len > ISOTP_CLASSIC_MAX_PDU_LEN) {
    if (!suppress_err_output) write_line("CAN ERROR");
    return false;
  }
  clear_local_can();
  gunkdong_twai_service();
  gunkdong_twai_rx_clear(s_can_bus);

  const uint32_t pre_err_cnt = gunkdong_twai_get_rx_missed(s_can_bus);
  const bool     was_awake   = gunkdong_vehicle_is_bus_awake();
  const bool     use_isotp   = (s_caf && !s_raw_can_stn) || (payload_len > 8U);

  auto check_and_heal_open_bus = [&](uint32_t tx_started_ms) -> bool {
    const bool had_err = !gunkdong_vehicle_is_bus_awake() && !was_awake &&
                         ((gunkdong_twai_get_rx_missed(s_can_bus) != pre_err_cnt) ||
                          (gunkdong_twai_get_error_flags(s_can_bus) != 0U));
    if (had_err) {
      // Pump gunkdong_twai_service() past its 250 ms tx_fail_recovery_pending window
      // so TWAI cleanly recreates the node and never wedges on open desk CAN pins.
      while ((uint32_t)(millis() - tx_started_ms) < 260UL) {
        gunkdong_twai_service();
        delay(1);
      }
      gunkdong_twai_service();
    }
    return had_err;
  };

  if (use_isotp) {
    IsotpConfig icfg;
    memset(&icfg, 0, sizeof(icfg));
    icfg.enabled = true;
    icfg.bus = s_can_bus;
    icfg.is_ext = is_ext;
    icfg.tx_id = tx_id;
    icfg.rx_id = s_rx_id;
    icfg.rx_mask = s_rx_mask;
    icfg.pad_enable = true;
    icfg.pad_byte = 0x00U;
    icfg.fc_bs = 0x00U;
    icfg.fc_stmin = 0x00U;
    icfg.fc_tx_id = (s_fc_id != 0) ? s_fc_id : ((tx_id == 0x7DFU) ? 0x7E0U : tx_id);
    if (s_fc_mode > 0 && s_fc_data_len > 0) {
      icfg.fc_custom_len = s_fc_data_len;
      memcpy(icfg.fc_custom, s_fc_data, s_fc_data_len);
    }
    icfg.stmin_floor_us = (s_can_bus == CAN_BUS_IBUS)
                              ? ISOTP_IBUS_DEFAULT_FLOOR_US
                              : ISOTP_PBUS_DEFAULT_FLOOR_US;
    gunkdong_isotp_reset();
    gunkdong_isotp_configure(icfg);

    const uint32_t tx_t0 = millis();
    if (!gunkdong_isotp_start_tx(payload, payload_len)) {
      (void)check_and_heal_open_bus(tx_t0);
      if (out_unacked_bus != nullptr) *out_unacked_bus = true;
      if (!suppress_err_output) write_line("CAN ERROR");
      return false;
    }

    // Wait for multi-frame TX completion first (capped during open-bus desk probes)
    const uint32_t tx_wait_budget = (!was_awake && payload_len <= 64U)
                                        ? 400UL
                                        : (2500UL + (uint32_t)payload_len * 3UL);
    while (gunkdong_isotp_tx_busy()) {
      gunkdong_twai_service();
      drain_twai_into_elm(true);
      gunkdong_isotp_service();
      if ((uint32_t)(millis() - tx_t0) > tx_wait_budget) {
        gunkdong_isotp_reset();
        const bool open_bus = check_and_heal_open_bus(tx_t0);
        if (out_unacked_bus != nullptr) *out_unacked_bus = open_bus;
        if (!suppress_err_output) write_line("CAN ERROR");
        return false;
      }
      delayMicroseconds(100);
    }

    bool done_evt = false;
    if (!gunkdong_isotp_tx_succeeded(&done_evt)) {
      const bool open_bus = check_and_heal_open_bus(tx_t0);
      if (out_unacked_bus != nullptr) *out_unacked_bus = open_bus;
      if (!suppress_err_output) write_line("CAN ERROR");
      return false;
    }

    if (!s_wait_resp || resp_limit == 0) {
      return true;
    }

    int got_count = 0;
    uint32_t wait_start = millis();
    uint32_t cur_budget = (timeout_ms > 0) ? timeout_ms : s_timeout_ms;

    while ((uint32_t)(millis() - wait_start) <= cur_budget) {
      gunkdong_twai_service();
      drain_twai_into_elm(true);
      gunkdong_isotp_service();

      IsotpRxPdu *rx = nullptr;
      if (gunkdong_isotp_pop_rx(rx) && rx != nullptr) {
        s_auto_proto_locked = true;
        // UDS/KWP 0x7F <sid> 0x78 responsePending extends timeout cleanly (up to 5 s)
        const bool is_rcr_rp = (rx->len >= 3U && rx->data[0] == 0x7FU && rx->data[2] == 0x78U);
        format_and_print_pdu(rx->rx_id, rx->is_ext, rx->data, rx->len);
        gunkdong_isotp_release_rx();

        if (is_rcr_rp) {
          wait_start = millis();
          cur_budget = 5000UL;
          continue;
        }

        got_count++;
        if (resp_limit > 0 && got_count >= resp_limit) {
          break;
        }
        if (resp_limit < 0 && s_tx_id != 0x7DFU) {
          break; // Physical request expects 1 ECU reply by default
        }
        wait_start = millis();
        cur_budget = 60UL; // Brief window for multi-ECU functional broadcast replies
      } else if (got_count == 0 && !was_awake &&
                 (uint32_t)(millis() - tx_t0) >= ELM_SEARCH_CAN_CAP_MS &&
                 !gunkdong_vehicle_is_bus_awake() &&
                 ((gunkdong_twai_get_rx_missed(s_can_bus) != pre_err_cnt) ||
                  (gunkdong_twai_get_error_flags(s_can_bus) != 0U))) {
        // Un-ACKed open/unpowered desk CAN bus: break at 265 ms even if ATSTFF (1020 ms) was set!
        break;
      }
      delayMicroseconds(100);
    }

    if (got_count == 0) {
      const bool open_bus = check_and_heal_open_bus(tx_t0);
      if (out_unacked_bus != nullptr) *out_unacked_bus = open_bus;
      if (!suppress_err_output) write_line("NO DATA");
      return false;
    }
    return true;
  }

  // Raw CAN Frame Mode (ATCAF0 or STP 31/61 with payload_len <= 8)
  const uint8_t dlc = (uint8_t)payload_len;
  const uint32_t tx_t0 = millis();
  if (!gunkdong_twai_tx(s_can_bus, tx_id, is_ext, false, payload, dlc, 30)) {
    (void)check_and_heal_open_bus(tx_t0);
    if (out_unacked_bus != nullptr) *out_unacked_bus = true;
    if (!suppress_err_output) write_line("CAN ERROR");
    return false;
  }

  if (!s_wait_resp || resp_limit == 0) {
    return true;
  }

  int got_raw = 0;
  uint32_t wait_start = millis();
  uint32_t cur_budget = (timeout_ms > 0) ? timeout_ms : s_timeout_ms;

  while ((uint32_t)(millis() - wait_start) <= cur_budget) {
    gunkdong_twai_service();
    drain_twai_into_elm(false);

    GunkCanMsg m;
    while (pop_local_can(m)) {
      if (!matches_active_rx_filter(m)) {
        continue;
      }
      s_auto_proto_locked = true;
      // Handle automatic FlowControl when ATCAF0 + ATCFC1 and a First Frame arrives
      if (s_cfc && m.dlc == 8U && (m.data[0] >> 4) == 0x01U) {
        uint8_t fc[8] = {0x30U, 0x00U, 0x00U, 0, 0, 0, 0, 0};
        if (s_fc_mode > 0 && s_fc_data_len > 0) {
          memcpy(fc, s_fc_data, s_fc_data_len);
        }
        const uint32_t fc_tx = (s_fc_id != 0) ? s_fc_id : tx_id;
        gunkdong_twai_tx(s_can_bus, fc_tx, is_ext, false, fc, 8U, 20);
        cur_budget = 500UL;
      }

      format_and_print_pdu(m.id, m.extd, m.data, m.dlc, (int8_t)m.dlc);
      got_raw++;
      wait_start = millis();
      if (resp_limit > 0 && got_raw >= resp_limit) {
        return true;
      }
      if (resp_limit < 0 && !(m.dlc >= 1U && (m.data[0] >> 4) == 0x01U)) {
        cur_budget = 35UL;
      }
    }
    if (got_raw == 0 && !was_awake &&
        (uint32_t)(millis() - tx_t0) >= ELM_SEARCH_CAN_CAP_MS &&
        !gunkdong_vehicle_is_bus_awake() &&
        ((gunkdong_twai_get_rx_missed(s_can_bus) != pre_err_cnt) ||
         (gunkdong_twai_get_error_flags(s_can_bus) != 0U))) {
      break;
    }
    delayMicroseconds(100);
  }

  if (got_raw == 0) {
    const bool open_bus = check_and_heal_open_bus(tx_t0);
    if (out_unacked_bus != nullptr) *out_unacked_bus = open_bus;
    if (!suppress_err_output) write_line("NO DATA");
    return false;
  }
  return true;
}

bool ensure_kline_initialized(ElmProto proto, bool print_bus_init) {
  if (s_kline_pin != 7U && s_kline_pin != 8U) {
    if (print_bus_init) write_line("KLINE_UNPOPULATED");
    return false;
  }
  if (s_kline_inited && gunkdong_kline_is_session_open() &&
      gunkdong_kline_get_active_pin() == s_kline_pin) {
    return true;
  }

  if (!gunkdong_kline_is_populated(s_kline_pin, true)) {
    s_kline_inited = false;
    if (print_bus_init) write_line("KLINE_UNPOPULATED");
    return false;
  }

  if (print_bus_init) {
    write_str("BUS INIT: ");
  }

  KlineInitResult kr;
  if (proto == EP_KWP_FAST) {
    uint8_t start_frame[16];
    uint8_t start_len = 0;
    if (s_kline_wm_len > 0) {
      memcpy(start_frame, s_kline_wm, s_kline_wm_len);
      start_len = s_kline_wm_len;
      uint8_t csum = 0;
      for (uint8_t i = 0; i < start_len; ++i) csum = (uint8_t)(csum + start_frame[i]);
      if (start_len < sizeof(start_frame)) start_frame[start_len++] = csum;
    } else {
      start_frame[0] = 0xC1U;
      start_frame[1] = s_kline_hdr[1];
      start_frame[2] = s_kline_hdr[2];
      start_frame[3] = 0x81U;
      start_frame[4] = (uint8_t)(start_frame[0] + start_frame[1] + start_frame[2] + start_frame[3]);
      start_len = 5U;
    }
    kr = gunkdong_kline_fast_init(s_kline_pin, s_kline_baud, start_frame, start_len);
  } else {
    kr = gunkdong_kline_slow_init_5baud(s_kline_pin, s_kline_iia, s_kline_baud, proto == EP_ISO9141_5B);
  }

  if (kr.status == KLINE_OK) {
    s_kline_inited = true;
    if (print_bus_init) write_line("OK");
    return true;
  }

  s_kline_inited = false;
  if (print_bus_init) {
    write_line((kr.status == KLINE_ERR_UNPOPULATED) ? "KLINE_UNPOPULATED" : "...ERROR");
  }
  return false;
}

bool execute_kline_exchange(ElmProto proto, const uint8_t *payload, uint16_t payload_len,
                            uint32_t timeout_ms, bool suppress_err_output = false) {
  if (s_kline_pin == 0U || !gunkdong_kline_is_populated(s_kline_pin, true)) {
    if (!suppress_err_output) write_line("UNABLE TO CONNECT");
    return false;
  }
  if (!ensure_kline_initialized(proto, false)) {
    if (!suppress_err_output) write_line("UNABLE TO CONNECT");
    return false;
  }

  // Frame ISO 9141-2 / ISO 14230-4 message: [Header(3 or 4 bytes) + Payload + Checksum]
  uint8_t tx_pkt[270];
  size_t pos = 0;
  if (proto == EP_KWP_FAST || proto == EP_KWP_5B) {
    const uint8_t fmt_base = (uint8_t)(s_kline_hdr[0] & 0xC0U);
    if (payload_len <= 63U && fmt_base != 0x80U) {
      tx_pkt[pos++] = (uint8_t)((fmt_base ? fmt_base : 0xC0U) | (payload_len & 0x3FU));
      tx_pkt[pos++] = s_kline_hdr[1];
      tx_pkt[pos++] = s_kline_hdr[2];
    } else {
      tx_pkt[pos++] = (uint8_t)(fmt_base ? (fmt_base & 0xC0U) : 0x80U);
      tx_pkt[pos++] = s_kline_hdr[1];
      tx_pkt[pos++] = s_kline_hdr[2];
      tx_pkt[pos++] = (uint8_t)(payload_len & 0xFFU);
    }
  } else {
    tx_pkt[pos++] = s_kline_hdr[0];
    tx_pkt[pos++] = s_kline_hdr[1];
    tx_pkt[pos++] = s_kline_hdr[2];
  }

  if ((pos + payload_len + 1U) > sizeof(tx_pkt)) {
    if (!suppress_err_output) write_line("DATA ERROR");
    return false;
  }
  memcpy(&tx_pkt[pos], payload, payload_len);
  pos += payload_len;

  uint8_t csum = 0;
  for (size_t i = 0; i < pos; ++i) {
    csum = (uint8_t)(csum + tx_pkt[i]);
  }
  tx_pkt[pos++] = csum;

  gunkdong_kline_tx_bytes(tx_pkt, pos);

  if (!s_wait_resp) {
    return true;
  }

  uint8_t rx_buf[270];
  const uint32_t wait_ms = (timeout_ms > 0) ? timeout_ms : ((s_timeout_ms < 120U) ? 120U : s_timeout_ms);
  const size_t rx_len = gunkdong_kline_rx_read(rx_buf, sizeof(rx_buf), wait_ms, 30U);
  if (rx_len == 0) {
    if (!suppress_err_output) write_line("NO DATA");
    return false;
  }

  s_auto_proto_locked = true;
  if (s_headers || rx_len <= 4U) {
    format_and_print_pdu(0, false, rx_buf, (uint16_t)rx_len, -1, false);
  } else {
    // Strip 3/4-byte K-Line header and 1-byte trailing checksum when ATH0
    size_t hdr_bytes = 3U;
    if ((proto == EP_KWP_FAST || proto == EP_KWP_5B) && ((rx_buf[0] & 0x3FU) == 0U)) {
      hdr_bytes = 4U;
    }
    if (rx_len > (hdr_bytes + 1U)) {
      format_and_print_pdu(0, false, &rx_buf[hdr_bytes], (uint16_t)(rx_len - hdr_bytes - 1U), -1, false);
    } else {
      format_and_print_pdu(0, false, rx_buf, (uint16_t)rx_len, -1, false);
    }
  }
  return true;
}

void handle_stpx_command(const char *args) {
  s_stpx.awaiting_data = false;
  s_stpx.has_hdr = false;
  s_stpx.hdr_id = s_tx_id;
  s_stpx.hdr_ext = s_can_ext;
  s_stpx.expected_len = 0;
  s_stpx.timeout_ms = s_timeout_ms;
  s_stpx.resp_limit = -1;

  const char *data_hex_start = nullptr;
  size_t data_hex_chars = 0;
  bool has_data = false;
  bool has_len  = false;

  const char *p = args;
  while (*p != '\0') {
    while (*p == ' ' || *p == ',' || *p == '\t') p++;
    if (*p == '\0') break;

    char key = *p++;
    if (key >= 'a' && key <= 'z') key = (char)(key - 32);
    while (*p == ' ') p++;
    if (*p != ':') {
      write_line("?");
      return;
    }
    p++;
    while (*p == ' ') p++;

    const char *val_start = p;
    while (*p != '\0' && *p != ',') p++;
    size_t val_len = (size_t)(p - val_start);
    while (val_len > 0 && (val_start[val_len - 1] == ' ' || val_start[val_len - 1] == '\t')) {
      val_len--;
    }

    char token[32];
    if (key != 'D') {
      if (val_len >= sizeof(token)) val_len = sizeof(token) - 1U;
      memcpy(token, val_start, val_len);
      token[val_len] = '\0';
    }

    if (key == 'H') {
      char *endp = nullptr;
      const unsigned long hid = strtoul(token, &endp, 16);
      s_stpx.has_hdr = true;
      s_stpx.hdr_id = (uint32_t)hid;
      s_stpx.hdr_ext = (val_len > 3U) || (hid > 0x7FFUL);
    } else if (key == 'D') {
      has_data = true;
      data_hex_start = val_start;
      data_hex_chars = val_len;
    } else if (key == 'L') {
      has_len = true;
      const unsigned long dl = strtoul(token, nullptr, 10);
      if (dl == 0 || dl > ISOTP_CLASSIC_MAX_PDU_LEN) {
        write_line("?");
        return;
      }
      s_stpx.expected_len = (uint16_t)dl;
    } else if (key == 'T') {
      s_stpx.timeout_ms = (uint32_t)strtoul(token, nullptr, 10);
    } else if (key == 'R') {
      s_stpx.resp_limit = (int)strtol(token, nullptr, 10);
    } else if (key == 'X') {
      s_stpx.hdr_ext = (atoi(token) != 0);
    }
  }

  if (has_data && has_len) {
    write_line("?");
    return;
  }

  if (has_len) {
    // Two-stage burst STPX (used by TrionicCANFlasher for $36 flash blocks!):
    // Prompt "DATA>" without normal '>' prompt and read hex payload on next line.
    s_stpx.awaiting_data = true;
    write_str("DATA>");
    elm_flush_tx();
    return;
  }

  if (!has_data || data_hex_chars == 0) {
    write_line("?");
    return;
  }

  static uint8_t s_stpx_payload[ISOTP_MAX_PDU_SIZE];
  size_t byte_cnt = 0;
  int hi = -1;
  for (size_t i = 0; i < data_hex_chars; ++i) {
    const char c = data_hex_start[i];
    if (c == ' ' || c == '\t') continue;
    const int nib = hex_nibble(c);
    if (nib < 0 || byte_cnt >= sizeof(s_stpx_payload)) {
      write_line("?");
      return;
    }
    if (hi < 0) hi = nib;
    else { s_stpx_payload[byte_cnt++] = (uint8_t)((hi << 4) | nib); hi = -1; }
  }
  if (hi >= 0 || byte_cnt == 0) {
    write_line("?");
    return;
  }

  const uint32_t prev_tx = s_tx_id;
  const bool prev_ext = s_can_ext;
  if (s_stpx.has_hdr) {
    s_tx_id = s_stpx.hdr_id;
    s_can_ext = s_stpx.hdr_ext;
    sync_default_rx_for_tx();
  }

  execute_can_exchange(s_tx_id, s_can_ext, s_stpx_payload, (uint16_t)byte_cnt,
                       s_stpx.timeout_ms, s_stpx.resp_limit);

  s_tx_id = prev_tx;
  s_can_ext = prev_ext;
}

} // namespace

void gunkdong_elm_init() {
  gunkdong_elm_reset(false);
}

void gunkdong_elm_reset(bool send_banner) {
  s_line_len = 0;
  s_prev_was_cr = false;
  s_prev_e7 = false;
  s_in_cobs_probe = false;
  s_cobs_probe_len = 0;
  s_stpx.awaiting_data = false;
  s_stbr_wait_cr = false;
  if (!send_banner) {
    s_tx_batch_len = 0U;
  }

  s_echo = true;
  s_linefeed = false;
  s_spaces = true;
  s_headers = false;
  s_caf = true;
  s_cfc = true;
  s_dlc_show = false;
  s_wait_resp = true;
  s_monitor_all = false;
  s_adaptive_tm = 1;
  s_timeout_ms = 200;

  s_proto_auto = true;
  s_auto_proto_locked = false;
  s_raw_can_stn = false;
  s_tx_id = 0x7DFU;
  s_tx_id_custom = false;
  s_rx_id = 0x7E8U;
  s_rx_mask = 0x7F8U;
  s_rx_custom = false;

  s_fc_id = 0;
  s_fc_mode = 0;
  s_fc_data_len = 0;

  s_kline_baud = 10400UL;
  s_kline_iia = 0x33U;
  s_kline_hdr[0] = 0x68U;
  s_kline_hdr[1] = 0x6AU;
  s_kline_hdr[2] = 0xF1U;
  s_kline_hdr_custom = false;
  s_kline_wm_len = 0;
  s_kline_inited = false;

  apply_protocol_hardware(EP_CAN11_500K);
  clear_local_can();

  if (send_banner) {
    write_eol();
    write_eol();
    write_line("ELM327 v1.5");
    write_prompt();
  }
}

void gunkdong_elm_execute_line(const char *raw_line) {
  if (raw_line == nullptr) return;
  gunkdong_led_pulse_tx();

  // Handle second stage of two-stage STPX burst payload ("DATA>" mode)
  if (s_stpx.awaiting_data) {
    s_stpx.awaiting_data = false;
    if (s_echo) {
      write_line(raw_line);
    }
    static uint8_t s_burst_buf[ISOTP_MAX_PDU_SIZE];
    const size_t n = parse_hex_bytes(raw_line, s_burst_buf, sizeof(s_burst_buf));
    if (n == 0 || (s_stpx.expected_len != 0 && n != s_stpx.expected_len)) {
      write_line("DATA ERROR");
      write_prompt();
      return;
    }
    const uint32_t prev_tx = s_tx_id;
    const bool prev_ext = s_can_ext;
    if (s_stpx.has_hdr) {
      s_tx_id = s_stpx.hdr_id;
      s_can_ext = s_stpx.hdr_ext;
      sync_default_rx_for_tx();
    }
    execute_can_exchange(s_tx_id, s_can_ext, s_burst_buf, (uint16_t)n,
                         s_stpx.timeout_ms, s_stpx.resp_limit);
    s_tx_id = prev_tx;
    s_can_ext = prev_ext;
    write_prompt();
    return;
  }

  // Handle STBR software handshake confirmation '\r'
  if (s_stbr_wait_cr && raw_line[0] == '\0') {
    s_stbr_wait_cr = false;
    write_line("OK");
    write_prompt();
    return;
  }
  s_stbr_wait_cr = false;

  if (s_echo) {
    write_line(raw_line);
  }

  // Trim leading spaces
  const char *src = raw_line;
  while (*src == ' ' || *src == '\t') src++;

  // Empty line repeats last command per ELM327 specification
  char working[256];
  if (*src == '\0') {
    if (s_last_cmd[0] == '\0') {
      write_prompt();
      return;
    }
    strncpy(working, s_last_cmd, sizeof(working) - 1U);
    working[sizeof(working) - 1U] = '\0';
    src = working;
  } else if (strlen(src) < sizeof(s_last_cmd)) {
    strncpy(s_last_cmd, src, sizeof(s_last_cmd) - 1U);
    s_last_cmd[sizeof(s_last_cmd) - 1U] = '\0';
  }

  // Build compact uppercase command string (without spaces) for easy prefix matching,
  // while keeping original `src` available for STPX key:val parsing.
  char up_nospace[128];
  size_t un = 0;
  for (size_t i = 0; src[i] != '\0' && un + 1U < sizeof(up_nospace); ++i) {
    const char c = src[i];
    if (c == ' ' || c == '\t') continue;
    up_nospace[un++] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
  }
  up_nospace[un] = '\0';

  // Accept bare "CFC0" / "CFC1" shorthand as well as "ATCFC0" / "ATCFC1"
  if (strcmp(up_nospace, "CFC0") == 0 || strcmp(up_nospace, "ATCFC0") == 0) {
    s_cfc = false;
    write_line("OK");
    write_prompt();
    return;
  }
  if (strcmp(up_nospace, "CFC1") == 0 || strcmp(up_nospace, "ATCFC1") == 0) {
    s_cfc = true;
    write_line("OK");
    write_prompt();
    return;
  }

  // ==========================================================================
  // 1. "AT..." COMMANDS
  // ==========================================================================
  if (strncmp(up_nospace, "AT", 2) == 0) {
    const char *cmd = &up_nospace[2];

    if (strcmp(cmd, "Z") == 0) {
      gunkdong_elm_reset(true);
      return;
    } else if (strcmp(cmd, "D") == 0) {
      gunkdong_elm_reset(false);
      write_line("OK");
    } else if (strcmp(cmd, "WS") == 0) {
      const bool keep_echo = s_echo;
      const bool keep_lf   = s_linefeed;
      gunkdong_elm_reset(false);
      s_echo     = keep_echo;
      s_linefeed = keep_lf;
      write_line("ELM327 v1.5");
    } else if (strcmp(cmd, "I") == 0) {
      write_line("ELM327 v1.5");
    } else if (strcmp(cmd, "@1") == 0) {
      write_line(gunkdong_device_id_str());
    } else if (strcmp(cmd, "@2") == 0) {
      uint8_t mac[6] = {0};
      gunkdong_get_mac(mac);
      char id2[16];
      snprintf(id2, sizeof(id2), "GD%02X%02X%02X%02X%02X",
               mac[1], mac[2], mac[3], mac[4], mac[5]);
      write_line(id2);
    } else if (strncmp(cmd, "@3", 2) == 0) {
      write_line("OK");
    } else if (strcmp(cmd, "IGN") == 0) {
      const bool ign_on = (gunkdong_read_vbat_mv(nullptr) >= 6000U) || gunkdong_vehicle_is_bus_awake();
      write_line(ign_on ? "ON" : "OFF");
    } else if (strcmp(cmd, "E0") == 0) {
      s_echo = false; write_line("OK");
    } else if (strcmp(cmd, "E1") == 0) {
      s_echo = true;  write_line("OK");
    } else if (strcmp(cmd, "L0") == 0) {
      s_linefeed = false; write_line("OK");
    } else if (strcmp(cmd, "L1") == 0) {
      s_linefeed = true;  write_line("OK");
    } else if (strcmp(cmd, "S0") == 0) {
      s_spaces = false; write_line("OK");
    } else if (strcmp(cmd, "S1") == 0) {
      s_spaces = true;  write_line("OK");
    } else if (strcmp(cmd, "H0") == 0) {
      s_headers = false; write_line("OK");
    } else if (strcmp(cmd, "H1") == 0) {
      s_headers = true;  write_line("OK");
    } else if (strcmp(cmd, "CAF0") == 0) {
      s_caf = false; write_line("OK");
    } else if (strcmp(cmd, "CAF1") == 0) {
      s_caf = true;  write_line("OK");
    } else if (strcmp(cmd, "D0") == 0 || strcmp(cmd, "DLC0") == 0) {
      s_dlc_show = false; write_line("OK");
    } else if (strcmp(cmd, "D1") == 0 || strcmp(cmd, "DLC1") == 0) {
      s_dlc_show = true;  write_line("OK");
    } else if (strcmp(cmd, "R0") == 0) {
      s_wait_resp = false; write_line("OK");
    } else if (strcmp(cmd, "R1") == 0) {
      s_wait_resp = true;  write_line("OK");
    } else if (strcmp(cmd, "AL") == 0 || strcmp(cmd, "NL") == 0 ||
               strcmp(cmd, "BI") == 0 || strcmp(cmd, "CEA") == 0 ||
               strcmp(cmd, "FE") == 0 || strcmp(cmd, "SS") == 0 ||
               strcmp(cmd, "CSM0") == 0 || strcmp(cmd, "CSM1") == 0 ||
               strcmp(cmd, "CTM1") == 0 || strcmp(cmd, "CTM5") == 0 ||
               strcmp(cmd, "KW0") == 0 || strcmp(cmd, "KW1") == 0 ||
               (cmd[0] == 'M' && (cmd[1] == '0' || cmd[1] == '1') && cmd[2] == '\0')) {
      write_line("OK");
    } else if (strcmp(cmd, "PC") == 0) {
      s_kline_inited      = false;
      s_auto_proto_locked = false;
      gunkdong_kline_close();
      gunkdong_isotp_reset();
      write_line("OK");
    } else if (strncmp(cmd, "AT", 2) == 0 && cmd[2] >= '0' && cmd[2] <= '2' && cmd[3] == '\0') {
      s_adaptive_tm = (uint8_t)(cmd[2] - '0');
      write_line("OK");
    } else if (strncmp(cmd, "ST", 2) == 0 && strlen(cmd) == 4U) {
      uint8_t tv = 0;
      if (parse_hex_bytes(&cmd[2], &tv, 1) == 1) {
        s_timeout_ms = (tv == 0) ? 1020UL : ((uint32_t)tv * 4UL);
        write_line("OK");
      } else {
        write_line("?");
      }
    } else if (strncmp(cmd, "SW", 2) == 0 && strlen(cmd) == 4U && is_all_hex_chars(&cmd[2], 2U)) {
      write_line("OK");
    } else if (strcmp(cmd, "PPS") == 0) {
      char ppline[64];
      for (uint8_t row = 0U; row < 12U; ++row) {
        const uint8_t base = (uint8_t)(row * 4U);
        snprintf(ppline, sizeof(ppline),
                 "%02X:FF F  %02X:FF F  %02X:FF F  %02X:FF F",
                 (unsigned)base, (unsigned)(base + 1U), (unsigned)(base + 2U), (unsigned)(base + 3U));
        write_line(ppline);
      }
    } else if (strncmp(cmd, "PP", 2) == 0) {
      write_line("OK");
    } else if (strcmp(cmd, "RV") == 0) {
      const uint16_t mv     = gunkdong_read_vbat_mv(nullptr);
      const uint32_t tenths = ((uint32_t)mv + 50UL) / 100UL;
      char vbuf[16];
      snprintf(vbuf, sizeof(vbuf), "%lu.%luV",
               (unsigned long)(tenths / 10UL),
               (unsigned long)(tenths % 10UL));
      write_line(vbuf);
    } else if (strncmp(cmd, "SP", 2) == 0 || strncmp(cmd, "TP", 2) == 0) {
      const char *parg = &cmd[2];
      bool auto_flag   = false;
      if (parg[0] == 'A' && parg[1] != '\0') {
        auto_flag = true;
        parg++;
      }
      if (parg[0] == '0' && parg[1] == '0' && parg[2] == '\0') {
        parg++; // "ATSP00" -> '0'
      }
      const char pchar = (parg[0] != '\0' && parg[1] == '\0') ? parg[0] : '\0';
      if (is_ble_elm_session() && pchar == 'B') {
        write_str("ACCESS DENIED (USB ONLY)");
        write_prompt();
        return;
      }
      s_raw_can_stn       = false;
      s_auto_proto_locked = false;
      bool ok = true;
      switch (pchar) {
        case '0': s_proto_auto = true;      apply_protocol_hardware(EP_AUTO);        break;
        case '3': s_proto_auto = auto_flag; apply_protocol_hardware(EP_ISO9141_5B);  break;
        case '4': s_proto_auto = auto_flag; apply_protocol_hardware(EP_KWP_5B);      break;
        case '5': s_proto_auto = auto_flag; apply_protocol_hardware(EP_KWP_FAST);    break;
        case '6': s_proto_auto = auto_flag; apply_protocol_hardware(EP_CAN11_500K);  break;
        case '7': s_proto_auto = auto_flag; apply_protocol_hardware(EP_CAN29_500K);  break;
        case '8': s_proto_auto = auto_flag; apply_protocol_hardware(EP_CAN11_250K);  break;
        case '9': s_proto_auto = auto_flag; apply_protocol_hardware(EP_CAN29_250K);  break;
        case 'B': s_proto_auto = auto_flag; apply_protocol_hardware(EP_SWCAN11_33K); break;
        default: ok = false; break;
      }
      write_line(ok ? "OK" : "?");
    } else if (strcmp(cmd, "DP") == 0) {
      const char *auto_pfx = (s_proto == EP_AUTO || s_proto_auto) ? "AUTO, " : "";
      char dpb[48];
      const char *pname = "ISO 15765-4 (CAN 11/500)";
      switch (s_proto) {
        case EP_AUTO:        pname = "ISO 15765-4 (CAN 11/500)"; break;
        case EP_ISO9141_5B:  pname = "ISO 9141-2";               break;
        case EP_KWP_5B:      pname = "ISO 14230-4 (KWP 5BAUD)";  break;
        case EP_KWP_FAST:    pname = "ISO 14230-4 (KWP FAST)";   break;
        case EP_CAN11_500K:  pname = "ISO 15765-4 (CAN 11/500)"; break;
        case EP_CAN29_500K:  pname = "ISO 15765-4 (CAN 29/500)"; break;
        case EP_CAN11_250K:  pname = "ISO 15765-4 (CAN 11/250)"; break;
        case EP_CAN29_250K:  pname = "ISO 15765-4 (CAN 29/250)"; break;
        case EP_SWCAN11_33K: pname = "GMW3089 (SW-CAN 11/33.3)"; break;
        case EP_SWCAN29_33K: pname = "GMW3089 (SW-CAN 29/33.3)"; break;
      }
      snprintf(dpb, sizeof(dpb), "%s%s", auto_pfx, pname);
      write_line(dpb);
    } else if (strcmp(cmd, "DPN") == 0) {
      char pnb[8];
      snprintf(pnb, sizeof(pnb), "%s%X",
               (s_proto == EP_AUTO || s_proto_auto) ? "A" : "",
               (unsigned)((s_proto == EP_AUTO) ? 6U : (uint8_t)s_proto));
      write_line(pnb);
    } else if (strncmp(cmd, "IB", 2) == 0) {
      if (strcmp(&cmd[2], "10") == 0)      { s_kline_baud = 10400UL; write_line("OK"); }
      else if (strcmp(&cmd[2], "96") == 0) { s_kline_baud = 9600UL;  write_line("OK"); }
      else if (strcmp(&cmd[2], "48") == 0) { s_kline_baud = 4800UL;  write_line("OK"); }
      else write_line("?");
    } else if (strncmp(cmd, "IIA", 3) == 0 && strlen(cmd) == 5U) {
      uint8_t iia = 0;
      if (parse_hex_bytes(&cmd[3], &iia, 1) == 1) {
        s_kline_iia = iia;
        write_line("OK");
      } else {
        write_line("?");
      }
    } else if (strncmp(cmd, "WM", 2) == 0) {
      const size_t n = parse_hex_bytes(&cmd[2], s_kline_wm, sizeof(s_kline_wm));
      if (n > 0) {
        s_kline_wm_len = (uint8_t)n;
        write_line("OK");
      } else {
        write_line("?");
      }
    } else if (strcmp(cmd, "FI") == 0) {
      ensure_kline_initialized(EP_KWP_FAST, true);
    } else if (strcmp(cmd, "SI") == 0) {
      const ElmProto p = (s_proto == EP_KWP_5B) ? EP_KWP_5B : EP_ISO9141_5B;
      ensure_kline_initialized(p, true);
    } else if (strncmp(cmd, "KL", 2) == 0) {
      // Electronic Dual TLIN1027DRQ1 K-Line Selector: ATKL 7, ATKL 8, ATKL 0, ATKL?
      if (strcmp(&cmd[2], "?") == 0) {
        char kinfo[48];
        snprintf(kinfo, sizeof(kinfo), "PIN=%u K7=%u K8=%u",
                 (unsigned)s_kline_pin,
                 gunkdong_kline_is_populated(7U, true) ? 1U : 0U,
                 gunkdong_kline_is_populated(8U, true) ? 1U : 0U);
        write_line(kinfo);
      } else if (strcmp(&cmd[2], "0") == 0) {
        s_kline_pin = 0U;
        s_kline_inited = false;
        gunkdong_kline_close();
        write_line("OK");
      } else if (strcmp(&cmd[2], "7") == 0 || strcmp(&cmd[2], "8") == 0) {
        const uint8_t req_pin = (uint8_t)(cmd[2] - '0');
        s_kline_inited = false;
        s_kline_pin = req_pin;
        const KlineStatus ks = gunkdong_kline_select_pin(req_pin, s_kline_baud, 5000U, true, false);
        if (ks == KLINE_OK) {
          write_line("OK");
        } else {
          write_line("KLINE_UNPOPULATED");
        }
      } else {
        write_line("?");
      }
    } else if (strncmp(cmd, "SH", 2) == 0) {
      const char *arg = &cmd[2];
      const size_t alen = strlen(arg);
      if (alen == 3U && is_all_hex_chars(arg, 3U)) {
        const uint32_t req_id = (uint32_t)strtoul(arg, nullptr, 16) & 0x7FFUL;
        if (is_ble_elm_session() && !is_ble_elm_allowed_can_id(req_id, false, false)) {
          write_str("ACCESS DENIED (USB ONLY)");
          write_prompt();
          return;
        }
        s_tx_id = req_id;
        if (!is_kline_protocol(s_proto)) {
          s_can_ext = false;
        }
        s_tx_id_custom = true;
        sync_default_rx_for_tx();
        write_line("OK");
      } else if (alen == 6U && is_all_hex_chars(arg, 6U)) {
        if (is_kline_protocol(s_proto)) {
          if (is_ble_elm_session()) {
            write_str("ACCESS DENIED (USB ONLY)");
            write_prompt();
            return;
          }
          if (parse_hex_bytes(arg, s_kline_hdr, 3) == 3U) {
            s_kline_hdr_custom = true;
            write_line("OK");
          } else {
            write_line("?");
          }
        } else {
          // 24-bit ELM shorthand for 29-bit CAN header (prefixes priority 0x18 / raw)
          const uint32_t req_id = (uint32_t)strtoul(arg, nullptr, 16) & 0x1FFFFFFFUL;
          if (is_ble_elm_session() && !is_ble_elm_allowed_can_id(req_id, s_can_ext, false)) {
            write_str("ACCESS DENIED (USB ONLY)");
            write_prompt();
            return;
          }
          s_tx_id = req_id;
          s_tx_id_custom = true;
          sync_default_rx_for_tx();
          write_line("OK");
        }
      } else if (alen == 8U && is_all_hex_chars(arg, 8U)) {
        const uint32_t req_id = (uint32_t)strtoul(arg, nullptr, 16) & 0x1FFFFFFFUL;
        if (is_ble_elm_session() && !is_ble_elm_allowed_can_id(req_id, true, false)) {
          write_str("ACCESS DENIED (USB ONLY)");
          write_prompt();
          return;
        }
        s_tx_id = req_id;
        s_can_ext = true;
        s_tx_id_custom = true;
        sync_default_rx_for_tx();
        write_line("OK");
      } else {
        write_line("?");
      }
    } else if (strcmp(cmd, "CRA") == 0 || strcmp(cmd, "AR") == 0) {
      s_rx_custom = false;
      sync_default_rx_for_tx();
      if (!gdBlkxC6OwnsBus(s_can_bus)) {
        gunkdong_twai_set_filter(s_can_bus, 0, 0, false);
      }
      write_line("OK");
    } else if (strncmp(cmd, "CRA", 3) == 0) {
      bool ext = false;
      uint32_t id = 0, mask = 0;
      if (parse_cra_pattern(&cmd[3], ext, id, mask)) {
        s_rx_id = id;
        s_rx_mask = mask;
        s_rx_custom = true;
        write_line("OK");
      } else {
        write_line("?");
      }
    } else if (strncmp(cmd, "CF", 2) == 0 && (strlen(cmd) == 5U || strlen(cmd) == 10U) &&
               is_all_hex_chars(&cmd[2], strlen(cmd) - 2U)) {
      s_rx_id = (uint32_t)strtoul(&cmd[2], nullptr, 16);
      s_rx_custom = true;
      write_line("OK");
    } else if (strncmp(cmd, "CM", 2) == 0 && (strlen(cmd) == 5U || strlen(cmd) == 10U) &&
               is_all_hex_chars(&cmd[2], strlen(cmd) - 2U)) {
      s_rx_mask = (uint32_t)strtoul(&cmd[2], nullptr, 16);
      s_rx_custom = true;
      write_line("OK");
    } else if (strncmp(cmd, "FCSH", 4) == 0) {
      const size_t alen = strlen(&cmd[4]);
      if ((alen == 3U || alen == 6U || alen == 8U) && is_all_hex_chars(&cmd[4], alen)) {
        const uint32_t req_fc = (uint32_t)strtoul(&cmd[4], nullptr, 16);
        if (is_ble_elm_session() && !is_ble_elm_allowed_can_id(req_fc, alen > 3U, true)) {
          write_str("ACCESS DENIED (USB ONLY)");
          write_prompt();
          return;
        }
        s_fc_id = req_fc;
        write_line("OK");
      } else {
        write_line("?");
      }
    } else if (strncmp(cmd, "FCSD", 4) == 0) {
      const size_t n = parse_hex_bytes(&cmd[4], s_fc_data, sizeof(s_fc_data));
      if (n >= 1U && n <= 8U) {
        s_fc_data_len = (uint8_t)n;
        write_line("OK");
      } else {
        write_line("?");
      }
    } else if (strncmp(cmd, "FCSM", 4) == 0 && cmd[4] >= '0' && cmd[4] <= '2' && cmd[5] == '\0') {
      s_fc_mode = (uint8_t)(cmd[4] - '0');
      write_line("OK");
    } else if (strcmp(cmd, "MA") == 0) {
      clear_local_can();
      s_monitor_all = true;
      elm_flush_tx();
      return; // Suppress '>' prompt until monitor mode stops
    } else if (strncmp(cmd, "BRD", 3) == 0) {
      write_line("OK");
    } else {
      write_line("?");
    }

    write_prompt();
    return;
  }

  // ==========================================================================
  // 2. "ST..." EXTENDED STN1170 / OBDLINK COMMANDS (Wired USB-C Only)
  // ==========================================================================
  if (strncmp(up_nospace, "ST", 2) == 0) {
    // Over BLE 4.0+ ELM327 (0xFFF0 / 0xFFE0), explicitly deny STN SW-CAN / HVWU / STPX writes,
    // while answering "STI" and passive STN probes with "?" for Car Scanner ELM327 v1.4b compatibility.
    if (is_ble_elm_session()) {
      if (strncmp(up_nospace, "STCSWM", 6) == 0 ||
          strncmp(up_nospace, "STPX", 4) == 0 ||
          strncmp(up_nospace, "STP6", 4) == 0) {
        write_str("ACCESS DENIED (USB ONLY)");
      } else {
        write_line("?");
      }
      write_prompt();
      return;
    }

    const char *st = &up_nospace[2];

    if (strcmp(st, "I") == 0) {
      write_line("STN1170 v5.6.5");
    } else if (strcmp(st, "DI") == 0) {
      write_line(gunkdong_device_id_str());
    } else if (strcmp(st, "MFR") == 0) {
      write_line("Sanderson Tech LLC");
    } else if (strcmp(st, "SN") == 0) {
      uint8_t mac[6];
      gunkdong_get_mac(mac);
      char sn[16];
      snprintf(sn, sizeof(sn), "%02X%02X%02X%02X%02X%02X",
               mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
      write_line(sn);
    } else if (strcmp(st, "VR") == 0) {
      const uint16_t mv = gunkdong_read_vbat_mv(nullptr);
      char vbuf[16];
      snprintf(vbuf, sizeof(vbuf), "%u.%02u", (unsigned)(mv / 1000U), (unsigned)((mv % 1000U + 5U) / 10U));
      write_line(vbuf);
    } else if (strncmp(st, "SBR", 3) == 0 || strcmp(st, "WBR") == 0) {
      // Terminal-friendly baud rate switch (USB-CDC runs at full 12 Mbps bulk speed)
      write_line("OK");
    } else if (strncmp(st, "BR", 2) == 0 && st[2] >= '0' && st[2] <= '9') {
      // Software-friendly STN baud rate switch (TrionicCANFlasher / FORScan STBR 2000000)
      write_line("OK");
      delay(35);
      write_line("STN1170 v5.6.5");
      // Wait briefly for optional host '\r' confirmation; proceed cleanly either way
      const uint32_t t0 = millis();
      bool got_cr = false;
      while ((uint32_t)(millis() - t0) < 120U) {
        if (Serial.available() > 0) {
          const int c = Serial.peek();
          if (c == '\r' || c == '\n') {
            Serial.read();
            got_cr = true;
            break;
          } else {
            break;
          }
        }
        delay(1);
      }
      if (got_cr) {
        write_line("OK");
      }
    } else if (strncmp(st, "PX", 2) == 0) {
      // Pass original line after "STPX" to preserve key:value commas
      const char *px_args = src + 4;
      handle_stpx_command(px_args);
      if (!s_stpx.awaiting_data) {
        write_prompt();
      }
      return;
    } else if (strncmp(st, "CSWM", 4) == 0 && st[4] >= '0' && st[4] <= '3') {
      if (gdBlkxC6OwnsBus(CAN_BUS_IBUS)) {
        write_line("CAN ERROR");
        write_prompt();
        return;
      }
      // STN1170 Single-Wire CAN Transceiver Mode (TH8056KDC):
      //   0 = Sleep (0,0), 1 = 83.333k High-Speed (1,0),
      //   2 = 12V HVWU wake pulse (0,1 -> 150ms settle), 3 = 33.333k Normal (1,1)
      const uint8_t m = (uint8_t)(st[4] - '0');
      if (m == 2U) {
        gunkdong_swcan_hvwu_pulse(0x100U, 5U, 150U);
      } else {
        gunkdong_swcan_set_mode((SwcanMode)m, true);
      }
      write_line("OK");
    } else if (strncmp(st, "PTO", 3) == 0 && st[3] >= '0' && st[3] <= '9') {
      const uint32_t ms = (uint32_t)strtoul(&st[3], nullptr, 10);
      if (ms > 0) s_timeout_ms = ms;
      write_line("OK");
    } else if (strncmp(st, "PTOT", 4) == 0) {
      write_line("OK");
    } else if (strncmp(st, "PBRR", 4) == 0) {
      char brs[16];
      snprintf(brs, sizeof(brs), "%lu", (unsigned long)gunkdong_twai_get_bitrate(s_can_bus));
      write_line(brs);
    } else if (strncmp(st, "PBR", 3) == 0 && st[3] >= '0' && st[3] <= '9') {
      if (gdBlkxC6OwnsBus(s_can_bus)) {
        write_line("CAN ERROR");
        write_prompt();
        return;
      }
      const uint32_t br = (uint32_t)strtoul(&st[3], nullptr, 10);
      const bool ok = gunkdong_twai_reconfig(s_can_bus, br, false, true);
      write_line(ok ? "OK" : "?");
    } else if (strcmp(st, "PR") == 0) {
      write_line((s_can_bus == CAN_BUS_IBUS) ? "61" : "33");
    } else if (strncmp(st, "P", 1) == 0 && st[1] >= '1' && st[1] <= '9') {
      const int pnum = atoi(&st[1]);
      bool ok = true;
      s_proto_auto = false;
      switch (pnum) {
        case 31: s_raw_can_stn = true;  s_caf = false; apply_protocol_hardware(EP_CAN11_500K);  break;
        case 32: s_raw_can_stn = true;  s_caf = false; apply_protocol_hardware(EP_CAN29_500K);  break;
        case 33: s_raw_can_stn = false; s_caf = true;  apply_protocol_hardware(EP_CAN11_500K);  break;
        case 34: s_raw_can_stn = false; s_caf = true;  apply_protocol_hardware(EP_CAN29_500K);  break;
        case 35: s_raw_can_stn = false; s_caf = true;  apply_protocol_hardware(EP_CAN11_250K);  break;
        case 36: s_raw_can_stn = false; s_caf = true;  apply_protocol_hardware(EP_CAN29_250K);  break;
        case 61: s_raw_can_stn = true;  s_caf = false; apply_protocol_hardware(EP_SWCAN11_33K); break;
        case 62: s_raw_can_stn = true;  s_caf = false; apply_protocol_hardware(EP_SWCAN29_33K); break;
        case 63: s_raw_can_stn = false; s_caf = true;  apply_protocol_hardware(EP_SWCAN11_33K); break;
        case 64: s_raw_can_stn = false; s_caf = true;  apply_protocol_hardware(EP_SWCAN29_33K); break;
        default: ok = false; break;
      }
      write_line(ok ? "OK" : "?");
    } else if (strcmp(st, "FCP") == 0 || strcmp(st, "FAC") == 0 || strcmp(st, "FCB") == 0) {
      s_rx_custom = false;
      sync_default_rx_for_tx();
      write_line("OK");
    } else if (strncmp(st, "FAP", 3) == 0 || strncmp(st, "FPGA", 4) == 0 || strncmp(st, "FFCA", 4) == 0) {
      const char *farg = strchr(st, 'A');
      if (farg != nullptr) {
        while (*farg >= 'A' && *farg <= 'Z') farg++;
        const char *comma = strchr(farg, ',');
        if (comma != nullptr) {
          char id_s[12] = {0};
          const size_t il = (size_t)(comma - farg);
          if (il > 0 && il < sizeof(id_s)) {
            memcpy(id_s, farg, il);
            s_rx_id = (uint32_t)strtoul(id_s, nullptr, 16);
            s_rx_mask = (uint32_t)strtoul(comma + 1, nullptr, 16);
            s_rx_custom = true;
          }
        }
      }
      write_line("OK");
    } else if (strcmp(st, "M") == 0 || strcmp(st, "MA") == 0) {
      clear_local_can();
      s_monitor_all = true;
      elm_flush_tx();
      return;
    } else {
      write_line("?");
    }

    write_prompt();
    return;
  }

  // ==========================================================================
  // 3. HEX OBD / UDS / KWP2000 / TRIONIC PAYLOAD TRANSMISSION
  // ==========================================================================
  static uint8_t s_hex_req[ISOTP_MAX_PDU_SIZE];
  int resp_limit = -1;
  const size_t n_bytes = parse_obd_hex_with_resp_limit(
      src, s_hex_req, sizeof(s_hex_req), !s_raw_can_stn, resp_limit);
  if (n_bytes == 0) {
    write_line("?");
    write_prompt();
    return;
  }

  // Sandbox wireless BLE ELM327 (ROLE_ELM): block SW-CAN / I-Bus TX, non-OBD CAN IDs, and UDS write/security SIDs
  if (is_ble_elm_session()) {
    const bool bad_bus = (s_can_bus != CAN_BUS_PBUS) ||
                         (s_proto == EP_SWCAN11_33K) ||
                         (s_proto == EP_SWCAN29_33K) ||
                         is_kline_protocol(s_proto);
    const bool bad_id  = !is_ble_elm_allowed_can_id(s_tx_id, s_can_ext, false) ||
                         (s_fc_id != 0U && !is_ble_elm_allowed_can_id(s_fc_id, s_can_ext, true));
    const bool bad_sid = is_ble_elm_blocked_payload(s_hex_req, n_bytes, s_caf && !s_raw_can_stn);
    if (bad_bus || bad_id || bad_sid) {
      write_str("ACCESS DENIED (USB ONLY)");
      write_prompt();
      return;
    }
  }

  const bool is_obd_0100 = (n_bytes == 2U && s_hex_req[0] == 0x01U && s_hex_req[1] == 0x00U);
  const bool in_auto_search = (s_proto == EP_AUTO) || (s_proto_auto && !s_auto_proto_locked);

  if (is_kline_protocol(s_proto)) {
    execute_kline_exchange(s_proto, s_hex_req, (uint16_t)n_bytes, s_timeout_ms);
  } else if (in_auto_search) {
    const uint32_t can_budget = (s_timeout_ms > ELM_SEARCH_CAN_CAP_MS)
                                    ? ELM_SEARCH_CAN_CAP_MS
                                    : ((s_timeout_ms < 120UL) ? 120UL : s_timeout_ms);
    bool unacked_bus = false;
    bool ok = execute_can_exchange(s_tx_id, s_can_ext, s_hex_req, (uint16_t)n_bytes,
                                   can_budget, resp_limit, true, &unacked_bus);
    if (!ok && !is_ble_elm_session() && s_proto == EP_AUTO && s_kline_pin != 0U &&
        gunkdong_kline_is_populated(s_kline_pin, false) &&
        gunkdong_read_vbat_mv(nullptr) >= 7000U) {
      // Only probe K-Line on real >= 7.0 V OBD Pin 16 battery power (never on 5V USB desk power)
      if (execute_kline_exchange(EP_KWP_FAST, s_hex_req, (uint16_t)n_bytes, 180UL, true)) {
        s_proto = EP_KWP_FAST;
        ok      = true;
      }
    }
    if (!ok) {
      write_line("UNABLE TO CONNECT");
    }
  } else {
    const uint32_t can_budget = (is_obd_0100 && !s_auto_proto_locked && s_timeout_ms > 350UL)
                                    ? 350UL
                                    : s_timeout_ms;
    bool unacked_bus = false;
    const bool ok = execute_can_exchange(s_tx_id, s_can_ext, s_hex_req, (uint16_t)n_bytes,
                                         can_budget, resp_limit, true, &unacked_bus);
    if (!ok) {
      if ((is_obd_0100 || !s_auto_proto_locked) && unacked_bus) {
        write_line("UNABLE TO CONNECT");
      } else {
        write_line("NO DATA");
      }
    }
  }

  write_prompt();
}

ElmEscape gunkdong_elm_feed_byte(uint8_t b,
                                 uint8_t *out_cobs_frame,
                                 size_t *out_cobs_len,
                                 size_t max_cobs) {
  // Any incoming character stops ATMA / STM bus monitor mode
  if (s_monitor_all) {
    s_monitor_all = false;
    s_prev_was_cr = false;
    write_line("STOPPED");
    write_prompt();
    return ELM_ESC_NONE;
  }

  // 1. Detect SavvyCAN 0xE7 0xE7 binary escape
  if (b == 0xE7U && !s_in_cobs_probe) {
    s_prev_was_cr = false;
    if (s_prev_e7) {
      s_prev_e7 = false;
      s_line_len = 0;
      return ELM_ESC_GVRET;
    }
    s_prev_e7 = true;
    return ELM_ESC_NONE;
  }
  s_prev_e7 = false;

  // 2. Detect COBS_NATIVE binary packet ([0x00,] code_byte, 0xA5, 'G', 'D', ..., 0x00)
  if (!s_stpx.awaiting_data && s_line_len == 0) {
    if (b == 0x00U && !s_in_cobs_probe) {
      s_prev_was_cr = false;
      return ELM_ESC_NONE;
    }
    if (!s_in_cobs_probe && b >= 0x05U && (b < 0x20U || b > 0x7EU)) {
      s_prev_was_cr = false;
      s_in_cobs_probe = true;
      s_cobs_probe_len = 0;
      s_cobs_probe[s_cobs_probe_len++] = b;
      return ELM_ESC_NONE;
    }
  }

  if (s_in_cobs_probe) {
    if (b == 0x00U) {
      s_in_cobs_probe = false;
      if (s_cobs_probe_len >= 10U &&
          s_cobs_probe[1] == GD_COBS_MAGIC0 &&
          s_cobs_probe[2] == GD_COBS_MAGIC1 &&
          s_cobs_probe[3] == GD_COBS_MAGIC2) {
        if (out_cobs_frame != nullptr && out_cobs_len != nullptr && s_cobs_probe_len <= max_cobs) {
          memcpy(out_cobs_frame, s_cobs_probe, s_cobs_probe_len);
          *out_cobs_len = s_cobs_probe_len;
        }
        s_cobs_probe_len = 0;
        return ELM_ESC_COBS;
      }
      s_cobs_probe_len = 0;
      return ELM_ESC_NONE;
    }
    if (s_cobs_probe_len < sizeof(s_cobs_probe)) {
      s_cobs_probe[s_cobs_probe_len++] = b;
      if (s_cobs_probe_len == 4U &&
          !(s_cobs_probe[1] == GD_COBS_MAGIC0 &&
            s_cobs_probe[2] == GD_COBS_MAGIC1 &&
            s_cobs_probe[3] == GD_COBS_MAGIC2)) {
        s_in_cobs_probe = false;
        s_cobs_probe_len = 0;
      }
    } else {
      s_in_cobs_probe = false;
      s_cobs_probe_len = 0;
    }
    return ELM_ESC_NONE;
  }

  // 3. Normal ASCII command line assembly ('\r', '\r\n', or standalone '\n')
  if (b == '\n') {
    if (s_prev_was_cr) {
      s_prev_was_cr = false;
      return ELM_ESC_NONE;
    }
    if (s_line_len > 0U) {
      s_line[s_line_len] = '\0';
      s_line_len = 0;
      gunkdong_elm_execute_line(s_line);
    }
    return ELM_ESC_NONE;
  }
  s_prev_was_cr = false;

  if (b == '\b' || b == 0x7FU) {
    if (s_line_len > 0) s_line_len--;
    return ELM_ESC_NONE;
  }
  if (b == '\r') {
    s_prev_was_cr = true;
    s_line[s_line_len] = '\0';
    s_line_len = 0;
    gunkdong_elm_execute_line(s_line);
    return ELM_ESC_NONE;
  }
  if (b >= 0x20U && b <= 0x7EU && (s_line_len + 1U) < sizeof(s_line)) {
    s_line[s_line_len++] = (char)b;
  }
  return ELM_ESC_NONE;
}

void gunkdong_elm_on_can_rx(const GunkCanMsg &msg) {
  if (s_monitor_all && msg.bus == s_can_bus && !msg.rtr) {
    if (s_rx_mask == 0 || !s_rx_custom || ((msg.id & s_rx_mask) == (s_rx_id & s_rx_mask))) {
      format_and_print_pdu(msg.id, msg.extd, msg.data, msg.dlc, (int8_t)msg.dlc);
    }
  }
}

void gunkdong_elm_service() {
  if (s_monitor_all && is_kline_protocol(s_proto) && gunkdong_kline_available() > 0) {
    uint8_t kbuf[128];
    const size_t n = gunkdong_kline_rx_read(kbuf, sizeof(kbuf), 0U, 15U);
    if (n > 0) {
      format_and_print_pdu(0, false, kbuf, (uint16_t)n);
    }
  }
}

void gunkdong_elm_set_tx_sink(void (*sink_fn)(const uint8_t *data, size_t len)) {
  if (s_tx_sink != sink_fn) {
    s_tx_batch_len = 0U;
    s_tx_sink = sink_fn;
  }
}

bool gunkdong_elm_is_monitoring() {
  return s_monitor_all;
}
