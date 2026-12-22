/*
 * GunkDong(TM) v1.0 - Clean-Room Native COBS Protocol Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_proto_cobs.h"
#include "gunkdong_pins.h"
#include "gunkdong_attest.h"
#include "gunkdong_isotp.h"
#include "gunkdong_kline.h"
#include <string.h>

namespace {

static constexpr size_t MAX_DECODED_FRAME = sizeof(GunkCobsHdr) + sizeof(GunkIsotpPduHdr) + GD_ISOTP_MAX_LEN + 16U;
static constexpr size_t MAX_ENCODED_FRAME = MAX_DECODED_FRAME + (MAX_DECODED_FRAME / 254U) + 8U;

uint8_t  s_rx_enc[MAX_ENCODED_FRAME];
size_t   s_rx_enc_len = 0;
uint8_t  s_dec_buf[MAX_DECODED_FRAME];
uint8_t  s_tx_raw[MAX_DECODED_FRAME];
uint8_t  s_tx_enc[MAX_ENCODED_FRAME + 2U];

bool     s_stream_raw[CAN_BUS_COUNT] = {false, false};
uint8_t  s_evt_seq = 0;
uint8_t  s_atz_match = 0;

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

void send_cobs_packet(uint8_t cmd, uint8_t seq, const void *payload, uint16_t payload_len) {
  const size_t raw_len = sizeof(GunkCobsHdr) + payload_len + sizeof(uint16_t);
  if (raw_len > sizeof(s_tx_raw)) {
    return;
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
  Serial.write(s_tx_enc, enc_len + 1U);
}

void send_status_rsp(uint8_t seq, uint8_t orig_cmd, uint8_t status, uint16_t detail = 0) {
  GunkStatusRsp rsp;
  rsp.orig_cmd = orig_cmd;
  rsp.status = status;
  rsp.detail = detail;
  send_cobs_packet(GD_RSP_STATUS, seq, &rsp, sizeof(rsp));
}

void handle_decoded_command(const GunkCobsHdr &hdr, const uint8_t *payload) {
  switch (hdr.cmd) {
    case GD_CMD_PING: {
      send_cobs_packet(GD_RSP_PONG, hdr.seq, payload, hdr.payload_len);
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
                      GD_CAP_SWCAN_HVWU | GD_CAP_ISOTP_HW;
      if (gunkdong_kline_is_populated(7U, true)) caps |= GD_CAP_KLINE7_POP;
      if (gunkdong_kline_is_populated(8U, true)) caps |= GD_CAP_KLINE8_POP;
      if (adc_pop) caps |= GD_CAP_VBAT_ADC_POP;
      if (gunkdong_is_official()) caps |= GD_CAP_OFFICIAL_HW;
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
      s_stream_raw[req.bus] = (req.stream_raw != 0);
      const uint32_t br = (req.bitrate != 0) ? req.bitrate : gunkdong_twai_get_bitrate(req.bus);
      const bool ok1 = gunkdong_twai_reconfig(req.bus, br, req.listen_only != 0, req.enable != 0);
      const bool ok2 = gunkdong_twai_set_filter(req.bus, req.filter_id, req.filter_mask, req.filter_ext != 0);
      send_status_rsp(hdr.seq, hdr.cmd, (ok1 && ok2) ? GD_STATUS_OK : GD_STATUS_ERR_BAD_ARG);
      break;
    }

    case GD_CMD_SWCAN_MODE: {
      if (hdr.payload_len < sizeof(GunkSwcanModeReq)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GunkSwcanModeReq req;
      memcpy(&req, payload, sizeof(req));
      if (req.run_hvwu_pulse != 0) {
        const bool ok = gunkdong_swcan_hvwu_pulse(req.wake_can_id, req.pulse_ms, req.settle_ms);
        send_status_rsp(hdr.seq, hdr.cmd, ok ? GD_STATUS_OK : GD_STATUS_ERR_CAN_TX);
      } else if (req.mode <= 3U) {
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
      GunkRawCanFrame f;
      memcpy(&f, payload, sizeof(f));
      const bool extd = (f.flags & 0x01U) != 0;
      const bool rtr  = (f.flags & 0x02U) != 0;
      const bool ok = gunkdong_twai_tx(f.bus, f.can_id, extd, rtr, f.data, f.dlc, 25);
      send_status_rsp(hdr.seq, hdr.cmd, ok ? GD_STATUS_OK : GD_STATUS_ERR_CAN_TX);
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
      IsotpConfig icfg;
      memset(&icfg, 0, sizeof(icfg));
      icfg.enabled = (req.enable != 0);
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
      if (ph.pdu_len == 0 || ph.pdu_len > GD_ISOTP_MAX_LEN ||
          hdr.payload_len < (sizeof(GunkIsotpPduHdr) + ph.pdu_len)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      if (gunkdong_isotp_tx_busy()) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BUSY);
        break;
      }
      // Allow per-request bus/tx_id override if configured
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
      const bool started = gunkdong_isotp_start_tx(pdu_bytes, ph.pdu_len);
      send_status_rsp(hdr.seq, hdr.cmd, started ? GD_STATUS_OK : GD_STATUS_ERR_CAN_TX, ph.pdu_len);
      break;
    }

    case GD_CMD_KLINE_CFG: {
      if (hdr.payload_len < sizeof(GunkKlineCfgReq)) {
        send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
        break;
      }
      GunkKlineCfgReq req;
      memcpy(&req, payload, sizeof(req));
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
        const KlineStatus ks = gunkdong_kline_select_pin(target_pin, gunkdong_kline_get_baud(), 5000U, true, false);
        if (ks == KLINE_ERR_UNPOPULATED) {
          send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_KLINE_UNPOPULATED, target_pin);
          break;
        } else if (ks != KLINE_OK) {
          send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG, target_pin);
          break;
        }
      }

      const uint8_t *tx_bytes = &payload[sizeof(GunkKlineDataHdr)];
      const size_t n_sent = gunkdong_kline_tx_bytes(tx_bytes, kh.data_len);
      send_status_rsp(hdr.seq, hdr.cmd, (n_sent == kh.data_len) ? GD_STATUS_OK : GD_STATUS_ERR_TIMEOUT, (uint16_t)n_sent);

      if ((kh.flags & 0x01U) != 0 && kh.timeout_ms > 0) {
        uint8_t rx_pkt[sizeof(GunkKlineDataHdr) + 280U];
        const size_t n_rx = gunkdong_kline_rx_read(&rx_pkt[sizeof(GunkKlineDataHdr)], 280U, kh.timeout_ms, 25U);
        if (n_rx > 0) {
          GunkKlineDataHdr rxh = {target_pin, 0, 0, (uint16_t)n_rx};
          memcpy(rx_pkt, &rxh, sizeof(rxh));
          send_cobs_packet(GD_EVT_KLINE_RX, s_evt_seq++, rx_pkt, (uint16_t)(sizeof(rxh) + n_rx));
        }
      }
      break;
    }

    default:
      send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_BAD_ARG);
      break;
  }
}

} // namespace

void gunkdong_cobs_init() {
  gunkdong_cobs_reset();
}

void gunkdong_cobs_reset() {
  s_rx_enc_len = 0;
  s_stream_raw[0] = false;
  s_stream_raw[1] = false;
  s_atz_match = 0;
}

bool gunkdong_cobs_process_encoded_frame(const uint8_t *enc, size_t enc_len) {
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

  const uint16_t rx_crc = (uint16_t)s_dec_buf[dec_len - 2U] |
                          ((uint16_t)s_dec_buf[dec_len - 1U] << 8);
  const uint16_t calc_crc = gunkdong_crc16_ccitt(s_dec_buf, dec_len - 2U);
  if (rx_crc != calc_crc) {
    send_status_rsp(hdr.seq, hdr.cmd, GD_STATUS_ERR_CRC);
    return false;
  }

  handle_decoded_command(hdr, &s_dec_buf[sizeof(GunkCobsHdr)]);
  return true;
}

bool gunkdong_cobs_feed_byte(uint8_t b) {
  // Watch for "\rATZ\r" cross-protocol hot-escape to ELM327 mode
  static const char kAtzEsc[5] = {'\r', 'A', 'T', 'Z', '\r'};
  const char up = (b >= 'a' && b <= 'z') ? (char)(b - 32) : (char)b;
  if (up == kAtzEsc[s_atz_match]) {
    s_atz_match++;
    if (s_atz_match == 5U) {
      s_atz_match = 0;
      s_rx_enc_len = 0;
      return true; // Trigger hot-switch to ELM327 ATZ
    }
  } else {
    s_atz_match = (up == '\r') ? 1U : 0U;
  }

  if (b == 0x00U) {
    if (s_rx_enc_len > 0) {
      gunkdong_cobs_process_encoded_frame(s_rx_enc, s_rx_enc_len);
      s_rx_enc_len = 0;
    }
    return false;
  }

  if (s_rx_enc_len < sizeof(s_rx_enc)) {
    s_rx_enc[s_rx_enc_len++] = b;
  } else {
    s_rx_enc_len = 0; // Overflow recovery until next 0x00 delimiter
  }
  return false;
}

void gunkdong_cobs_on_can_rx(const GunkCanMsg &msg) {
  const bool consumed_isotp = gunkdong_isotp_on_can_rx(msg);
  if (msg.bus < CAN_BUS_COUNT && s_stream_raw[msg.bus] && !consumed_isotp) {
    GunkRawCanFrame rf;
    rf.bus = msg.bus;
    rf.flags = (uint8_t)((msg.extd ? 0x01U : 0x00U) | (msg.rtr ? 0x02U : 0x00U));
    rf.dlc = msg.dlc;
    rf.reserved = 0;
    rf.can_id = msg.id;
    rf.timestamp_us = msg.timestamp_us;
    memcpy(rf.data, msg.data, 8);
    send_cobs_packet(GD_EVT_RAW_CAN_RX, s_evt_seq++, &rf, sizeof(rf));
  }
}

void gunkdong_cobs_service() {
  gunkdong_isotp_service();

  // Emit asynchronous ISO-TP TX completion notification
  bool tx_done_evt = false;
  const bool tx_ok = gunkdong_isotp_tx_succeeded(&tx_done_evt);
  if (tx_done_evt) {
    GunkStatusRsp done_rsp;
    done_rsp.orig_cmd = GD_CMD_ISOTP_TX;
    done_rsp.status = tx_ok ? GD_STATUS_OK : GD_STATUS_ERR_TIMEOUT;
    done_rsp.detail = 0;
    send_cobs_packet(GD_EVT_ISOTP_DONE, s_evt_seq++, &done_rsp, sizeof(done_rsp));
  }

  // Emit reassembled ISO-TP RX PDUs (up to 4,095 bytes)
  IsotpRxPdu *rx_pdu = nullptr;
  if (gunkdong_isotp_pop_rx(rx_pdu) && rx_pdu != nullptr) {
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
    gunkdong_isotp_release_rx();
  }

  // Forward asynchronous K-Line bytes when raw UART passthrough is active
  if (gunkdong_kline_available() > 0) {
    uint8_t kbuf[sizeof(GunkKlineDataHdr) + 256U];
    const size_t n = gunkdong_kline_rx_read(&kbuf[sizeof(GunkKlineDataHdr)], 256U, 0U, 5U);
    if (n > 0) {
      GunkKlineDataHdr kh = {gunkdong_kline_get_active_pin(), 0, 0, (uint16_t)n};
      memcpy(kbuf, &kh, sizeof(kh));
      send_cobs_packet(GD_EVT_KLINE_RX, s_evt_seq++, kbuf, (uint16_t)(sizeof(kh) + n));
    }
  }
}
