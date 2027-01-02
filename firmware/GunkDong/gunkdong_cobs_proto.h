/*
 * GunkDong(TM) v2.0 - Native COBS & J2534 Binary Wire Protocol Specification
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Shared C/C++ packed wire definitions for:
 *   - GunkDong ESP32-C6 USB + BLE 5.0 + SAE J2534 Modem
 *   - GunkDiag Waveshare ESP32-P4 Handheld (USB-C OTG + BLE Client)
 *   - Windows 32-Bit SAE J2534-1/2 PassThru DLL (gunkdong_j2534_32.dll)
 *
 * COBS Wire Framing:
 *   [COBS-encoded( GunkCobsHdr || Payload[payload_len] || uint16_t crc16_le )] + 0x00
 * J2534 RPC Wire Framing:
 *   [0xA5, 0x5A, op, seq, uint16_t payload_len_le, Payload[payload_len], uint16_t crc16_le]
 * CRC-16/CCITT-FALSE: poly = 0x1021, init = 0xFFFF, xorout = 0x0000.
 */
#pragma once

#include <stdint.h>

static constexpr uint8_t  GD_COBS_MAGIC0   = 0xA5;
static constexpr uint8_t  GD_COBS_MAGIC1   = 'G';
static constexpr uint8_t  GD_COBS_MAGIC2   = 'D';
static constexpr uint8_t  GD_COBS_VERSION  = 0x01;
static constexpr uint16_t GD_ISOTP_MAX_LEN = 4128;

static constexpr uint8_t  GD_J2534_MAGIC0  = 0xA5;
static constexpr uint8_t  GD_J2534_MAGIC1  = 0x5A;

// BLE 5.0 GATT UUIDs (Nordic/GunkDiag COBS Service + Capabilities + Mobile ELM-BLE)
#define GD_BLE_SVC_COBS_UUID       "6E400001-B5A3-F393-E0A9-E50E24DCCA9E"
#define GD_BLE_CHR_COBS_RX_UUID    "6E400002-B5A3-F393-E0A9-E50E24DCCA9E"
#define GD_BLE_CHR_COBS_TX_UUID    "6E400003-B5A3-F393-E0A9-E50E24DCCA9E"
#define GD_BLE_CHR_COBS_CAPS_UUID  "6E400004-B5A3-F393-E0A9-E50E24DCCA9E"

#define GD_BLE_SVC_ELM_UUID        "0000FFF0-0000-1000-8000-00805F9B34FB"
#define GD_BLE_CHR_ELM_NOTIFY_UUID "0000FFF1-0000-1000-8000-00805F9B34FB"
#define GD_BLE_CHR_ELM_WRITE_UUID  "0000FFF2-0000-1000-8000-00805F9B34FB"

// Primary 31-byte advertisement manufacturer tag: {'G','D', GD_BLE_MFG_TAG_VER, flags}
//   flags bit0     = dongle is bound (1-to-1 lifetime pairing) to a GunkDiag handheld
//   flags bits1..7 = 7-bit owner hint (gunkdong_bind_owner_hint7(bound_host_id)), never the id itself
static constexpr uint8_t  GD_BLE_MFG_TAG0            = 'G';
static constexpr uint8_t  GD_BLE_MFG_TAG1            = 'D';
static constexpr uint8_t  GD_BLE_MFG_TAG_VER         = 0x22;
static constexpr uint8_t  GD_BLE_MFG_FLG_BOUND       = 0x01;

// GdBleConfig::require_bonding == GD_BLE_BIND_HOST_REQ -> bind / re-pair using passkey = bound_host_id
static constexpr uint8_t  GD_BLE_BIND_HOST_REQ       = 2U;

// GunkStatusRsp::detail codes for BLE-sink rejections (status = GD_STATUS_ERR_BUSY)
static constexpr uint16_t GD_DETAIL_BIND_REQUIRED    = 0xB1D0;  // dongle bound to another handheld
static constexpr uint16_t GD_DETAIL_ELM_PHONE_LOCK   = 0xE1A0;  // 0xFFF0 ELM327 phone owns the CAN routing

// Capability Bitmask (GunkHelloInfoRsp::cap_flags)
static constexpr uint32_t GD_CAP_TWAI0_PBUS   = (1UL << 0);
static constexpr uint32_t GD_CAP_TWAI1_IBUS   = (1UL << 1);
static constexpr uint32_t GD_CAP_SWCAN_HVWU   = (1UL << 2);
static constexpr uint32_t GD_CAP_ISOTP_HW     = (1UL << 3);
static constexpr uint32_t GD_CAP_KLINE7_POP   = (1UL << 4);
static constexpr uint32_t GD_CAP_KLINE8_POP   = (1UL << 5);
static constexpr uint32_t GD_CAP_VBAT_ADC_POP = (1UL << 6);
static constexpr uint32_t GD_CAP_OFFICIAL_HW  = (1UL << 7);
static constexpr uint32_t GD_CAP_BLE5_DUAL    = (1UL << 8);
static constexpr uint32_t GD_CAP_J2534_RPC    = (1UL << 9);
static constexpr uint32_t GD_CAP_POWERLOSS    = (1UL << 10);
static constexpr uint32_t GD_CAP_AUTONOMOUS   = (1UL << 11);
static constexpr uint32_t GD_CAP_TEMP_SENS    = (1UL << 12);
// Note: (1UL << 13) is GD_CAP_BLKX in gunkdong_blkx_proto.h
static constexpr uint32_t GD_CAP_DUAL_OTA_C6  = (1UL << 14);

// Heartbeat / Recovery Status Flags (GunkDongTelemetryRsp::hb_flags)
static constexpr uint8_t GD_HB_FLG_RECOVERY_PENDING   = (1U << 0);
static constexpr uint8_t GD_HB_FLG_SESSION_HELD_ALIVE = (1U << 1);
static constexpr uint8_t GD_HB_FLG_DIAG_KILLSWITCH    = (1U << 2);
static constexpr uint8_t GD_HB_FLG_BUS_AWAKE          = (1U << 3);
static constexpr uint8_t GD_HB_FLG_BLE_CONNECTED      = (1U << 4);
static constexpr uint8_t GD_HB_FLG_ELM_BLE_MODE       = (1U << 5);
static constexpr uint8_t GD_HB_FLG_JOB_ARMED          = (1U << 6);
static constexpr uint8_t GD_HB_FLG_SAAB_9440_VERIFIED = (1U << 7);

// Active Multi-Protocol Modem Mode
enum GdActiveMode : uint8_t {
  GD_MODE_IDLE         = 0,
  GD_PROTO_COBS_USB    = 1,
  GD_PROTO_COBS_BLE    = 2,
  GD_PROTO_J2534       = 3,
  GD_PROTO_SLCAN       = 4,
  GD_PROTO_ELM327      = 5,
  GD_PROTO_GVRET       = 6,
  GD_PROTO_KLINE       = 7,
  GD_PROTO_PASSTHROUGH = 8,
};

