/*
 * GunkDong(TM) v1.0 - On-Dongle Hardware-Timed ISO-TP (ISO 15765-2) Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Offloads multi-frame ISO 15765-2 segmentation, FlowControl (0x30), microsecond
 * STmin pacing (with 1.5 ms P-Bus / 5.0 ms I-Bus default safety floors),
 * $36 TransferData flash blocks up to 4,095 bytes, and periodic $3E TesterPresent
 * keepalive generation onto the ESP32-C6.
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "gunkdong_twai.h"

static constexpr uint16_t ISOTP_MAX_PDU_SIZE        = 4128;
static constexpr uint16_t ISOTP_CLASSIC_MAX_PDU_LEN = 4095; // Classic ISO 15765-2 12-bit FF max
static constexpr uint16_t ISOTP_PBUS_DEFAULT_FLOOR_US = 1500; // 1.5 ms P-Bus floor
static constexpr uint16_t ISOTP_IBUS_DEFAULT_FLOOR_US = 5000; // 5.0 ms I-Bus SW-CAN floor

struct IsotpConfig {
  bool     enabled;
  uint8_t  bus;             // CAN_BUS_PBUS (0) or CAN_BUS_IBUS (1)
  bool     is_ext;          // true = 29-bit CAN IDs
  uint32_t tx_id;           // Tester -> ECU ID
  uint32_t rx_id;           // ECU -> Tester ID (0 = accept any matching filter_mask)
  uint32_t rx_mask;         // Mask applied to rx_id (default 0x7FF / 0x1FFFFFFF)
  bool     pad_enable;      // Pad outgoing SF/CF/FC frames to 8 bytes
  uint8_t  pad_byte;        // Padding byte (0x00 or 0xAA)
  uint8_t  fc_bs;           // Outgoing FlowControl BlockSize (0 = continuous)
  uint8_t  fc_stmin;        // Outgoing FlowControl STmin byte
  uint8_t  fc_custom_len;   // Optional custom FlowControl bytes (ATFCSD, 0 = standard)
  uint8_t  fc_custom[8];
  uint32_t fc_tx_id;        // FlowControl TX ID (defaults to tx_id)
  uint16_t stmin_floor_us;  // Minimum CF spacing floor in microseconds
  bool     tp_enable;       // Periodic $3E TesterPresent keepalive enabled
  uint16_t tp_interval_ms;  // Keepalive interval in ms (e.g. 2000)
  uint8_t  tp_len;          // Keepalive raw CAN DLC (1..8)
  uint8_t  tp_data[8];
};

struct IsotpRxPdu {
  uint8_t  bus;
  bool     is_ext;
  uint32_t rx_id;
  uint16_t len;
  uint8_t  data[ISOTP_MAX_PDU_SIZE];
};

enum IsotpTxError : uint8_t {
  ISOTP_TX_ERR_NONE       = 0,
  ISOTP_TX_ERR_NO_ACK     = 1,
  ISOTP_TX_ERR_BUS_OFF    = 2,
  ISOTP_TX_ERR_FC_TIMEOUT = 3,
  ISOTP_TX_ERR_FC_WFT_MAX = 4,
  ISOTP_TX_ERR_FC_OVFLW   = 5,
  ISOTP_TX_ERR_CF_NO_ACK  = 6,
};

void gunkdong_isotp_init();
void gunkdong_isotp_reset();
void gunkdong_isotp_configure(const IsotpConfig &cfg);
const IsotpConfig &gunkdong_isotp_get_config();

bool gunkdong_isotp_start_tx(const uint8_t *pdu, uint16_t len);
bool gunkdong_isotp_tx_busy();
void gunkdong_isotp_abort_tx_clean();
bool gunkdong_isotp_tx_succeeded(bool *out_done_event = nullptr);
IsotpTxError gunkdong_isotp_get_last_tx_error();

// Inspects an incoming CAN frame. Returns true if consumed by ISO-TP state machine.
bool gunkdong_isotp_on_can_rx(const GunkCanMsg &msg);

// Services microsecond CF transmissions, N_Bs / N_Cr timeouts, and $3E keepalives.
void gunkdong_isotp_service();

// Pops a completed reassembled RX PDU (up to 4,095 bytes) if ready.
bool gunkdong_isotp_pop_rx(IsotpRxPdu *&out_pdu_ptr);
void gunkdong_isotp_release_rx();
