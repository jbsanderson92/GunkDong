/*
 * GunkDong(TM) v2.0 - Clean-Room Native COBS Protocol Engine (USB + BLE 5.0)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_proto_cobs.h"
#include "gd_blkx_c6.h"
#include "gunkdong_blkx_proto.h"
#include "gunkdong_fw_ota.h"
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "gunkdong_pins.h"
#include "gunkdong_attest.h"
#include "gunkdong_isotp.h"
#include "gunkdong_kline.h"
#include "gunkdong_led.h"
#include "gunkdong_vehicle.h"
#include "gunkdong_powerloss.h"
#include "gunkdong_autonomous.h"
#include "gunkdong_ble.h"
#include "esp_timer.h"
#include <esp_system.h>
#include <stddef.h>
#include <string.h>

extern GdActiveMode gunkdong_get_effective_mode();
extern bool gunkdong_is_usb_host_attached();

namespace {

static constexpr size_t MAX_DECODED_FRAME = sizeof(GunkCobsHdr) + sizeof(GunkIsotpPduHdr) + GD_ISOTP_MAX_LEN + 16U;
static constexpr size_t MAX_ENCODED_FRAME = MAX_DECODED_FRAME + (MAX_DECODED_FRAME / 254U) + 8U;

uint8_t    s_rx_enc_usb[MAX_ENCODED_FRAME];
size_t     s_rx_enc_usb_len = 0;
uint8_t    s_rx_enc_ble[MAX_ENCODED_FRAME];
size_t     s_rx_enc_ble_len = 0;

uint8_t    s_dec_buf[MAX_DECODED_FRAME];
uint8_t    s_tx_raw[MAX_DECODED_FRAME];
uint8_t    s_tx_enc[MAX_ENCODED_FRAME + 2U];

GdCobsSink s_active_sink = GD_COBS_SINK_USB;
SemaphoreHandle_t s_cobs_tx_mtx = nullptr;
static constexpr size_t USB_TX_Q_CAP = 24576U;
uint8_t         s_usb_tx_q[USB_TX_Q_CAP];
size_t          s_usb_tx_head = 0U;
size_t          s_usb_tx_tail = 0U;
volatile size_t s_usb_tx_used = 0U;

void pump_usb_tx_q_locked() {
  while (s_usb_tx_used > 0U) {
    const int avail = Serial.availableForWrite();
    if (avail <= 0) { break; }
    size_t contig = USB_TX_Q_CAP - s_usb_tx_tail;
    if (contig > s_usb_tx_used) { contig = s_usb_tx_used; }
    if (contig > (size_t)avail) { contig = (size_t)avail; }
    const size_t written = Serial.write(&s_usb_tx_q[s_usb_tx_tail], contig);
    if (written == 0U) { break; }
    s_usb_tx_tail = (s_usb_tx_tail + written) % USB_TX_Q_CAP;
    s_usb_tx_used -= written;
  }
}
bool       s_stream_raw[CAN_BUS_COUNT] = {false, false};
bool       s_bench_override = false;

// BLE Raw CAN Whitelist, Coalescing Staging Table & Hard <= 20 notif/s Token Bucket
uint8_t          s_raw_filter_flags         = 0U;
uint8_t          s_raw_filter_count         = 0U;
uint16_t         s_raw_filter_ids[GD_RAW_FILTER_MAX_IDS] = {};
uint32_t         s_ble_raw_min_interval_us  = 62500UL; // 16.0 Hz default (+ 4 Hz PIK = <= 20 BLE notif/s)
uint32_t         s_last_ble_raw_flush_us    = 0UL;
GunkRawCanFrame  s_ble_raw_batch[GD_RAW_BATCH_MAX_FRAMES];
uint8_t          s_ble_raw_batch_len        = 0U;
bool             s_ble_raw_has_diag         = false;
volatile uint32_t s_raw_drops_total         = 0UL;
uint32_t         s_raw_drops_since_flush    = 0UL;
uint8_t          s_ble_batch_tx_buf[sizeof(GunkRawCanBatchHdr) + sizeof(GunkRawCanFrame) * GD_RAW_BATCH_MAX_FRAMES];

// 4 Hz (250 ms) Compact P/I/K + VBAT Heartbeat Tracker (24 B wire frame = < 100 B/s)
uint32_t         s_last_pik_hb_ms           = 0UL;
uint32_t         s_last_pik_prx             = 0UL;
uint32_t         s_last_pik_irx             = 0UL;
uint32_t         s_last_pik_ptx             = 0UL;
uint32_t         s_last_pik_itx             = 0UL;
uint32_t         s_last_pik_krx             = 0UL;
uint32_t         s_last_pik_ktx             = 0UL;
uint32_t         s_pbus_alive_ms            = 0UL;
uint32_t         s_ibus_alive_ms            = 0UL;

bool is_diag_reply_can_id(uint32_t id, bool extd) {
  if (extd) return false;
  return (id >= 0x540U && id <= 0x5FFU) ||
         (id >= 0x640U && id <= 0x65FU) ||
         (id >= 0x7E0U && id <= 0x7EFU);
}

bool ble_raw_whitelist_admits(const GunkCanMsg &msg) {
  if (msg.extd) {
    return false;
  }
  const uint16_t id11 = (uint16_t)(msg.id & 0x7FFU);
  if ((s_raw_filter_flags & GD_RAW_FLT_USE_EXPLICIT) != 0U) {
    for (uint8_t i = 0U; i < s_raw_filter_count; ++i) {
      if (s_raw_filter_ids[i] == id11) {
        return true;
      }
    }
    return false;
  }
  if (is_diag_reply_can_id(msg.id, false) &&
      (s_raw_filter_flags == 0U || (s_raw_filter_flags & GD_RAW_FLT_ALLOW_DIAG) != 0U)) {
    return true;
  }
  // Default 12-ID Saab 9-3 / 9440 core live-diag gauge whitelist over BLE
  switch (id11) {
    case 0x060U: case 0x110U: case 0x120U: case 0x170U:
    case 0x1A0U: case 0x280U: case 0x290U: case 0x300U:
    case 0x320U: case 0x370U: case 0x380U: case 0x460U:
      return true;
    default:
      return false;
  }
}

uint8_t ble_raw_max_batch_frames() {
  const uint16_t mtu = gunkdong_ble_get_peer_mtu();
  uint16_t att = (mtu > 23U) ? (uint16_t)(mtu - 3U) : 20U;
  if (att > 508U) att = 508U;
  // Wire size: 8 (GunkCobsHdr) + 2 (GunkRawCanBatchHdr) + 20*N + 2 (CRC16) + 3 (max COBS) + 1 (0x00) = 16 + 20*N
  uint8_t cap = (att > 36U) ? (uint8_t)((att - 16U) / sizeof(GunkRawCanFrame)) : 1U;
  if (cap == 0U) cap = 1U;
  if (cap > GD_RAW_BATCH_MAX_FRAMES) cap = GD_RAW_BATCH_MAX_FRAMES;
  return cap;
}

bool is_obd_car_power_ok() {
  if (s_bench_override) return true;
  bool adc_pop = false;
  const uint16_t mv = gunkdong_get_cached_vbat_mv(&adc_pop);
  if (!adc_pop) return true;
  return mv >= 8000U;
}
uint8_t    s_evt_seq = 0;
uint8_t    s_atz_match = 0;
uint8_t    s_usb_zero_run = 0;
bool       s_usb_idle_handoff = false;
uint8_t    s_usb_handoff_buf[64];
size_t     s_usb_handoff_len = 0;

// USB Cable Benchmark Stream Counters
uint16_t   s_bench_expect_seq = 1U;
uint32_t   s_bench_crc_errors = 0U;
uint32_t   s_bench_seq_drops  = 0U;
uint32_t   s_bench_total_rx   = 0U;
uint8_t    s_bench_echo_buf[sizeof(GdCableStreamRsp) + 1024U];

uint32_t xorshift32_step(uint32_t &state) {
  uint32_t x = (state != 0U) ? state : 0x6D2B79F5UL;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  state = x;
  return x;
}

void fill_prng_bytes(uint8_t *dst, uint16_t len, uint32_t seed) {
  uint32_t st = (seed != 0U) ? seed : 0xA55A6793UL;
  uint16_t i = 0;
  while (i + 4U <= len) {
    const uint32_t v = xorshift32_step(st);
    dst[i + 0] = (uint8_t)(v & 0xFFU);
    dst[i + 1] = (uint8_t)((v >> 8) & 0xFFU);
    dst[i + 2] = (uint8_t)((v >> 16) & 0xFFU);
    dst[i + 3] = (uint8_t)((v >> 24) & 0xFFU);
    i = (uint16_t)(i + 4U);
  }
  if (i < len) {
    uint32_t v = xorshift32_step(st);
    while (i < len) {
      dst[i++] = (uint8_t)(v & 0xFFU);
      v >>= 8;
    }
  }
}

// Clean-room Cheshire & Baker COBS encoder
size_t cobs_encode(const uint8_t *in, size_t len, uint8_t *out) {
  size_t read_idx = 0;
  size_t write_idx = 1;
  size_t code_idx = 0;
  uint8_t code = 1;

  while (read_idx < len) {
    const uint8_t b = in[read_idx++];
    if (b == 0U) {
      out[code_idx] = code;
      code = 1;
      code_idx = write_idx++;
    } else {
      out[write_idx++] = b;
      code++;
      if (code == 0xFFU) {
        out[code_idx] = code;
        code = 1;
        code_idx = write_idx++;
      }
    }
  }
  out[code_idx] = code;
  return write_idx;
}

// Clean-room Cheshire & Baker COBS decoder
size_t cobs_decode(const uint8_t *in, size_t len, uint8_t *out, size_t max_out) {
  if (len == 0) return 0;
  size_t read_idx = 0;
  size_t write_idx = 0;

  while (read_idx < len) {
    const uint8_t code = in[read_idx++];
    if (code == 0U || (read_idx + code - 1U) > len) {
      return 0; // Framing error
    }
    for (uint8_t i = 1; i < code; ++i) {
      if (write_idx >= max_out) return 0;
      out[write_idx++] = in[read_idx++];
    }
    if (code < 0xFFU && read_idx < len) {
      if (write_idx >= max_out) return 0;
      out[write_idx++] = 0U;
    }
  }
  return write_idx;
}

void send_cobs_packet_to(GdCobsSink sink, uint8_t cmd, uint8_t seq,
                         const void *payload, uint16_t payload_len) {
  const size_t raw_len = sizeof(GunkCobsHdr) + payload_len + sizeof(uint16_t);
  if (raw_len > sizeof(s_tx_raw)) {
    return;
  }
  if (s_cobs_tx_mtx != nullptr) {
    xSemaphoreTake(s_cobs_tx_mtx, portMAX_DELAY);
  }

  GunkCobsHdr hdr;
  hdr.magic0 = GD_COBS_MAGIC0;
  hdr.magic1 = GD_COBS_MAGIC1;
  hdr.magic2 = GD_COBS_MAGIC2;
  hdr.version = GD_COBS_VERSION;
  hdr.cmd = cmd;
  hdr.seq = seq;
  hdr.payload_len = payload_len;

  memcpy(s_tx_raw, &hdr, sizeof(hdr));
  if (payload != nullptr && payload_len > 0) {
    memcpy(&s_tx_raw[sizeof(hdr)], payload, payload_len);
  }
  const uint16_t crc = gunkdong_crc16_ccitt(s_tx_raw, sizeof(hdr) + payload_len);
  s_tx_raw[sizeof(hdr) + payload_len]     = (uint8_t)(crc & 0xFFU);
  s_tx_raw[sizeof(hdr) + payload_len + 1] = (uint8_t)((crc >> 8) & 0xFFU);

  const size_t enc_len = cobs_encode(s_tx_raw, raw_len, s_tx_enc);
  s_tx_enc[enc_len] = 0x00U; // Trailing 0x00 frame delimiter

  if (sink == GD_COBS_SINK_BLE) {
    if (gunkdong_ble_is_cobs_connected()) {
      gunkdong_ble_cobs_write(s_tx_enc, enc_len + 1U);
    }
  } else {
    static constexpr size_t USB_TX_CTRL_RESERVE = 8192U;
    const bool   is_raw_can_evt = (cmd == GD_EVT_RAW_CAN_RX || cmd == GD_EVT_RAW_CAN_BATCH);
    const size_t reserve        = is_raw_can_evt ? USB_TX_CTRL_RESERVE : 0U;
    const size_t wire_len       = enc_len + 1U;
    pump_usb_tx_q_locked();
    if (!is_raw_can_evt && (USB_TX_Q_CAP - s_usb_tx_used) < wire_len) {
      for (uint16_t w = 0U; w < 480U && (USB_TX_Q_CAP - s_usb_tx_used) < wire_len; ++w) {
        if ((w & 3U) == 3U) { delay(1); } else { delayMicroseconds(250); }
        pump_usb_tx_q_locked();
      }
    }
    if ((USB_TX_Q_CAP - s_usb_tx_used) >= (wire_len + reserve)) {
      const size_t first = ((USB_TX_Q_CAP - s_usb_tx_head) < wire_len)
                               ? (USB_TX_Q_CAP - s_usb_tx_head) : wire_len;
      memcpy(&s_usb_tx_q[s_usb_tx_head], s_tx_enc, first);
      if (wire_len > first) {
        memcpy(&s_usb_tx_q[0], &s_tx_enc[first], wire_len - first);
      }
      s_usb_tx_head = (s_usb_tx_head + wire_len) % USB_TX_Q_CAP;
      s_usb_tx_used += wire_len;
      pump_usb_tx_q_locked();
    }
  }
  if (s_cobs_tx_mtx != nullptr) {
    xSemaphoreGive(s_cobs_tx_mtx);
  }
}

void send_cobs_packet(uint8_t cmd, uint8_t seq, const void *payload, uint16_t payload_len) {
  send_cobs_packet_to(s_active_sink, cmd, seq, payload, payload_len);
}

void send_status_rsp(uint8_t seq, uint8_t orig_cmd, uint8_t status, uint16_t detail = 0) {
  GunkStatusRsp rsp;
  rsp.orig_cmd = orig_cmd;
  rsp.status = status;
  rsp.detail = detail;
  send_cobs_packet(GD_RSP_STATUS, seq, &rsp, sizeof(rsp));
}

void fill_full_heartbeat(GunkDongTelemetryRsp &t) {
  memset(&t, 0, sizeof(t));
  gunkdong_vehicle_fill_telemetry(t);
  t.active_mode = (uint8_t)gunkdong_get_effective_mode();
  t.ble_rssi = gunkdong_ble_get_rssi();
  t.auto_kill_layer = gunkdong_autonomous_get_kill_layer();
  t.auto_cooldown_sec = gunkdong_autonomous_get_cooldown_sec();
  t.active_led_rgb = gunkdong_led_get_current_rgb();

  if (gunkdong_powerloss_is_recovery_pending()) {
    t.hb_flags |= GD_HB_FLG_RECOVERY_PENDING;
  }
  if (gunkdong_powerloss_is_session_held_alive()) {
    t.hb_flags |= GD_HB_FLG_SESSION_HELD_ALIVE;
  }
  if (gunkdong_powerloss_is_armed()) {
    t.hb_flags |= GD_HB_FLG_JOB_ARMED;
  }
  if (t.auto_kill_layer != 0U) {
    t.hb_flags |= GD_HB_FLG_DIAG_KILLSWITCH;
  }
  if (gunkdong_ble_is_connected()) {
    t.hb_flags |= GD_HB_FLG_BLE_CONNECTED;
  }
  // ELM327 phone lock: set only while a 0xFFF0 phone client is attached (USB-C idle)
  if (gunkdong_ble_is_elm_phone_connected()) {
    t.hb_flags |= GD_HB_FLG_ELM_BLE_MODE;
  }
  t.hb_flags |= gdBlkxC6HbFlags();
}

// BLE-sink admission control:
//   1. Over wired USB-C: always trusted, and GD_CMD_HELLO_INFO (GdHelloAuthReq) updates & saves s_bound_host_id.
//   2. Over wireless BLE COBS: until gunkdong_ble_cobs_peer_authorized() succeeds (matching saved P4 ID
//      or first-time bind within the 60s pairing window), ONLY HELLO / auth handshake packets pass;
//      all raw CAN TX, ISO-TP TX, 12V SW-CAN HVWU, NVS config writes, autonomous writes, and BLKX are rejected!
//   3. 0xFFF0 ELM327 phone lock: while a phone is attached only passive read-only commands pass.
bool ble_sink_admit(const GunkCobsHdr &hdr, const uint8_t *payload) {
  if (s_active_sink != GD_COBS_SINK_BLE) {
    if (hdr.cmd == GD_CMD_HELLO_INFO && hdr.payload_len >= sizeof(GdHelloAuthReqV2)) {
      GdHelloAuthReqV2 auth2;
      memcpy(&auth2, payload, sizeof(auth2));
      gunkdong_ble_cobs_try_suite_auth(auth2.host_bind_id, auth2.suite_magic, true);
    } else if (hdr.cmd == GD_CMD_HELLO_INFO && hdr.payload_len >= sizeof(GdHelloAuthReq)) {
      GdHelloAuthReq auth;
      memcpy(&auth, payload, sizeof(auth));
      gunkdong_ble_cobs_try_auth(auth.host_bind_id, true);
    }
    return true;   // wired USB-C always trusted (and can always clear / rebind)
  }

  if (hdr.cmd == GD_CMD_HELLO_INFO && hdr.payload_len >= sizeof(GdHelloAuthReqV2)) {
    GdHelloAuthReqV2 auth2;
    memcpy(&auth2, payload, sizeof(auth2));
    gunkdong_ble_cobs_try_suite_auth(auth2.host_bind_id, auth2.suite_magic, false);
  } else if (hdr.cmd == GD_CMD_HELLO_INFO && hdr.payload_len >= sizeof(GdHelloAuthReq)) {
    GdHelloAuthReq auth;
    memcpy(&auth, payload, sizeof(auth));
    gunkdong_ble_cobs_try_auth(auth.host_bind_id, false);
  }
  if (!gunkdong_ble_cobs_peer_authorized()) {
    if (hdr.cmd == GD_CMD_BLE_SET_CFG && hdr.payload_len >= sizeof(GdBleConfig)) {
      GdBleConfig bcfg;
      memcpy(&bcfg, payload, sizeof(bcfg));
      if (bcfg.require_bonding == GD_BLE_BIND_HOST_REQ &&
          bcfg.passkey != 0U && bcfg.clear_bonds == 0U) {
        gunkdong_ble_cobs_try_auth(bcfg.passkey, false);
      }
    }
    if (!gunkdong_ble_cobs_peer_authorized()) {
      if (hdr.cmd != GD_CMD_HELLO_INFO && hdr.cmd != GD_CMD_PING) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUSY, GD_DETAIL_BIND_REQUIRED);
        return false;
      }
    }
  }
  if (gunkdong_ble_is_elm_phone_connected()) {
    const bool unpair_phones = (hdr.cmd == GD_CMD_BLE_SET_CFG) &&
                               (hdr.payload_len >= sizeof(GdBleConfig)) &&
                               (payload[offsetof(GdBleConfig, clear_bonds)] == 2U);
    if (!unpair_phones) {
      switch (hdr.cmd) {
        case GD_CMD_PING:
        case GD_CMD_HELLO_INFO:
        case GD_CMD_HEARTBEAT_STATUS:
        case GD_CMD_LED_GET_CFG:
        case GD_CMD_BLE_GET_CFG:
        case GD_CMD_AUTO_GET_CFG:
        case GD_CMD_VBAT_GET_CAL:
        case GD_CMD_BLKX_HELLO:
        case GD_CMD_CLUSTER_HUD_GET:
        case GD_CMD_FW_OTA_QUERY:
          break;
        default:
          send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUSY, GD_DETAIL_ELM_PHONE_LOCK);
          return false;
      }
    }
  }
  return true;
}

void handle_decoded_command(const GunkCobsHdr &hdr, const uint8_t *payload) {
  gunkdong_powerloss_notify_host_packet();
  if (!ble_sink_admit(hdr, payload)) {
    return;
  }
  if (gdBlkxC6OnHostFrame(hdr.cmd, hdr.seq, payload, hdr.payload_len)) {
    return;
  }
  if (hdr.cmd == GD_CMD_FW_OTA_BEGIN) {
    gunkdong_cobs_disable_raw_stream();
  }
  if (gunkdong_fw_ota_handle_cmd(hdr.cmd, hdr.seq, payload, hdr.payload_len,
                                 gunkdong_cobs_send_packet, (uint8_t)s_active_sink)) {
    return;
  }

  switch (hdr.cmd) {
    case GD_CMD_PING: {
      if (hdr.payload_len == 4U && payload != nullptr && memcmp(payload, "UPMS", 4U) == 0) {
        uint8_t upRsp[12];
        memcpy(upRsp, "UPMS", 4U);
        const uint32_t upMs = (uint32_t)(esp_timer_get_time() / 1000ULL);
        upRsp[4] = (uint8_t)(upMs & 0xFFU);
        upRsp[5] = (uint8_t)((upMs >> 8) & 0xFFU);
        upRsp[6] = (uint8_t)((upMs >> 16) & 0xFFU);
        upRsp[7] = (uint8_t)((upMs >> 24) & 0xFFU);
        const uint32_t rst = (uint32_t)esp_reset_reason();
        upRsp[8]  = (uint8_t)(rst & 0xFFU);
        upRsp[9]  = (uint8_t)((rst >> 8) & 0xFFU);
        upRsp[10] = (uint8_t)((rst >> 16) & 0xFFU);
        upRsp[11] = (uint8_t)((rst >> 24) & 0xFFU);
        send_cobs_packet(GD_RSP_PONG, hdr.seq, upRsp, sizeof(upRsp));
      } else {
        send_cobs_packet(GD_RSP_PONG, hdr.seq, payload, hdr.payload_len);
      }
      break;
    }

    case GD_CMD_HELLO_INFO: {
      GunkHelloInfoRsp info;
      memset(&info, 0, sizeof(info));
      info.fw_major = GUNKDONG_FW_MAJOR;
      info.fw_minor = GUNKDONG_FW_MINOR;
      info.fw_patch = GUNKDONG_FW_PATCH;
      info.hw_rev = GUNKDONG_HW_REV;

      bool adc_pop = false;
      info.vbat_mv = gunkdong_read_vbat_mv(&adc_pop);

      uint32_t caps = GD_CAP_TWAI0_PBUS | GD_CAP_TWAI1_IBUS |
                      GD_CAP_SWCAN_HVWU | GD_CAP_ISOTP_HW |
                      GD_CAP_BLE5_DUAL  | GD_CAP_J2534_RPC |
                      GD_CAP_POWERLOSS  | GD_CAP_AUTONOMOUS |
                      GD_CAP_TEMP_SENS | gdBlkxC6CapFlags();
      if (gunkdong_kline_is_populated(7U, false)) caps |= GD_CAP_KLINE7_POP;
      if (gunkdong_kline_is_populated(8U, false)) caps |= GD_CAP_KLINE8_POP;
      if (adc_pop) caps |= GD_CAP_VBAT_ADC_POP;
      if (gunkdong_is_official()) caps |= GD_CAP_OFFICIAL_HW;
      if (gunkdong_fw_ota_has_dual_slots()) caps |= GD_CAP_DUAL_OTA_C6;
      info.cap_flags = caps;

      info.attest_tier = gunkdong_is_official() ? 1U : 0U;
      info.swcan_mode = (uint8_t)gunkdong_swcan_get_mode();
      info.serial_num = gunkdong_get_serial();
      gunkdong_get_mac(info.mac);
      info.pbus_bitrate = gunkdong_twai_get_bitrate(CAN_BUS_PBUS);
      info.ibus_bitrate = gunkdong_twai_get_bitrate(CAN_BUS_IBUS);
      info.active_kline_pin = gunkdong_kline_get_active_pin();
      strncpy(info.device_name, gunkdong_device_id_str(), sizeof(info.device_name) - 1U);

      send_cobs_packet(GD_RSP_HELLO_INFO, hdr.seq, &info, sizeof(info));
      break;
    }

    case GD_CMD_HEARTBEAT_STATUS: {
      GunkDongTelemetryRsp rsp = {};
      fill_full_heartbeat(rsp);
      send_cobs_packet(GD_RSP_HEARTBEAT_STATUS, hdr.seq, &rsp, sizeof(rsp));
      break;
    }

    case GD_CMD_BUS_CFG: {
      if (hdr.payload_len < sizeof(GunkBusCfgReq)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GunkBusCfgReq req;
      memcpy(&req, payload, sizeof(req));
      if (req.bus >= CAN_BUS_COUNT) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      if (gdBlkxC6OwnsBus(req.bus)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUSY);
        break;
      }
      s_bench_override = (req.enable & 0x80U) != 0U;
      const bool want_en = (req.enable & 0x01U) != 0U;
      const uint32_t br = (req.bitrate != 0) ? req.bitrate : gunkdong_twai_get_bitrate(req.bus);
      if (!is_obd_car_power_ok()) {
        s_stream_raw[req.bus] = false;
        (void)gunkdong_twai_reconfig(req.bus, br, true, false);
        if (!gunkdong_twai_is_enabled(CAN_BUS_PBUS) && !gunkdong_twai_is_enabled(CAN_BUS_IBUS)) {
          gunkdong_swcan_set_mode(SWCAN_MODE_SLEEP, false);
        }
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK);
        break;
      }
      if (want_en && (req.stream_raw != 0) && s_active_sink == GD_COBS_SINK_BLE) {
        const uint16_t peer_mtu = gunkdong_ble_get_peer_mtu();
        if (peer_mtu < 247U) {
          s_stream_raw[req.bus] = false;
          if (!s_stream_raw[0] && !s_stream_raw[1]) {
            s_ble_raw_batch_len     = 0U;
            s_ble_raw_has_diag      = false;
            s_raw_drops_since_flush = 0UL;
          }
          send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUSY, peer_mtu);
          break;
        }
      }
      s_stream_raw[req.bus] = want_en && (req.stream_raw != 0);
      if (!s_stream_raw[0] && !s_stream_raw[1]) {
        s_ble_raw_batch_len     = 0U;
        s_ble_raw_has_diag      = false;
        s_raw_drops_since_flush = 0UL;
      }
      // Quiet/Listen-Only bus release: drop leftover hwIsotp/$3E keepalive & idle K-Line pin
      if (!want_en || req.listen_only != 0) {
        if (gunkdong_isotp_get_config().enabled && gunkdong_isotp_get_config().bus == req.bus) {
          gunkdong_isotp_init();
        }
        if (!s_stream_raw[0] && !s_stream_raw[1]) {
          gunkdong_kline_close();
        }
      }
      if (want_en && req.listen_only == 0) {
        if (!gunkdong_twai_is_host_active()) { gunkdong_twai_set_host_active(true); }
        if (gunkdong_swcan_get_mode() == SWCAN_MODE_SLEEP) {
          gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, false);
        }
      }
      const bool ok1 = gunkdong_twai_reconfig(req.bus, br, req.listen_only != 0, want_en);
      const bool ok2 = gunkdong_twai_set_filter(req.bus, req.filter_id, req.filter_mask, req.filter_ext != 0);
      send_status_rsp(hdr.seq, hdr.cmd, (ok1 && ok2) ? GD_STATUS_OK : GD_STATUS_ERR_BAD_ARG);
      break;
    }

    case GD_CMD_SWCAN_MODE: {
      if (hdr.payload_len < sizeof(GunkSwcanModeReq)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      if (gdBlkxC6OwnsBus(CAN_BUS_IBUS)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUSY);
        break;
      }
      GunkSwcanModeReq req;
      memcpy(&req, payload, sizeof(req));
      if (!is_obd_car_power_ok()) {
        gunkdong_swcan_set_mode(SWCAN_MODE_SLEEP, false);
        send_status_rsp(hdr.seq, hdr.cmd, (req.run_hvwu_pulse == 0 && req.mode == 0U) ? GD_STATUS_OK : GD_STATUS_ERR_CAN_TX);
        break;
      }
      if (req.run_hvwu_pulse != 0) {
        gunkdong_autonomous_notify_hvwu();
        const bool ok = gunkdong_swcan_hvwu_pulse(req.wake_can_id, req.pulse_ms, req.settle_ms);
        send_status_rsp(hdr.seq, hdr.cmd, ok ? GD_STATUS_OK : GD_STATUS_ERR_CAN_TX);
      } else if (req.mode <= 3U) {
        if (req.mode == SWCAN_MODE_HVWU_12V) {
          gunkdong_autonomous_notify_hvwu();
        }
        gunkdong_swcan_set_mode((SwcanMode)req.mode, true);
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK);
      } else {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
      }
      break;
    }

    case GD_CMD_RAW_CAN_TX: {
      if (hdr.payload_len < sizeof(GunkRawCanFrame)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      if (!is_obd_car_power_ok()) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_CAN_TX, (uint16_t)GD_STATUS_ERR_TIMEOUT);
        break;
      }
      GunkRawCanFrame f;
      memcpy(&f, payload, sizeof(f));
      if (f.bus >= CAN_BUS_COUNT) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      if (gdBlkxC6OwnsBus(f.bus)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUSY);
        break;
      }
      const bool extd = (f.flags & 0x01U) != 0;
      const bool rtr  = (f.flags & 0x02U) != 0;
      if (!extd && (rtr ? gunkdong_is_sdm_airbag_tx_id(f.can_id)
                        : !gunkdong_is_safe_sdm_raw_can_tx(f.can_id, f.data, f.dlc))) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG, 0x0250U);
        break;
      }
      if (f.bus < CAN_BUS_COUNT && is_obd_car_power_ok()) {
        if (!gunkdong_twai_is_host_active()) { gunkdong_twai_set_host_active(true); }
        if (gunkdong_swcan_get_mode() == SWCAN_MODE_SLEEP) {
          gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, false);
        }
      }
      if (f.bus < CAN_BUS_COUNT && (!gunkdong_twai_is_enabled(f.bus) || gunkdong_twai_is_listen_only(f.bus))) {
        const uint32_t br = gunkdong_twai_get_bitrate(f.bus);
        gunkdong_twai_reconfig(f.bus, br ? br : ((f.bus == CAN_BUS_PBUS) ? PBUS_DEFAULT_BITRATE : IBUS_NORMAL_BITRATE), false, true);
      }
      const GdTwaiTxStatus tw_st = gunkdong_twai_tx_ex(f.bus, f.can_id, extd, rtr, f.data, f.dlc, 25);
      if (tw_st == GD_TWAI_TX_OK) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK);
      } else if (tw_st == GD_TWAI_TX_BUS_OFF) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUS_OFF, (uint16_t)tw_st);
      } else {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_CAN_TX, (uint16_t)GD_STATUS_ERR_TIMEOUT);
      }
      break;
    }

    case GD_CMD_ISOTP_CFG: {
      if (hdr.payload_len < sizeof(GunkIsotpCfgReq)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GunkIsotpCfgReq req;
      memcpy(&req, payload, sizeof(req));
      if (req.bus >= CAN_BUS_COUNT) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      if (gdBlkxC6OwnsBus(req.bus)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUSY);
        break;
      }
      IsotpConfig icfg;
      memset(&icfg, 0, sizeof(icfg));
      icfg.enabled = (req.enable != 0) && is_obd_car_power_ok();
      icfg.bus = req.bus;
      icfg.is_ext = (req.is_ext != 0);
      icfg.tx_id = req.tx_id;
      icfg.rx_id = req.rx_id;
      icfg.rx_mask = icfg.is_ext ? 0x1FFFFFFFUL : 0x7FFUL;
      icfg.pad_enable = (req.pad_enable != 0);
      icfg.pad_byte = req.pad_byte;
      icfg.fc_bs = req.fc_bs;
      icfg.fc_stmin = req.fc_stmin;
      icfg.fc_tx_id = req.tx_id;
      icfg.stmin_floor_us = req.stmin_floor_us;
      icfg.tp_enable = (req.tp_enable != 0);
      icfg.tp_interval_ms = req.tp_interval_ms;
      icfg.tp_len = req.tp_len;
      memcpy(icfg.tp_data, req.tp_data, 8);
      gunkdong_isotp_configure(icfg);
      send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK);
      break;
    }

    case GD_CMD_ISOTP_TX: {
      if (hdr.payload_len < sizeof(GunkIsotpPduHdr)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GunkIsotpPduHdr ph;
      memcpy(&ph, payload, sizeof(ph));
      if (ph.pdu_len == 0 || ph.pdu_len > ISOTP_CLASSIC_MAX_PDU_LEN ||
          hdr.payload_len < (sizeof(GunkIsotpPduHdr) + ph.pdu_len)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      const uint8_t target_bus = (ph.bus < CAN_BUS_COUNT) ? ph.bus : gunkdong_isotp_get_config().bus;
      if (gdBlkxC6OwnsBus(target_bus)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUSY);
        break;
      }
      if (!is_obd_car_power_ok()) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_CAN_TX, (uint16_t)ISOTP_TX_ERR_NO_ACK);
        break;
      }
      if (gunkdong_isotp_tx_busy()) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUSY);
        break;
      }
      IsotpConfig icfg = gunkdong_isotp_get_config();
      icfg.enabled = true;
      if (ph.bus < CAN_BUS_COUNT) icfg.bus = ph.bus;
      if (ph.can_id != 0) {
        icfg.tx_id = ph.can_id;
        icfg.fc_tx_id = ph.can_id;
      }
      icfg.is_ext = (ph.flags & 0x01U) != 0;
      gunkdong_isotp_configure(icfg);

      const uint8_t *pdu_bytes = &payload[sizeof(GunkIsotpPduHdr)];
      if (!icfg.is_ext && !gunkdong_is_safe_sdm_isotp_tx(icfg.tx_id, pdu_bytes, ph.pdu_len)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG, 0x0250U);
        break;
      }
      if (icfg.bus < CAN_BUS_COUNT && is_obd_car_power_ok()) {
        if (!gunkdong_twai_is_host_active()) { gunkdong_twai_set_host_active(true); }
        if (gunkdong_swcan_get_mode() == SWCAN_MODE_SLEEP) {
          gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, false);
        }
      }
      if (icfg.bus < CAN_BUS_COUNT && (!gunkdong_twai_is_enabled(icfg.bus) || gunkdong_twai_is_listen_only(icfg.bus))) {
        const uint32_t br = gunkdong_twai_get_bitrate(icfg.bus);
        gunkdong_twai_reconfig(icfg.bus, br ? br : ((icfg.bus == CAN_BUS_PBUS) ? PBUS_DEFAULT_BITRATE : IBUS_NORMAL_BITRATE), false, true);
      }
      const bool started = gunkdong_isotp_start_tx(pdu_bytes, ph.pdu_len);
      if (started) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK, ph.pdu_len);
      } else {
        const IsotpTxError ierr = gunkdong_isotp_get_last_tx_error();
        const uint8_t st = (ierr == ISOTP_TX_ERR_BUS_OFF) ? GD_STATUS_ERR_BUS_OFF : GD_STATUS_ERR_CAN_TX;
        send_status_rsp(hdr.seq, hdr.cmd, st, (uint16_t)ierr);
      }
      break;
    }

    case GD_CMD_KLINE_CFG: {
      if (hdr.payload_len < sizeof(GunkKlineCfgReq)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GunkKlineCfgReq req;
      memcpy(&req, payload, sizeof(req));
      if (req.obd_pin == 0U) {
        gunkdong_kline_close();
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK, 0U);
        break;
      }
      if (!is_obd_car_power_ok()) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_TIMEOUT);
        break;
      }
      const uint32_t baud = (req.baud != 0) ? req.baud : 10400UL;
      const uint16_t p4 = (req.p4_us != 0 || req.echo_strip == 0) ? req.p4_us : 5000U;
      const KlineStatus ks = gunkdong_kline_select_pin(req.obd_pin, baud, p4, req.echo_strip != 0, false);
      if (ks == KLINE_OK) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK, req.obd_pin);
      } else if (ks == KLINE_ERR_UNPOPULATED) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_KLINE_UNPOPULATED, req.obd_pin);
      } else {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG, req.obd_pin);
      }
      break;
    }

    case GD_CMD_KLINE_TIMING: {
      if (hdr.payload_len < sizeof(GunkKlineTimingReq)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GunkKlineTimingReq req;
      memcpy(&req, payload, sizeof(req));
      gunkdong_kline_set_timing(req.p1_max_ms, req.p2_max_ms, req.p3_min_ms, req.p4_min_us);
      send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK);
      break;
    }

    case GD_CMD_KLINE_INIT: {
      if (hdr.payload_len < sizeof(GunkKlineInitReq)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GunkKlineInitReq req;
      memcpy(&req, payload, sizeof(req));
      const uint32_t baud = (req.baud != 0) ? req.baud : 10400UL;

      GunkKlineInitRsp rsp;
      memset(&rsp, 0, sizeof(rsp));
      rsp.obd_pin = req.obd_pin;
      if (!is_obd_car_power_ok()) {
        rsp.status = GD_STATUS_KLINE_INIT_FAIL;
        send_cobs_packet(GD_RSP_KLINE_INIT, hdr.seq, &rsp, sizeof(rsp));
        break;
      }

      if (req.init_mode == GD_KLINE_INIT_RAW_UART) {
        const KlineStatus ks = gunkdong_kline_select_pin(req.obd_pin, baud, 5000U, true, false);
        rsp.status = (ks == KLINE_OK) ? GD_STATUS_OK :
                     (ks == KLINE_ERR_UNPOPULATED) ? GD_STATUS_KLINE_UNPOPULATED :
                     GD_STATUS_ERR_BAD_ARG;
      } else if (req.init_mode == GD_KLINE_INIT_KWP_FAST) {
        const uint8_t req_len = (req.start_req_len <= sizeof(req.start_req)) ? req.start_req_len : 0U;
        const KlineInitResult kr = gunkdong_kline_fast_init(req.obd_pin, baud, req.start_req, req_len);
        rsp.kw1 = kr.kw1;
        rsp.kw2 = kr.kw2;
        rsp.rx_len = kr.rx_len;
        memcpy(rsp.rx_data, kr.rx_buf, kr.rx_len);
        rsp.status = (kr.status == KLINE_OK) ? GD_STATUS_OK :
                     (kr.status == KLINE_ERR_UNPOPULATED) ? GD_STATUS_KLINE_UNPOPULATED :
                     GD_STATUS_KLINE_INIT_FAIL;
      } else if (req.init_mode == GD_KLINE_INIT_ISO9141_5BAUD ||
                 req.init_mode == GD_KLINE_INIT_KWP_5BAUD) {
        const uint8_t addr = (req.target_addr != 0) ? req.target_addr : 0x33U;
        const KlineInitResult kr = gunkdong_kline_slow_init_5baud(
            req.obd_pin, addr, baud, req.init_mode == GD_KLINE_INIT_ISO9141_5BAUD);
        rsp.kw1 = kr.kw1;
        rsp.kw2 = kr.kw2;
        rsp.rx_len = kr.rx_len;
        memcpy(rsp.rx_data, kr.rx_buf, kr.rx_len);
        rsp.status = (kr.status == KLINE_OK) ? GD_STATUS_OK :
                     (kr.status == KLINE_ERR_UNPOPULATED) ? GD_STATUS_KLINE_UNPOPULATED :
                     GD_STATUS_KLINE_INIT_FAIL;
      } else {
        rsp.status = GD_STATUS_ERR_BAD_ARG;
      }

      send_cobs_packet(GD_RSP_KLINE_INIT, hdr.seq, &rsp, sizeof(rsp));
      break;
    }

    case GD_CMD_KLINE_TX: {
      if (hdr.payload_len < sizeof(GunkKlineDataHdr)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      if (!is_obd_car_power_ok()) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_TIMEOUT);
        break;
      }
      GunkKlineDataHdr kh;
      memcpy(&kh, payload, sizeof(kh));
      if (kh.data_len == 0 || kh.data_len > 300U ||
          hdr.payload_len < (sizeof(GunkKlineDataHdr) + kh.data_len)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      const uint8_t target_pin = (kh.obd_pin == 7U || kh.obd_pin == 8U)
                                     ? kh.obd_pin
                                     : gunkdong_kline_get_active_pin();
      if (target_pin != 7U && target_pin != 8U) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      if (gunkdong_kline_get_active_pin() != target_pin) {
        uint16_t p1 = 20, p2 = 50, p3 = 55, p4 = 5000;
        gunkdong_kline_get_timing(p1, p2, p3, p4);
        const KlineStatus ks = gunkdong_kline_select_pin(target_pin, gunkdong_kline_get_baud(), p4, true, false);
        if (ks == KLINE_ERR_UNPOPULATED) {
          send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_KLINE_UNPOPULATED, target_pin);
          break;
        } else if (ks != KLINE_OK) {
          send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG, target_pin);
          break;
        }
      }

      uint8_t ktx[304];
      uint16_t klen = kh.data_len;
      memcpy(ktx, &payload[sizeof(GunkKlineDataHdr)], klen);
      if ((kh.flags & 0x02U) != 0) {
        ktx[klen] = gunkdong_kline_calc_checksum(ktx, klen);
        klen++;
      }

      const size_t n_sent = gunkdong_kline_tx_bytes(ktx, klen);
      send_status_rsp(hdr.seq, hdr.cmd, (n_sent == klen) ? GD_STATUS_OK : GD_STATUS_ERR_TIMEOUT, (uint16_t)n_sent);

      if ((kh.flags & 0x01U) != 0 && kh.timeout_ms > 0) {
        uint8_t rx_pkt[sizeof(GunkKlineDataHdr) + 280U];
        uint16_t p1 = 20, p2 = 50, p3 = 55, p4 = 5000;
        gunkdong_kline_get_timing(p1, p2, p3, p4);
        const size_t n_rx = gunkdong_kline_rx_read(&rx_pkt[sizeof(GunkKlineDataHdr)], 280U, kh.timeout_ms, p1);
        if (n_rx > 0) {
          gunkdong_led_pulse_rx();
          gunkdong_vehicle_on_kline_rx(target_pin, &rx_pkt[sizeof(GunkKlineDataHdr)], n_rx);
          GunkKlineDataHdr rxh = {target_pin, 0, 0, (uint16_t)n_rx};
          memcpy(rx_pkt, &rxh, sizeof(rxh));
          send_cobs_packet(GD_EVT_KLINE_RX, s_evt_seq++, rx_pkt, (uint16_t)(sizeof(rxh) + n_rx));
        }
      }
      break;
    }

    // ---- v2.0 Black-Box Power-Loss Engine Commands -------------------------
    case GD_CMD_JOB_ARM: {
      if (hdr.payload_len < sizeof(GdJobCheckpoint)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GdJobCheckpoint cp;
      memcpy(&cp, payload, sizeof(cp));
      gunkdong_powerloss_arm(cp);
      send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK);
      break;
    }

    case GD_CMD_JOB_PROGRESS: {
      if (hdr.payload_len < sizeof(GdJobProgressTag)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GdJobProgressTag tag;
      memcpy(&tag, payload, sizeof(tag));
      gunkdong_powerloss_tag_progress(tag);
      send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK);
      break;
    }

    case GD_CMD_JOB_QUERY: {
      GdJobRecoveryState st;
      gunkdong_powerloss_get_state(st);
      send_cobs_packet(GD_RSP_JOB_STATE, hdr.seq, &st, sizeof(st));
      break;
    }

    case GD_CMD_JOB_RESUME: {
      gunkdong_powerloss_resume();
      GdJobRecoveryState st;
      gunkdong_powerloss_get_state(st);
      send_cobs_packet(GD_RSP_JOB_STATE, hdr.seq, &st, sizeof(st));
      break;
    }

    case GD_CMD_JOB_DISARM: {
      gunkdong_powerloss_disarm();
      send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK);
      break;
    }

    case GD_CMD_SET_DIAG_LOCK: {
      if (hdr.payload_len < sizeof(GdDiagLockReq)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GdDiagLockReq req;
      memcpy(&req, payload, sizeof(req));
      gunkdong_autonomous_set_handheld_lock(req.diag_lock != 0, req.flash_safe != 0);
      send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK);
      break;
    }

    // ---- v2.0 Custom Idle & Per-Protocol RGB LED Commands ------------------
    case GD_CMD_LED_GET_CFG: {
      GdLedConfig lcfg;
      gunkdong_led_get_config(lcfg);
      send_cobs_packet(GD_RSP_LED_CFG, hdr.seq, &lcfg, sizeof(lcfg));
      break;
    }

    case GD_CMD_LED_SET_CFG: {
      if (hdr.payload_len == 0) {
        // Empty payload resets defaults
        gunkdong_led_reset_defaults(true);
      } else if (hdr.payload_len >= GD_LED_CFG_LEGACY_SIZE) {
        GdLedConfig lcfg;
        gunkdong_led_get_config(lcfg);
        const size_t copy_n = (hdr.payload_len >= sizeof(GdLedConfig))
                                  ? sizeof(GdLedConfig)
                                  : (size_t)GD_LED_CFG_LEGACY_SIZE;
        memcpy(&lcfg, payload, copy_n);
        gunkdong_led_set_config(lcfg, true);
      } else {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GdLedConfig out;
      gunkdong_led_get_config(out);
      send_cobs_packet(GD_RSP_LED_CFG, hdr.seq, &out, sizeof(out));
      break;
    }

    case GD_CMD_PREVIEW_LED_RGB: {
      if (hdr.payload_len < sizeof(GdLedPreviewReq)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GdLedPreviewReq req;
      memcpy(&req, payload, sizeof(req));
      gunkdong_led_set_preview(req.rgb24, req.hold_ms);
      send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK);
      break;
    }

    // ---- v2.0 Autonomous ACC Start & Comfort Blinkers Commands -------------
    case GD_CMD_AUTO_GET_CFG: {
      GdAutonomousConfig acfg;
      gunkdong_autonomous_get_config(acfg);
      send_cobs_packet(GD_RSP_AUTO_CFG, hdr.seq, &acfg, sizeof(acfg));
      break;
    }

    case GD_CMD_AUTO_SET_CFG: {
      if (hdr.payload_len < GD_AUTO_CFG_LEGACY_SIZE) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GdAutonomousConfig acfg;
      gunkdong_autonomous_get_config(acfg);
      const size_t copy_n = (hdr.payload_len >= sizeof(GdAutonomousConfig))
                                ? sizeof(GdAutonomousConfig)
                                : (size_t)hdr.payload_len;
      memcpy(&acfg, payload, copy_n);
      const GunkStatus st = gunkdong_autonomous_set_config(acfg, true);
      if (st != GD_STATUS_OK) {
        send_status_rsp(hdr.seq, hdr.cmd, st);
      } else {
        GdAutonomousConfig out;
        gunkdong_autonomous_get_config(out);
        send_cobs_packet(GD_RSP_AUTO_CFG, hdr.seq, &out, sizeof(out));
      }
      break;
    }

    // ---- v2.0 BLE 5.0 Configuration Commands -------------------------------
    case GD_CMD_BLE_GET_CFG: {
      GdBleConfig bcfg;
      gunkdong_ble_get_config(bcfg);
      send_cobs_packet(GD_RSP_BLE_CFG, hdr.seq, &bcfg, sizeof(bcfg));
      break;
    }

    case GD_CMD_BLE_SET_CFG: {
      if (hdr.payload_len < sizeof(GdBleConfig)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      // clear_bonds == 1U clears handheld bound_host_id; clear_bonds == 2U wipes bonded phone BLE
      // peers & drops active phone while preserving bound_host_id.
      GdBleConfig bcfg;
      memcpy(&bcfg, payload, sizeof(bcfg));
      if (!gunkdong_ble_set_config(bcfg, true, s_active_sink == GD_COBS_SINK_USB)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUSY, GD_DETAIL_BIND_REQUIRED);
        break;
      }
      GdBleConfig out;
      gunkdong_ble_get_config(out);
      send_cobs_packet(GD_RSP_BLE_CFG, hdr.seq, &out, sizeof(out));
      break;
    }

    // ---- v2.0 Embedded 3-Second USB Cable Benchmark ------------------------
    case GD_CMD_CABLE_BENCH_PING: {
      if (hdr.payload_len < sizeof(GdCablePingPayload)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      gunkdong_led_pulse_rx();
      GdCablePingPayload p;
      memcpy(&p, payload, sizeof(p));
      p.dongle_rx_us = (uint32_t)esp_timer_get_time();
      send_cobs_packet(GD_RSP_CABLE_BENCH_PING, hdr.seq, &p, sizeof(p));
      gunkdong_led_pulse_tx();
      break;
    }

    case GD_CMD_CABLE_BENCH_STREAM: {
      if (hdr.payload_len < sizeof(GdCableStreamReq)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      gunkdong_led_pulse_rx();
      GdCableStreamReq req;
      memcpy(&req, payload, sizeof(req));
      if (req.seq16 == 0U) {
        s_bench_expect_seq = 1U;
        s_bench_crc_errors = 0U;
        s_bench_seq_drops  = 0U;
        s_bench_total_rx   = 0U;
      } else {
        if (req.seq16 > s_bench_expect_seq) {
          s_bench_seq_drops += (uint32_t)(req.seq16 - s_bench_expect_seq);
        }
        s_bench_expect_seq = (uint16_t)(req.seq16 + 1U);

        const uint16_t avail_chunk = (hdr.payload_len >= sizeof(GdCableStreamReq))
                                         ? (uint16_t)(hdr.payload_len - sizeof(GdCableStreamReq))
                                         : 0U;
        if (avail_chunk != req.chunk_len) {
          s_bench_crc_errors++;
        } else if (avail_chunk > 0U) {
          const uint8_t *rx_chunk = &payload[sizeof(GdCableStreamReq)];
          const uint32_t calc_crc = gunkdong_crc32_ieee(rx_chunk, avail_chunk);
          if (calc_crc != req.expected_crc32) {
            s_bench_crc_errors++;
          }
          s_bench_total_rx += avail_chunk;
        }
      }

      const uint16_t echo_len = (req.echo_back != 0U && req.chunk_len <= 1024U) ? req.chunk_len : 0U;
      GdCableStreamRsp rsp;
      rsp.seq16 = req.seq16;
      rsp.echo_len = echo_len;
      rsp.rx_crc_errors = s_bench_crc_errors;
      rsp.seq_drops = s_bench_seq_drops;
      rsp.total_rx_bytes = s_bench_total_rx;
      rsp.echo_crc32 = 0U;

      if (echo_len > 0U) {
        uint8_t *echo_dst = &s_bench_echo_buf[sizeof(GdCableStreamRsp)];
        fill_prng_bytes(echo_dst, echo_len, req.prng_seed ^ 0x55AA55AAUL);
        rsp.echo_crc32 = gunkdong_crc32_ieee(echo_dst, echo_len);
      }
      memcpy(s_bench_echo_buf, &rsp, sizeof(rsp));
      send_cobs_packet(GD_RSP_CABLE_BENCH_STREAM, hdr.seq,
                       s_bench_echo_buf, (uint16_t)(sizeof(rsp) + echo_len));
      gunkdong_led_pulse_tx();
      break;
    }

    // ---- v2.1.0 Persisted GPIO0 VBAT Divider Calibration -------------------
    case GD_CMD_VBAT_GET_CAL: {
      GdVbatCalConfig cal{};
      gunkdong_vbat_get_cal(cal);
      send_cobs_packet(GD_RSP_VBAT_CAL, hdr.seq, &cal, sizeof(cal));
      break;
    }

    case GD_CMD_VBAT_SET_CAL: {
      uint32_t ratio_milli     = VBAT_DEFAULT_RATIO_MILLI;
      uint16_t diode_offset_mv = VBAT_DEFAULT_DIODE_OFFSET_MV;
      if (hdr.payload_len != 0U) {
        if (hdr.payload_len < 6U) {
          send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
          break;
        }
        memcpy(&ratio_milli, payload, sizeof(uint32_t));
        memcpy(&diode_offset_mv, payload + sizeof(uint32_t), sizeof(uint16_t));
      }
      if (!gunkdong_vbat_set_cal(ratio_milli, diode_offset_mv, true)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GdVbatCalConfig out{};
      gunkdong_vbat_get_cal(out);
      send_cobs_packet(GD_RSP_VBAT_CAL, hdr.seq, &out, sizeof(out));
      break;
    }

    // ---- v3.0 Sub-250ms Two-Stage Fast Car Scan & DID 0xF8 Manifest ---------
    case GD_CMD_FAST_CAR_SCAN: {
      GdFastCarScanReq req = {};
      if (hdr.payload_len >= sizeof(GdFastCarScanReq) && payload != nullptr) {
        memcpy(&req, payload, sizeof(req));
      }
      GdFastCarScanRsp rsp = {};
      bool adc_pop = false;
      rsp.vbat_mv = gunkdong_read_vbat_mv(&adc_pop);

      if (gdBlkxC6OwnsBus(CAN_BUS_PBUS) || gdBlkxC6OwnsBus(CAN_BUS_IBUS)) {
        rsp.status = GD_STATUS_ERR_BUSY;
        send_cobs_packet(GD_RSP_FAST_CAR_SCAN, hdr.seq, &rsp, sizeof(rsp));
        break;
      }
      if (!is_obd_car_power_ok()) {
        rsp.status = GD_STATUS_ERR_TIMEOUT;
        send_cobs_packet(GD_RSP_FAST_CAR_SCAN, hdr.seq, &rsp, sizeof(rsp));
        break;
      }

      const bool prev_diag_lock  = gunkdong_autonomous_is_diag_locked();
      const bool prev_flash_safe = gunkdong_autonomous_is_flash_safe();
      gunkdong_autonomous_set_handheld_lock(true, prev_flash_safe);
      gunkdong_twai_set_host_active(true);

      const IsotpConfig saved_isotp = gunkdong_isotp_get_config();
      if (!gunkdong_twai_is_enabled(CAN_BUS_PBUS) || gunkdong_twai_is_listen_only(CAN_BUS_PBUS)) {
        (void)gunkdong_twai_reconfig(CAN_BUS_PBUS, PBUS_DEFAULT_BITRATE, false, true);
      }

      auto parse_pn_pay = [](const uint8_t *pay, uint16_t len) -> uint32_t {
        if (!pay || len < 4U) return 0UL;
        bool pr = (len >= 6U);
        for (uint16_t i = 0U; pr && i < len; ++i) {
          if (pay[i] != 0U && (pay[i] < 0x20U || pay[i] > 0x7EU)) pr = false;
        }
        if (pr) {
          for (uint16_t i = 0U; i < len; ++i) {
            if (pay[i] >= '0' && pay[i] <= '9') {
              uint64_t v = 0ULL;
              uint8_t dg = 0U;
              while (i < len && pay[i] >= '0' && pay[i] <= '9') {
                v = v * 10ULL + (uint64_t)(pay[i] - '0');
                if (v > 0xFFFFFFFFULL) { dg = 0U; break; }
                ++dg; ++i;
              }
              if (dg >= 6U) return (uint32_t)v;
            }
          }
        }
        const uint32_t be = ((uint32_t)pay[0] << 24) | ((uint32_t)pay[1] << 16) |
                            ((uint32_t)pay[2] << 8)  | (uint32_t)pay[3];
        return (be >= 1000000UL && be <= 99999999UL) ? be : 0UL;
      };

      auto decode_my = [](const char *v17) -> uint16_t {
        char c = v17[9];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        if (c >= '1' && c <= '9') return (uint16_t)(2000U + (uint16_t)(c - '0'));
        if (c >= 'A' && c <= 'H') return (uint16_t)(2010U + (uint16_t)(c - 'A'));
        return 0U;
      };

      auto fast_1a = [](uint8_t bus, uint16_t tx_id, uint16_t rx_id, uint8_t did,
                        uint8_t *out_pay, uint16_t max_pay, uint16_t &out_len, uint32_t timeout_us) -> bool {
        out_len = 0U;
        IsotpConfig ic = {};
        ic.enabled        = true;
        ic.bus            = bus;
        ic.is_ext         = false;
        ic.tx_id          = tx_id;
        ic.rx_id          = rx_id;
        ic.rx_mask        = 0x7FFU;
        ic.pad_enable     = true;
        ic.pad_byte       = 0x00U;
        ic.fc_bs          = 0U;
        ic.fc_stmin       = 0U;
        ic.stmin_floor_us = (bus == CAN_BUS_PBUS) ? ISOTP_PBUS_DEFAULT_FLOOR_US : ISOTP_IBUS_DEFAULT_FLOOR_US;
        gunkdong_isotp_configure(ic);

        const uint8_t req_pdu[2] = { 0x1AU, did };
        if (!gunkdong_isotp_start_tx(req_pdu, 2U)) {
          return false;
        }
        const int64_t deadline = esp_timer_get_time() + (int64_t)timeout_us;
        while (esp_timer_get_time() < deadline) {
          GunkCanMsg msg;
          while (gunkdong_twai_rx_pop(msg)) {
            gunkdong_vehicle_on_can_rx(msg);
            (void)gunkdong_isotp_on_can_rx(msg);
          }
          gunkdong_isotp_service();
          IsotpRxPdu *rxp = nullptr;
          if (gunkdong_isotp_pop_rx(rxp) && rxp != nullptr) {
            bool ok = false;
            if (rxp->len >= 3U && rxp->data[0] == 0x5AU && rxp->data[1] == did) {
              const uint16_t plen = (uint16_t)(rxp->len - 2U);
              out_len = (plen <= max_pay) ? plen : max_pay;
              if (out_pay && out_len > 0U) memcpy(out_pay, &rxp->data[2], out_len);
              ok = true;
            } else if (rxp->len >= 3U && rxp->data[0] == 0x7FU && rxp->data[1] == 0x1AU) {
              gunkdong_isotp_release_rx();
              return false;
            }
            gunkdong_isotp_release_rx();
            if (ok) return true;
          }
          delayMicroseconds(120U);
        }
        gunkdong_isotp_abort_tx_clean();
        return false;
      };

      // Stage 1: Tight P-Bus 03_CIM burst (<25 ms on 500 kbps P-Bus)
      const int64_t t_s1 = esp_timer_get_time();
      uint8_t dbuf[48] = {};
      uint16_t dlen = 0U;

      if (fast_1a(CAN_BUS_PBUS, 0x245U, 0x645U, 0x90U, dbuf, sizeof(dbuf), dlen, 18000UL) && dlen >= 17U) {
        rsp.cim_online = 1U;
        for (uint8_t i = 0U; i < 17U; ++i) {
          const char c = (char)dbuf[i];
          rsp.vin[i] = ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')) ? c : 'X';
        }
        rsp.vin[17]    = '\0';
        rsp.model_year = decode_my(rsp.vin);
        if (strncmp(rsp.vin, "YSC", 3) == 0 || strncmp(rsp.vin, "1G6B", 4) == 0) {
          rsp.platform_code = 2U; // 9460 Cadillac BLS
        } else if (strncmp(rsp.vin, "YS3", 3) == 0) {
          rsp.platform_code = 1U; // 9440 Saab 9-3NG
        }
      }
      if (fast_1a(CAN_BUS_PBUS, 0x245U, 0x645U, 0xCBU, dbuf, sizeof(dbuf), dlen, 12000UL)) {
        rsp.cim_online                  = 1U;
        rsp.mods[GD_FMOD_CIM].hw_pn     = parse_pn_pay(dbuf, dlen);
      }
      if (fast_1a(CAN_BUS_PBUS, 0x245U, 0x645U, 0xC1U, dbuf, sizeof(dbuf), dlen, 12000UL)) {
        rsp.cim_online                  = 1U;
        rsp.mods[GD_FMOD_CIM].sw_pn     = parse_pn_pay(dbuf, dlen);
      }
      if (fast_1a(CAN_BUS_PBUS, 0x245U, 0x645U, 0x45U, dbuf, sizeof(dbuf), dlen, 10000UL)) {
        rsp.cim_online = 1U;
        for (uint16_t i = 0U; i < dlen; ++i) {
          if (dbuf[i] != 0U) { rsp.ign_on = 1U; rsp.key_valid = 1U; break; }
        }
      }
      if (fast_1a(CAN_BUS_PBUS, 0x245U, 0x645U, 0x10U, dbuf, sizeof(dbuf), dlen, 10000UL) && dlen >= 1U) {
        rsp.cim_online = 1U;
        if ((dbuf[0] & 0x01U) != 0U || (dlen >= 2U && (dbuf[1] & 0x0FU) != 0U)) rsp.ign_on = 1U;
      }
      if (rsp.cim_online != 0U) {
        rsp.status                   = GD_STATUS_OK;
        rsp.live_online_mask16      |= (1U << GD_FMOD_CIM);
        rsp.mods[GD_FMOD_CIM].flags |= GD_FMOD_FLG_ONLINE;

        const uint32_t sw = rsp.mods[GD_FMOD_CIM].sw_pn;
        const uint32_t hw = rsp.mods[GD_FMOD_CIM].hw_pn;
        if (sw == 12821667UL || hw == 12821667UL) {
          rsp.cim_era = 3U;
        } else if (rsp.model_year >= 2003U && rsp.model_year <= 2005U) {
          rsp.cim_era = 1U;
        } else if (sw == 12805099UL || sw == 12804200UL || sw == 12805566UL) {
          rsp.cim_era = 1U;
        } else if (hw != 0UL || sw != 0UL) {
          rsp.cim_era = 2U;
        }

        if (fast_1a(CAN_BUS_PBUS, 0x245U, 0x645U, 0xF7U, dbuf, sizeof(dbuf), dlen, 12000UL) &&
            dlen >= 16U && dbuf[0] == 'G' && dbuf[1] == 'K') {
          memcpy(rsp.cim_opt_f7, dbuf, 16U);
          rsp.live_gunked_mask16             |= (1U << GD_FMOD_CIM);
          rsp.mods[GD_FMOD_CIM].flags        |= (GD_FMOD_FLG_GUNKED | GD_FMOD_FLG_F7_VALID);
          rsp.mods[GD_FMOD_CIM].rev_and_opts  = (uint8_t)((3U << 5U) | ((dbuf[15] ^ dbuf[4] ^ dbuf[14]) & 0x1FU));
        }
        if (fast_1a(CAN_BUS_PBUS, 0x245U, 0x645U, 0xF8U, dbuf, sizeof(dbuf), dlen, 12000UL) &&
            dlen >= 24U && dbuf[0] == 'K' && dbuf[1] == 'G' && dbuf[2] == 1U) {
          const uint16_t stored_crc = (uint16_t)dbuf[22] | ((uint16_t)dbuf[23] << 8);
          if (stored_crc == gunkdong_crc16_ccitt(dbuf, 22U)) {
            memcpy(rsp.cim_reg_f8, dbuf, 24U);
            rsp.f8_valid = 1U;
          }
        }
      } else {
        rsp.status = GD_STATUS_ERR_TIMEOUT;
      }
      rsp.stage1_us = (uint32_t)(esp_timer_get_time() - t_s1);

      // Stage 2: Pipelined P+I-Bus Live Verification (~150-200 ms)
      if (rsp.cim_online != 0U && (req.flags & GD_FAST_SCAN_STAGE1_ONLY) == 0U) {
        const int64_t t_s2 = esp_timer_get_time();
        GunkDongTelemetryRsp tel = {};
        gunkdong_vehicle_fill_telemetry(tel);

        if (!gunkdong_twai_is_enabled(CAN_BUS_IBUS) || gunkdong_twai_is_listen_only(CAN_BUS_IBUS)) {
          (void)gunkdong_twai_reconfig(CAN_BUS_IBUS, IBUS_NORMAL_BITRATE, false, true);
        }
        if (!tel.ibus_active || (req.flags & GD_FAST_SCAN_FORCE_HVWU) != 0U) {
          gunkdong_swcan_hvwu_pulse(5U, 95U, 0x100U);
        } else if (gunkdong_swcan_get_mode() != SWCAN_MODE_NORMAL_33K) {
          gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, false);
        }

        struct FastSlotDef {
          uint8_t  idx;
          uint8_t  bus;
          uint16_t tx1;
          uint16_t rx1;
          uint16_t tx2;
          uint16_t rx2;
          uint32_t to_us;
        };
        static const FastSlotDef kFastSlots[9] = {
          { GD_FMOD_ECM, CAN_BUS_PBUS, 0x7E0U, 0x7E8U, 0U,     0U,     14000UL },
          { GD_FMOD_TCM, CAN_BUS_PBUS, 0x7E1U, 0x7E9U, 0U,     0U,     14000UL },
          { GD_FMOD_UEC, CAN_BUS_IBUS, 0x24FU, 0x64FU, 0U,     0U,     26000UL },
          { GD_FMOD_REC, CAN_BUS_IBUS, 0x249U, 0x649U, 0U,     0U,     26000UL },
          { GD_FMOD_ACC, CAN_BUS_IBUS, 0x245U, 0x645U, 0U,     0U,     26000UL },
          { GD_FMOD_BCM, CAN_BUS_IBUS, 0x242U, 0x642U, 0x241U, 0x641U, 24000UL },
          { GD_FMOD_MIU, CAN_BUS_IBUS, 0x246U, 0x646U, 0x247U, 0x647U, 24000UL },
          { GD_FMOD_DDM, CAN_BUS_IBUS, 0x243U, 0x643U, 0U,     0U,     22000UL },
          { GD_FMOD_PDM, CAN_BUS_IBUS, 0x248U, 0x648U, 0U,     0U,     22000UL },
        };

        for (uint8_t s = 0U; s < 9U; ++s) {
          const FastSlotDef &fs = kFastSlots[s];
          uint16_t utx = fs.tx1;
          uint16_t urx = fs.rx1;
          bool on = false;
          if (fast_1a(fs.bus, utx, urx, 0xCBU, dbuf, sizeof(dbuf), dlen, fs.to_us)) {
            on = true;
            rsp.mods[fs.idx].hw_pn = parse_pn_pay(dbuf, dlen);
          } else if (fs.tx2 != 0U && fast_1a(fs.bus, fs.tx2, fs.rx2, 0xCBU, dbuf, sizeof(dbuf), dlen, fs.to_us)) {
            utx = fs.tx2;
            urx = fs.rx2;
            on  = true;
            rsp.mods[fs.idx].hw_pn = parse_pn_pay(dbuf, dlen);
          }
          if (!on) continue;

          if (fast_1a(fs.bus, utx, urx, 0xC1U, dbuf, sizeof(dbuf), dlen, fs.to_us)) {
            rsp.mods[fs.idx].sw_pn = parse_pn_pay(dbuf, dlen);
          }
          rsp.live_online_mask16 |= (uint16_t)(1U << fs.idx);
          rsp.mods[fs.idx].flags |= GD_FMOD_FLG_ONLINE;

          if (fast_1a(fs.bus, utx, urx, 0xF7U, dbuf, sizeof(dbuf), dlen, fs.to_us) &&
              dlen >= 16U && dbuf[0] == 'G' && dbuf[1] == 'K') {
            rsp.live_gunked_mask16            |= (uint16_t)(1U << fs.idx);
            rsp.mods[fs.idx].flags            |= (GD_FMOD_FLG_GUNKED | GD_FMOD_FLG_F7_VALID);
            rsp.mods[fs.idx].rev_and_opts      = (uint8_t)((3U << 5U) | ((dbuf[15] ^ dbuf[4] ^ dbuf[14]) & 0x1FU));
          }
        }
        rsp.stage2_ran = 1U;
        rsp.stage2_us  = (uint32_t)(esp_timer_get_time() - t_s2);
      }

      gunkdong_isotp_configure(saved_isotp);
      gunkdong_autonomous_set_handheld_lock(prev_diag_lock, prev_flash_safe);
      send_cobs_packet(GD_RSP_FAST_CAR_SCAN, hdr.seq, &rsp, sizeof(rsp));
      break;
    }

    // ---- v3.0 Facelift (2007-2011 9440 & 9460) SW-CAN Cluster Info HUD ------
    case GD_CMD_CLUSTER_HUD_GET: {
      GdClusterHudCfg out{};
      gunkdong_cluster_hud_get_cfg(out);
      send_cobs_packet(GD_RSP_CLUSTER_HUD_CFG, hdr.seq, &out, sizeof(out));
      break;
    }

    case GD_CMD_CLUSTER_HUD_CFG: {
      if (hdr.payload_len < 4U || payload == nullptr) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GdClusterHudCfg cfg{};
      gunkdong_cluster_hud_get_cfg(cfg);
      const size_t n = (hdr.payload_len < sizeof(cfg)) ? hdr.payload_len : sizeof(cfg);
      memcpy(&cfg, payload, n);
      (void)gunkdong_cluster_hud_set_cfg(cfg, true);
      GdClusterHudCfg out{};
      gunkdong_cluster_hud_get_cfg(out);
      send_cobs_packet(GD_RSP_CLUSTER_HUD_CFG, hdr.seq, &out, sizeof(out));
      break;
    }

    case GD_CMD_RAW_FILTER_CFG: {
      if (hdr.payload_len < 4U || payload == nullptr) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GunkRawFilterCfgReq req = {};
      const size_t copy_n = (hdr.payload_len < sizeof(req)) ? hdr.payload_len : sizeof(req);
      memcpy(&req, payload, copy_n);
      if (req.flags == 0U) {
        gunkdong_cobs_disable_raw_stream();
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK, 0U);
        break;
      }
      if (s_active_sink == GD_COBS_SINK_BLE) {
        const uint16_t peer_mtu = gunkdong_ble_get_peer_mtu();
        if (peer_mtu < 247U) {
          gunkdong_cobs_disable_raw_stream();
          send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUSY, peer_mtu);
          break;
        }
      }
      if ((gdBlkxC6OwnsBus(CAN_BUS_PBUS) && (req.flags & GD_RAW_FLT_ENABLE_PBUS) != 0U) ||
          (gdBlkxC6OwnsBus(CAN_BUS_IBUS) && (req.flags & GD_RAW_FLT_ENABLE_IBUS) != 0U)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUSY);
        break;
      }
      uint8_t hz = (req.max_notif_hz == 0U) ? 16U : req.max_notif_hz;
      if (hz > 16U) hz = 16U; // Hard ceiling: <= 16 Hz raw (+ 4 Hz PIK <= 20 BLE notifications/sec)
      s_ble_raw_min_interval_us = 1000000UL / (uint32_t)hz;
      if (s_ble_raw_min_interval_us < 62500UL) s_ble_raw_min_interval_us = 62500UL;

      s_raw_filter_flags = req.flags;
      s_raw_filter_count = (req.id_count <= GD_RAW_FILTER_MAX_IDS) ? req.id_count : GD_RAW_FILTER_MAX_IDS;
      for (uint8_t i = 0U; i < s_raw_filter_count; ++i) {
        s_raw_filter_ids[i] = (uint16_t)(req.ids[i] & 0x7FFU);
      }
      s_ble_raw_batch_len     = 0U;
      s_ble_raw_has_diag      = false;
      s_raw_drops_since_flush = 0UL;
      s_stream_raw[CAN_BUS_PBUS] = ((req.flags & GD_RAW_FLT_ENABLE_PBUS) != 0U) && is_obd_car_power_ok();
      s_stream_raw[CAN_BUS_IBUS] = ((req.flags & GD_RAW_FLT_ENABLE_IBUS) != 0U) && is_obd_car_power_ok();
      send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_OK, hz);
      break;
    }

    default:
      send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
      break;
  }
}

} // namespace

void gunkdong_cobs_init() {
  if (s_cobs_tx_mtx == nullptr) {
    s_cobs_tx_mtx = xSemaphoreCreateMutex();
  }
  gunkdong_cobs_reset();
}

void gunkdong_cobs_reset() {
  if (s_cobs_tx_mtx != nullptr) { xSemaphoreTake(s_cobs_tx_mtx, portMAX_DELAY); }
  s_usb_tx_head = 0U;
  s_usb_tx_tail = 0U;
  s_usb_tx_used = 0U;
  if (s_cobs_tx_mtx != nullptr) { xSemaphoreGive(s_cobs_tx_mtx); }
  s_rx_enc_usb_len = 0;
  s_rx_enc_ble_len = 0;
  s_bench_override = false;
  gunkdong_cobs_disable_raw_stream();
  s_atz_match = 0;
  s_usb_zero_run = 0;
  s_usb_idle_handoff = false;
  s_usb_handoff_len = 0;
}

void gunkdong_cobs_clear_ble_rx() {
  s_rx_enc_ble_len = 0U;
}

void gunkdong_cobs_disable_raw_stream() {
  s_stream_raw[0]           = false;
  s_stream_raw[1]           = false;
  s_raw_filter_flags        = 0U;
  s_raw_filter_count        = 0U;
  s_ble_raw_min_interval_us = 62500UL;
  s_ble_raw_batch_len       = 0U;
  s_ble_raw_has_diag        = false;
  s_raw_drops_since_flush   = 0UL;
}

uint32_t gunkdong_cobs_get_raw_drop_count() {
  return __atomic_load_n(&s_raw_drops_total, __ATOMIC_RELAXED);
}

void gunkdong_cobs_reset_raw_drop_count() {
  __atomic_store_n(&s_raw_drops_total, 0UL, __ATOMIC_RELAXED);
  s_raw_drops_since_flush = 0UL;
}

void gunkdong_cobs_reset_pik_state() {
  s_pbus_alive_ms = 0U;
  s_ibus_alive_ms = 0U;
  s_last_pik_prx  = gunkdong_twai_get_rx_count(CAN_BUS_PBUS);
  s_last_pik_irx  = gunkdong_twai_get_rx_count(CAN_BUS_IBUS);
  s_last_pik_ptx  = gunkdong_twai_get_tx_count(CAN_BUS_PBUS);
  s_last_pik_itx  = gunkdong_twai_get_tx_count(CAN_BUS_IBUS);
  s_last_pik_krx  = gunkdong_kline_get_rx_count();
  s_last_pik_ktx  = gunkdong_kline_get_tx_count();
  gunkdong_cobs_reset_raw_drop_count();
}

bool gunkdong_cobs_take_idle_handoff(uint8_t *out_replay, size_t *out_len, size_t cap) {
  if (!s_usb_idle_handoff) {
    return false;
  }
  s_usb_idle_handoff = false;
  const size_t n = (s_usb_handoff_len <= cap) ? s_usb_handoff_len : 0U;
  if (out_replay != nullptr && n > 0U) {
    memcpy(out_replay, s_usb_handoff_buf, n);
  }
  if (out_len != nullptr) {
    *out_len = n;
  }
  s_usb_handoff_len = 0U;
  return true;
}

bool gunkdong_cobs_is_raw_streaming() {
  return s_stream_raw[0] || s_stream_raw[1];
}

bool gunkdong_cobs_process_encoded_frame(const uint8_t *enc, size_t enc_len, GdCobsSink sink) {
  if (enc == nullptr || enc_len < (sizeof(GunkCobsHdr) + 3U)) {
    return false;
  }
  const size_t dec_len = cobs_decode(enc, enc_len, s_dec_buf, sizeof(s_dec_buf));
  if (dec_len < (sizeof(GunkCobsHdr) + sizeof(uint16_t))) {
    return false;
  }

  GunkCobsHdr hdr;
  memcpy(&hdr, s_dec_buf, sizeof(hdr));
  if (hdr.magic0 != GD_COBS_MAGIC0 || hdr.magic1 != GD_COBS_MAGIC1 ||
      hdr.magic2 != GD_COBS_MAGIC2 || hdr.version != GD_COBS_VERSION) {
    return false;
  }
  if (dec_len != (sizeof(GunkCobsHdr) + hdr.payload_len + sizeof(uint16_t))) {
    return false;
  }

  s_active_sink = sink;
  const uint16_t rx_crc = (uint16_t)s_dec_buf[dec_len - 2U] |
                          ((uint16_t)s_dec_buf[dec_len - 1U] << 8);
  const uint16_t calc_crc = gunkdong_crc16_ccitt(s_dec_buf, (uint32_t)(dec_len - 2U));
  if (rx_crc != calc_crc) {
    send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_CRC);
    return false;
  }

  handle_decoded_command(hdr, &s_dec_buf[sizeof(GunkCobsHdr)]);
  return true;
}

bool gunkdong_cobs_feed_byte(uint8_t b, GdCobsSink sink) {
  if (sink == GD_COBS_SINK_USB) {
    // Watch for "\rATZ\r" cross-protocol hot-escape to ELM327 mode on USB
    static const char kAtzEsc[5] = {'\r', 'A', 'T', 'Z', '\r'};
    const char up = (b >= 'a' && b <= 'z') ? (char)(b - 32) : (char)b;
    if (up == kAtzEsc[s_atz_match]) {
      s_atz_match++;
      if (s_atz_match == 5U) {
        s_atz_match = 0;
        s_rx_enc_usb_len = 0;
        return true; // Trigger hot-switch to ELM327 ATZ
      }
    } else {
      s_atz_match = (up == '\r') ? 1U : 0U;
    }

    if (b == 0x00U) {
      if (s_rx_enc_usb_len > 0) {
        s_usb_zero_run = 0U;
        gunkdong_cobs_process_encoded_frame(s_rx_enc_usb, s_rx_enc_usb_len, GD_COBS_SINK_USB);
        s_rx_enc_usb_len = 0;
      } else if (!gunkdong_powerloss_is_armed()) {
        // 6+ consecutive 0x00 delimiters while idle between frames = clean Studio COM port release
        if (++s_usb_zero_run >= 6U) {
          s_usb_zero_run = 0U;
          s_atz_match = 0U;
          s_usb_handoff_len = 0U;
          s_usb_idle_handoff = true;
        }
      }
      return false;
    }
    s_usb_zero_run = 0U;
    if (s_rx_enc_usb_len < sizeof(s_rx_enc_usb)) {
      s_rx_enc_usb[s_rx_enc_usb_len++] = b;
    } else {
      s_rx_enc_usb_len = 0;
    }

    // Instant cross-protocol handoff if a non-COBS tool (J2534, GVRET, ELM327, SLCAN) writes
    // immediately after a COBS client closed the port without waiting for the 5s idle timeout.
    if (!gunkdong_powerloss_is_armed() && s_rx_enc_usb_len <= sizeof(s_usb_handoff_buf)) {
      if (s_rx_enc_usb_len == 2U &&
          ((s_rx_enc_usb[0] == 0xE7U && s_rx_enc_usb[1] == 0xE7U) ||
           (s_rx_enc_usb[0] == GD_J2534_MAGIC0 && s_rx_enc_usb[1] == GD_J2534_MAGIC1))) {
        memcpy(s_usb_handoff_buf, s_rx_enc_usb, 2U);
        s_usb_handoff_len = 2U;
        s_rx_enc_usb_len = 0U;
        s_atz_match = 0U;
        s_usb_idle_handoff = true;
        return false;
      }
      const bool has_cobs_sig = (s_rx_enc_usb_len >= 4U &&
                                 s_rx_enc_usb[1] == GD_COBS_MAGIC0 &&
                                 s_rx_enc_usb[2] == GD_COBS_MAGIC1 &&
                                 s_rx_enc_usb[3] == GD_COBS_MAGIC2);
      if (b == '\r' && s_rx_enc_usb_len >= 2U && !has_cobs_sig &&
          s_rx_enc_usb[1] != GD_COBS_MAGIC0) {
        memcpy(s_usb_handoff_buf, s_rx_enc_usb, s_rx_enc_usb_len);
        s_usb_handoff_len = s_rx_enc_usb_len;
        s_rx_enc_usb_len = 0U;
        s_atz_match = 0U;
        s_usb_idle_handoff = true;
        return false;
      }
    }
    return false;
  }

  // BLE COBS stream
  if (b == 0x00U) {
    if (s_rx_enc_ble_len > 0) {
      gunkdong_cobs_process_encoded_frame(s_rx_enc_ble, s_rx_enc_ble_len, GD_COBS_SINK_BLE);
      s_rx_enc_ble_len = 0;
    }
    return false;
  }
  if (s_rx_enc_ble_len < sizeof(s_rx_enc_ble)) {
    s_rx_enc_ble[s_rx_enc_ble_len++] = b;
  } else {
    s_rx_enc_ble_len = 0;
  }
  return false;
}

void gunkdong_cobs_on_can_rx(const GunkCanMsg &msg) {
  const bool consumed_isotp = gdBlkxC6OwnsBus(msg.bus) ? true : gunkdong_isotp_on_can_rx(msg);
  if (s_active_sink == GD_COBS_SINK_BLE && !gunkdong_ble_cobs_peer_authorized()) {
    return;
  }
  if (msg.bus >= CAN_BUS_COUNT || !s_stream_raw[msg.bus] || consumed_isotp) {
    return;
  }

  GunkRawCanFrame rf;
  rf.bus = msg.bus;
  rf.flags = (uint8_t)((msg.extd ? 0x01U : 0x00U) | (msg.rtr ? 0x02U : 0x00U));
  rf.dlc = msg.dlc;
  rf.reserved = 0;
  rf.can_id = msg.id;
  rf.timestamp_us = msg.timestamp_us;
  memcpy(rf.data, msg.data, 8);

  if (s_active_sink == GD_COBS_SINK_BLE) {
    if (!ble_raw_whitelist_admits(msg)) {
      __atomic_fetch_add(&s_raw_drops_total, 1UL, __ATOMIC_RELAXED);
      s_raw_drops_since_flush++;
      return;
    }
    const uint8_t batch_cap = ble_raw_max_batch_frames();
    if (s_ble_raw_batch_len > batch_cap) {
      const uint8_t trimmed = (uint8_t)(s_ble_raw_batch_len - batch_cap);
      s_ble_raw_batch_len = batch_cap;
      __atomic_fetch_add(&s_raw_drops_total, (uint32_t)trimmed, __ATOMIC_RELAXED);
      s_raw_drops_since_flush += trimmed;
    }
    const bool is_diag = is_diag_reply_can_id(msg.id, msg.extd);
    if (is_diag) {
      if (s_ble_raw_batch_len >= batch_cap) {
        // Evict oldest non-diagnostic broadcast frame first; if all slots are diag, evict oldest slot 0
        // so notification rate stays strictly bounded (>= 25 ms spacing) inside gunkdong_cobs_service().
        int evict_idx = 0;
        for (uint8_t i = 0U; i < s_ble_raw_batch_len; ++i) {
          if (!is_diag_reply_can_id(s_ble_raw_batch[i].can_id, (s_ble_raw_batch[i].flags & 0x01U) != 0U)) {
            evict_idx = (int)i;
            break;
          }
        }
        for (uint8_t j = (uint8_t)evict_idx; j + 1U < s_ble_raw_batch_len; ++j) {
          s_ble_raw_batch[j] = s_ble_raw_batch[j + 1U];
        }
        s_ble_raw_batch[s_ble_raw_batch_len - 1U] = rf;
        __atomic_fetch_add(&s_raw_drops_total, 1UL, __ATOMIC_RELAXED);
        s_raw_drops_since_flush++;
      } else {
        s_ble_raw_batch[s_ble_raw_batch_len++] = rf;
      }
      s_ble_raw_has_diag = true;
      gunkdong_led_pulse_rx();
      return;
    }

    // Coalesce broadcast gauge frame in-place (keep latest frame per bus + CAN ID)
    for (uint8_t i = 0U; i < s_ble_raw_batch_len; ++i) {
      if (s_ble_raw_batch[i].bus == rf.bus &&
          s_ble_raw_batch[i].can_id == rf.can_id &&
          s_ble_raw_batch[i].flags == rf.flags &&
          !is_diag_reply_can_id(s_ble_raw_batch[i].can_id, (s_ble_raw_batch[i].flags & 0x01U) != 0U)) {
        s_ble_raw_batch[i] = rf;
        __atomic_fetch_add(&s_raw_drops_total, 1UL, __ATOMIC_RELAXED);
        s_raw_drops_since_flush++;
        return;
      }
    }
    if (s_ble_raw_batch_len < batch_cap) {
      s_ble_raw_batch[s_ble_raw_batch_len++] = rf;
      gunkdong_led_pulse_rx();
    } else {
      __atomic_fetch_add(&s_raw_drops_total, 1UL, __ATOMIC_RELAXED);
      s_raw_drops_since_flush++;
    }
    return;
  }

  // Wired USB-C COBS raw forwarding
  if (s_usb_tx_used > 0U && s_cobs_tx_mtx != nullptr && xSemaphoreTake(s_cobs_tx_mtx, 0) == pdTRUE) {
    pump_usb_tx_q_locked();
    xSemaphoreGive(s_cobs_tx_mtx);
  }
  const bool tier2_diag =
      (!msg.extd) &&
      (msg.id == 0x060U || msg.id == 0x090U ||
       (msg.id >= 0x100U && msg.id <= 0x102U) ||
       (msg.id >= 0x140U && msg.id <= 0x16FU) ||
       (msg.id >= 0x200U && msg.id <= 0x27FU) ||
       msg.id == 0x380U ||
       msg.id == 0x480U || msg.id == 0x488U ||
       (msg.id >= 0x540U && msg.id <= 0x55FU) ||
       (msg.id >= 0x5E0U && msg.id <= 0x5FFU) ||
       (msg.id >= 0x640U && msg.id <= 0x65FU) ||
       (msg.id >= 0x7D0U && msg.id <= 0x7FFU));
  const size_t min_free = tier2_diag ? 6144U : 10240U;
  if ((USB_TX_Q_CAP - s_usb_tx_used) < min_free) {
    return;
  }
  send_cobs_packet(GD_EVT_RAW_CAN_RX, s_evt_seq++, &rf, sizeof(rf));
  gunkdong_led_pulse_rx();
}

void gunkdong_cobs_service() {
  if (!is_obd_car_power_ok() && (s_stream_raw[0] || s_stream_raw[1])) {
    gunkdong_cobs_disable_raw_stream();
    (void)gunkdong_twai_reconfig(CAN_BUS_PBUS, PBUS_DEFAULT_BITRATE, true, false);
    (void)gunkdong_twai_reconfig(CAN_BUS_IBUS, IBUS_NORMAL_BITRATE, true, false);
    gunkdong_swcan_set_mode(SWCAN_MODE_SLEEP, false);
  }
  if (s_usb_tx_used > 0U && s_cobs_tx_mtx != nullptr && xSemaphoreTake(s_cobs_tx_mtx, 0) == pdTRUE) {
    pump_usb_tx_q_locked();
    xSemaphoreGive(s_cobs_tx_mtx);
  }
  gunkdong_fw_ota_service();
  if (!gdBlkxC6OwnsBus(CAN_BUS_PBUS) && !gdBlkxC6OwnsBus(CAN_BUS_IBUS)) {
    gunkdong_isotp_service();
  }

  bool tx_done_evt = false;
  const bool tx_ok = gunkdong_isotp_tx_succeeded(&tx_done_evt);
  if (tx_done_evt) {
    GunkStatusRsp done_rsp;
    done_rsp.orig_cmd = GD_CMD_ISOTP_TX;
    if (tx_ok) {
      done_rsp.status = GD_STATUS_OK;
      done_rsp.detail = 0;
    } else {
      const IsotpTxError ierr = gunkdong_isotp_get_last_tx_error();
      done_rsp.status = (ierr == ISOTP_TX_ERR_BUS_OFF) ? GD_STATUS_ERR_BUS_OFF
                      : (ierr == ISOTP_TX_ERR_CF_NO_ACK || ierr == ISOTP_TX_ERR_NO_ACK) ? GD_STATUS_ERR_CAN_TX
                      : GD_STATUS_ERR_TIMEOUT;
      done_rsp.detail = (uint16_t)ierr;
    }
    send_cobs_packet(GD_EVT_ISOTP_DONE, s_evt_seq++, &done_rsp, sizeof(done_rsp));
  }

  // Emit reassembled ISO-TP RX PDUs (up to 4,128 bytes) & feed Power-Loss Engine
  IsotpRxPdu *rx_pdu = nullptr;
  while (gunkdong_isotp_pop_rx(rx_pdu) && rx_pdu != nullptr) {
    gunkdong_powerloss_on_isotp_rx(rx_pdu->bus, rx_pdu->rx_id, rx_pdu->data, rx_pdu->len);

    static uint8_t s_isotp_evt_buf[sizeof(GunkIsotpPduHdr) + GD_ISOTP_MAX_LEN];
    GunkIsotpPduHdr ph;
    ph.bus = rx_pdu->bus;
    ph.flags = rx_pdu->is_ext ? 0x01U : 0x00U;
    ph.can_id = rx_pdu->rx_id;
    ph.pdu_len = rx_pdu->len;
    memcpy(s_isotp_evt_buf, &ph, sizeof(ph));
    memcpy(&s_isotp_evt_buf[sizeof(ph)], rx_pdu->data, rx_pdu->len);
    send_cobs_packet(GD_EVT_ISOTP_RX, s_evt_seq++, s_isotp_evt_buf,
                     (uint16_t)(sizeof(ph) + rx_pdu->len));
    gunkdong_led_pulse_rx();
    gunkdong_isotp_release_rx();
  }

  if (gunkdong_kline_available() > 0) {
    uint8_t kbuf[sizeof(GunkKlineDataHdr) + 256U];
    const size_t n = gunkdong_kline_rx_read(&kbuf[sizeof(GunkKlineDataHdr)], 256U, 0U, 5U);
    if (n > 0) {
      gunkdong_led_pulse_rx();
      const uint8_t kpin = gunkdong_kline_get_active_pin();
      gunkdong_vehicle_on_kline_rx(kpin, &kbuf[sizeof(GunkKlineDataHdr)], n);
      GunkKlineDataHdr kh = {kpin, 0, 0, (uint16_t)n};
      memcpy(kbuf, &kh, sizeof(kh));
      send_cobs_packet(GD_EVT_KLINE_RX, s_evt_seq++, kbuf, (uint16_t)(sizeof(kh) + n));
    }
  }

  // Flush BLE Coalesced Raw CAN Batch (immediate for diagnostic replies, token-bucketed <= 20 notif/s for gauges)
  if (s_ble_raw_batch_len > 0U) {
    if (s_active_sink != GD_COBS_SINK_BLE || !gunkdong_ble_is_cobs_connected() ||
        !gunkdong_ble_cobs_peer_authorized()) {
      s_ble_raw_batch_len     = 0U;
      s_ble_raw_has_diag      = false;
      s_raw_drops_since_flush = 0UL;
    } else {
      const uint32_t now_us = (uint32_t)esp_timer_get_time();
      const uint32_t elapsed_us = (uint32_t)(now_us - s_last_ble_raw_flush_us);
      if ((s_ble_raw_has_diag && elapsed_us >= 25000UL) ||
          elapsed_us >= s_ble_raw_min_interval_us) {
        const uint8_t batch_cap = ble_raw_max_batch_frames();
        const uint8_t send_cnt = (s_ble_raw_batch_len <= batch_cap) ? s_ble_raw_batch_len : batch_cap;
        if (s_ble_raw_batch_len > send_cnt) {
          const uint8_t dropped_over = (uint8_t)(s_ble_raw_batch_len - send_cnt);
          __atomic_fetch_add(&s_raw_drops_total, (uint32_t)dropped_over, __ATOMIC_RELAXED);
          s_raw_drops_since_flush += dropped_over;
        }
        GunkRawCanBatchHdr bh;
        bh.count = send_cnt;
        bh.dropped_since_last = (s_raw_drops_since_flush > 255UL) ? 255U : (uint8_t)s_raw_drops_since_flush;
        const size_t pay_bytes = (size_t)send_cnt * sizeof(GunkRawCanFrame);
        memcpy(s_ble_batch_tx_buf, &bh, sizeof(bh));
        memcpy(&s_ble_batch_tx_buf[sizeof(bh)], s_ble_raw_batch, pay_bytes);
        send_cobs_packet_to(GD_COBS_SINK_BLE, GD_EVT_RAW_CAN_BATCH, s_evt_seq++,
                            s_ble_batch_tx_buf, (uint16_t)(sizeof(bh) + pay_bytes));
        s_ble_raw_batch_len     = 0U;
        s_ble_raw_has_diag      = false;
        s_raw_drops_since_flush = 0UL;
        s_last_ble_raw_flush_us = now_us;
      }
    }
  }

  // Emit 4 Hz (250 ms) Compact P/I/K + s_vbat_cached_mv Heartbeat (12 B payload = 24 B wire = 96 B/s < 100 B/s)
  const uint32_t now_hb_ms = millis();
  if ((uint32_t)(now_hb_ms - s_last_pik_hb_ms) >= 250UL && !gunkdong_fw_ota_is_active()) {
    s_last_pik_hb_ms = now_hb_ms;
    const bool ble_ready = (s_active_sink == GD_COBS_SINK_BLE) &&
                           gunkdong_ble_is_cobs_connected() &&
                           gunkdong_ble_cobs_peer_authorized();
    const bool usb_ready = (s_active_sink == GD_COBS_SINK_USB) &&
                           gunkdong_is_usb_host_attached();
    if (ble_ready || usb_ready) {
      const uint32_t prx = gunkdong_twai_get_rx_count(CAN_BUS_PBUS);
      const uint32_t irx = gunkdong_twai_get_rx_count(CAN_BUS_IBUS);
      const uint32_t ptx = gunkdong_twai_get_tx_count(CAN_BUS_PBUS);
      const uint32_t itx = gunkdong_twai_get_tx_count(CAN_BUS_IBUS);
      const uint32_t krx = gunkdong_kline_get_rx_count();
      const uint32_t ktx = gunkdong_kline_get_tx_count();

      uint8_t act = 0U;
      if (prx > s_last_pik_prx) {
        act |= GD_PIK_ACT_PBUS_RX;
        s_pbus_alive_ms = (now_hb_ms != 0U) ? now_hb_ms : 1U;
      }
      if (irx > s_last_pik_irx) {
        act |= GD_PIK_ACT_IBUS_RX;
        s_ibus_alive_ms = (now_hb_ms != 0U) ? now_hb_ms : 1U;
      }
      if (krx > s_last_pik_krx) { act |= GD_PIK_ACT_KLINE_RX; }
      if (ptx > s_last_pik_ptx) { act |= GD_PIK_ACT_PBUS_TX; }
      if (itx > s_last_pik_itx) { act |= GD_PIK_ACT_IBUS_TX; }
      if (ktx > s_last_pik_ktx) { act |= GD_PIK_ACT_KLINE_TX; }
      if (s_pbus_alive_ms != 0U && (uint32_t)(now_hb_ms - s_pbus_alive_ms) <= 1250UL) {
        act |= GD_PIK_ACT_PBUS_ALIVE;
      }
      if (s_ibus_alive_ms != 0U && (uint32_t)(now_hb_ms - s_ibus_alive_ms) <= 1250UL) {
        act |= GD_PIK_ACT_IBUS_ALIVE;
      }

      s_last_pik_prx = prx;
      s_last_pik_irx = irx;
      s_last_pik_ptx = ptx;
      s_last_pik_itx = itx;
      s_last_pik_krx = krx;
      s_last_pik_ktx = ktx;

      uint8_t hbf = gdBlkxC6HbFlags();
      if (gunkdong_vehicle_is_bus_awake() ||
          ((act & (GD_PIK_ACT_PBUS_ALIVE | GD_PIK_ACT_IBUS_ALIVE)) != 0U)) {
        hbf |= GD_HB_FLG_BUS_AWAKE;
      }
      if (gunkdong_powerloss_is_recovery_pending())   { hbf |= GD_HB_FLG_RECOVERY_PENDING; }
      if (gunkdong_powerloss_is_session_held_alive()) { hbf |= GD_HB_FLG_SESSION_HELD_ALIVE; }
      if (gunkdong_powerloss_is_armed())              { hbf |= GD_HB_FLG_JOB_ARMED; }
      if (gunkdong_ble_is_connected())                { hbf |= GD_HB_FLG_BLE_CONNECTED; }

      GunkPikHeartbeatEvt hb = {};
      hb.vbat_mv        = gunkdong_get_cached_vbat_mv(nullptr);
      hb.act_mask       = act;
      hb.hb_flags       = hbf;
      hb.pbus_rx_cnt16  = (uint16_t)(prx & 0xFFFFU);
      hb.ibus_rx_cnt16  = (uint16_t)(irx & 0xFFFFU);
      hb.pbus_tx_cnt8   = (uint8_t)(ptx & 0xFFU);
      hb.ibus_tx_cnt8   = (uint8_t)(itx & 0xFFU);
      hb.kline_cnt8     = (uint8_t)((krx + ktx) & 0xFFU);
      hb.raw_drops_cnt8 = (uint8_t)(gunkdong_cobs_get_raw_drop_count() & 0xFFU);

      send_cobs_packet(GD_EVT_PIK_HEARTBEAT, s_evt_seq++, &hb, sizeof(hb));
    }
  }
}

bool gunkdong_cobs_is_host_link_up() {
  if (s_active_sink == GD_COBS_SINK_BLE) {
    return gunkdong_ble_is_cobs_connected();
  }
  return gunkdong_is_usb_host_attached();
}

bool gunkdong_cobs_send_packet(uint8_t cmd, uint8_t seq, const void *payload, uint16_t payload_len) {
  if (s_active_sink == GD_COBS_SINK_BLE && !gunkdong_ble_is_cobs_connected()) {
    return false;
  }
  if ((sizeof(GunkCobsHdr) + payload_len + sizeof(uint16_t)) > sizeof(s_tx_raw)) {
    return false;
  }
  send_cobs_packet(cmd, seq, payload, payload_len);
  return true;
}