// Universal Passive Vehicle Classification
enum GdVehicleProfile : uint8_t {
  VEH_DISCONNECTED         = 0,
  VEH_SAAB_93_NG_03_06     = 1,
  VEH_SAAB_93_NG_07_14     = 2,
  VEH_SAAB_95_OG           = 3,
  VEH_SAAB_93_OG_900       = 4,
  VEH_SAAB_95_NG           = 5,
  VEH_SAAB_9000            = 6,
  VEH_SAAB_COUSIN          = 7,
  VEH_NON_SAAB_UNSUPPORTED = 8,
};

// Black-Box Power-Loss Engine Job Types
enum GdJobType : uint8_t {
  JOB_NONE          = 0,
  JOB_T8_BIN_FLASH  = 1,
  JOB_T7_BIN_FLASH  = 2,
  JOB_GBF_FLASH     = 3,
  JOB_TCM_FLASH     = 4,
  JOB_WIZARD_WRITE  = 5,
  JOB_CIM_PATCH     = 6,
  JOB_BENCH_93LC66  = 7,
};

enum GunkCobsCmd : uint8_t {
  // v1.0 Core Requests (Host -> GunkDong)
  GD_CMD_PING               = 0x01,
  GD_CMD_HELLO_INFO         = 0x02,
  GD_CMD_BUS_CFG            = 0x03,
  GD_CMD_SWCAN_MODE         = 0x04,
  GD_CMD_RAW_CAN_TX         = 0x05,
  GD_CMD_ISOTP_CFG          = 0x06,
  GD_CMD_ISOTP_TX           = 0x07,
  GD_CMD_KLINE_CFG          = 0x08,
  GD_CMD_KLINE_INIT         = 0x09,
  GD_CMD_KLINE_TX           = 0x0A,

  // v2.0 Master Build Requests (Host -> GunkDong)
  GD_CMD_HEARTBEAT_STATUS   = 0x0B,
  GD_CMD_KLINE_TIMING       = 0x0C,
  GD_CMD_JOB_ARM            = 0x10,
  GD_CMD_JOB_PROGRESS       = 0x11,
  GD_CMD_JOB_QUERY          = 0x12,
  GD_CMD_JOB_RESUME         = 0x13,
  GD_CMD_JOB_DISARM         = 0x14,
  GD_CMD_SET_DIAG_LOCK      = 0x15,
  GD_CMD_LED_GET_CFG        = 0x16,
  GD_CMD_LED_SET_CFG        = 0x17,
  GD_CMD_PREVIEW_LED_RGB    = 0x18,
  GD_CMD_AUTO_GET_CFG       = 0x19,
  GD_CMD_AUTO_SET_CFG       = 0x1A,
  GD_CMD_BLE_GET_CFG        = 0x1B,
  GD_CMD_BLE_SET_CFG        = 0x1C,
  GD_CMD_CABLE_BENCH_PING   = 0x1D,
  GD_CMD_CABLE_BENCH_STREAM = 0x1E,
  GD_CMD_VBAT_GET_CAL       = 0x1F,
  GD_CMD_VBAT_SET_CAL       = 0x0F,

  // v3.0 Carbon Master Fast Car Scan & Facelift Cluster Info HUD (Host -> GunkDong)
  GD_CMD_FAST_CAR_SCAN      = 0x30,
  GD_CMD_CLUSTER_HUD_CFG    = 0x31,
  GD_CMD_CLUSTER_HUD_GET    = 0x32,

  // v3.0 Brick-Proof Dual-OTA Firmware Update over USB-C & BLE 5.0 (Host -> GunkDong)
  GD_CMD_FW_OTA_BEGIN       = 0x34,
  GD_CMD_FW_OTA_DATA        = 0x35,
  GD_CMD_FW_OTA_COMMIT      = 0x36,
  GD_CMD_FW_OTA_ABORT       = 0x37,
  GD_CMD_FW_OTA_QUERY       = 0x38,

  // v3.0 Silence-by-Default BLE Raw CAN Filter & Rate-Cap Config (Host -> GunkDong)
  GD_CMD_RAW_FILTER_CFG     = 0x39,

  // Synchronous Responses (GunkDong -> Host)
  GD_RSP_PONG               = 0x81,
  GD_RSP_HELLO_INFO         = 0x82,
  GD_RSP_STATUS             = 0x83,
  GD_RSP_KLINE_INIT         = 0x89,
  GD_RSP_HEARTBEAT_STATUS   = 0x8B,
  GD_RSP_JOB_STATE          = 0x92,
  GD_RSP_LED_CFG            = 0x96,
  GD_RSP_AUTO_CFG           = 0x99,
  GD_RSP_BLE_CFG            = 0x9B,
  GD_RSP_CABLE_BENCH_PING   = 0x9D,
  GD_RSP_CABLE_BENCH_STREAM = 0x9E,
  GD_RSP_VBAT_CAL           = 0x9F,
  GD_RSP_FAST_CAR_SCAN      = 0xB0,
  GD_RSP_CLUSTER_HUD_CFG    = 0xB1,
  GD_RSP_FW_OTA             = 0xB4,

  // Asynchronous Bus Events (GunkDong -> Host)
  GD_EVT_RAW_CAN_RX         = 0xE5,
  GD_EVT_ISOTP_RX           = 0xE7,
  GD_EVT_ISOTP_DONE         = 0xE8,
  GD_EVT_KLINE_RX           = 0xEA,
  GD_EVT_PIK_HEARTBEAT      = 0xEB,
  GD_EVT_RAW_CAN_BATCH      = 0xEC,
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
  GD_STATUS_VEH_UNSUPPORTED   = 0x09,
};

enum GunkKlineInitMode : uint8_t {
  GD_KLINE_INIT_RAW_UART      = 0x00,
  GD_KLINE_INIT_KWP_FAST      = 0x01,
  GD_KLINE_INIT_ISO9141_5BAUD = 0x02,
  GD_KLINE_INIT_KWP_5BAUD     = 0x03,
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
  uint8_t  tp_data[8];       // e.g. {0x02, 0x3E, 0x80, 0,0,0,0,0}
};

struct GunkIsotpPduHdr {
  uint8_t  bus;              // 0 = TWAI0, 1 = TWAI1
  uint8_t  flags;            // bit0 = ext29
  uint32_t can_id;           // tx_id on TX, rx_id on RX
  uint16_t pdu_len;          // 1..4128 bytes immediately following this header
};

struct GunkKlineCfgReq {
  uint8_t  obd_pin;          // 0 = Off/Sleep, 7 = OBD Pin 7, 8 = Saab OBD Pin 8
  uint8_t  echo_strip;       // 1 = strip single-wire local TX echo (default 1)
  uint16_t p4_us;            // Inter-byte TX spacing in microseconds (default 5000)
  uint32_t baud;             // Default 10400 (supports 9600 or custom)
};

