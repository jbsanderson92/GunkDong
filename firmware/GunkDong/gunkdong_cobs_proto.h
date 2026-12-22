/*
 * GunkDong(TM) v1.0 - Native COBS Binary Wire Protocol Specification
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Shared C/C++ packed wire definitions for GunkDiag handhelds (ESP32-S3 /
 * Waveshare ESP32-P4 USB OTG Hosts) and the Windows J2534 pass-thru DLL.
 *
 * Wire Framing:
 *   [COBS-encoded( GunkCobsHdr || Payload[payload_len] || uint16_t crc16_le )] + 0x00
 * CRC-16/CCITT-FALSE: poly = 0x1021, init = 0xFFFF, xorout = 0x0000.
 */
#pragma once

#include <stdint.h>

static constexpr uint8_t  GD_COBS_MAGIC0  = 0xA5;
static constexpr uint8_t  GD_COBS_MAGIC1  = 'G';
static constexpr uint8_t  GD_COBS_MAGIC2  = 'D';
static constexpr uint8_t  GD_COBS_VERSION = 0x01;
static constexpr uint16_t GD_ISOTP_MAX_LEN = 4095;

// Capability Bitmask (GunkHelloInfoRsp::cap_flags)
static constexpr uint32_t GD_CAP_TWAI0_PBUS   = (1UL << 0);
static constexpr uint32_t GD_CAP_TWAI1_IBUS   = (1UL << 1);
static constexpr uint32_t GD_CAP_SWCAN_HVWU   = (1UL << 2);
static constexpr uint32_t GD_CAP_ISOTP_HW     = (1UL << 3);
static constexpr uint32_t GD_CAP_KLINE7_POP   = (1UL << 4);
static constexpr uint32_t GD_CAP_KLINE8_POP   = (1UL << 5);
static constexpr uint32_t GD_CAP_VBAT_ADC_POP = (1UL << 6);
static constexpr uint32_t GD_CAP_OFFICIAL_HW  = (1UL << 7);

enum GunkCobsCmd : uint8_t {
  // Requests (Host -> GunkDong)
  GD_CMD_PING         = 0x01,
  GD_CMD_HELLO_INFO   = 0x02,
  GD_CMD_BUS_CFG      = 0x03,
  GD_CMD_SWCAN_MODE   = 0x04,
  GD_CMD_RAW_CAN_TX   = 0x05,
  GD_CMD_ISOTP_CFG    = 0x06,
  GD_CMD_ISOTP_TX     = 0x07,
  GD_CMD_KLINE_CFG    = 0x08,
  GD_CMD_KLINE_INIT   = 0x09,
  GD_CMD_KLINE_TX     = 0x0A,

  // Synchronous Responses (GunkDong -> Host)
  GD_RSP_PONG         = 0x81,
  GD_RSP_HELLO_INFO   = 0x82,
  GD_RSP_STATUS       = 0x83,
  GD_RSP_KLINE_INIT   = 0x89,

  // Asynchronous Bus Events (GunkDong -> Host)
  GD_EVT_RAW_CAN_RX   = 0xE5,
  GD_EVT_ISOTP_RX     = 0xE7,
  GD_EVT_ISOTP_DONE   = 0xE8,
  GD_EVT_KLINE_RX     = 0xEA,
};

enum GunkStatus : uint8_t {
  GD_STATUS_OK                = 0x00,
  GD_STATUS_ERR_BAD_ARG       = 0x01,
  GD_STATUS_ERR_BUSY          = 0x02,
  GD_STATUS_ERR_TIMEOUT       = 0x03,
  GD_STATUS_ERR_CAN_TX        = 0x04,
  GD_STATUS_ERR_BUS_OFF       = 0x05,
  GD_STATUS_KLINE_UNPOPULATED = 0x06,
  GD_STATUS_KLINE_INIT_FAIL   = 0x07,
  GD_STATUS_ERR_CRC           = 0x08,
};

enum GunkKlineInitMode : uint8_t {
  GD_KLINE_INIT_RAW_UART      = 0x00, // Open UART1 directly without wake pattern
  GD_KLINE_INIT_KWP_FAST      = 0x01, // >=300ms HIGH, 25.0ms LOW, 25.0ms HIGH, 10400 8N1
  GD_KLINE_INIT_ISO9141_5BAUD = 0x02, // 5-baud 7O1 addr -> 0x55, KW1, KW2, ~KW2, ~addr
  GD_KLINE_INIT_KWP_5BAUD     = 0x03, // 5-baud 7O1 addr -> 0x55, KW1, KW2, ~KW2, (~addr)
};

#pragma pack(push, 1)

struct GunkCobsHdr {
  uint8_t  magic0;       // 0xA5
  uint8_t  magic1;       // 'G'
  uint8_t  magic2;       // 'D'
  uint8_t  version;      // 0x01
  uint8_t  cmd;          // GunkCobsCmd
  uint8_t  seq;          // Sequence tag
  uint16_t payload_len;  // Little-endian payload byte count
};

struct GunkStatusRsp {
  uint8_t  orig_cmd;
  uint8_t  status;       // GunkStatus
  uint16_t detail;
};

struct GunkHelloInfoRsp {
  uint8_t  fw_major;
  uint8_t  fw_minor;
  uint8_t  fw_patch;
  uint8_t  hw_rev;
  uint32_t cap_flags;
  uint16_t vbat_mv;
  uint8_t  attest_tier;      // 0 = DIY, 1 = Official Sanderson Tech LLC
  uint8_t  swcan_mode;       // 0..3
  uint16_t serial_num;
  uint8_t  mac[6];
  uint32_t pbus_bitrate;
  uint32_t ibus_bitrate;
  uint8_t  active_kline_pin; // 0, 7, or 8
  char     device_name[48];
};

