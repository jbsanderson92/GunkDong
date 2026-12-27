/*
 * GunkDong(TM) v2.0 - SAE J2534-1 (04.04) + GM J2534-2 PassThru Binary RPC Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_j2534.h"
#include "gunkdong_pins.h"
#include "gunkdong_isotp.h"
#include "gunkdong_kline.h"
#include "gunkdong_led.h"
#include "esp_timer.h"
#include <string.h>
#include <stdio.h>

namespace {

// SAE J2534-1 (04.04) + J2534-2 Protocol IDs
static constexpr uint32_t J2534_PROTO_ISO9141        = 3UL;
static constexpr uint32_t J2534_PROTO_ISO14230       = 4UL;
static constexpr uint32_t J2534_PROTO_CAN            = 5UL;
static constexpr uint32_t J2534_PROTO_ISO15765       = 6UL;
static constexpr uint32_t J2534_PROTO_CAN_PS         = 0x8004UL; // Also GM SW_CAN_PS
static constexpr uint32_t J2534_PROTO_SW_CAN_PS      = 0x8004UL;
static constexpr uint32_t J2534_PROTO_SW_ISO15765_PS = 0x8005UL;
static constexpr uint32_t J2534_PROTO_ISO9141_PS     = 0x8006UL;
static constexpr uint32_t J2534_PROTO_ISO14230_PS    = 0x8007UL;

// SAE J2534 Error Codes
static constexpr int32_t J2534_STATUS_NOERROR          = 0x00;
static constexpr int32_t J2534_ERR_NOT_SUPPORTED       = 0x01;
static constexpr int32_t J2534_ERR_INVALID_CHANNEL_ID  = 0x02;
static constexpr int32_t J2534_ERR_INVALID_PROTOCOL_ID = 0x03;
static constexpr int32_t J2534_ERR_NULL_PARAMETER      = 0x04;
static constexpr int32_t J2534_ERR_INVALID_IOCTL_VALUE = 0x05;
static constexpr int32_t J2534_ERR_FAILED              = 0x07;
static constexpr int32_t J2534_ERR_TIMEOUT             = 0x09;
static constexpr int32_t J2534_ERR_INVALID_MSG         = 0x0A;
static constexpr int32_t J2534_ERR_EXCEEDED_LIMIT      = 0x0C;
static constexpr int32_t J2534_ERR_INVALID_FILTER_ID   = 0x0D;
static constexpr int32_t J2534_ERR_BUFFER_EMPTY        = 0x10;
static constexpr int32_t J2534_ERR_INVALID_MSG_ID      = 0x13;

// SAE J2534 Flags & IOCTLs
static constexpr uint32_t J2534_FLG_CAN_29BIT_ID        = 0x00000100UL;
static constexpr uint32_t J2534_FLG_ISO9141_NO_CHECKSUM = 0x00000200UL;
static constexpr uint32_t J2534_FLG_ISO15765_FRAME_PAD  = 0x00000040UL;
static constexpr uint32_t J2534_FLG_SW_CAN_HV_TX        = 0x00000400UL;
static constexpr uint32_t J2534_FLG_SW_CAN_HV_TX_ALT    = 0x00008000UL;
static constexpr uint32_t J2534_RX_TX_MSG_TYPE          = 0x00000001UL;
static constexpr uint32_t J2534_RX_START_OF_MESSAGE     = 0x00000002UL;

static constexpr uint32_t IOCTL_GET_CONFIG              = 0x01UL;
static constexpr uint32_t IOCTL_SET_CONFIG              = 0x02UL;
static constexpr uint32_t IOCTL_READ_VBATT              = 0x03UL;
static constexpr uint32_t IOCTL_FIVE_BAUD_INIT          = 0x04UL;
static constexpr uint32_t IOCTL_FAST_INIT               = 0x05UL;
static constexpr uint32_t IOCTL_CLEAR_TX_BUFFER         = 0x07UL;
static constexpr uint32_t IOCTL_CLEAR_RX_BUFFER         = 0x08UL;
static constexpr uint32_t IOCTL_CLEAR_PERIODIC_MSGS     = 0x09UL;
static constexpr uint32_t IOCTL_CLEAR_MSG_FILTERS       = 0x0AUL;
static constexpr uint32_t IOCTL_SW_CAN_HS               = 0x8000UL;
static constexpr uint32_t IOCTL_SW_CAN_NS               = 0x8001UL;

// SET_CONFIG / GET_CONFIG Parameter IDs
static constexpr uint32_t CFG_DATA_RATE                 = 0x01UL;
static constexpr uint32_t CFG_LOOPBACK                  = 0x03UL;
static constexpr uint32_t CFG_P1_MAX                    = 0x07UL;
static constexpr uint32_t CFG_P2_MAX                    = 0x09UL;
static constexpr uint32_t CFG_P3_MIN                    = 0x0AUL;
static constexpr uint32_t CFG_P4_MIN                    = 0x0CUL;
static constexpr uint32_t CFG_ISO15765_BS               = 0x1EUL;
static constexpr uint32_t CFG_ISO15765_STMIN            = 0x1FUL;
static constexpr uint32_t CFG_J1962_PINS                = 0x8001UL;

static constexpr uint8_t  MAX_CHANNELS = 4U;
static constexpr uint8_t  MAX_FILTERS_PER_CH = 16U;
static constexpr uint8_t  MAX_PERIODICS = 10U;
static constexpr uint8_t  RX_QUEUE_DEPTH = 32U;

struct J2534FilterSlot {
  bool     active;
  uint32_t id;
  uint32_t type; // 1=PASS, 2=BLOCK, 3=FLOW_CONTROL
  uint8_t  mask_len;
  uint8_t  mask[12];
  uint8_t  pattern[12];
  uint8_t  fc[12];
};

struct J2534Channel {
  bool            active;
  uint32_t        channel_id;
  uint32_t        protocol_id;
  uint32_t        flags;
  uint32_t        baudrate;
  uint8_t         bus;       // CAN_BUS_PBUS or CAN_BUS_IBUS
  uint8_t         kline_pin; // 7 or 8 for ISO9141/14230
  bool            loopback;
  bool            is_isotp;
  bool            is_kline;
  uint8_t         fc_bs;
  uint8_t         fc_stmin;
  J2534FilterSlot filters[MAX_FILTERS_PER_CH];
};

struct J2534PeriodicSlot {
  bool     active;
  uint32_t msg_id;
  uint32_t channel_id;
  uint32_t interval_ms;
  uint32_t last_tx_ms;
  uint32_t tx_flags;
  uint16_t data_size;
  uint8_t  data[16];
};

struct J2534QueuedMsg {
  uint32_t channel_id;
  uint32_t protocol_id;
  uint32_t rx_status;
  uint32_t timestamp_us;
  uint16_t data_size;
  uint8_t  data[264]; // Small msgs; 4,128 B ISO-TP multi-frame stored in dedicated big slot
};

struct J2534BigQueuedMsg {
  bool     occupied;
  uint32_t channel_id;
  uint32_t protocol_id;
  uint32_t rx_status;
  uint32_t timestamp_us;
  uint16_t data_size;
  uint8_t  data[GD_ISOTP_MAX_LEN];
};

J2534Channel      s_channels[MAX_CHANNELS];
J2534PeriodicSlot s_periodics[MAX_PERIODICS];
J2534QueuedMsg    s_rx_q[RX_QUEUE_DEPTH];
uint8_t           s_rx_head = 0;
uint8_t           s_rx_tail = 0;
J2534BigQueuedMsg s_big_rx;

uint32_t s_next_filter_id = 100UL;
uint32_t s_next_periodic_id = 500UL;

// Wire packet assembler
static constexpr size_t MAX_RPC_PKT = sizeof(GdJ2534Hdr) + sizeof(GdJ2534WireMsg) + GD_ISOTP_MAX_LEN + 16U;
uint8_t  s_pkt_buf[MAX_RPC_PKT];
size_t   s_pkt_len = 0;
uint32_t s_pkt_last_ms = 0;
uint8_t  s_tx_pkt[MAX_RPC_PKT];
uint8_t  s_atz_idx = 0;

void enqueue_rx_msg(uint32_t ch_id, uint32_t proto_id, uint32_t rx_status,
                    uint32_t ts_us, const uint8_t *data, uint16_t len) {
  if (len > sizeof(s_rx_q[0].data)) {
    if (len <= sizeof(s_big_rx.data)) {
      s_big_rx.occupied = true;
      s_big_rx.channel_id = ch_id;
      s_big_rx.protocol_id = proto_id;
      s_big_rx.rx_status = rx_status;
      s_big_rx.timestamp_us = ts_us;
      s_big_rx.data_size = len;
      memcpy(s_big_rx.data, data, len);
    }
    return;
  }
  const uint8_t next = (uint8_t)((s_rx_head + 1U) % RX_QUEUE_DEPTH);
  if (next == s_rx_tail) {
    s_rx_tail = (uint8_t)((s_rx_tail + 1U) % RX_QUEUE_DEPTH);
  }
  J2534QueuedMsg &slot = s_rx_q[s_rx_head];
  slot.channel_id = ch_id;
  slot.protocol_id = proto_id;
  slot.rx_status = rx_status;
  slot.timestamp_us = ts_us;
  slot.data_size = len;
  if (len > 0 && data != nullptr) {
    memcpy(slot.data, data, len);
  }
  s_rx_head = next;
}

void clear_rx_for_channel(uint32_t ch_id) {
  if (s_big_rx.occupied && s_big_rx.channel_id == ch_id) {
    s_big_rx.occupied = false;
  }
  uint8_t new_tail = s_rx_tail;
  while (new_tail != s_rx_head && s_rx_q[new_tail].channel_id == ch_id) {
    new_tail = (uint8_t)((new_tail + 1U) % RX_QUEUE_DEPTH);
  }
  s_rx_tail = new_tail;
}

J2534Channel *find_channel(uint32_t ch_id) {
  for (uint8_t i = 0; i < MAX_CHANNELS; ++i) {
    if (s_channels[i].active && s_channels[i].channel_id == ch_id) {
      return &s_channels[i];
    }
  }
  return nullptr;
}

bool check_channel_filters(const J2534Channel &ch, const uint8_t *msg_bytes, uint16_t msg_len) {
  bool has_pass = false;
  bool passed = false;

  for (uint8_t i = 0; i < MAX_FILTERS_PER_CH; ++i) {
    const J2534FilterSlot &f = ch.filters[i];
    if (!f.active) continue;

    const uint8_t cmp_len = (f.mask_len <= msg_len) ? f.mask_len : (uint8_t)msg_len;
    bool match = true;
    for (uint8_t b = 0; b < cmp_len; ++b) {
      if ((msg_bytes[b] & f.mask[b]) != (f.pattern[b] & f.mask[b])) {
        match = false;
        break;
      }
    }

    if (f.type == 2UL && match) { // BLOCK_FILTER
      return false;
    }
    if (f.type == 1UL || f.type == 3UL) { // PASS_FILTER or FLOW_CONTROL_FILTER
      has_pass = true;
      if (match) {
        passed = true;
      }
    }
  }
  return has_pass ? passed : true;
}

void send_j2534_rsp(uint8_t orig_op, uint8_t seq, int32_t err, uint32_t detail,
                    const void *extra = nullptr, uint16_t extra_len = 0) {
  const uint16_t payload_len = (uint16_t)(sizeof(GdJ2534RspHdr) + extra_len);
  const size_t total = sizeof(GdJ2534Hdr) + payload_len + sizeof(uint16_t);
  if (total > sizeof(s_tx_pkt)) {
    return;
  }

  GdJ2534Hdr hdr;
  hdr.magic0 = GD_J2534_MAGIC0;
  hdr.magic1 = GD_J2534_MAGIC1;
  hdr.op = (uint8_t)(orig_op | 0x80U);
  hdr.seq = seq;
  hdr.payload_len = payload_len;

  GdJ2534RspHdr rh;
  rh.j2534_err = err;
  rh.detail = detail;

  memcpy(s_tx_pkt, &hdr, sizeof(hdr));
  memcpy(&s_tx_pkt[sizeof(hdr)], &rh, sizeof(rh));
  if (extra != nullptr && extra_len > 0) {
    memcpy(&s_tx_pkt[sizeof(hdr) + sizeof(rh)], extra, extra_len);
  }
  const uint16_t crc = gunkdong_crc16_ccitt(s_tx_pkt, sizeof(hdr) + payload_len);
  s_tx_pkt[sizeof(hdr) + payload_len]     = (uint8_t)(crc & 0xFFU);
  s_tx_pkt[sizeof(hdr) + payload_len + 1] = (uint8_t)((crc >> 8) & 0xFFU);
  Serial.write(s_tx_pkt, total);
}

uint32_t parse_be32(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

void write_be32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)((v >> 24) & 0xFFU);
  p[1] = (uint8_t)((v >> 16) & 0xFFU);
  p[2] = (uint8_t)((v >> 8) & 0xFFU);
  p[3] = (uint8_t)(v & 0xFFU);
}

void sync_isotp_from_channel(const J2534Channel &ch, uint32_t tx_id) {
  IsotpConfig icfg = gunkdong_isotp_get_config();
  icfg.enabled = true;
  icfg.bus = ch.bus;
  icfg.is_ext = ((ch.flags & J2534_FLG_CAN_29BIT_ID) != 0);
  icfg.pad_enable = true;
  icfg.pad_byte = 0x00U;
  icfg.fc_bs = ch.fc_bs;
  icfg.fc_stmin = ch.fc_stmin;
  icfg.tx_id = tx_id;
  icfg.fc_tx_id = tx_id;

  // Match FlowControl filter if registered by J2534 application
  icfg.rx_id = 0U;
  icfg.rx_mask = 0U;
  for (uint8_t i = 0; i < MAX_FILTERS_PER_CH; ++i) {
    const J2534FilterSlot &f = ch.filters[i];
    if (f.active && f.type == 3UL && f.mask_len >= 4U) {
      const uint32_t fc_id = parse_be32(f.fc);
      if (tx_id == 0U || fc_id == tx_id) {
        icfg.rx_mask = parse_be32(f.mask);
        icfg.rx_id = parse_be32(f.pattern);
        icfg.fc_tx_id = fc_id;
        break;
      }
    }
  }
  gunkdong_isotp_configure(icfg);
}

GdTwaiTxStatus transmit_can_or_hvwu(const J2534Channel &ch, uint32_t can_id, bool extd,
                                    uint32_t tx_flags, const uint8_t *payload, uint8_t dlc,
                                    uint32_t timeout_ms) {
  const int wait_ms = (timeout_ms == 0UL) ? 35 : ((timeout_ms > 250UL) ? 250 : (int)timeout_ms);
  const bool hv_wake = (ch.bus == CAN_BUS_IBUS) &&
                       ((tx_flags & (J2534_FLG_SW_CAN_HV_TX | J2534_FLG_SW_CAN_HV_TX_ALT)) != 0);
  if (hv_wake) {
    // GM J2534-2 SW_CAN_HV_TX: temporarily assert TH8056 12V HVWU mode (M0=0, M1=1)
    const SwcanMode prev = gunkdong_swcan_get_mode();
    gunkdong_led_set_hvwu(true);
    gunkdong_swcan_set_mode(SWCAN_MODE_HVWU_12V, false);
    delayMicroseconds(250);
    const GdTwaiTxStatus st = gunkdong_twai_tx_ex(CAN_BUS_IBUS, can_id, extd, false, payload, dlc,
                                                  (wait_ms < 35) ? 35 : wait_ms);
    delay(5);
    gunkdong_swcan_set_mode((prev == SWCAN_MODE_SLEEP) ? SWCAN_MODE_NORMAL_33K : prev, false);
    gunkdong_led_set_hvwu(false);
    return st;
  }
  return gunkdong_twai_tx_ex(ch.bus, can_id, extd, false, payload, dlc, wait_ms);
}

void handle_j2534_op(const GdJ2534Hdr &hdr, const uint8_t *pl);
bool s_j2534_closed_to_idle = false;

void handle_j2534_op(const GdJ2534Hdr &hdr, const uint8_t *pl) {
  switch (hdr.op) {
    case J2534_OP_OPEN: {
      send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 1UL);
      break;
    }

    case J2534_OP_CLOSE: {
      gunkdong_j2534_reset();
      send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 0UL);
      s_j2534_closed_to_idle = true;
      break;
    }

    case J2534_OP_READ_VERSION: {
      // Three NUL-terminated 80-byte strings: FwVersion, DllVersion, ApiVersion
      char vers[240];
      memset(vers, 0, sizeof(vers));
      snprintf(&vers[0], 79, "GunkDong ESP32-C6 FW %s", GUNKDONG_FW_VERSION_STR);
      snprintf(&vers[80], 79, "2.0.1");
      snprintf(&vers[160], 79, "04.04");
      send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 0UL, vers, sizeof(vers));
      break;
    }

    case J2534_OP_CONNECT: {
      if (hdr.payload_len < sizeof(GdJ2534ConnectReq)) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_NULL_PARAMETER, 0UL);
        break;
      }
      GdJ2534ConnectReq req;
      memcpy(&req, pl, sizeof(req));

      int slot = -1;
      for (uint8_t i = 0; i < MAX_CHANNELS; ++i) {
        if (!s_channels[i].active) { slot = i; break; }
      }
      if (slot < 0) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_EXCEEDED_LIMIT, 0UL);
        break;
      }

      J2534Channel &ch = s_channels[slot];
      memset(&ch, 0, sizeof(ch));
      ch.channel_id = (uint32_t)(slot + 1);
      ch.protocol_id = req.protocol_id;
      ch.flags = req.flags;
      ch.baudrate = req.baudrate;

      if (req.protocol_id == J2534_PROTO_CAN || req.protocol_id == J2534_PROTO_ISO15765) {
        ch.bus = CAN_BUS_PBUS;
        ch.is_isotp = (req.protocol_id == J2534_PROTO_ISO15765);
        const uint32_t br = (req.baudrate != 0) ? req.baudrate : 500000UL;
        gunkdong_twai_reconfig(CAN_BUS_PBUS, br, false, true);
        gunkdong_twai_set_filter(CAN_BUS_PBUS, 0, 0, (req.flags & J2534_FLG_CAN_29BIT_ID) != 0);
        if (ch.is_isotp) sync_isotp_from_channel(ch, 0x7E0UL);
      } else if (req.protocol_id == J2534_PROTO_SW_CAN_PS || req.protocol_id == J2534_PROTO_SW_ISO15765_PS) {
        ch.bus = CAN_BUS_IBUS;
        ch.is_isotp = (req.protocol_id == J2534_PROTO_SW_ISO15765_PS);
        const uint32_t br = (req.baudrate != 0) ? req.baudrate : 33333UL;
        gunkdong_swcan_set_mode((br > 50000UL) ? SWCAN_MODE_HS_83K : SWCAN_MODE_NORMAL_33K, false);
        gunkdong_twai_reconfig(CAN_BUS_IBUS, br, false, true);
        gunkdong_twai_set_filter(CAN_BUS_IBUS, 0, 0, (req.flags & J2534_FLG_CAN_29BIT_ID) != 0);
        if (ch.is_isotp) sync_isotp_from_channel(ch, 0x240UL);
      } else if (req.protocol_id == J2534_PROTO_ISO9141 || req.protocol_id == J2534_PROTO_ISO14230 ||
                 req.protocol_id == J2534_PROTO_ISO9141_PS || req.protocol_id == J2534_PROTO_ISO14230_PS) {
        // K-Line (ISO9141/ISO14230) is disabled in v2.0.1 firmware
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_PROTOCOL_ID, req.protocol_id);
        break;
      } else {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_PROTOCOL_ID, req.protocol_id);
        break;
      }

      ch.active = true;
      send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, ch.channel_id);
      break;
    }

    case J2534_OP_DISCONNECT: {
      if (hdr.payload_len < sizeof(uint32_t)) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_CHANNEL_ID, 0UL);
        break;
      }
      uint32_t ch_id = 0;
      memcpy(&ch_id, pl, sizeof(ch_id));
      J2534Channel *ch = find_channel(ch_id);
      if (ch == nullptr) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_CHANNEL_ID, ch_id);
        break;
      }
      if (ch->is_kline) gunkdong_kline_close();
      if (ch->is_isotp) gunkdong_isotp_reset();
      for (uint8_t p = 0; p < MAX_PERIODICS; ++p) {
        if (s_periodics[p].active && s_periodics[p].channel_id == ch_id) {
          s_periodics[p].active = false;
        }
      }
      clear_rx_for_channel(ch_id);
      ch->active = false;
      send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 0UL);
      break;
    }

    case J2534_OP_WRITE_MSGS: {
      if (hdr.payload_len < (sizeof(uint32_t) * 2U + sizeof(GdJ2534WireMsg))) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_MSG, 0UL);
        break;
      }
      uint32_t ch_id = 0, timeout_ms = 0;
      memcpy(&ch_id, pl, 4);
      memcpy(&timeout_ms, pl + 4, 4);
      J2534Channel *ch = find_channel(ch_id);
      if (ch == nullptr) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_CHANNEL_ID, ch_id);
        break;
      }

      size_t off = 8U;
      uint32_t sent_cnt = 0;
      while (off + sizeof(GdJ2534WireMsg) <= hdr.payload_len) {
        GdJ2534WireMsg wm;
        memcpy(&wm, pl + off, sizeof(wm));
        off += sizeof(wm);
        if (off + wm.data_size > hdr.payload_len) break;
        const uint8_t *mdata = pl + off;
        off += wm.data_size;

        if (ch->is_kline) {
          uint8_t kbuf[300];
          size_t klen = (wm.data_size <= 298U) ? wm.data_size : 298U;
          memcpy(kbuf, mdata, klen);
          if ((ch->flags & J2534_FLG_ISO9141_NO_CHECKSUM) == 0 &&
              (wm.tx_flags & J2534_FLG_ISO9141_NO_CHECKSUM) == 0) {
            kbuf[klen] = gunkdong_kline_calc_checksum(kbuf, klen);
            klen++;
          }
          gunkdong_kline_tx_bytes(kbuf, klen);
          if (ch->loopback) {
            enqueue_rx_msg(ch->channel_id, ch->protocol_id, J2534_RX_TX_MSG_TYPE,
                           (uint32_t)esp_timer_get_time(), mdata, wm.data_size);
          }
          uint8_t rx_tmp[260];
          uint16_t p1 = 20, p2 = 50, p3 = 55, p4 = 5000;
          gunkdong_kline_get_timing(p1, p2, p3, p4);
          const size_t n_rx = gunkdong_kline_rx_read(rx_tmp, sizeof(rx_tmp), (timeout_ms > 0) ? timeout_ms : (uint32_t)(p2 + 40U), p1);
          if (n_rx > 0) {
            enqueue_rx_msg(ch->channel_id, ch->protocol_id, 0UL,
                           (uint32_t)esp_timer_get_time(), rx_tmp, (uint16_t)n_rx);
          }
          sent_cnt++;
        } else if (ch->is_isotp) {
          if (wm.data_size < 5U || wm.data_size > GD_ISOTP_MAX_LEN) {
            send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_MSG, sent_cnt);
            return;
          }
          const uint16_t pdu_len = (uint16_t)(wm.data_size - 4U);
          const uint32_t tx_id = parse_be32(mdata);
          sync_isotp_from_channel(*ch, tx_id);
          if (!gunkdong_isotp_start_tx(&mdata[4], pdu_len)) {
            const IsotpTxError ierr = gunkdong_isotp_get_last_tx_error();
            const int32_t jerr = (ierr == ISOTP_TX_ERR_BUS_OFF) ? J2534_ERR_FAILED : J2534_ERR_TIMEOUT;
            const uint32_t reason = (ierr == ISOTP_TX_ERR_BUS_OFF) ? 0xB0FFUL : 0xAC00UL;
            send_j2534_rsp(hdr.op, hdr.seq, jerr, (reason << 16) | (sent_cnt & 0xFFFFUL));
            return;
          }
          if (gunkdong_isotp_tx_busy()) {
            const uint32_t wait_limit = (timeout_ms == 0UL)
                                            ? (1150UL + (uint32_t)pdu_len * 2UL)
                                            : ((timeout_ms >= 1000UL) ? (timeout_ms + 50UL) : timeout_ms);
            const uint32_t t0 = millis();
            while (gunkdong_isotp_tx_busy() && (uint32_t)(millis() - t0) < wait_limit) {
              gunkdong_twai_service();
              GunkCanMsg cm;
              while (gunkdong_twai_rx_pop(cm)) {
                gunkdong_j2534_on_can_rx(cm);
              }
              gunkdong_isotp_service();
              delayMicroseconds(150);
            }
            if (gunkdong_isotp_tx_busy()) {
              gunkdong_isotp_abort_tx_clean();
              send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_TIMEOUT, (0xFC30UL << 16) | (sent_cnt & 0xFFFFUL));
              return;
            }
          }
          if (!gunkdong_isotp_tx_succeeded(nullptr)) {
            const IsotpTxError ierr = gunkdong_isotp_get_last_tx_error();
            int32_t jerr = J2534_ERR_TIMEOUT;
            uint32_t reason = 0xFC30UL;
            if (ierr == ISOTP_TX_ERR_FC_OVFLW)        { jerr = J2534_ERR_FAILED;  reason = 0xFC32UL; }
            else if (ierr == ISOTP_TX_ERR_FC_WFT_MAX) { jerr = J2534_ERR_TIMEOUT; reason = 0xFC31UL; }
            else if (ierr == ISOTP_TX_ERR_CF_NO_ACK)  { jerr = J2534_ERR_TIMEOUT; reason = 0xCF00UL; }
            else if (ierr == ISOTP_TX_ERR_BUS_OFF)    { jerr = J2534_ERR_FAILED;  reason = 0xB0FFUL; }
            else if (ierr == ISOTP_TX_ERR_NO_ACK)     { jerr = J2534_ERR_TIMEOUT; reason = 0xAC00UL; }
            send_j2534_rsp(hdr.op, hdr.seq, jerr, (reason << 16) | (sent_cnt & 0xFFFFUL));
            return;
          }
          if (ch->loopback) {
            enqueue_rx_msg(ch->channel_id, ch->protocol_id, J2534_RX_TX_MSG_TYPE,
                           (uint32_t)esp_timer_get_time(), mdata, wm.data_size);
          }
          sent_cnt++;
        } else {
          if (wm.data_size < 4U || wm.data_size > 12U) {
            send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_MSG, sent_cnt);
            return;
          }
          const uint32_t can_id = parse_be32(mdata);
          const bool extd = ((ch->flags | wm.tx_flags) & J2534_FLG_CAN_29BIT_ID) != 0;
          const uint8_t dlc = (uint8_t)(wm.data_size - 4U);
          const GdTwaiTxStatus tw_st = transmit_can_or_hvwu(*ch, can_id, extd, wm.tx_flags,
                                                            &mdata[4], dlc, timeout_ms);
          if (tw_st != GD_TWAI_TX_OK) {
            const int32_t jerr = (tw_st == GD_TWAI_TX_BUS_OFF) ? J2534_ERR_FAILED : J2534_ERR_TIMEOUT;
            const uint32_t reason = (tw_st == GD_TWAI_TX_BUS_OFF) ? 0xB0FFUL : 0xAC00UL;
            send_j2534_rsp(hdr.op, hdr.seq, jerr, (reason << 16) | (sent_cnt & 0xFFFFUL));
            return;
          }
          if (ch->loopback) {
            enqueue_rx_msg(ch->channel_id, ch->protocol_id, J2534_RX_TX_MSG_TYPE,
                           (uint32_t)esp_timer_get_time(), mdata, wm.data_size);
          }
          sent_cnt++;
        }
      }
      send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, sent_cnt);
      break;
    }

    case J2534_OP_READ_MSGS: {
      if (hdr.payload_len < 12U) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_NULL_PARAMETER, 0UL);
        break;
      }
      uint32_t ch_id = 0, max_msgs = 1, timeout_ms = 0;
      memcpy(&ch_id, pl, 4);
      memcpy(&max_msgs, pl + 4, 4);
      memcpy(&timeout_ms, pl + 8, 4);
      J2534Channel *ch = find_channel(ch_id);
      if (ch == nullptr) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_CHANNEL_ID, ch_id);
        break;
      }

      const uint32_t t0 = millis();
      static uint8_t s_read_out[GD_ISOTP_MAX_LEN + 128U];
      size_t out_off = 0;
      uint32_t count = 0;

      do {
        gunkdong_twai_service();
        GunkCanMsg cm;
        while (gunkdong_twai_rx_pop(cm)) {
          gunkdong_j2534_on_can_rx(cm);
        }
        gunkdong_j2534_service();

        // 1. Check dedicated 4,128 B ISO-TP slot first
        if (s_big_rx.occupied && s_big_rx.channel_id == ch_id && count < max_msgs) {
          if (out_off + sizeof(GdJ2534WireMsg) + s_big_rx.data_size <= sizeof(s_read_out)) {
            GdJ2534WireMsg wm = {
              s_big_rx.protocol_id, s_big_rx.rx_status, 0UL,
              s_big_rx.timestamp_us, 0UL, s_big_rx.data_size
            };
            memcpy(&s_read_out[out_off], &wm, sizeof(wm));
            out_off += sizeof(wm);
            memcpy(&s_read_out[out_off], s_big_rx.data, s_big_rx.data_size);
            out_off += s_big_rx.data_size;
            s_big_rx.occupied = false;
            count++;
          }
        }

        // 2. Drain matching messages from RX ring
        uint8_t scan = s_rx_tail;
        while (scan != s_rx_head && count < max_msgs) {
          J2534QueuedMsg &qm = s_rx_q[scan];
          if (qm.channel_id == ch_id) {
            if (out_off + sizeof(GdJ2534WireMsg) + qm.data_size > sizeof(s_read_out)) {
              break;
            }
            GdJ2534WireMsg wm = {
              qm.protocol_id, qm.rx_status, 0UL, qm.timestamp_us, 0UL, qm.data_size
            };
            memcpy(&s_read_out[out_off], &wm, sizeof(wm));
            out_off += sizeof(wm);
            memcpy(&s_read_out[out_off], qm.data, qm.data_size);
            out_off += qm.data_size;
            qm.channel_id = 0; // consumed
            count++;
          }
          scan = (uint8_t)((scan + 1U) % RX_QUEUE_DEPTH);
        }
        while (s_rx_tail != s_rx_head && s_rx_q[s_rx_tail].channel_id == 0) {
          s_rx_tail = (uint8_t)((s_rx_tail + 1U) % RX_QUEUE_DEPTH);
        }

        if (count > 0 || timeout_ms == 0) break;
        delayMicroseconds(300);
      } while ((uint32_t)(millis() - t0) < timeout_ms);

      const int32_t st = (count > 0) ? J2534_STATUS_NOERROR : J2534_ERR_BUFFER_EMPTY;
      send_j2534_rsp(hdr.op, hdr.seq, st, count, s_read_out, (uint16_t)out_off);
      break;
    }

    case J2534_OP_START_FILTER: {
      if (hdr.payload_len < sizeof(GdJ2534FilterReq)) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_NULL_PARAMETER, 0UL);
        break;
      }
      GdJ2534FilterReq req;
      memcpy(&req, pl, sizeof(req));
      J2534Channel *ch = find_channel(req.channel_id);
      if (ch == nullptr) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_CHANNEL_ID, req.channel_id);
        break;
      }
      int fslot = -1;
      for (uint8_t i = 0; i < MAX_FILTERS_PER_CH; ++i) {
        if (!ch->filters[i].active) { fslot = i; break; }
      }
      if (fslot < 0) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_EXCEEDED_LIMIT, 0UL);
        break;
      }
      J2534FilterSlot &f = ch->filters[fslot];
      f.active = true;
      f.id = s_next_filter_id++;
      f.type = req.filter_type;
      f.mask_len = (req.mask_len <= 12U) ? (uint8_t)req.mask_len : 12U;
      memcpy(f.mask, req.mask, 12);
      memcpy(f.pattern, req.pattern, 12);
      memcpy(f.fc, req.flow_control, 12);
      if (ch->is_isotp && f.type == 3UL && f.mask_len >= 4U) {
        sync_isotp_from_channel(*ch, parse_be32(f.fc));
      }
      send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, f.id);
      break;
    }

    case J2534_OP_STOP_FILTER: {
      if (hdr.payload_len < 8U) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_FILTER_ID, 0UL);
        break;
      }
      uint32_t ch_id = 0, fid = 0;
      memcpy(&ch_id, pl, 4);
      memcpy(&fid, pl + 4, 4);
      J2534Channel *ch = find_channel(ch_id);
      if (ch == nullptr) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_CHANNEL_ID, ch_id);
        break;
      }
      bool found = false;
      for (uint8_t i = 0; i < MAX_FILTERS_PER_CH; ++i) {
        if (ch->filters[i].active && ch->filters[i].id == fid) {
          ch->filters[i].active = false;
          found = true;
          break;
        }
      }
      send_j2534_rsp(hdr.op, hdr.seq, found ? J2534_STATUS_NOERROR : J2534_ERR_INVALID_FILTER_ID, 0UL);
      break;
    }

    case J2534_OP_START_PERIODIC: {
      if (hdr.payload_len < sizeof(GdJ2534PeriodicReq)) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_NULL_PARAMETER, 0UL);
        break;
      }
      GdJ2534PeriodicReq req;
      memcpy(&req, pl, sizeof(req));
      if (find_channel(req.channel_id) == nullptr) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_CHANNEL_ID, req.channel_id);
        break;
      }
      int pslot = -1;
      for (uint8_t i = 0; i < MAX_PERIODICS; ++i) {
        if (!s_periodics[i].active) { pslot = i; break; }
      }
      if (pslot < 0) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_EXCEEDED_LIMIT, 0UL);
        break;
      }
      J2534PeriodicSlot &ps = s_periodics[pslot];
      ps.active = true;
      ps.msg_id = s_next_periodic_id++;
      ps.channel_id = req.channel_id;
      ps.interval_ms = (req.interval_ms >= 5UL) ? req.interval_ms : 5UL;
      ps.last_tx_ms = millis();
      ps.tx_flags = req.tx_flags;
      ps.data_size = (req.data_size <= 16U) ? req.data_size : 16U;
      memcpy(ps.data, req.data, ps.data_size);
      send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, ps.msg_id);
      break;
    }

    case J2534_OP_STOP_PERIODIC: {
      if (hdr.payload_len < 8U) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_MSG_ID, 0UL);
        break;
      }
      uint32_t ch_id = 0, mid = 0;
      memcpy(&ch_id, pl, 4);
      memcpy(&mid, pl + 4, 4);
      bool found = false;
      for (uint8_t i = 0; i < MAX_PERIODICS; ++i) {
        if (s_periodics[i].active && s_periodics[i].msg_id == mid) {
          s_periodics[i].active = false;
          found = true;
          break;
        }
      }
      send_j2534_rsp(hdr.op, hdr.seq, found ? J2534_STATUS_NOERROR : J2534_ERR_INVALID_MSG_ID, 0UL);
      break;
    }

    case J2534_OP_IOCTL: {
      if (hdr.payload_len < sizeof(GdJ2534IoctlReq)) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_NULL_PARAMETER, 0UL);
        break;
      }
      GdJ2534IoctlReq req;
      memcpy(&req, pl, sizeof(req));

      if (req.ioctl_id == IOCTL_READ_VBATT) {
        const uint16_t mv = gunkdong_read_vbat_mv(nullptr);
        send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, (uint32_t)mv);
        break;
      }

      J2534Channel *ch = find_channel(req.channel_id);
      if (ch == nullptr) {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_CHANNEL_ID, req.channel_id);
        break;
      }

      switch (req.ioctl_id) {
        case IOCTL_CLEAR_TX_BUFFER:
          if (ch->is_isotp) gunkdong_isotp_abort_tx_clean();
          send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 0UL);
          break;

        case IOCTL_CLEAR_RX_BUFFER:
          clear_rx_for_channel(ch->channel_id);
          send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 0UL);
          break;

        case IOCTL_CLEAR_PERIODIC_MSGS:
          for (uint8_t i = 0; i < MAX_PERIODICS; ++i) {
            if (s_periodics[i].channel_id == ch->channel_id) s_periodics[i].active = false;
          }
          send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 0UL);
          break;

        case IOCTL_CLEAR_MSG_FILTERS:
          memset(ch->filters, 0, sizeof(ch->filters));
          send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 0UL);
          break;

        case IOCTL_SW_CAN_HS:
          gunkdong_swcan_set_mode(SWCAN_MODE_HS_83K, true);
          ch->baudrate = 83333UL;
          send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 83333UL);
          break;

        case IOCTL_SW_CAN_NS:
          gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, true);
          ch->baudrate = 33333UL;
          send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 33333UL);
          break;

        case IOCTL_FIVE_BAUD_INIT: {
          const uint8_t addr = (req.extra_len > 0) ? req.extra[0] : 0x33U;
          const KlineInitResult kr = gunkdong_kline_slow_init_5baud(
              ch->kline_pin, addr, ch->baudrate ? ch->baudrate : 10400UL,
              ch->protocol_id == J2534_PROTO_ISO9141 || ch->protocol_id == J2534_PROTO_ISO9141_PS);
          if (kr.status != KLINE_OK) {
            send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_TIMEOUT, 0UL);
          } else {
            uint8_t kw[2] = {kr.kw1, kr.kw2};
            send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 2UL, kw, 2U);
          }
          break;
        }

        case IOCTL_FAST_INIT: {
          uint8_t sreq[32];
          uint8_t slen = (req.extra_len <= 30U) ? (uint8_t)req.extra_len : 30U;
          memcpy(sreq, req.extra, slen);
          if (slen > 0 && (ch->flags & J2534_FLG_ISO9141_NO_CHECKSUM) == 0) {
            sreq[slen] = gunkdong_kline_calc_checksum(sreq, slen);
            slen++;
          }
          const KlineInitResult kr = gunkdong_kline_fast_init(
              ch->kline_pin, ch->baudrate ? ch->baudrate : 10400UL, sreq, slen);
          if (kr.status != KLINE_OK) {
            send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_TIMEOUT, 0UL);
          } else {
            send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, kr.rx_len, kr.rx_buf, kr.rx_len);
          }
          break;
        }

        case IOCTL_GET_CONFIG: {
          uint32_t val = 0;
          uint16_t p1 = 20, p2 = 50, p3 = 55, p4 = 5000;
          gunkdong_kline_get_timing(p1, p2, p3, p4);
          if (req.param_id == CFG_DATA_RATE) val = ch->baudrate;
          else if (req.param_id == CFG_LOOPBACK) val = ch->loopback ? 1UL : 0UL;
          else if (req.param_id == CFG_P1_MAX) val = (uint32_t)p1 * 2UL;
          else if (req.param_id == CFG_P2_MAX) val = (uint32_t)p2 * 2UL;
          else if (req.param_id == CFG_P3_MIN) val = (uint32_t)p3 * 2UL;
          else if (req.param_id == CFG_P4_MIN) val = (uint32_t)(p4 / 500U);
          else if (req.param_id == CFG_ISO15765_BS) val = ch->fc_bs;
          else if (req.param_id == CFG_ISO15765_STMIN) val = ch->fc_stmin;
          else if (req.param_id == CFG_J1962_PINS) val = ((uint32_t)ch->kline_pin << 8);
          send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, val);
          break;
        }

        case IOCTL_SET_CONFIG: {
          uint16_t p1 = 20, p2 = 50, p3 = 55, p4 = 5000;
          gunkdong_kline_get_timing(p1, p2, p3, p4);
          if (req.param_id == CFG_DATA_RATE && req.param_val > 0) {
            ch->baudrate = req.param_val;
            if (!ch->is_kline) gunkdong_twai_reconfig(ch->bus, ch->baudrate, false, true);
          } else if (req.param_id == CFG_LOOPBACK) {
            ch->loopback = (req.param_val != 0);
          } else if (req.param_id == CFG_P1_MAX) {
            gunkdong_kline_set_timing((uint16_t)(req.param_val / 2UL), p2, p3, p4);
          } else if (req.param_id == CFG_P2_MAX) {
            gunkdong_kline_set_timing(p1, (uint16_t)(req.param_val / 2UL), p3, p4);
          } else if (req.param_id == CFG_P3_MIN) {
            gunkdong_kline_set_timing(p1, p2, (uint16_t)(req.param_val / 2UL), p4);
          } else if (req.param_id == CFG_P4_MIN) {
            gunkdong_kline_set_timing(p1, p2, p3, (uint16_t)(req.param_val * 500UL));
          } else if (req.param_id == CFG_ISO15765_BS) {
            ch->fc_bs = (uint8_t)req.param_val;
            if (ch->is_isotp) sync_isotp_from_channel(*ch, 0);
          } else if (req.param_id == CFG_ISO15765_STMIN) {
            ch->fc_stmin = (uint8_t)req.param_val;
            if (ch->is_isotp) sync_isotp_from_channel(*ch, 0);
          } else if (req.param_id == CFG_J1962_PINS) {
            // GM J2534-2 J1962_PINS: 0x0700 or 7 = Pin 7, 0x0800 or 8 = Saab Pin 8, 0x0100 or 1 = Pin 1
            uint8_t pin = (uint8_t)((req.param_val >> 8) & 0xFFU);
            if (pin == 0U) pin = (uint8_t)(req.param_val & 0xFFU);
            if (ch->is_kline && (pin == 7U || pin == 8U)) {
              ch->kline_pin = pin;
              if (gunkdong_kline_select_pin(pin, ch->baudrate ? ch->baudrate : 10400UL, p4, true, false) == KLINE_ERR_UNPOPULATED) {
                send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_FAILED, pin);
                break;
              }
            }
          }
          send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 0UL);
          break;
        }

        default:
          send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 0UL);
          break;
      }
      break;
    }

    case J2534_OP_SET_PROG_VOLTAGE:
    default:
      send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_NOT_SUPPORTED, 0UL);
      break;
  }
}

} // namespace

void gunkdong_j2534_init() {
  gunkdong_j2534_reset();
}

void gunkdong_j2534_reset() {
  memset(s_channels, 0, sizeof(s_channels));
  memset(s_periodics, 0, sizeof(s_periodics));
  s_rx_head = 0;
  s_rx_tail = 0;
  s_big_rx.occupied = false;
  s_pkt_len = 0;
  s_atz_idx = 0;
}

bool gunkdong_j2534_process_packet(const uint8_t *pkt, size_t len) {
  if (pkt == nullptr || len < (sizeof(GdJ2534Hdr) + sizeof(uint16_t))) {
    return false;
  }
  GdJ2534Hdr hdr;
  memcpy(&hdr, pkt, sizeof(hdr));
  if (hdr.magic0 != GD_J2534_MAGIC0 || hdr.magic1 != GD_J2534_MAGIC1) {
    return false;
  }
  if (len != (sizeof(GdJ2534Hdr) + hdr.payload_len + sizeof(uint16_t))) {
    return false;
  }
  const uint16_t rx_crc = (uint16_t)pkt[len - 2U] | ((uint16_t)pkt[len - 1U] << 8);
  const uint16_t calc = gunkdong_crc16_ccitt(pkt, (uint32_t)(len - 2U));
  if (rx_crc != calc) {
    send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_FAILED, 0xC2C0UL);
    return false;
  }
  handle_j2534_op(hdr, &pkt[sizeof(GdJ2534Hdr)]);
  return true;
}

bool gunkdong_j2534_feed_byte(uint8_t b) {
  // Hot-escape "\rATZ\r" back to ELM327 if user opens an ELM tool after J2534
  static const char kAtz[5] = {'\r', 'A', 'T', 'Z', '\r'};
  const char up = (b >= 'a' && b <= 'z') ? (char)(b - 32) : (char)b;
  if (s_pkt_len == 0 && up == kAtz[s_atz_idx]) {
    if (++s_atz_idx == 5U) {
      s_atz_idx = 0;
      return true;
    }
  } else {
    s_atz_idx = (s_pkt_len == 0 && up == '\r') ? 1U : 0U;
  }

  const uint32_t now_ms = millis();
  if (s_pkt_len > 0 && (uint32_t)(now_ms - s_pkt_last_ms) > 500UL) {
    s_pkt_len = 0;
  }
  s_pkt_last_ms = now_ms;

  if (s_pkt_len == 0U && b != GD_J2534_MAGIC0) return false;
  if (s_pkt_len == 1U && b != GD_J2534_MAGIC1) {
    s_pkt_len = (b == GD_J2534_MAGIC0) ? 1U : 0U;
    return false;
  }

  if (s_pkt_len < sizeof(s_pkt_buf)) {
    s_pkt_buf[s_pkt_len++] = b;
  } else {
    s_pkt_len = 0;
    return false;
  }

  if (s_pkt_len >= sizeof(GdJ2534Hdr)) {
    GdJ2534Hdr hdr;
    memcpy(&hdr, s_pkt_buf, sizeof(hdr));
    const size_t expected = sizeof(GdJ2534Hdr) + hdr.payload_len + sizeof(uint16_t);
    if (expected > sizeof(s_pkt_buf)) {
      s_pkt_len = 0;
      return false;
    }
    if (s_pkt_len == expected) {
      gunkdong_j2534_process_packet(s_pkt_buf, expected);
      s_pkt_len = 0;
    }
  }
  return false;
}

bool gunkdong_j2534_take_close_to_idle() {
  if (!s_j2534_closed_to_idle) {
    return false;
  }
  s_j2534_closed_to_idle = false;
  return true;
}

void gunkdong_j2534_on_can_rx(const GunkCanMsg &msg) {
  // Feed ISO-TP first if any ISO15765 channel is active on this bus
  bool fed_isotp = false;
  for (uint8_t i = 0; i < MAX_CHANNELS; ++i) {
    if (s_channels[i].active && s_channels[i].is_isotp && s_channels[i].bus == msg.bus) {
      fed_isotp = gunkdong_isotp_on_can_rx(msg);
      break;
    }
  }

  // Deliver raw CAN frames to active raw CAN / SW_CAN_PS channels
  uint8_t jmsg[12];
  write_be32(jmsg, msg.id);
  memcpy(&jmsg[4], msg.data, msg.dlc);
  const uint16_t jlen = (uint16_t)(4U + msg.dlc);
  const uint32_t rx_st = msg.extd ? J2534_FLG_CAN_29BIT_ID : 0UL;

  for (uint8_t i = 0; i < MAX_CHANNELS; ++i) {
    const J2534Channel &ch = s_channels[i];
    if (!ch.active || ch.is_kline || ch.is_isotp || ch.bus != msg.bus) continue;
    if (!fed_isotp && check_channel_filters(ch, jmsg, jlen)) {
      enqueue_rx_msg(ch.channel_id, ch.protocol_id, rx_st, msg.timestamp_us, jmsg, jlen);
    }
  }
}

void gunkdong_j2534_service() {
  gunkdong_isotp_service();

  // Pop reassembled ISO 15765-2 multi-frame PDUs (up to 4,128 bytes)
  IsotpRxPdu *pdu = nullptr;
  if (gunkdong_isotp_pop_rx(pdu) && pdu != nullptr) {
    static uint8_t s_iso_jmsg[GD_ISOTP_MAX_LEN];
    const uint16_t copy_len = (pdu->len <= (GD_ISOTP_MAX_LEN - 4U))
                                  ? pdu->len
                                  : (uint16_t)(GD_ISOTP_MAX_LEN - 4U);
    write_be32(s_iso_jmsg, pdu->rx_id);
    memcpy(&s_iso_jmsg[4], pdu->data, copy_len);
    const uint16_t jlen = (uint16_t)(4U + copy_len);
    const uint32_t rx_st = pdu->is_ext ? J2534_FLG_CAN_29BIT_ID : 0UL;

    for (uint8_t i = 0; i < MAX_CHANNELS; ++i) {
      const J2534Channel &ch = s_channels[i];
      if (ch.active && ch.is_isotp && ch.bus == pdu->bus) {
        if (check_channel_filters(ch, s_iso_jmsg, jlen)) {
          enqueue_rx_msg(ch.channel_id, ch.protocol_id, rx_st,
                         (uint32_t)esp_timer_get_time(), s_iso_jmsg, jlen);
        }
      }
    }
    gunkdong_isotp_release_rx();
  }

  // Service 10 Periodic Message Timers
  const uint32_t now_ms = millis();
  for (uint8_t i = 0; i < MAX_PERIODICS; ++i) {
    J2534PeriodicSlot &ps = s_periodics[i];
    if (!ps.active) continue;
    if ((uint32_t)(now_ms - ps.last_tx_ms) >= ps.interval_ms) {
      ps.last_tx_ms = now_ms;
      J2534Channel *ch = find_channel(ps.channel_id);
      if (ch == nullptr) {
        ps.active = false;
        continue;
      }
      if (ch->is_kline) {
        gunkdong_kline_tx_bytes(ps.data, ps.data_size);
      } else if (ps.data_size >= 4U) {
        const uint32_t cid = parse_be32(ps.data);
        const bool extd = ((ch->flags | ps.tx_flags) & J2534_FLG_CAN_29BIT_ID) != 0;
        const uint8_t dlc = (ps.data_size - 4U <= 8U) ? (uint8_t)(ps.data_size - 4U) : 8U;
        (void)transmit_can_or_hvwu(*ch, cid, extd, ps.tx_flags, &ps.data[4], dlc, 15UL);
      }
    }
  }
}