struct GunkKlineTimingReq {
  uint16_t p1_max_ms;        // Inter-byte ECU response max (default 20 ms)
  uint16_t p2_max_ms;        // Request -> Response max (default 50 ms)
  uint16_t p3_min_ms;        // Response -> Next Request min (default 55 ms)
  uint16_t p4_min_us;        // Inter-byte Tester TX min (default 5000 us)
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
  uint8_t  kw1;              // Keyword 1
  uint8_t  kw2;              // Keyword 2
  uint8_t  rx_len;           // Bytes captured into rx_data
  uint8_t  rx_data[32];      // ECU StartCommunication response (if any)
};

struct GunkKlineDataHdr {
  uint8_t  obd_pin;          // 7 or 8
  uint8_t  flags;            // bit0 = wait_rx_window on TX, bit1 = append_iso_checksum
  uint16_t timeout_ms;       // Optional RX collect window (0 = fire-and-stream async)
  uint16_t data_len;         // Payload bytes immediately following this header
};

// ---- v2.0 Heartbeat & Universal Passive Vehicle Telemetry --------------------
struct GunkDongTelemetryRsp {
  uint8_t  active_mode;          // GdActiveMode
  uint8_t  hb_flags;             // GD_HB_FLG_*
  uint8_t  veh_profile;          // GdVehicleProfile
  char     detected_veh_label[24];
  int16_t  mcu_temp_c10;         // C6 silicon temp in 0.1 C (e.g. 385 = 38.5 C)
  uint16_t vbat_mv;              // Analog VBAT or passive CAN 0x060/PID42 mV
  int8_t   ble_rssi;             // dBm when BLE client connected, else 0
  uint8_t  k1_hw_present;        // 1 if Pin 7 TLIN1027 populated
  uint8_t  k2_hw_present;        // 1 if Pin 8 TLIN1027 populated
  uint8_t  pbus_active;          // 1 if recent TWAI0 frames seen
  uint8_t  ibus_active;          // 1 if recent TWAI1 frames seen
  uint8_t  pbus_err_flags;       // TWAI0 error/bus-off flags
  uint8_t  ibus_err_flags;       // TWAI1 error/bus-off flags
  uint8_t  auto_kill_layer;      // 0 = clear, 1..5 = active kill-switch layer
  uint8_t  auto_cooldown_sec;    // Remaining post-diag cooldown seconds (0..30)
  uint32_t active_led_rgb;       // Current 0xRRGGBB shown on dongle WS2812
  uint16_t ign060_word;          // Passive 0x060 [d0<<8 | d1]
  uint16_t rpm;                  // Passive engine RPM
  uint16_t speed_kph10;          // Passive vehicle speed * 10 km/h
  int16_t  coolant_c;            // Passive coolant C (-99 if unknown)
  int16_t  ambient_c;            // Passive ambient C (-99 if unknown)
  int8_t   fuel_pct;             // Passive fuel level % (-1 if unknown)
  uint8_t  gear_prndm;           // Passive gear nibble
  uint8_t  door_mask;            // Passive 0x320 door ajar/lock mask
  uint8_t  bulb380[8];           // Passive 0x380 exterior bulb status bytes
  char     snooped_vin[18];      // Passive VIN (NUL-terminated)
};

// ---- v2.0 Black-Box Power-Loss Engine Wire Structs ---------------------------
struct GdJobCheckpoint {
  uint8_t  job_type;             // GdJobType
  uint8_t  bus;                  // 0 = P-Bus, 1 = I-Bus
  uint16_t wizard_id;            // WizardRecipeId if wizard/patch
  uint32_t tester_can_id;        // e.g. 0x7E0 / 0x245
  uint32_t ecu_can_id;           // e.g. 0x7E8 / 0x645
  uint32_t total_bytes;          // Total flash size
  uint32_t image_crc32;          // IEEE CRC-32 of source file
  uint32_t completed_seg_mask;   // Bitmask of completed flash partitions/sectors
  uint8_t  step_idx;             // Current wizard/script step
  uint8_t  total_steps;          // Total wizard/script steps
  uint8_t  segment_idx;          // Active flash segment/partition index
  uint8_t  full_clone_unlocked;  // 1 if boot/NVRAM clone explicitly unlocked
  char     file_path[64];        // Source .bin / .gbf path
  char     backup_path[64];      // Pre-write rollback backup path
};

struct GdJobProgressTag {
  uint16_t block_seq16;          // Pending block sequence # (1..N)
  uint32_t byte_offset;          // Byte offset once ECU ACKs this block
  uint32_t completed_seg_mask;   // Completed partition/sector bitmask
  uint8_t  step_idx;             // Current step index
  uint8_t  segment_idx;          // Current segment index
  uint8_t  expect_pos_sid;       // Expected positive response SID (0x76, 0x74, 0x7B, 0x71; 0=commit immediately)
  uint8_t  commit_nvs_now;       // 1 = segment/step boundary -> persist to C6 NVS
};

struct GdJobRecoveryState {
  uint8_t         recovery_pending;       // 1 if sudden power loss / disconnect caught while armed
  uint8_t         job_armed;              // 1 if currently armed
  uint8_t         ecu_session_held_alive; // 1 if autonomous $3E 00 received 0x7E keepalive replies
  uint8_t         current_step_idx;
  uint8_t         current_segment_idx;
  uint16_t        last_acked_block_seq16;
  uint32_t        last_ecu_acked_offset;
  uint32_t        completed_seg_mask;
  uint32_t        tp_keepalive_sent;
  uint32_t        tp_keepalive_acked;
  GdJobCheckpoint checkpoint;
};

struct GdDiagLockReq {
  uint8_t diag_lock;             // 1 = handheld diagnostic/wizard/flasher active
  uint8_t flash_safe;            // 1 = flash-safe bus silence asserted
};