struct GunkBusCfgReq {
  uint8_t  bus;              // 0 = TWAI0 (P-Bus), 1 = TWAI1 (I-Bus)
  uint8_t  enable;           // 1 = enabled, 0 = disabled
  uint8_t  listen_only;      // 1 = listen-only, 0 = active ACK/TX
  uint8_t  stream_raw;       // 1 = forward raw RX frames via GD_EVT_RAW_CAN_RX
  uint32_t bitrate;          // e.g. 500000, 33333, 83333
  uint32_t filter_id;        // Hardware acceptance filter ID (0 = accept all if mask=0)
  uint32_t filter_mask;      // 1 = match bit, 0 = don't care (0 = accept all)
  uint8_t  filter_ext;       // 1 = 29-bit filter, 0 = 11-bit filter
};

struct GunkSwcanModeReq {
  uint8_t  mode;             // 0=Sleep, 1=83.333k HS, 2=12V HVWU, 3=33.333k Normal
  uint8_t  run_hvwu_pulse;   // 1 = execute timed 12V HVWU wake pulse + settle
  uint16_t pulse_ms;         // Default 5 ms if 0
  uint16_t settle_ms;        // Default 150 ms if 0
  uint32_t wake_can_id;      // Default 0x100 if 0
};

struct GunkRawCanFrame {
  uint8_t  bus;              // 0 = TWAI0, 1 = TWAI1
  uint8_t  flags;            // bit0 = ext29, bit1 = rtr
  uint8_t  dlc;              // 0..8
  uint8_t  reserved;
  uint32_t can_id;
  uint32_t timestamp_us;     // Populated on RX (ignored on TX)
  uint8_t  data[8];
};

struct GunkIsotpCfgReq {
  uint8_t  bus;              // 0 = TWAI0 (P-Bus), 1 = TWAI1 (I-Bus)
  uint8_t  enable;           // 1 = enable ISO-TP channel
  uint8_t  is_ext;           // 1 = 29-bit IDs, 0 = 11-bit IDs
  uint8_t  pad_enable;       // 1 = pad frames to 8 bytes
  uint8_t  pad_byte;         // Typically 0x00 or 0xAA
  uint8_t  fc_bs;            // Local FlowControl BlockSize (0 = continuous)
  uint8_t  fc_stmin;         // Local FlowControl STmin byte (0x00 default)
  uint8_t  tp_enable;        // 1 = enable periodic $3E TesterPresent timer
  uint32_t tx_id;            // Tester -> ECU CAN ID (e.g. 0x7E0 / 0x240)
  uint32_t rx_id;            // ECU -> Tester CAN ID (e.g. 0x7E8 / 0x640)
  uint16_t stmin_floor_us;   // 0 = auto floor (1500us P-Bus, 5000us I-Bus)
  uint16_t tp_interval_ms;   // TesterPresent period (e.g. 2000 ms)
  uint8_t  tp_len;           // TesterPresent raw CAN frame length (1..8)
  uint8_t  tp_data[8];       // e.g. {0x02, 0x3E, 0x80, 0,0,0,0,0} or {0x01, 0x3E, ...}
};

struct GunkIsotpPduHdr {
  uint8_t  bus;              // 0 = TWAI0, 1 = TWAI1
  uint8_t  flags;            // bit0 = ext29
  uint32_t can_id;           // tx_id on TX, rx_id on RX
  uint16_t pdu_len;          // 1..4095 bytes immediately following this header
};

struct GunkKlineCfgReq {
  uint8_t  obd_pin;          // 0 = Off/Sleep, 7 = OBD Pin 7, 8 = Saab OBD Pin 8
  uint8_t  echo_strip;       // 1 = strip single-wire local TX echo (default 1)
  uint16_t p4_us;            // Inter-byte TX spacing in microseconds (default 5000)
  uint32_t baud;             // Default 10400 (supports 9600 or custom)
};

struct GunkKlineInitReq {
  uint8_t  obd_pin;          // 7 or 8
  uint8_t  init_mode;        // GunkKlineInitMode
  uint8_t  target_addr;      // 5-baud slow-init address (default 0x33)
  uint8_t  start_req_len;    // Optional StartCommunication TX length after Fast Init (0..16)
  uint32_t baud;             // 10400 default if 0
  uint8_t  start_req[16];    // Optional StartCommunication bytes (incl. checksum)
};

struct GunkKlineInitRsp {
  uint8_t  status;           // GunkStatus
  uint8_t  obd_pin;          // 7 or 8
  uint8_t  kw1;              // Keyword 1 (if 5-baud or KWP StartComm)
  uint8_t  kw2;              // Keyword 2
  uint8_t  rx_len;           // Bytes captured into rx_data
  uint8_t  rx_data[32];      // ECU StartCommunication response (if any)
};

struct GunkKlineDataHdr {
  uint8_t  obd_pin;          // 7 or 8
  uint8_t  flags;            // bit0 = wait_rx_window on TX
  uint16_t timeout_ms;       // Optional RX collect window (0 = fire-and-stream async)
  uint16_t data_len;         // Payload bytes immediately following this header
};

#pragma pack(pop)

// Clean-room CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF)
inline uint16_t gunkdong_crc16_ccitt(const uint8_t *data, uint32_t len) {
  uint16_t crc = 0xFFFF;
  for (uint32_t i = 0; i < len; ++i) {
    crc ^= (uint16_t)((uint16_t)data[i] << 8);
    for (uint8_t b = 0; b < 8; ++b) {
      if (crc & 0x8000U) {
        crc = (uint16_t)((crc << 1) ^ 0x1021U);
      } else {
        crc = (uint16_t)(crc << 1);
      }
    }
  }
  return crc;
}
