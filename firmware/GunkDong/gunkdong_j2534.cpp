/*
 * GunkDong(TM) v2.1.0 - SAE J2534-1 (04.04) + GM J2534-2 PassThru Binary RPC Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Native GM Tech2Win ISO 22900-2 (GunkDongleDPDU.dll) & SAE J2534-1/2 v2.1.0 Compliance:
 *   - Exact Protocol IDs: ISO9141=0x03, ISO14230=0x04, CAN=0x05, ISO15765=0x06,
 *     ISO9141_PS=0x8002, ISO14230_PS=0x8003, CAN_PS=0x8004, ISO15765_PS=0x8005,
 *     SW_ISO15765_PS=0x8007, SW_CAN_PS=0x8008.
 *   - Concurrent Dual Raw CAN (HS-CAN TWAI0 500k + SW-CAN TWAI1 33.3k/83.3k) with
 *     asynchronous J2534_EVT_RX_MSG (0xE5) push streaming so zero ECU frames are ever
 *     dropped during PassThruWriteMsgs or synchronous IOCTLs.
 *   - Clean MS-CAN (0x030B / 95238 bps) ERR_NOT_SUPPORTED rejection without touching TWAI0.
 *   - DLC=0 (DataSize==4) SW-CAN 12V HVWU (0x100, SW_CAN_HV_TX 0x0400) with immediate
 *     TH8056KDC restoration to 33.333 kbps normal mode after TX.
 *   - Dual K-Line (K1 Pin 7 + K2 Saab Pin 8) with ISO9141_NO_CHECKSUM, TLIN1027 TX->RX
 *     echo presence check ("K-Line transceiver not populated"), configurable TIDLE/TINIL/TWUP
 *     Fast Init, and 0x55 auto-baud 5-Baud Init (incl. Saab SRS KW82 @ 8192 baud).
 */
#include "gunkdong_j2534.h"
#include "gd_blkx_c6.h"
#include "gunkdong_pins.h"
#include "gunkdong_isotp.h"
#include "gunkdong_kline.h"
#include "gunkdong_led.h"
#include "esp_timer.h"
#include <string.h>
#include <stdio.h>