// ---- v2.0 Custom Idle & Per-Protocol RGB LED Config --------------------------
// proto_rgb[8] slot indices:
//   0 = COBS_USB, 1 = COBS_BLE, 2 = J2534, 3 = SLCAN,
//   4 = ELM327,   5 = GVRET,    6 = KLINE, 7 = PASSTHROUGH
// GdLedConfig::idle_style bit field:
//   bit0 (0x01) = GD_LED_STYLE_STATIC_BIT    (0 = PULSING, 1 = STATIC idle)
//   bit1 (0x02) = GD_LED_BLE_ALWAYS_BLUE_BIT (legacy symbol kept so existing callers compile)
//   bit2 (0x04) = GD_LED_BLE_PIN15_OFF_BIT   (1 = GPIO15 BT LED OFF)
//   bits 3..4 (0x08 | 0x10) = Universal MAIN LED SEND / RECEIVE STATUS:
//     0x00                     = FLASH TX + RX (default)
//     GD_LED_TXRX_TX_ONLY_BIT  = FLASH TX ONLY (0x10)
//     GD_LED_MAIN_TXRX_OFF_BIT = OFF (0x08)
static constexpr uint8_t  GD_LED_STYLE_STATIC_BIT    = 0x01U;  // 0 = PULSING, 1 = STATIC idle
static constexpr uint8_t  GD_LED_BLE_ALWAYS_BLUE_BIT = 0x02U;  // Legacy symbol kept for compatibility
#define GD_LED_BLE_PIN15_OFF_BIT 0x04U
static constexpr uint8_t  GD_LED_MAIN_TXRX_OFF_BIT   = 0x08U;  // 1 = OFF
#define GD_LED_MAIN_BLE_OFF_BIT  0x08U
static constexpr uint8_t  GD_LED_TXRX_TX_ONLY_BIT    = 0x10U;  // 1 = FLASH TX ONLY
static constexpr uint16_t GD_LED_CFG_LEGACY_SIZE     = 40U;
static constexpr uint32_t GD_LED_DEFAULT_TXRX_RGB    = 0x00C8FFUL;
#define GD_CMD_SET_LED_CFG       GD_CMD_LED_SET_CFG

struct GdLedConfig {
  uint8_t  led_enabled;          // 1 = ON (default), 0 = OFF (0x000000)
  uint8_t  brightness_pct;       // 5..100% (100% default)
  uint8_t  idle_style;           // bit0 static, bit2 pin15 off, bits3..4 TX/RX flash mode
  uint8_t  blink_with_comfort;   // 1 = 1:1 Amber 0xFF9600 sync with comfort blinkers
  uint32_t idle_rgb;             // Default 0x0E7A3A
  uint32_t proto_rgb[8];         // Per-protocol 0x00RRGGBB colors
  uint32_t txrx_rgb;             // Default 0x00C8FF Cyan
};

struct GdLedPreviewReq {
  uint32_t rgb24;                // Live H/S/V slider preview color
  uint16_t hold_ms;              // Preview duration (e.g. 1500 ms; 0 = cancel preview)
};

// ---- v2.0 Autonomous ACC Start & Comfort Blinkers C6 Config ------------------
struct GdAutonomousConfig {
  // openACC (12758248CA) normal-mode 0x310 engine
  uint8_t acc_master_enable;     // 0 = OFF, 1 = ON
  uint8_t acc_zone_sync;         // 1 = SYNC BOTH
  uint8_t acc_driver_temp;       // 0=KEEP, 1=LO, 30..54=15.0..27.0C, 55=HI
  uint8_t acc_passenger_temp;
  uint8_t acc_start_fan;         // 0=KEEP, 1=AUTO, 2..11=10..100%
  uint8_t acc_start_airflow;     // 0..6
  uint8_t acc_ac_mode;           // 0..2
  uint8_t acc_recirc_mode;       // 0..3
  uint8_t acc_warmup_enable;     // 0..1
  uint8_t acc_warmup_half_c;     // 98..176 (49..88 C)
  uint8_t acc_warmup_fan;
  uint8_t acc_warmup_airflow;
  uint8_t acc_cold_defrost;      // <= 3C / 38F defrost assist
  uint8_t acc_seat_heat;         // 0=KEEP, 1=OFF, 2=OEM AUTO, 3=<=3C AUTO
  uint8_t temp_unit_f;           // 1 = Fahrenheit, 0 = Celsius

  // Comfort & Extra Blinkers + 3rd Brake CHMSL 3-Pulse
  uint8_t comfort_enable;        // 0 = OFF, 1 = ON
  uint8_t comfort_flashes;       // 3, 4, or 5
  uint8_t tap_window_mode;       // 0=350ms, 1=250ms, 2=450ms
  uint8_t opp_tap_cancel;        // 1 = opposite stalk tap cancels
  uint8_t highway_plus2;         // 1 = +2 flashes > 55 mph (88.5 km/h)
  uint8_t hazard_abort;          // 1 = hazard / full latch aborts
  uint8_t extra_flags;           // bit0=FrontFog, bit1=RearFog, bit2=RearBrake, bit3=Reverse, bit4=CHMSL_3Blink, bit5=FogLowSpdOnly
  uint8_t trigger_test_acc;      // 1 = one-shot test apply ACC now (not persisted)

  // v2.3 Warmup Window Roll-Down & Native Gunk Firmware Yield
  uint8_t win_mask;              // bit0=FL, bit1=FR, bit2=RL, bit3=RR
  uint8_t win_open_mode;         // 0=OFF, 1=CRACK ~10%, 2=25%, 3=50%, 4=100%
  uint8_t win_parked_only;       // 1 = Speed == 0 mph default ON
  uint8_t native_gunk_fw_mask;   // Read-only detected GD_NATIVE_GFW_* bitmask (CIM/REC/UEC/ACC)
};

static constexpr uint16_t GD_AUTO_CFG_LEGACY_SIZE = 23U;
static constexpr uint8_t  GD_NATIVE_GFW_CIM       = 0x01U;
static constexpr uint8_t  GD_NATIVE_GFW_REC       = 0x02U;
static constexpr uint8_t  GD_NATIVE_GFW_UEC       = 0x04U;
static constexpr uint8_t  GD_NATIVE_GFW_ACC       = 0x08U;

enum GdWinOpenMode : uint8_t {
  GD_WIN_OPEN_OFF      = 0,
  GD_WIN_OPEN_CRACK_10 = 1,
  GD_WIN_OPEN_25       = 2,
  GD_WIN_OPEN_50       = 3,
  GD_WIN_OPEN_100      = 4,
};

// ---- v2.0 BLE 5.0 Configuration ----------------------------------------------
struct GdBleConfig {
  uint8_t  ble_enabled;          // 1 = BLE 5.0 enabled (default 1)
  uint8_t  elm_ble_mode;         // 1 = Expose 0xFFF0 Mobile ELM-BLE when USB-C idle (default 1)
  uint8_t  require_bonding;      // 0 = open (default), 1 = passkey bonding, 2 = GD_BLE_BIND_HOST_REQ
  uint8_t  clear_bonds;          // 1 = Wipe bonded peers + bound_host_id (unbind) on apply
  uint32_t passkey;              // bound_host_id (CRC32 of handheld eFuse MAC), 0 = unbound
  uint8_t  ble_connected;        // Read-only status
  int8_t   ble_rssi;             // Read-only RSSI
  char     ble_name[24];         // Read-only advertised name
};

// ---- v2.0 Embedded 3-Second USB Cable Analyzer -------------------------------
// Optional GD_CMD_HELLO_INFO request payload: authenticates a BLE host against bound_host_id
struct GdHelloAuthReq {
  uint32_t host_bind_id;
};

static constexpr uint32_t GD_HELLO_SUITE_AUTH_MAGIC = 0x47535043UL; // "GSPC" Windows Suite / Gunk68K WinRT BLE direct auth
struct GdHelloAuthReqV2 {
  uint32_t host_bind_id;
  uint32_t suite_magic;
};

struct GdCablePingPayload {
  uint32_t seq32;
  uint32_t host_tx_us;
  uint32_t dongle_rx_us;
  uint8_t  pad[20];              // Exact 32-byte payload
};

struct GdCableStreamReq {
  uint16_t seq16;                // 0 = reset counters, 1..N = stream block
  uint16_t chunk_len;            // Bytes following header (e.g. 512 or 1024)
  uint32_t prng_seed;            // xorshift32 seed for this block
  uint32_t expected_crc32;       // IEEE CRC-32 of Host->Dongle PRNG bytes
  uint8_t  echo_back;            // 1 = send matching PRNG chunk back to host
};

struct GdCableStreamRsp {
  uint16_t seq16;
  uint16_t echo_len;
  uint32_t rx_crc_errors;
  uint32_t seq_drops;
  uint32_t total_rx_bytes;
  uint32_t echo_crc32;
  // Followed by echo_len PRNG bytes when echo_back != 0
};

// ---- SAE J2534-1 (04.04) + GM J2534-2 Binary RPC Wire Definitions ------------
enum GdJ2534RpcOp : uint8_t {
  J2534_OP_OPEN               = 0x01,
  J2534_OP_CLOSE              = 0x02,
  J2534_OP_CONNECT            = 0x03,
  J2534_OP_DISCONNECT         = 0x04,
  J2534_OP_READ_MSGS          = 0x05,
  J2534_OP_WRITE_MSGS         = 0x06,
  J2534_OP_START_PERIODIC     = 0x07,
  J2534_OP_STOP_PERIODIC      = 0x08,
  J2534_OP_START_FILTER       = 0x09,
  J2534_OP_STOP_FILTER        = 0x0A,
  J2534_OP_SET_PROG_VOLTAGE   = 0x0B,
  J2534_OP_READ_VERSION       = 0x0C,
  J2534_OP_IOCTL              = 0x0D,
  J2534_EVT_RX_MSG            = 0xE5, // Async C6 -> Host RX frame: [uint32_t channel_id][GdJ2534WireMsg][data...]
};

struct GdJ2534Hdr {
  uint8_t  magic0;               // 0xA5
  uint8_t  magic1;               // 0x5A
  uint8_t  op;                   // GdJ2534RpcOp (response sets bit 7: op | 0x80)
  uint8_t  seq;
  uint16_t payload_len;
};

struct GdJ2534RspHdr {
  int32_t  j2534_err;            // 0 = STATUS_NOERROR, else J2534 ERR_*
  uint32_t detail;
};

struct GdJ2534ConnectReq {
  uint32_t protocol_id;          // 3=ISO9141, 4=ISO14230, 5=CAN, 6=ISO15765, 0x8004=SW_CAN_PS, 0x8005=SW_ISO15765_PS
  uint32_t flags;                // CAN_29BIT_ID, ISO9141_NO_CHECKSUM, CAN_ID_BOTH, etc.
  uint32_t baudrate;
};

struct GdJ2534WireMsg {
  uint32_t protocol_id;
  uint32_t rx_status;
  uint32_t tx_flags;
  uint32_t timestamp_us;
  uint32_t extra_data_index;
  uint16_t data_size;            // Up to 4128 bytes (4B CAN ID + up to 4124B payload)
  // Followed immediately by data[data_size]
};

struct GdJ2534FilterReq {
  uint32_t channel_id;
  uint32_t filter_type;          // 1=PASS_FILTER, 2=BLOCK_FILTER, 3=FLOW_CONTROL_FILTER
  uint16_t mask_len;
  uint16_t pattern_len;
  uint16_t fc_len;
  uint8_t  mask[12];
  uint8_t  pattern[12];
  uint8_t  flow_control[12];
};

struct GdJ2534PeriodicReq {
  uint32_t channel_id;
  uint32_t interval_ms;
  uint32_t tx_flags;
  uint16_t data_size;            // 4B CAN ID + up to 8B data (<= 12)
  uint8_t  data[16];
};

struct GdJ2534IoctlReq {
  uint32_t channel_id;
  uint32_t ioctl_id;
  uint32_t param_id;             // Used by GET_CONFIG / SET_CONFIG / J1962_PINS / SW_CAN_*
  uint32_t param_val;
  uint8_t  extra[32];            // Used by FIVE_BAUD_INIT / FAST_INIT
  uint16_t extra_len;
};

// v2.1.0 Persisted GPIO0 VBAT Divider Calibration & Live ADC Snapshot
struct GdVbatCalConfig {
  uint32_t ratio_milli;          // Default 15667 (220k/15k = 15.667x); range 2000..50000
  uint16_t diode_offset_mv;      // Default 0 (0..600 mV post-Schottky drop trim)
  uint16_t raw_adc_mv;           // Read-only live GPIO0 middle-24 averaged mV
  uint16_t calc_vbat_mv;         // Read-only live computed physical VBAT mV (0 on USB bench)
  uint8_t  atten_db_code;        // Read-only active attenuation: 0=2.5dB, 1=6dB, 2=11dB
  uint8_t  reserved;
};

// ---- v3.0 Two-Stage Sub-250ms Fast Car Scan & On-CIM DID 0xF8 Manifest ------
static constexpr uint8_t GD_FAST_SCAN_STAGE1_ONLY = (1U << 0); // <25ms P-Bus 03_CIM burst only
static constexpr uint8_t GD_FAST_SCAN_STAGE2_LIVE = (1U << 1); // ~200ms pipelined P+I-Bus live verification
static constexpr uint8_t GD_FAST_SCAN_FORCE_HVWU  = (1U << 2); // force 12V SW-CAN HVWU even if bus recently seen

// Canonical 10-Module Fast-Scan / DID 0xF8 Registry Indices (0..9)
enum GdFastModIndex : uint8_t {
  GD_FMOD_CIM = 0, // 03_CIM (P-Bus 0x245)
  GD_FMOD_UEC = 1, // 04_UEC (I-Bus 0x24F)
  GD_FMOD_REC = 2, // 05_REC (I-Bus 0x249)
  GD_FMOD_ACC = 3, // 16_ACC (I-Bus 0x245)
  GD_FMOD_BCM = 4, // 06_BCM (I-Bus 0x241/0x242)
  GD_FMOD_MIU = 5, // 08_MIU / IPC (I-Bus 0x246/0x247)
  GD_FMOD_DDM = 6, // 17_DDM (I-Bus 0x243)
  GD_FMOD_PDM = 7, // 18_PDM (I-Bus 0x248)
  GD_FMOD_ECM = 8, // 01_ECM (P-Bus 0x7E0)
  GD_FMOD_TCM = 9, // 02_TCM (P-Bus 0x7E1)
  GD_FMOD_COUNT = 10
};