namespace {

// Exact SAE J2534-1 (04.04) + J2534-2 Protocol IDs
static constexpr uint32_t J2534_PROTO_ISO9141        = 0x0003UL;
static constexpr uint32_t J2534_PROTO_ISO14230       = 0x0004UL;
static constexpr uint32_t J2534_PROTO_CAN            = 0x0005UL;
static constexpr uint32_t J2534_PROTO_ISO15765       = 0x0006UL;
static constexpr uint32_t J2534_PROTO_ISO9141_PS     = 0x8002UL;
static constexpr uint32_t J2534_PROTO_ISO14230_PS    = 0x8003UL;
static constexpr uint32_t J2534_PROTO_CAN_PS         = 0x8004UL;
static constexpr uint32_t J2534_PROTO_ISO15765_PS    = 0x8005UL;
static constexpr uint32_t J2534_PROTO_SW_ISO15765_PS = 0x8007UL;
static constexpr uint32_t J2534_PROTO_SW_CAN_PS      = 0x8008UL;

// SAE J2534-1 (04.04) Error Codes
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
static constexpr int32_t J2534_ERR_INVALID_MSG_ID      = 0x0D;
static constexpr int32_t J2534_ERR_BUFFER_EMPTY        = 0x10;
static constexpr int32_t J2534_ERR_PIN_INVALID         = 0x13;
static constexpr int32_t J2534_ERR_INVALID_FILTER_ID   = 0x16;
static constexpr int32_t J2534_ERR_INVALID_BAUDRATE    = 0x19;

// Detail reason tags sent in GdJ2534RspHdr::detail upper/lower words
static constexpr uint32_t DETAIL_KLINE_UNPOPULATED     = 0x4B30UL; // "K-Line transceiver not populated"
static constexpr uint32_t DETAIL_MSCAN_UNSUPPORTED     = 0x030BUL; // "MS-CAN pins 3/11 (0x030B) not supported"

// SAE J2534 Connect / Msg Flags & IOCTLs
static constexpr uint32_t J2534_FLG_ISO15765_FRAME_PAD  = 0x00000040UL;
static constexpr uint32_t J2534_FLG_CAN_29BIT_ID        = 0x00000100UL;
static constexpr uint32_t J2534_FLG_ISO9141_NO_CHECKSUM = 0x00000200UL;
static constexpr uint32_t J2534_FLG_SW_CAN_HV_TX        = 0x00000400UL;
static constexpr uint32_t J2534_FLG_CAN_ID_BOTH         = 0x00000800UL;
static constexpr uint32_t J2534_FLG_ISO9141_K_LINE_ONLY = 0x00001000UL;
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
static constexpr uint32_t CFG_NODE_ADDRESS              = 0x04UL;
static constexpr uint32_t CFG_NETWORK_LINE              = 0x05UL;
static constexpr uint32_t CFG_P1_MIN                    = 0x06UL;
static constexpr uint32_t CFG_P1_MAX                    = 0x07UL;
static constexpr uint32_t CFG_P2_MIN                    = 0x08UL;
static constexpr uint32_t CFG_P2_MAX                    = 0x09UL;
static constexpr uint32_t CFG_P3_MIN                    = 0x0AUL;
static constexpr uint32_t CFG_P3_MAX                    = 0x0BUL;
static constexpr uint32_t CFG_P4_MIN                    = 0x0CUL;
static constexpr uint32_t CFG_P4_MAX                    = 0x0DUL;
static constexpr uint32_t CFG_W1                        = 0x0EUL;
static constexpr uint32_t CFG_W2                        = 0x0FUL;
static constexpr uint32_t CFG_W3                        = 0x10UL;
static constexpr uint32_t CFG_W4                        = 0x11UL;
static constexpr uint32_t CFG_W5                        = 0x12UL;
static constexpr uint32_t CFG_TIDLE                     = 0x13UL;
static constexpr uint32_t CFG_TINIL                     = 0x14UL;
static constexpr uint32_t CFG_TWUP                      = 0x15UL;
static constexpr uint32_t CFG_PARITY                    = 0x16UL;
static constexpr uint32_t CFG_BIT_SAMPLE_POINT          = 0x17UL;
static constexpr uint32_t CFG_SYNC_JUMP_WIDTH           = 0x18UL;
static constexpr uint32_t CFG_W0                        = 0x19UL;
static constexpr uint32_t CFG_ISO15765_BS               = 0x1EUL;
static constexpr uint32_t CFG_ISO15765_STMIN            = 0x1FUL;
static constexpr uint32_t CFG_DATA_BITS                 = 0x20UL;
static constexpr uint32_t CFG_FIVE_BAUD_MOD             = 0x21UL;
static constexpr uint32_t CFG_BS_TX                     = 0x22UL;
static constexpr uint32_t CFG_STMIN_TX                  = 0x23UL;
static constexpr uint32_t CFG_ISO15765_WFT_MAX          = 0x25UL;
static constexpr uint32_t CFG_J1962_PINS                = 0x8001UL;

static constexpr uint8_t  MAX_CHANNELS       = 8U;
static constexpr uint8_t  MAX_FILTERS_PER_CH = 16U;
static constexpr uint8_t  MAX_PERIODICS      = 10U;
static constexpr uint8_t  RX_QUEUE_DEPTH     = 48U;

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
  uint32_t        j1962_pins;
  uint8_t         bus;          // CAN_BUS_PBUS (0) or CAN_BUS_IBUS (1)
  uint8_t         kline_pin;    // 7 or 8 for ISO9141/14230
  bool            pins_pending; // true on CAN_PS / ISO15765_PS until J1962_PINS validated
  bool            loopback;     // default false (0)
  bool            is_isotp;
  bool            is_kline;
  uint8_t         fc_bs;
  uint8_t         fc_stmin;
  uint8_t         bit_sp;       // BIT_SAMPLE_POINT (default 80)
  uint8_t         sjw;          // SYNC_JUMP_WIDTH (default 15)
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
  uint8_t  data[280];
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

uint32_t s_next_filter_id   = 100UL;
uint32_t s_next_periodic_id = 500UL;
uint8_t  s_evt_seq          = 1U;

// Wire packet assembler
static constexpr size_t MAX_RPC_PKT = sizeof(GdJ2534Hdr) + sizeof(GdJ2534WireMsg) + GD_ISOTP_MAX_LEN + 24U;
uint8_t  s_pkt_buf[MAX_RPC_PKT];
size_t   s_pkt_len     = 0;
uint32_t s_pkt_last_ms = 0;
uint8_t  s_tx_pkt[MAX_RPC_PKT];
uint8_t  s_atz_idx     = 0;
bool     s_j2534_closed_to_idle = false;
bool     s_j2534_device_open    = false;

static constexpr size_t J2534_USB_TX_Q_CAP       = 16384U;
static constexpr size_t J2534_USB_RSP_RESERVE_B  = 4352U;
uint8_t  s_j2534_tx_q[J2534_USB_TX_Q_CAP];
size_t   s_j2534_tx_head = 0U;
size_t   s_j2534_tx_tail = 0U;

bool any_j2534_channel_active() {
  for (uint8_t i = 0; i < MAX_CHANNELS; ++i) {
    if (s_channels[i].active) return true;
  }
  return false;
}

size_t j2534_tx_q_used() {
  return (s_j2534_tx_head >= s_j2534_tx_tail)
             ? (s_j2534_tx_head - s_j2534_tx_tail)
             : (J2534_USB_TX_Q_CAP - (s_j2534_tx_tail - s_j2534_tx_head));
}

size_t j2534_tx_q_free() {
  return (J2534_USB_TX_Q_CAP - 1U) - j2534_tx_q_used();
}

void pump_j2534_usb_tx() {
  int budget = 32;
  while (budget-- > 0 && s_j2534_tx_tail != s_j2534_tx_head) {
    const int avail = Serial.availableForWrite();
    if (avail <= 0) break;
    const size_t contig = (s_j2534_tx_head >= s_j2534_tx_tail)
                              ? (s_j2534_tx_head - s_j2534_tx_tail)
                              : (J2534_USB_TX_Q_CAP - s_j2534_tx_tail);
    const size_t chunk = (contig < (size_t)avail) ? contig : (size_t)avail;
    if (chunk == 0U) break;
    const size_t wr = Serial.write(&s_j2534_tx_q[s_j2534_tx_tail], chunk);
    if (wr == 0U) break;
    s_j2534_tx_tail = (s_j2534_tx_tail + wr) % J2534_USB_TX_Q_CAP;
  }
}

bool enqueue_j2534_usb_tx(const uint8_t *data, size_t len, bool is_sync_rsp) {
  if (data == nullptr || len == 0U || len >= J2534_USB_TX_Q_CAP) return false;
  pump_j2534_usb_tx();
  const size_t guard = is_sync_rsp ? 0U : J2534_USB_RSP_RESERVE_B;
  if (is_sync_rsp && j2534_tx_q_free() < len) {
    const uint32_t t0 = millis();
    while (j2534_tx_q_free() < len && (uint32_t)(millis() - t0) < 40UL) {
      pump_j2534_usb_tx();
      delayMicroseconds(100);
    }
  }
  if (j2534_tx_q_free() < (len + guard)) {
    return false;
  }
  const size_t first = ((J2534_USB_TX_Q_CAP - s_j2534_tx_head) < len)
                           ? (J2534_USB_TX_Q_CAP - s_j2534_tx_head)
                           : len;
  memcpy(&s_j2534_tx_q[s_j2534_tx_head], data, first);
  if (len > first) {
    memcpy(&s_j2534_tx_q[0], data + first, len - first);
  }
  s_j2534_tx_head = (s_j2534_tx_head + len) % J2534_USB_TX_Q_CAP;
  pump_j2534_usb_tx();
  return true;
}

bool try_send_async_rx_event(uint32_t ch_id, uint32_t proto_id, uint32_t rx_status,
                             uint32_t ts_us, const uint8_t *data, uint16_t len) {
  const uint16_t payload_len = (uint16_t)(sizeof(uint32_t) + sizeof(GdJ2534WireMsg) + len);
  const size_t total = sizeof(GdJ2534Hdr) + payload_len + sizeof(uint16_t);
  if (total > sizeof(s_tx_pkt)) {
    return false;
  }
  pump_j2534_usb_tx();
  if (j2534_tx_q_free() < (total + J2534_USB_RSP_RESERVE_B)) {
    return false; // Backpressure fallback: queue locally and flush in gunkdong_j2534_service()
  }

  GdJ2534Hdr hdr;
  hdr.magic0      = GD_J2534_MAGIC0;
  hdr.magic1      = GD_J2534_MAGIC1;
  hdr.op          = J2534_EVT_RX_MSG;
  hdr.seq         = s_evt_seq++;
  hdr.payload_len = payload_len;

  GdJ2534WireMsg wm;
  wm.protocol_id      = proto_id;
  wm.rx_status        = rx_status;
  wm.tx_flags         = 0UL;
  wm.timestamp_us     = ts_us;
  wm.extra_data_index = len;
  wm.data_size        = len;

  size_t off = 0;
  memcpy(&s_tx_pkt[off], &hdr, sizeof(hdr)); off += sizeof(hdr);
  memcpy(&s_tx_pkt[off], &ch_id, sizeof(ch_id)); off += sizeof(ch_id);
  memcpy(&s_tx_pkt[off], &wm, sizeof(wm)); off += sizeof(wm);
  if (len > 0 && data != nullptr) {
    memcpy(&s_tx_pkt[off], data, len);
    off += len;
  }
  const uint16_t crc = gunkdong_crc16_ccitt(s_tx_pkt, (uint32_t)off);
  s_tx_pkt[off]     = (uint8_t)(crc & 0xFFU);
  s_tx_pkt[off + 1] = (uint8_t)((crc >> 8) & 0xFFU);
  return enqueue_j2534_usb_tx(s_tx_pkt, total, false);
}

void enqueue_or_push_rx_msg(uint32_t ch_id, uint32_t proto_id, uint32_t rx_status,
                            uint32_t ts_us, const uint8_t *data, uint16_t len) {
  gunkdong_led_pulse_rx();
  if (try_send_async_rx_event(ch_id, proto_id, rx_status, ts_us, data, len)) {
    return;
  }
  if (len > sizeof(s_rx_q[0].data)) {
    if (len <= sizeof(s_big_rx.data)) {
      s_big_rx.occupied     = true;
      s_big_rx.channel_id   = ch_id;
      s_big_rx.protocol_id  = proto_id;
      s_big_rx.rx_status    = rx_status;
      s_big_rx.timestamp_us = ts_us;
      s_big_rx.data_size    = len;
      memcpy(s_big_rx.data, data, len);
    }
    return;
  }
  const uint8_t next = (uint8_t)((s_rx_head + 1U) % RX_QUEUE_DEPTH);
  if (next == s_rx_tail) {
    s_rx_tail = (uint8_t)((s_rx_tail + 1U) % RX_QUEUE_DEPTH);
  }
  J2534QueuedMsg &slot = s_rx_q[s_rx_head];
  slot.channel_id   = ch_id;
  slot.protocol_id  = proto_id;
  slot.rx_status    = rx_status;
  slot.timestamp_us = ts_us;
  slot.data_size    = len;
  if (len > 0 && data != nullptr) {
    memcpy(slot.data, data, len);
  }
  s_rx_head = next;
}

void flush_queued_async_rx() {
  if (s_big_rx.occupied) {
    if (try_send_async_rx_event(s_big_rx.channel_id, s_big_rx.protocol_id, s_big_rx.rx_status,
                                s_big_rx.timestamp_us, s_big_rx.data, s_big_rx.data_size)) {
      s_big_rx.occupied = false;
    } else {
      return;
    }
  }
  while (s_rx_tail != s_rx_head) {
    J2534QueuedMsg &qm = s_rx_q[s_rx_tail];
    if (qm.channel_id == 0U) {
      s_rx_tail = (uint8_t)((s_rx_tail + 1U) % RX_QUEUE_DEPTH);
      continue;
    }
    if (!try_send_async_rx_event(qm.channel_id, qm.protocol_id, qm.rx_status,
                                 qm.timestamp_us, qm.data, qm.data_size)) {
      break;
    }
    qm.channel_id = 0U;
    s_rx_tail = (uint8_t)((s_rx_tail + 1U) % RX_QUEUE_DEPTH);
  }
}

void clear_rx_for_channel(uint32_t ch_id) {
  if (s_big_rx.occupied && s_big_rx.channel_id == ch_id) {
    s_big_rx.occupied = false;
  }
  uint8_t scan = s_rx_tail;
  while (scan != s_rx_head) {
    if (s_rx_q[scan].channel_id == ch_id) {
      s_rx_q[scan].channel_id = 0U;
    }
    scan = (uint8_t)((scan + 1U) % RX_QUEUE_DEPTH);
  }
  while (s_rx_tail != s_rx_head && s_rx_q[s_rx_tail].channel_id == 0U) {
    s_rx_tail = (uint8_t)((s_rx_tail + 1U) % RX_QUEUE_DEPTH);
  }
}

J2534Channel *find_channel(uint32_t ch_id) {
  for (uint8_t i = 0; i < MAX_CHANNELS; ++i) {
    if (s_channels[i].active && s_channels[i].channel_id == ch_id) {
      return &s_channels[i];
    }
  }
  return nullptr;
}

bool any_other_kline_channel(uint32_t except_ch_id) {
  for (uint8_t i = 0; i < MAX_CHANNELS; ++i) {
    if (s_channels[i].active && s_channels[i].is_kline && s_channels[i].channel_id != except_ch_id) {
      return true;
    }
  }
  return false;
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
  hdr.magic0      = GD_J2534_MAGIC0;
  hdr.magic1      = GD_J2534_MAGIC1;
  hdr.op          = (uint8_t)(orig_op | 0x80U);
  hdr.seq         = seq;
  hdr.payload_len = payload_len;

  GdJ2534RspHdr rh;
  rh.j2534_err = err;
  rh.detail    = detail;

  memcpy(s_tx_pkt, &hdr, sizeof(hdr));
  memcpy(&s_tx_pkt[sizeof(hdr)], &rh, sizeof(rh));
  if (extra != nullptr && extra_len > 0) {
    memcpy(&s_tx_pkt[sizeof(hdr) + sizeof(rh)], extra, extra_len);
  }
  const uint16_t crc = gunkdong_crc16_ccitt(s_tx_pkt, sizeof(hdr) + payload_len);
  s_tx_pkt[sizeof(hdr) + payload_len]     = (uint8_t)(crc & 0xFFU);
  s_tx_pkt[sizeof(hdr) + payload_len + 1] = (uint8_t)((crc >> 8) & 0xFFU);
  (void)enqueue_j2534_usb_tx(s_tx_pkt, total, true);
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

bool is_supported_pbus_baud(uint32_t br) {
  // Reject 95238 bps (MS-CAN) and invalid rates so TWAI0 HS-CAN is never clobbered!
  if (br == 95238UL || br < 10000UL || br > 1000000UL) {
    return false;
  }
  return true;
}

bool is_supported_ibus_baud(uint32_t br) {
  return (br >= 10000UL && br <= 125000UL);
}

void configure_can_bus_for_channel(const J2534Channel &ch) {
  if (ch.pins_pending || gdBlkxC6OwnsBus(ch.bus)) return;
  const bool filter_ext_only = ((ch.flags & J2534_FLG_CAN_29BIT_ID) != 0) &&
                               ((ch.flags & J2534_FLG_CAN_ID_BOTH) == 0);
  if (ch.bus == CAN_BUS_PBUS) {
    const uint32_t br = (ch.baudrate != 0UL) ? ch.baudrate : PBUS_DEFAULT_BITRATE;
    gunkdong_twai_reconfig(CAN_BUS_PBUS, br, false, true);
    gunkdong_twai_set_filter(CAN_BUS_PBUS, 0, 0, filter_ext_only);
  } else if (ch.bus == CAN_BUS_IBUS) {
    const uint32_t br = (ch.baudrate != 0UL) ? ch.baudrate : IBUS_NORMAL_BITRATE;
    gunkdong_swcan_set_mode((br > 50000UL) ? SWCAN_MODE_HS_83K : SWCAN_MODE_NORMAL_33K, false);
    gunkdong_twai_reconfig(CAN_BUS_IBUS, br, false, true);
    gunkdong_twai_set_filter(CAN_BUS_IBUS, 0, 0, filter_ext_only);
  }
}

void sync_isotp_from_channel(const J2534Channel &ch, uint32_t tx_id) {
  if (ch.pins_pending || gdBlkxC6OwnsBus(ch.bus)) return;
  IsotpConfig icfg = gunkdong_isotp_get_config();
  icfg.enabled     = true;
  icfg.bus         = ch.bus;
  icfg.is_ext      = ((ch.flags & J2534_FLG_CAN_29BIT_ID) != 0) &&
                     ((ch.flags & J2534_FLG_CAN_ID_BOTH) == 0);
  icfg.pad_enable  = true;
  icfg.pad_byte    = 0x00U;
  icfg.fc_bs       = ch.fc_bs;
  icfg.fc_stmin    = ch.fc_stmin;
  icfg.tx_id       = tx_id;
  icfg.fc_tx_id    = (tx_id == 0x7DFUL || tx_id == 0x101UL) ? 0UL : tx_id;

  icfg.rx_id   = 0U;
  icfg.rx_mask = 0U;
  bool matched_exact = false;
  for (uint8_t i = 0; i < MAX_FILTERS_PER_CH; ++i) {
    const J2534FilterSlot &f = ch.filters[i];
    if (f.active && f.type == 3UL && f.mask_len >= 4U) {
      const uint32_t fc_id = parse_be32(f.fc);
      if (tx_id == 0U || fc_id == tx_id) {
        icfg.rx_mask  = parse_be32(f.mask);
        icfg.rx_id    = parse_be32(f.pattern);
        icfg.fc_tx_id = fc_id;
        matched_exact = true;
        break;
      }
    }
  }
  if (!matched_exact) {
    // Union all active FLOW_CONTROL_FILTER patterns on this channel (handles functional 0x7DF / 0x101)
    bool any_fc = false;
    uint32_t u_pat = 0UL, u_msk = 0xFFFFFFFFUL;
    for (uint8_t i = 0; i < MAX_FILTERS_PER_CH; ++i) {
      const J2534FilterSlot &f = ch.filters[i];
      if (f.active && f.type == 3UL && f.mask_len >= 4U) {
        const uint32_t fm = parse_be32(f.mask);
        const uint32_t fp = parse_be32(f.pattern) & fm;
        if (!any_fc) {
          u_pat  = fp;
          u_msk  = fm;
          any_fc = true;
        } else {
          const uint32_t diff = u_pat ^ fp;
          u_msk = (u_msk & fm) & ~diff;
          u_pat &= u_msk;
        }
      }
    }
    if (any_fc && u_msk != 0UL) {
      icfg.rx_id    = u_pat;
      icfg.rx_mask  = u_msk;
      icfg.fc_tx_id = 0UL;
    } else if (!icfg.is_ext && tx_id == 0x7DFUL) {
      icfg.rx_id    = 0x7E8UL;
      icfg.rx_mask  = 0x7F8UL;
      icfg.fc_tx_id = 0UL;
    } else if (!icfg.is_ext && tx_id == 0x101UL) {
      icfg.rx_id    = 0x640UL;
      icfg.rx_mask  = 0x7E0UL;
      icfg.fc_tx_id = 0UL;
    } else {
      // Never leave rx_mask==0 wildcard active on live car CAN broadcasts!
      icfg.rx_id   = 0x1FFFFFFFUL;
      icfg.rx_mask = 0x1FFFFFFFUL;
    }
  }
  gunkdong_isotp_configure(icfg);
}

void pump_kline_rx_frames() {
  uint8_t kbuf[272];
  uint32_t start_us = 0;
  size_t n = 0;
  while ((n = gunkdong_kline_poll_frame(kbuf, sizeof(kbuf), &start_us)) > 0U) {
    const uint8_t active_pin = gunkdong_kline_get_active_pin();
    for (uint8_t i = 0; i < MAX_CHANNELS; ++i) {
      const J2534Channel &ch = s_channels[i];
      if (!ch.active || !ch.is_kline) continue;
      if (active_pin != 0U && ch.kline_pin != active_pin) continue;
      if (check_channel_filters(ch, kbuf, (uint16_t)n)) {
        enqueue_or_push_rx_msg(ch.channel_id, ch.protocol_id, 0UL,
                               (start_us != 0U) ? start_us : (uint32_t)esp_timer_get_time(),
                               kbuf, (uint16_t)n);
      }
    }
  }
}

GdTwaiTxStatus transmit_can_or_hvwu(const J2534Channel &ch, uint32_t can_id, bool extd,
                                    uint32_t tx_flags, const uint8_t *payload, uint8_t dlc,
                                    uint32_t timeout_ms) {
  if (gdBlkxC6OwnsBus(ch.bus)) {
    return GD_TWAI_TX_DISABLED;
  }
  const int wait_ms = (timeout_ms == 0UL) ? 35 : ((timeout_ms > 250UL) ? 250 : (int)timeout_ms);
  const bool hv_wake = (ch.bus == CAN_BUS_IBUS) &&
                       ((tx_flags & (J2534_FLG_SW_CAN_HV_TX | J2534_FLG_SW_CAN_HV_TX_ALT)) != 0);
  if (hv_wake) {
    // SW_CAN_HV_TX (0x0400): pulse TH8056KDC in 12V HVWU mode for TX (incl. DLC=0 0x100 wakeup),
    // then immediately restore TH8056KDC to normal 33.333 kbps mode right after TX!
    if (gunkdong_twai_get_bitrate(CAN_BUS_IBUS) != IBUS_NORMAL_BITRATE) {
      gunkdong_twai_reconfig(CAN_BUS_IBUS, IBUS_NORMAL_BITRATE, false, true);
    }
    gunkdong_led_set_hvwu(true);
    gunkdong_swcan_set_mode(SWCAN_MODE_HVWU_12V, false);
    delayMicroseconds(250);
    const GdTwaiTxStatus st = gunkdong_twai_tx_ex(CAN_BUS_IBUS, can_id, extd, false, payload, dlc,
                                                  (wait_ms < 35) ? 35 : wait_ms);
    gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, false);
    gunkdong_led_set_hvwu(false);
    return st;
  }
  return gunkdong_twai_tx_ex(ch.bus, can_id, extd, false, payload, dlc, wait_ms);
}

bool determine_tx_extd(const J2534Channel &ch, uint32_t msg_tx_flags) {
  if ((msg_tx_flags & J2534_FLG_CAN_29BIT_ID) != 0) return true;
  if ((ch.flags & J2534_FLG_CAN_ID_BOTH) != 0) return false;
  return (ch.flags & J2534_FLG_CAN_29BIT_ID) != 0;
}

void handle_j2534_op(const GdJ2534Hdr &hdr, const uint8_t *pl) {
  // Drain any pending bus frames BEFORE handling command so async RX packets preserve wire order
  gunkdong_twai_service();
  GunkCanMsg pre_cm;
  while (gunkdong_twai_rx_pop(pre_cm)) {
    gunkdong_j2534_on_can_rx(pre_cm);
  }
  pump_kline_rx_frames();
  flush_queued_async_rx();

  switch (hdr.op) {
    case J2534_OP_OPEN: {
      s_j2534_device_open    = true;
      s_j2534_closed_to_idle = false;
      send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 1UL);
      break;
    }

    case J2534_OP_CLOSE: {
      gunkdong_kline_close();
      gunkdong_j2534_reset();
      send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, 0UL);
      const uint32_t t_flush = millis();
      while (s_j2534_tx_tail != s_j2534_tx_head && (uint32_t)(millis() - t_flush) < 20UL) {
        pump_j2534_usb_tx();
        delayMicroseconds(100);
      }
      s_j2534_closed_to_idle = true;
      break;
    }