static constexpr uint8_t GD_FMOD_FLG_ONLINE   = (1U << 0);
static constexpr uint8_t GD_FMOD_FLG_GUNKED   = (1U << 1);
static constexpr uint8_t GD_FMOD_FLG_F7_VALID = (1U << 2);
static constexpr uint8_t GD_FMOD_FLG_CACHED   = (1U << 3);

struct GdFastCarScanReq {
  uint8_t flags;   // GD_FAST_SCAN_* (0 = Stage 1 + Stage 2 full sub-250ms scan)
  uint8_t rsv[3];
};

struct GdFastModSlot {
  uint32_t hw_pn;        // $1A 0xCB
  uint32_t sw_pn;        // $1A 0xC1
  uint8_t  rev_and_opts; // bits 7..5 = patch gen, bits 4..0 = option-CRC summary
  uint8_t  flags;        // GD_FMOD_FLG_*
};

struct GdFastCarScanRsp {
  uint8_t       status;               // GunkStatus
  uint8_t       cim_online;           // 1 if 03_CIM answered on P-Bus 0x645
  uint8_t       ign_on;               // 1 if ignition key is in ON (+15/+X)
  uint8_t       key_valid;            // 1 if married key authenticated in ISM
  uint16_t      vbat_mv;              // Live OBD battery voltage (mV)
  uint16_t      model_year;           // Decoded VIN MY (2003..2014)
  uint8_t       platform_code;        // 0=Unknown, 1=9440 (Saab 9-3), 2=9460 (Cadillac BLS)
  uint8_t       cim_era;              // 0=Unknown, 1=Era A (03-05), 2=Era B (06-09), 3=Era C (10-11/BLS)
  uint8_t       f8_valid;             // 1 if 03_CIM DID 0xF8 GunkCarRegistry has valid magic+CRC
  uint8_t       swapped_cim_detected; // 1 if f8_valid && vinTailCrc16 != live VIN CRC16
  uint8_t       needs_f8_resync;      // 1 if live module state differs from 03_CIM DID 0xF8
  uint8_t       stage2_ran;           // 1 if Stage 2 live verification completed
  uint32_t      stage1_us;            // Stage 1 elapsed microseconds (<25,000 us target)
  uint32_t      stage2_us;            // Stage 2 elapsed microseconds
  uint16_t      live_online_mask16;   // Bitmask (0..9) of online modules
  uint16_t      live_gunked_mask16;   // Bitmask (0..9) of Gunked modules
  char          vin[18];              // NUL-terminated 17-char chassis VIN
  uint8_t       cim_opt_f7[16];       // Raw $1A 0xF7 GunkModOptionBlock (if Gunked)
  uint8_t       cim_reg_f8[24];       // Raw $1A 0xF8 GunkCarRegistry (if Gunked)
  GdFastModSlot mods[GD_FMOD_COUNT];  // Per-module HW/SW/Gunk summary
};

// ---- v3.0 2007-2011 9440 & 9460 SW-CAN In-Cluster Display (`Cluster Info HUD`) ----
enum GdClusterHudPage : uint8_t {
  GD_CHUD_PAGE_BOOST_VAC     = 0, // Turbo Boost / Manifold Pressure
  GD_CHUD_PAGE_COOLANT_TEMP  = 1, // Coolant & Intake Air Temp
  GD_CHUD_PAGE_BATTERY_VOLT  = 2, // Battery Voltage & Charging Load
  GD_CHUD_PAGE_TORQUE_POWER  = 3, // Live Engine Torque & Power
  GD_CHUD_PAGE_ETHANOL_TRION = 4, // BioPower Ethanol % / DPF Soot % / Trionic Status
  GD_CHUD_PAGE_COUNT         = 5
};

static constexpr uint8_t GD_CHUD_UNIT_FAHRENHEIT = (1U << 0);
static constexpr uint8_t GD_CHUD_UNIT_PSI        = (1U << 1);
static constexpr uint8_t GD_CHUD_UNIT_HP_LBFT    = (1U << 2);

struct GdClusterHudCfg {
  uint8_t  hud_enable;           // 0 = OFF, 1 = ON (2007-2011 9440 & 2006-2010 9460 IPC)
  uint8_t  active_page;          // GdClusterHudPage (0..4, cycled via wheel CLR/SET/thumbwheel)
  uint8_t  comfort_blinks;       // 0 = Defer to CIM, 3..5 = 3-5 blink comfort turn assist
  uint8_t  units_flags;          // GD_CHUD_UNIT_*
  uint8_t  suspended_by_diag;    // Read-only: 1 whenever diag_lock, flash_safe, or BLKX job active
  uint8_t  wheel_btn_last;       // Read-only: last SW-CAN 0x290 wheel button code
  int16_t  live_boost_kpa10;     // Read-only: relative boost in 0.1 kPa (-1000..+2500)
  int16_t  live_torque_nm;       // Read-only: Trionic/EDC16 live torque (Nm)
  int16_t  live_power_hp;        // Read-only: computed live power (HP)
  uint8_t  live_ethanol_pct;     // Read-only: BioPower E85 blend % (0..85)
  uint8_t  live_dpf_soot_pct;    // Read-only: Diesel DPF load % (0..100)
  char     hud_line_preview[24]; // Read-only: active 20-char cluster text line
};

// ---- v3.0 Brick-Proof Dual-OTA Firmware Update Wire Protocol (USB-C + BLE 5.0) ----
enum GdFwOtaStatus : uint8_t {
  GD_OTA_OK             = 0x00,
  GD_OTA_ERR_BAD_ARG    = 0x01,
  GD_OTA_ERR_CAN_BUSY   = 0x02, // Active CAN / ISO-TP / BLKX / Power-Loss session
  GD_OTA_ERR_NO_PART    = 0x03, // Dual-OTA partition missing or image exceeds slot capacity
  GD_OTA_ERR_BAD_HDR    = 0x04, // Invalid ESP image magic (0xE9) or wrong MCU chip_id
  GD_OTA_ERR_STATE      = 0x05, // Out-of-order command or session_id mismatch
  GD_OTA_ERR_SEQ_OFFSET = 0x06, // Non-contiguous offset; rewind to GdFwOtaRsp::staged_bytes
  GD_OTA_ERR_CRC        = 0x07, // Chunk CRC16 or NOR readback CRC32 mismatch
  GD_OTA_ERR_SHA256     = 0x08, // NOR readback SHA-256 mismatch
  GD_OTA_ERR_FLASH_IO   = 0x09, // esp_ota_begin / write / end / set_boot_partition failure
};

enum GdFwOtaState : uint8_t {
  GD_OTA_STATE_IDLE      = 0x00,
  GD_OTA_STATE_RECEIVING = 0x01,
  GD_OTA_STATE_VERIFIED  = 0x02,
  GD_OTA_STATE_REBOOTING = 0x03,
  GD_OTA_STATE_FAILED    = 0x04,
};

static constexpr uint8_t  GD_ESP_IMAGE_MAGIC          = 0xE9U;
static constexpr uint16_t GD_ESP_CHIP_ID_C6           = 0x000DU;
static constexpr uint16_t GD_ESP_CHIP_ID_P4           = 0x0012U;
static constexpr uint8_t  GD_OTA_DATA_FLG_ACK_NOW     = (1U << 0);
static constexpr uint8_t  GD_OTA_COMMIT_FLG_NO_REBOOT = (1U << 0);
static constexpr uint8_t  GD_OTA_COMMIT_FLG_DRY_RUN   = (1U << 1);

struct GdFwOtaBeginReq {
  uint8_t  session_id;
  uint8_t  flags;
  uint16_t target_chip_id;   // GD_ESP_CHIP_ID_C6 (0x000D)
  uint32_t total_bytes;      // Firmware .bin byte length
  uint32_t image_crc32;      // IEEE CRC-32 of entire .bin
  uint8_t  image_sha256[32]; // SHA-256 of entire .bin
};

struct GdFwOtaDataHdr {
  uint8_t  session_id;
  uint8_t  flags;            // GD_OTA_DATA_FLG_ACK_NOW
  uint16_t chunk_len;        // 1..1024 B (480 B over BLE 8-chunk sliding window)
  uint32_t offset;           // Contiguous byte offset in target OTA partition
  uint16_t crc16;            // CRC-16/CCITT-FALSE over chunk payload
  uint16_t seq16;            // Chunk sequence number
  // Followed immediately by data[chunk_len]
};

struct GdFwOtaCommitReq {
  uint8_t  session_id;
  uint8_t  flags;            // GD_OTA_COMMIT_FLG_*
  uint16_t rsv;
  uint32_t expected_crc32;
  uint8_t  expected_sha256[32];
};

struct GdFwOtaRsp {
  uint8_t  status;           // GdFwOtaStatus
  uint8_t  state;            // GdFwOtaState
  uint8_t  session_id;
  uint8_t  running_slot;     // 0 = ota_0, 1 = ota_1, 0xFF = factory/other
  uint8_t  target_slot;      // 0 = ota_0, 1 = ota_1, 0xFF = none
  uint8_t  rollback_armed;   // 1 if Dual-OTA rollback protection active
  uint16_t target_chip_id;   // Running MCU chip ID (0x000D on ESP32-C6)
  uint32_t slot_capacity;    // Target OTA slot capacity in bytes (1,376,256 B on C6)
  uint32_t staged_bytes;     // Contiguous bytes written so far
  uint32_t total_bytes;      // Expected total bytes
  uint32_t running_crc32;    // IEEE CRC-32 of staged bytes
  char     msg[24];          // Compact status message
};

// ---- v3.0 Silence-by-Default BLE 4 Hz PIK Heartbeat & Coalesced Raw CAN -----
static constexpr uint8_t GD_PIK_ACT_PBUS_RX    = (1U << 0);
static constexpr uint8_t GD_PIK_ACT_IBUS_RX    = (1U << 1);
static constexpr uint8_t GD_PIK_ACT_KLINE_RX   = (1U << 2);
static constexpr uint8_t GD_PIK_ACT_PBUS_TX    = (1U << 3);
static constexpr uint8_t GD_PIK_ACT_IBUS_TX    = (1U << 4);
static constexpr uint8_t GD_PIK_ACT_KLINE_TX   = (1U << 5);
static constexpr uint8_t GD_PIK_ACT_PBUS_ALIVE = (1U << 6);
static constexpr uint8_t GD_PIK_ACT_IBUS_ALIVE = (1U << 7);

// 12-byte payload -> 24-byte total COBS wire packet -> 96 B/s (< 100 B/s) at 4 Hz!
struct GunkPikHeartbeatEvt {
  uint16_t vbat_mv;          // Cached s_vbat_cached_mv
  uint8_t  act_mask;         // GD_PIK_ACT_* activity & bus-alive bits
  uint8_t  hb_flags;         // GD_HB_FLG_* summary
  uint16_t pbus_rx_cnt16;    // Wrapping P-Bus RX frame counter
  uint16_t ibus_rx_cnt16;    // Wrapping I-Bus RX frame counter
  uint8_t  pbus_tx_cnt8;     // Wrapping P-Bus TX frame counter
  uint8_t  ibus_tx_cnt8;     // Wrapping I-Bus TX frame counter
  uint8_t  kline_cnt8;       // Wrapping K-Line RX+TX counter
  uint8_t  raw_drops_cnt8;   // Wrapping BLE raw-stream dropped frame counter
};

static constexpr uint8_t GD_RAW_FILTER_MAX_IDS   = 24U;
static constexpr uint8_t GD_RAW_BATCH_MAX_FRAMES = 22U; // 2 + 22*20 = 442 B (< 508 B BLE MTU)

static constexpr uint8_t GD_RAW_FLT_ENABLE_PBUS  = (1U << 0);
static constexpr uint8_t GD_RAW_FLT_ENABLE_IBUS  = (1U << 1);
static constexpr uint8_t GD_RAW_FLT_ALLOW_DIAG   = (1U << 2); // Always pass 0x540..0x5FF, 0x640..0x65F, 0x7E8..0x7EF
static constexpr uint8_t GD_RAW_FLT_USE_EXPLICIT = (1U << 3); // Match ids[0..id_count-1] strictly

struct GunkRawFilterCfgReq {
  uint8_t  flags;                         // 0 = silence all raw streaming (stream_raw = 0)
  uint8_t  max_notif_hz;                  // BLE token-bucket cap (1..20 Hz; 0 -> default 16 Hz)
  uint8_t  id_count;                      // 0..GD_RAW_FILTER_MAX_IDS
  uint8_t  reserved;
  uint16_t ids[GD_RAW_FILTER_MAX_IDS];    // Whitelisted 11-bit CAN IDs
};

struct GunkRawCanBatchHdr {
  uint8_t  count;                         // 1..GD_RAW_BATCH_MAX_FRAMES
  uint8_t  dropped_since_last;            // Clamped 0..255 dropped excess broadcast frames
  // Followed immediately by GunkRawCanFrame frames[count]
};

#pragma pack(pop)

static_assert(sizeof(GdFwOtaBeginReq) == 44, "GdFwOtaBeginReq must be 44 bytes");
static_assert(sizeof(GdFwOtaDataHdr) == 12, "GdFwOtaDataHdr must be 12 bytes");
static_assert(sizeof(GdFwOtaCommitReq) == 40, "GdFwOtaCommitReq must be 40 bytes");
static_assert(sizeof(GdFwOtaRsp) == 48, "GdFwOtaRsp must be 48 bytes");
static_assert(sizeof(GunkPikHeartbeatEvt) == 12, "GunkPikHeartbeatEvt must be 12 bytes (24 B wire)");
static_assert(sizeof(GunkRawFilterCfgReq) == 52, "GunkRawFilterCfgReq must be 52 bytes");
static_assert(sizeof(GunkRawCanBatchHdr) == 2, "GunkRawCanBatchHdr must be 2 bytes");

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