    case J2534_OP_READ_VERSION: {
      char vers[240];
      memset(vers, 0, sizeof(vers));
      snprintf(&vers[0], 79, "GunkDong ESP32-C6 FW %s", GUNKDONG_FW_VERSION_STR);
      snprintf(&vers[80], 79, "%s", GUNKDONG_FW_VERSION_STR);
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
      ch.channel_id  = (uint32_t)(slot + 1);
      ch.protocol_id = req.protocol_id;
      ch.flags       = req.flags;
      ch.baudrate    = req.baudrate;
      ch.loopback    = false; // Default LOOPBACK = 0 (NEVER echo TX into RX unless LOOPBACK=1!)
      ch.bit_sp      = 80U;
      ch.sjw         = 15U;

      if (req.protocol_id == J2534_PROTO_CAN || req.protocol_id == J2534_PROTO_ISO15765) {
        const uint32_t br = (req.baudrate != 0UL) ? req.baudrate : PBUS_DEFAULT_BITRATE;
        if (!is_supported_pbus_baud(br)) {
          // Reject unsupported 95238 MS-CAN baudrate on fixed Pins 6/14 without touching TWAI0!
          send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_NOT_SUPPORTED, DETAIL_MSCAN_UNSUPPORTED);
          break;
        }
        ch.bus          = CAN_BUS_PBUS;
        ch.baudrate     = br;
        ch.j1962_pins   = 0x060EUL;
        ch.pins_pending = false;
        ch.is_isotp     = (req.protocol_id == J2534_PROTO_ISO15765);
        configure_can_bus_for_channel(ch);
        if (ch.is_isotp) sync_isotp_from_channel(ch, 0x7E0UL);
      } else if (req.protocol_id == J2534_PROTO_CAN_PS || req.protocol_id == J2534_PROTO_ISO15765_PS) {
        // Pin-switched CAN (0x8004) / ISO15765_PS (0x8005): defer touching TWAI0/TWAI1 until
        // SET_CONFIG(J1962_PINS) validates pins so MS-CAN (0x030B @ 95238) never clobbers HS-CAN!
        ch.bus          = CAN_BUS_PBUS;
        ch.baudrate     = (req.baudrate != 0UL) ? req.baudrate : PBUS_DEFAULT_BITRATE;
        ch.j1962_pins   = 0UL;
        ch.pins_pending = true;
        ch.is_isotp     = (req.protocol_id == J2534_PROTO_ISO15765_PS);
      } else if (req.protocol_id == J2534_PROTO_SW_CAN_PS || req.protocol_id == J2534_PROTO_SW_ISO15765_PS) {
        const uint32_t br = (req.baudrate != 0UL) ? req.baudrate : IBUS_NORMAL_BITRATE;
        if (!is_supported_ibus_baud(br)) {
          send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_BAUDRATE, br);
          break;
        }
        ch.bus          = CAN_BUS_IBUS;
        ch.baudrate     = br;
        ch.j1962_pins   = 0x0100UL;
        ch.pins_pending = false;
        ch.is_isotp     = (req.protocol_id == J2534_PROTO_SW_ISO15765_PS);
        configure_can_bus_for_channel(ch);
        if (ch.is_isotp) sync_isotp_from_channel(ch, 0x240UL);
      } else if (req.protocol_id == J2534_PROTO_ISO9141 || req.protocol_id == J2534_PROTO_ISO14230 ||
                 req.protocol_id == J2534_PROTO_ISO9141_PS || req.protocol_id == J2534_PROTO_ISO14230_PS) {
        const uint32_t br = (req.baudrate != 0UL) ? req.baudrate : 10400UL;
        ch.is_kline     = true;
        ch.baudrate     = br;
        ch.kline_pin    = 7U; // Default K1 Pin 7; _PS updates via SET_CONFIG(J1962_PINS)
        ch.j1962_pins   = 0x0700UL;
        ch.pins_pending = false;
        gunkdong_kline_reset_j2534_params();
        if (req.protocol_id == J2534_PROTO_ISO9141 || req.protocol_id == J2534_PROTO_ISO14230) {
          (void)gunkdong_kline_select_pin(7U, br, 5000U, true, false, false);
        }
      } else {
        send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_PROTOCOL_ID, req.protocol_id);
        break;
      }

      ch.active           = true;
      s_j2534_device_open = true;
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
      if (ch->is_kline && !any_other_kline_channel(ch_id)) {
        gunkdong_kline_close();
      }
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
      if (ch->pins_pending) {
        if (!is_supported_pbus_baud(ch->baudrate)) {
          send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_NOT_SUPPORTED, (DETAIL_MSCAN_UNSUPPORTED << 16));
          break;
        }
        ch->bus          = CAN_BUS_PBUS;
        ch->j1962_pins   = 0x060EUL;
        ch->pins_pending = false;
        configure_can_bus_for_channel(*ch);
      }

      size_t off = 8U;
      uint32_t sent_cnt = 0;
      gunkdong_led_pulse_tx();
      while (off + sizeof(GdJ2534WireMsg) <= hdr.payload_len) {
        GdJ2534WireMsg wm;
        memcpy(&wm, pl + off, sizeof(wm));
        off += sizeof(wm);
        if (off + wm.data_size > hdr.payload_len) break;
        const uint8_t *mdata = pl + off;
        off += wm.data_size;

        if (ch->is_kline) {
          if (wm.data_size == 0U || wm.data_size > 298U) {
            send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_MSG, sent_cnt);
            return;
          }
          // Ensure active pin & flush any pending ECU RX bytes BEFORE TX so RX & echo never mix
          pump_kline_rx_frames();
          if (gunkdong_kline_get_active_pin() != ch->kline_pin) {
            KlineJ2534Params kp;
            gunkdong_kline_get_j2534_params(kp);
            (void)gunkdong_kline_select_pin(ch->kline_pin, ch->baudrate ? ch->baudrate : 10400UL,
                                            kp.p4_min_us, true, false, false);
          }

          uint8_t kbuf[300];
          size_t klen = wm.data_size;
          memcpy(kbuf, mdata, klen);
          // ISO9141_NO_CHECKSUM (0x0200): transmit raw bytes verbatim (KW82 has 16-bit BE checksum, KW2000 has 8-bit)
          if ((ch->flags & J2534_FLG_ISO9141_NO_CHECKSUM) == 0 &&
              (wm.tx_flags & J2534_FLG_ISO9141_NO_CHECKSUM) == 0) {
            kbuf[klen] = gunkdong_kline_calc_checksum(kbuf, klen);
            klen++;
          }

          size_t sent_bytes = 0;
          const KlineStatus kst = gunkdong_kline_tx_bytes_checked(kbuf, klen, &sent_bytes);
          if (kst != KLINE_OK || sent_bytes != klen) {
            const uint32_t reason = (kst == KLINE_ERR_UNPOPULATED) ? DETAIL_KLINE_UNPOPULATED : 0xAC00UL;
            send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_TIMEOUT, (reason << 16) | (sent_cnt & 0xFFFFUL));
            return;
          }
          if (ch->loopback) {
            enqueue_or_push_rx_msg(ch->channel_id, ch->protocol_id, J2534_RX_TX_MSG_TYPE,
                                   (uint32_t)esp_timer_get_time(), mdata, wm.data_size);
          }
          sent_cnt++;
        } else if (ch->is_isotp) {
          static constexpr uint16_t J2534_MAX_CLASSIC_ISOTP_WIRE = 4U + ISOTP_CLASSIC_MAX_PDU_LEN; // 4099 B
          if (wm.data_size < 5U || wm.data_size > J2534_MAX_CLASSIC_ISOTP_WIRE) {
            send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_MSG, sent_cnt);
            return;
          }
          if (gdBlkxC6OwnsBus(ch->bus)) {
            send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_FAILED, (0xB0FFUL << 16) | (sent_cnt & 0xFFFFUL));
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
            enqueue_or_push_rx_msg(ch->channel_id, ch->protocol_id, J2534_RX_TX_MSG_TYPE,
                                   (uint32_t)esp_timer_get_time(), mdata, wm.data_size);
          }
          sent_cnt++;
        } else {
          // Raw CAN / CAN_PS / SW_CAN_PS: permit DataSize >= 4 (dlc = 0..8, incl. DLC=0 0x100 HVWU!)
          if (wm.data_size < 4U || wm.data_size > 12U) {
            send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_INVALID_MSG, sent_cnt);
            return;
          }
          const uint32_t can_id = parse_be32(mdata);
          const bool extd = determine_tx_extd(*ch, wm.tx_flags);
          const uint8_t dlc = (uint8_t)(wm.data_size - 4U);
          const GdTwaiTxStatus tw_st = transmit_can_or_hvwu(*ch, can_id, extd, wm.tx_flags,
                                                            &mdata[4], dlc, timeout_ms);
          // Drain any immediate ECU reply frames BEFORE sending synchronous WRITE_MSGS response!
          gunkdong_twai_service();
          GunkCanMsg rx_after;
          while (gunkdong_twai_rx_pop(rx_after)) {
            gunkdong_j2534_on_can_rx(rx_after);
          }
          flush_queued_async_rx();

          if (tw_st != GD_TWAI_TX_OK) {
            const int32_t jerr = (tw_st == GD_TWAI_TX_BUS_OFF) ? J2534_ERR_FAILED : J2534_ERR_TIMEOUT;
            const uint32_t reason = (tw_st == GD_TWAI_TX_BUS_OFF) ? 0xB0FFUL : 0xAC00UL;
            send_j2534_rsp(hdr.op, hdr.seq, jerr, (reason << 16) | (sent_cnt & 0xFFFFUL));
            return;
          }
          if (ch->loopback) {
            enqueue_or_push_rx_msg(ch->channel_id, ch->protocol_id, J2534_RX_TX_MSG_TYPE,
                                   (uint32_t)esp_timer_get_time(), mdata, wm.data_size);
          }
          sent_cnt++;
        }
      }
      send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, sent_cnt);
      break;
    }

    case J2534_OP_READ_MSGS: {
      // Backwards-compatible fallback poll (v2.1.0 DLL demuxes async J2534_EVT_RX_MSG 0xE5 locally)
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

        if (s_big_rx.occupied && s_big_rx.channel_id == ch_id && count < max_msgs) {
          if (out_off + sizeof(GdJ2534WireMsg) + s_big_rx.data_size <= sizeof(s_read_out)) {
            GdJ2534WireMsg wm = {
              s_big_rx.protocol_id, s_big_rx.rx_status, 0UL,
              s_big_rx.timestamp_us, s_big_rx.data_size, s_big_rx.data_size
            };
            memcpy(&s_read_out[out_off], &wm, sizeof(wm));
            out_off += sizeof(wm);
            memcpy(&s_read_out[out_off], s_big_rx.data, s_big_rx.data_size);
            out_off += s_big_rx.data_size;
            s_big_rx.occupied = false;
            count++;
          }
        }

        uint8_t scan = s_rx_tail;
        while (scan != s_rx_head && count < max_msgs) {
          J2534QueuedMsg &qm = s_rx_q[scan];
          if (qm.channel_id == ch_id) {
            if (out_off + sizeof(GdJ2534WireMsg) + qm.data_size > sizeof(s_read_out)) {
              break;
            }
            GdJ2534WireMsg wm = {
              qm.protocol_id, qm.rx_status, 0UL, qm.timestamp_us, qm.data_size, qm.data_size
            };
            memcpy(&s_read_out[out_off], &wm, sizeof(wm));
            out_off += sizeof(wm);
            memcpy(&s_read_out[out_off], qm.data, qm.data_size);
            out_off += qm.data_size;
            qm.channel_id = 0;
            count++;
          }
          scan = (uint8_t)((scan + 1U) % RX_QUEUE_DEPTH);
        }
        while (s_rx_tail != s_rx_head && s_rx_q[s_rx_tail].channel_id == 0) {
          s_rx_tail = (uint8_t)((s_rx_tail + 1U) % RX_QUEUE_DEPTH);
        }

        if (count > 0 || timeout_ms == 0) break;
        delayMicroseconds(250);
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
      f.active   = true;
      f.id       = s_next_filter_id++;
      f.type     = req.filter_type;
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
      ps.active      = true;
      ps.msg_id      = s_next_periodic_id++;
      ps.channel_id  = req.channel_id;
      ps.interval_ms = (req.interval_ms >= 5UL) ? req.interval_ms : 5UL;
      ps.last_tx_ms  = millis();
      ps.tx_flags    = req.tx_flags;
      ps.data_size   = (req.data_size <= 16U) ? req.data_size : 16U;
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
          if (ch->is_kline) gunkdong_kline_clear_rx();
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
          if (ch->is_kline || ch->bus != CAN_BUS_IBUS || gdBlkxC6OwnsBus(CAN_BUS_IBUS)) {
            send_j2534_rsp(hdr.op, hdr.seq,
                           gdBlkxC6OwnsBus(CAN_BUS_IBUS) ? J2534_ERR_FAILED : J2534_ERR_NOT_SUPPORTED, 0UL);
            break;
          }
          gunkdong_swcan_set_mode(SWCAN_MODE_HS_83K, true);
          ch->baudrate = IBUS_HISPEED_BITRATE;
          send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, IBUS_HISPEED_BITRATE);
          break;

        case IOCTL_SW_CAN_NS:
          if (ch->is_kline || ch->bus != CAN_BUS_IBUS || gdBlkxC6OwnsBus(CAN_BUS_IBUS)) {
            send_j2534_rsp(hdr.op, hdr.seq,
                           gdBlkxC6OwnsBus(CAN_BUS_IBUS) ? J2534_ERR_FAILED : J2534_ERR_NOT_SUPPORTED, 0UL);
            break;
          }
          gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, true);
          ch->baudrate = IBUS_NORMAL_BITRATE;
          send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, IBUS_NORMAL_BITRATE);
          break;

        case IOCTL_FIVE_BAUD_INIT: {
          if (!ch->is_kline) {
            send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_NOT_SUPPORTED, 0UL);
            break;
          }
          const uint8_t addr = (req.extra_len > 0) ? req.extra[0] : 0x33U;
          const KlineInitResult kr = gunkdong_kline_slow_init_5baud(
              ch->kline_pin, addr, ch->baudrate ? ch->baudrate : 10400UL,
              ch->protocol_id == J2534_PROTO_ISO9141 || ch->protocol_id == J2534_PROTO_ISO9141_PS);
          if (kr.status != KLINE_OK) {
            const uint32_t det = (kr.status == KLINE_ERR_UNPOPULATED) ? DETAIL_KLINE_UNPOPULATED : 0UL;
            send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_TIMEOUT, det);
          } else {
            if (kr.detected_baud != 0UL) {
              ch->baudrate = kr.detected_baud; // Store measured baud (e.g. 8192) for GET_CONFIG(DATA_RATE)!
            }
            uint8_t kw[2] = {kr.kw1, kr.kw2};
            send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, ch->baudrate, kw, 2U);
            // Immediately flush any early KW82 ECU frames already arriving right after ~KB2!
            pump_kline_rx_frames();
            flush_queued_async_rx();
          }
          break;
        }

        case IOCTL_FAST_INIT: {
          if (!ch->is_kline) {
            send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_NOT_SUPPORTED, 0UL);
            break;
          }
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
            const uint32_t det = (kr.status == KLINE_ERR_UNPOPULATED) ? DETAIL_KLINE_UNPOPULATED : 0UL;
            send_j2534_rsp(hdr.op, hdr.seq, J2534_ERR_TIMEOUT, det);
          } else {
            send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, kr.rx_len, kr.rx_buf, kr.rx_len);
          }
          break;
        }

        case IOCTL_GET_CONFIG: {
          uint32_t val = 0;
          KlineJ2534Params kp;
          gunkdong_kline_get_j2534_params(kp);
          switch (req.param_id) {
            case CFG_DATA_RATE:        val = ch->baudrate; break;
            case CFG_LOOPBACK:         val = ch->loopback ? 1UL : 0UL; break;
            case CFG_P1_MIN:           val = (uint32_t)kp.p1_min_ms * 2UL; break;
            case CFG_P1_MAX:           val = (uint32_t)kp.p1_max_ms * 2UL; break;
            case CFG_P2_MIN:           val = (uint32_t)kp.p2_min_ms * 2UL; break;
            case CFG_P2_MAX:           val = (uint32_t)kp.p2_max_ms * 2UL; break;
            case CFG_P3_MIN:           val = (uint32_t)kp.p3_min_ms * 2UL; break;
            case CFG_P3_MAX:           val = (uint32_t)kp.p3_max_ms * 2UL; break;
            case CFG_P4_MIN:           val = (uint32_t)(kp.p4_min_us / 500U); break;
            case CFG_P4_MAX:           val = (uint32_t)(kp.p4_max_us / 500U); break;
            case CFG_W1:               val = kp.w1_ms; break;
            case CFG_W2:               val = kp.w2_ms; break;
            case CFG_W3:               val = kp.w3_ms; break;
            case CFG_W4:               val = kp.w4_ms; break;
            case CFG_W5:               val = kp.w5_ms; break;
            case CFG_W0:               val = kp.w0_ms; break;
            case CFG_TIDLE:            val = kp.tidle_ms; break;
            case CFG_TINIL:            val = kp.tinil_ms; break;
            case CFG_TWUP:             val = kp.twup_ms; break;
            case CFG_PARITY:           val = kp.parity; break;
            case CFG_BIT_SAMPLE_POINT: val = ch->bit_sp; break;
            case CFG_SYNC_JUMP_WIDTH:  val = ch->sjw; break;
            case CFG_ISO15765_BS:      val = ch->fc_bs; break;
            case CFG_ISO15765_STMIN:   val = ch->fc_stmin; break;
            case CFG_DATA_BITS:        val = kp.data_bits; break;
            case CFG_FIVE_BAUD_MOD:    val = kp.five_baud_mod; break;
            case CFG_J1962_PINS:       val = ch->j1962_pins; break;
            default:                   val = 0UL; break;
          }
          send_j2534_rsp(hdr.op, hdr.seq, J2534_STATUS_NOERROR, val);
          break;
        }

        case IOCTL_SET_CONFIG: {
          KlineJ2534Params kp;
          gunkdong_kline_get_j2534_params(kp);
          int32_t cfg_err = J2534_STATUS_NOERROR;
          uint32_t cfg_det = 0UL;

          switch (req.param_id) {
            case CFG_DATA_RATE: {
              if (req.param_val == 0UL) {
                cfg_err = J2534_ERR_INVALID_IOCTL_VALUE;
                break;
              }
              if (ch->is_kline) {
                ch->baudrate = req.param_val;
                if (gunkdong_kline_get_active_pin() == ch->kline_pin) {
                  (void)gunkdong_kline_select_pin(ch->kline_pin, ch->baudrate, kp.p4_min_us, true, false, false);
                }
              } else if (!ch->pins_pending) {
                if (ch->bus == CAN_BUS_PBUS && !is_supported_pbus_baud(req.param_val)) {
                  cfg_err = J2534_ERR_NOT_SUPPORTED;
                  cfg_det = DETAIL_MSCAN_UNSUPPORTED;
                  break;
                }
                if (ch->bus == CAN_BUS_IBUS && !is_supported_ibus_baud(req.param_val)) {
                  cfg_err = J2534_ERR_INVALID_IOCTL_VALUE;
                  break;
                }
                ch->baudrate = req.param_val;
                configure_can_bus_for_channel(*ch);
              } else {
                ch->baudrate = req.param_val;
              }
              break;
            }

            case CFG_LOOPBACK:
              ch->loopback = (req.param_val != 0UL);
              break;

            case CFG_P1_MIN: kp.p1_min_ms = (uint16_t)(req.param_val / 2UL); gunkdong_kline_set_j2534_params(kp); break;
            case CFG_P1_MAX: kp.p1_max_ms = (uint16_t)((req.param_val >= 2UL) ? (req.param_val / 2UL) : 1UL); gunkdong_kline_set_j2534_params(kp); break;
            case CFG_P2_MIN: kp.p2_min_ms = (uint16_t)(req.param_val / 2UL); gunkdong_kline_set_j2534_params(kp); break;
            case CFG_P2_MAX: kp.p2_max_ms = (uint16_t)(req.param_val / 2UL); gunkdong_kline_set_j2534_params(kp); break;
            case CFG_P3_MIN: kp.p3_min_ms = (uint16_t)(req.param_val / 2UL); gunkdong_kline_set_j2534_params(kp); break;
            case CFG_P3_MAX: kp.p3_max_ms = (uint16_t)(req.param_val / 2UL); gunkdong_kline_set_j2534_params(kp); break;
            case CFG_P4_MIN: kp.p4_min_us = (uint16_t)(req.param_val * 500UL); gunkdong_kline_set_j2534_params(kp); break;
            case CFG_P4_MAX: kp.p4_max_us = (uint16_t)(req.param_val * 500UL); gunkdong_kline_set_j2534_params(kp); break;
            case CFG_W1:     kp.w1_ms = (uint16_t)req.param_val; gunkdong_kline_set_j2534_params(kp); break;
            case CFG_W2:     kp.w2_ms = (uint16_t)req.param_val; gunkdong_kline_set_j2534_params(kp); break;
            case CFG_W3:     kp.w3_ms = (uint16_t)req.param_val; gunkdong_kline_set_j2534_params(kp); break;
            case CFG_W4:     kp.w4_ms = (uint16_t)req.param_val; gunkdong_kline_set_j2534_params(kp); break;
            case CFG_W5:     kp.w5_ms = (uint16_t)req.param_val; gunkdong_kline_set_j2534_params(kp); break;
            case CFG_W0:     kp.w0_ms = (uint16_t)req.param_val; gunkdong_kline_set_j2534_params(kp); break;
            case CFG_TIDLE:  kp.tidle_ms = (uint16_t)req.param_val; gunkdong_kline_set_j2534_params(kp); break;
            case CFG_TINIL:  kp.tinil_ms = (uint16_t)req.param_val; gunkdong_kline_set_j2534_params(kp); break;
            case CFG_TWUP:   kp.twup_ms = (uint16_t)req.param_val; gunkdong_kline_set_j2534_params(kp); break;
            case CFG_PARITY: kp.parity = (uint8_t)req.param_val; gunkdong_kline_set_j2534_params(kp); break;
            case CFG_DATA_BITS:     kp.data_bits = (uint8_t)req.param_val; gunkdong_kline_set_j2534_params(kp); break;
            case CFG_FIVE_BAUD_MOD: kp.five_baud_mod = (uint8_t)req.param_val; gunkdong_kline_set_j2534_params(kp); break;

            case CFG_BIT_SAMPLE_POINT:
              ch->bit_sp = (uint8_t)req.param_val; // Accept 80, return STATUS_NOERROR (0)
              break;

            case CFG_SYNC_JUMP_WIDTH:
              ch->sjw = (uint8_t)req.param_val;    // Accept 15, return STATUS_NOERROR (0)
              break;

            case CFG_ISO15765_BS:
              ch->fc_bs = (uint8_t)req.param_val;
              if (ch->is_isotp) sync_isotp_from_channel(*ch, 0);
              break;

            case CFG_ISO15765_STMIN:
              ch->fc_stmin = (uint8_t)req.param_val;
              if (ch->is_isotp) sync_isotp_from_channel(*ch, 0);
              break;

            case CFG_J1962_PINS: {
              const uint32_t pins = req.param_val & 0xFFFFUL;
              if (ch->is_kline) {
                // J1962_PINS = (K << 8) | L: select K1 when K==7 (incl. 0x0700 and 0x0708 — ignore low L-line
                // nibble so Saab Pin 8 ABS is never pulsed as an L-line!) and K2 when K==8 (0x0800).
                uint8_t k_pin = (uint8_t)((pins >> 8) & 0xFFU);
                if (k_pin == 0U) k_pin = (uint8_t)(pins & 0xFFU);
                if (k_pin != 7U && k_pin != 8U) {
                  cfg_err = J2534_ERR_NOT_SUPPORTED;
                  cfg_det = pins;
                  break;
                }
                ch->kline_pin  = k_pin;
                ch->j1962_pins = ((uint32_t)k_pin << 8);
                (void)gunkdong_kline_select_pin(k_pin, ch->baudrate ? ch->baudrate : 10400UL,
                                                kp.p4_min_us, true, false, false);
              } else if (ch->protocol_id == J2534_PROTO_SW_CAN_PS ||
                         ch->protocol_id == J2534_PROTO_SW_ISO15765_PS) {
                if (pins == 0x0100UL || pins == 0x0001UL) {
                  ch->bus          = CAN_BUS_IBUS;
                  ch->j1962_pins   = 0x0100UL;
                  ch->pins_pending = false;
                } else {
                  cfg_err = J2534_ERR_NOT_SUPPORTED;
                  cfg_det = pins;
                }
              } else {
                // CAN / CAN_PS / ISO15765 / ISO15765_PS
                if (pins == 0x060EUL) {
                  if (!is_supported_pbus_baud(ch->baudrate)) {
                    cfg_err = J2534_ERR_NOT_SUPPORTED;
                    cfg_det = DETAIL_MSCAN_UNSUPPORTED;
                    break;
                  }
                  ch->bus          = CAN_BUS_PBUS;
                  ch->j1962_pins   = 0x060EUL;
                  ch->pins_pending = false;
                  configure_can_bus_for_channel(*ch);
                  if (ch->is_isotp) sync_isotp_from_channel(*ch, 0x7E0UL);
                } else if ((ch->protocol_id == J2534_PROTO_CAN_PS ||
                            ch->protocol_id == J2534_PROTO_ISO15765_PS) &&
                           (pins == 0x0100UL || pins == 0x0001UL)) {
                  if (!is_supported_ibus_baud(ch->baudrate)) {
                    cfg_err = J2534_ERR_NOT_SUPPORTED;
                    cfg_det = pins;
                    break;
                  }
                  ch->bus          = CAN_BUS_IBUS;
                  ch->j1962_pins   = 0x0100UL;
                  ch->pins_pending = false;
                  configure_can_bus_for_channel(*ch);
                  if (ch->is_isotp) sync_isotp_from_channel(*ch, 0x240UL);
                } else {
                  // Reject unsupported MS-CAN (0x030B Pins 3/11) without touching TWAI0!
                  cfg_err = J2534_ERR_NOT_SUPPORTED;
                  cfg_det = (pins == 0x030BUL) ? DETAIL_MSCAN_UNSUPPORTED : pins;
                }
              }
              break;
            }

            case CFG_NODE_ADDRESS:
            case CFG_NETWORK_LINE:
            case CFG_BS_TX:
            case CFG_STMIN_TX:
            case CFG_ISO15765_WFT_MAX:
            default:
              break;
          }

          send_j2534_rsp(hdr.op, hdr.seq, cfg_err, cfg_det);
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
  s_j2534_device_open = false;
  s_j2534_tx_head     = 0U;
  s_j2534_tx_tail     = 0U;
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

bool gunkdong_j2534_is_open() {
  return s_j2534_device_open || any_j2534_channel_active();
}

bool gunkdong_j2534_feed_byte(uint8_t b) {
  // Hot-escape "\rATZ\r" is disabled whenever J2534 is open so binary flash payloads cannot trigger it
  if (!gunkdong_j2534_is_open()) {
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
  } else {
    s_atz_idx = 0U;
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
  // Feed ISO-TP if any ISO15765 channel is active on this bus
  for (uint8_t i = 0; i < MAX_CHANNELS; ++i) {
    if (s_channels[i].active && !s_channels[i].pins_pending &&
        s_channels[i].is_isotp && s_channels[i].bus == msg.bus) {
      (void)gunkdong_isotp_on_can_rx(msg);
      break;
    }
  }

  // Always deliver raw CAN frames to active raw CAN / CAN_PS / SW_CAN_PS channels on this bus!
  uint8_t jmsg[12];
  write_be32(jmsg, msg.id);
  memcpy(&jmsg[4], msg.data, msg.dlc);
  const uint16_t jlen = (uint16_t)(4U + msg.dlc);
  const uint32_t rx_st = msg.extd ? J2534_FLG_CAN_29BIT_ID : 0UL;

  for (uint8_t i = 0; i < MAX_CHANNELS; ++i) {
    const J2534Channel &ch = s_channels[i];
    if (!ch.active || ch.pins_pending || ch.is_kline || ch.is_isotp || ch.bus != msg.bus) continue;
    // Enforce 11-bit vs 29-bit channel flag if CAN_ID_BOTH is not set
    if ((ch.flags & J2534_FLG_CAN_ID_BOTH) == 0) {
      const bool want_ext = (ch.flags & J2534_FLG_CAN_29BIT_ID) != 0;
      if (msg.extd != want_ext) continue;
    }
    if (check_channel_filters(ch, jmsg, jlen)) {
      enqueue_or_push_rx_msg(ch.channel_id, ch.protocol_id, rx_st, msg.timestamp_us, jmsg, jlen);
    }
  }
}

void gunkdong_j2534_service() {
  pump_j2534_usb_tx();
  gunkdong_isotp_service();
  pump_kline_rx_frames();
  flush_queued_async_rx();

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
      if (ch.active && !ch.pins_pending && ch.is_isotp && ch.bus == pdu->bus) {
        if (check_channel_filters(ch, s_iso_jmsg, jlen)) {
          enqueue_or_push_rx_msg(ch.channel_id, ch.protocol_id, rx_st,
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
      if (ch == nullptr || ch->pins_pending) {
        ps.active = false;
        continue;
      }
      if (ch->is_kline) {
        pump_kline_rx_frames();
        (void)gunkdong_kline_tx_bytes(ps.data, ps.data_size);
      } else if (ps.data_size >= 4U) {
        const uint32_t cid = parse_be32(ps.data);
        const bool extd = determine_tx_extd(*ch, ps.tx_flags);
        const uint8_t dlc = (ps.data_size - 4U <= 8U) ? (uint8_t)(ps.data_size - 4U) : 8U;
        (void)transmit_can_or_hvwu(*ch, cid, extd, ps.tx_flags, &ps.data[4], dlc, 15UL);
      }
    }
  }
}