// Clean-room IEEE 802.3 CRC-32 (poly 0xEDB88320)
inline uint32_t gunkdong_crc32_ieee(const uint8_t *data, uint32_t len, uint32_t seed = 0U) {
  uint32_t crc = ~seed;
  for (uint32_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (uint8_t b = 0; b < 8; ++b) {
      crc = (crc >> 1) ^ (0xEDB88320UL & (-(int32_t)(crc & 1U)));
    }
  }
  return ~crc;
}

// Tuple-safe semantic version encoder: (major * 10000U + minor * 100U + patch)
// Example: v2.4.8 -> 20408U, v3.0.0 -> 30000U (never use naive `major == 2` checks!).
static inline constexpr uint32_t gunkdong_ver_tuple(uint8_t major, uint8_t minor, uint8_t patch) {
  return (static_cast<uint32_t>(major) * 10000UL) +
         (static_cast<uint32_t>(minor) * 100UL) +
         static_cast<uint32_t>(patch);
}

// ============================================================================
// HARD PYROTECHNIC SAFETY INTERLOCK (Airbag / SRS SDM 0x250 / 0x257 / 0x24C)
// ============================================================================
// Compile-time + runtime lock guaranteeing DeviceControl ($AE), RoutineControl ($31),
// IOControl ($30), and all write/programming/security SIDs ($2E, $3B, $3D, $34, $36,
// $A5, $27, $10) can NEVER be transmitted to an Airbag / SRS module.
static inline constexpr bool gunkdong_is_sdm_airbag_tx_id(uint32_t can_id) {
  const uint32_t id11 = (can_id & 0x1FFFFFFFUL);
  return (id11 == 0x250UL) || (id11 == 0x257UL) || (id11 == 0x24CUL);
}

static inline constexpr bool gunkdong_is_safe_sdm_sid(uint8_t sid) {
  return (sid == 0x04U) || // GMW3110 ClearDiagnosticInformation
         (sid == 0x14U) || // Fallback ClearDiagnosticInformation
         (sid == 0x18U) || // ReadDiagnosticTroubleCodesByStatus (read-only)
         (sid == 0x1AU) || // GMW3110 ReadDataByIdentifier (read-only)
         (sid == 0x21U) || // ReadDataByLocalIdentifier (read-only)
         (sid == 0x22U) || // GMW3110 ReadDataByParameterIdentifier (read-only)
         (sid == 0x3EU) || // GMW3110 TesterPresent (keepalive)
         (sid == 0xA9U);   // GMW3110 ReadDiagnosticInformation (read-only)
}

static inline constexpr bool gunkdong_is_safe_sdm_isotp_tx(uint32_t tx_can_id,
                                                           const uint8_t *pdu,
                                                           uint16_t pdu_len) {
  if (!gunkdong_is_sdm_airbag_tx_id(tx_can_id)) return true;
  if (pdu == nullptr || pdu_len == 0U || pdu_len > 7U) return false;
  return gunkdong_is_safe_sdm_sid(pdu[0]);
}

static inline constexpr bool gunkdong_is_safe_sdm_raw_can_tx(uint32_t can_id,
                                                             const uint8_t *data,
                                                             uint8_t dlc) {
  if (!gunkdong_is_sdm_airbag_tx_id(can_id)) return true;
  if (data == nullptr || dlc < 2U || dlc > 8U) return false;
  const uint8_t pci_hi = static_cast<uint8_t>(data[0] & 0xF0U);
  if (pci_hi == 0x30U) {
    const uint8_t fs = static_cast<uint8_t>(data[0] & 0x0FU);
    return (dlc >= 3U) && (fs <= 0x02U);
  }
  if (pci_hi == 0x00U) {
    const uint8_t sf_len = static_cast<uint8_t>(data[0] & 0x0FU);
    if (sf_len == 0U || sf_len > 7U || static_cast<uint8_t>(1U + sf_len) > dlc) return false;
    return gunkdong_is_safe_sdm_sid(data[1]);
  }
  return false;
}

static_assert(!gunkdong_is_safe_sdm_sid(0xAEU), "Pyrotechnic safety interlock: $AE DeviceControl MUST be blocked on SDM");
static_assert(!gunkdong_is_safe_sdm_sid(0x30U), "Pyrotechnic safety interlock: $30 IOControl MUST be blocked on SDM");
static_assert(!gunkdong_is_safe_sdm_sid(0x31U), "Pyrotechnic safety interlock: $31 RoutineControl MUST be blocked on SDM");
static_assert(!gunkdong_is_safe_sdm_sid(0x2EU), "Pyrotechnic safety interlock: $2E WriteDataById MUST be blocked on SDM");
static_assert(!gunkdong_is_safe_sdm_sid(0x3BU), "Pyrotechnic safety interlock: $3B WriteDataById MUST be blocked on SDM");
static_assert(!gunkdong_is_safe_sdm_sid(0x34U), "Pyrotechnic safety interlock: $34 RequestDownload MUST be blocked on SDM");
static_assert(!gunkdong_is_safe_sdm_sid(0x36U), "Pyrotechnic safety interlock: $36 TransferData MUST be blocked on SDM");
static_assert(!gunkdong_is_safe_sdm_sid(0xA5U), "Pyrotechnic safety interlock: $A5 ProgrammingMode MUST be blocked on SDM");
static_assert(!gunkdong_is_safe_sdm_sid(0x27U), "Pyrotechnic safety interlock: $27 SecurityAccess MUST be blocked on SDM");
static_assert(gunkdong_is_safe_sdm_sid(0x04U) && gunkdong_is_safe_sdm_sid(0x14U) &&
              gunkdong_is_safe_sdm_sid(0x1AU) && gunkdong_is_safe_sdm_sid(0x22U) &&
              gunkdong_is_safe_sdm_sid(0xA9U) && gunkdong_is_safe_sdm_sid(0x3EU),
              "Safe read-only & clear SIDs must be permitted on SDM");

// 7-bit advertised owner hint for a bound_host_id (lets the picker show RE-PAIR vs IN USE
// without ever broadcasting the id). 0 is reserved for "unbound".
inline uint8_t gunkdong_bind_owner_hint7(uint32_t host_bind_id) {
  if (host_bind_id == 0U) return 0U;
  uint32_t h = host_bind_id ^ 0x5A17C0DEUL;
  h ^= h >> 16;
  h *= 0x7FEB352DUL;
  h ^= h >> 15;
  h *= 0x846CA68BUL;
  h ^= h >> 16;
  const uint8_t v = (uint8_t)(h & 0x7FU);
  return (v == 0U) ? 1U : v;
}
