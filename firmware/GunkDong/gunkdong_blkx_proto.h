/*
 * GunkDong(TM) v2.2 - BLKX Buffered Block-Transfer & Stage-to-Flash Protocol (shared P4 <-> C6)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Rides on the existing COBS framing of gunkdong_cobs_proto.h (same header, CRC16, seq tag).
 * KEEP THIS FILE BYTE-IDENTICAL IN GunkDiag (ESP32-P4), GunkDong (ESP32-C6), AND GunkDongleStudio.
 */
#pragma once

#include <stdint.h>
#include "gunkdong_cobs_proto.h"

static constexpr uint32_t GD_CAP_BLKX              = (1UL << 13);   // HELLO_INFO cap_flags bit
static constexpr uint8_t  GD_BLKX_VERSION          = 0x02;
static constexpr uint16_t GD_BLKX_JOB_MAX_BYTES            = 4096U;       // GDJ1 SRAM stage-then-execute limit
static constexpr uint32_t GD_BLKX_STAGE_MAX_BYTES          = 1310720UL;   // GDJ2 1.25 MB NOR blkx_stage capacity (Dual-OTA 4 MB C6)
static constexpr uint32_t GD_BLKX_MIN_CAPABLE_STAGE_BYTES  = 1048576UL;   // Minimum valid 4 MB C6 blkx_stage (>= 1.0 MB)
static constexpr uint16_t GD_BLKX_STRM_PDU_MAX     = 4095U;         // Classic ISO 15765-2 12-bit FF max (4095 B)
static constexpr uint8_t  GD_BLKX_STRM_WINDOW_MAX  = 8U;
static constexpr uint16_t GD_BLKX_HOLD_TP_MS       = 2000U;         // default autonomous $3E period
static constexpr uint16_t GD_BLKX_HOST_SILENCE_MS  = 3000U;         // C6: host considered lost after
static constexpr uint16_t GD_BLKX_INLINE_MAX       = 1024U;         // max inline ISO-TP response bytes
static constexpr uint8_t  GD_BLKX_PULL_WINDOW_MAX  = 32U;           // max chunks per BUF_READ
static constexpr uint8_t  GD_BLKX_STAGE_BLE_WINDOW = 8U;            // 8-chunk sliding window over BLE

// HELLO feature bits (GdBlkxHelloRsp::features)
static constexpr uint8_t GD_BLKX_FEAT_ISOTP       = (1U << 0);
static constexpr uint8_t GD_BLKX_FEAT_BURST       = (1U << 1);
static constexpr uint8_t GD_BLKX_FEAT_BUF_PULL    = (1U << 2);
static constexpr uint8_t GD_BLKX_FEAT_JOB         = (1U << 3);
static constexpr uint8_t GD_BLKX_FEAT_STREAM      = (1U << 4);
static constexpr uint8_t GD_BLKX_FEAT_HOLD_ALIVE  = (1U << 5);
static constexpr uint8_t GD_BLKX_FEAT_KEY_RELAY   = (1U << 6);
static constexpr uint8_t GD_BLKX_FEAT_ALL         = 0x7FU;
static constexpr uint8_t GD_BLKX_FEAT_STAGE_FLASH = (1U << 7);      // 4 MB C6 blkx_stage GDJ2 engine
static constexpr uint8_t GD_BLKX_FEAT_ALL_V2      = 0xFFU;

enum GdBlkxCmd : uint8_t {
  // Host -> GunkDong
  GD_CMD_BLKX_HELLO       = 0x20,
  GD_CMD_BLKX_ISOTP_REQ   = 0x21,
  GD_CMD_BLKX_BUF_READ    = 0x22,
  GD_CMD_BLKX_BUF_FREE    = 0x23,
  GD_CMD_BLKX_JOB_BEGIN   = 0x24,
  GD_CMD_BLKX_JOB_DATA    = 0x25,
  GD_CMD_BLKX_JOB_COMMIT  = 0x26,
  GD_CMD_BLKX_JOB_EXEC    = 0x27,
  GD_CMD_BLKX_JOB_KEY     = 0x28,
  GD_CMD_BLKX_JOB_QUERY   = 0x29,
  GD_CMD_BLKX_JOB_ABORT   = 0x2A,
  GD_CMD_BLKX_STRM_OPEN   = 0x2B,
  GD_CMD_BLKX_STRM_DATA   = 0x2C,
  GD_CMD_BLKX_STRM_QUERY  = 0x2D,
  GD_CMD_BLKX_STRM_CLOSE  = 0x2E,
  GD_CMD_BLKX_HOST_ALIVE  = 0x2F,   // empty payload; refreshes C6 host-silence timer

  // GunkDong -> Host (synchronous, echo request seq)
  GD_RSP_BLKX_HELLO       = 0xA0,
  GD_RSP_BLKX_ISOTP       = 0xA1,
  GD_RSP_BLKX_BUF_READ    = 0xA2,   // completion marker after the chunk burst
  GD_RSP_BLKX_JOB         = 0xA4,
  GD_RSP_BLKX_STRM        = 0xAB,

  // GunkDong -> Host (asynchronous, seq = 0 except CHUNK which echoes the BUF_READ seq)
  GD_EVT_BLKX_CHUNK       = 0xF0,
  GD_EVT_BLKX_JOB_SEED    = 0xF1,
  GD_EVT_BLKX_JOB_DONE    = 0xF2,
  GD_EVT_BLKX_STRM_ACK    = 0xF3,
};

enum GdBlkxStatus : uint8_t {
  GD_BLKX_OK            = 0x00,
  GD_BLKX_ERR_BAD_ARG   = 0x01,
  GD_BLKX_ERR_BUSY      = 0x02,   // window full / job running: retry later
  GD_BLKX_ERR_TIMEOUT   = 0x03,
  GD_BLKX_ERR_CAN_TX    = 0x04,
  GD_BLKX_ERR_NRC       = 0x05,   // negative response; see nrc
  GD_BLKX_ERR_CRC       = 0x06,
  GD_BLKX_ERR_SEQ       = 0x07,   // see next_expected_seq / staged_bytes32
  GD_BLKX_ERR_NO_MEM    = 0x08,
  GD_BLKX_ERR_STATE     = 0x09,
  GD_BLKX_ERR_NO_KEY    = 0x0A,   // host did not supply a SecurityAccess key in time
  GD_BLKX_ERR_SCRIPT    = 0x0B,   // job script failed validation
  GD_BLKX_ERR_PROTOCOL  = 0x0C,   // malformed ISO-TP / unexpected SID
  GD_BLKX_ERR_ABORTED   = 0x0D,
  GD_BLKX_ERR_LINK_LOST = 0x0E,
  GD_BLKX_ERR_NO_VBAT   = 0x0F,   // OBD2 +12V lost or < 10.7V pre-flight
};

// GdBlkxIsotpReq::flags
static constexpr uint8_t GD_BLKX_RQF_FUNCTIONAL   = (1U << 0);  // send on func_id with GMLAN 0xFE ext addr (SF only)
static constexpr uint8_t GD_BLKX_RQF_NO_RESPONSE  = (1U << 1);  // transmit only (e.g. A5 03)
static constexpr uint8_t GD_BLKX_RQF_BURST        = (1U << 2);  // capture burst_can_id frames during request
static constexpr uint8_t GD_BLKX_RQF_NO_78_WAIT   = (1U << 3);  // do NOT extend on 0x78 (default extends)
static constexpr uint8_t GD_BLKX_RQF_ANY_SID      = (1U << 4);  // accept first response regardless of SID

// Burst flags (GdBlkxIsotpRsp::burst_flags)
static constexpr uint8_t GD_BLKX_BF_COMPLETE  = (1U << 0);  // expected count reached, or quiet gap after response
static constexpr uint8_t GD_BLKX_BF_OVERRUN   = (1U << 1);  // TWAI RX overrun / ring overflow during capture
static constexpr uint8_t GD_BLKX_BF_TRUNCATED = (1U << 2);  // max_frames hit

// Stream states (GdBlkxStrmRsp::state)
enum GdBlkxStrmState : uint8_t {
  GD_BLKX_SS_IDLE       = 0,
  GD_BLKX_SS_RUNNING    = 1,   // executing / waiting for blocks
  GD_BLKX_SS_FAULT      = 2,   // ECU NRC / timeout on failed_seq; holding session alive
  GD_BLKX_SS_HOLD_ALIVE = 3,   // host link lost; buffered blocks drained; autonomous $3E
  GD_BLKX_SS_CLOSED     = 4,
};

// Job states (GdBlkxJobRsp::state)
enum GdBlkxJobState : uint8_t {
  GD_BLKX_JS_IDLE      = 0,
  GD_BLKX_JS_STAGING   = 1,
  GD_BLKX_JS_VERIFIED  = 2,   // CRC32 (+ SHA-256) + script validated, ready to execute
  GD_BLKX_JS_RUNNING   = 3,
  GD_BLKX_JS_WAIT_KEY  = 4,
  GD_BLKX_JS_DONE_OK   = 5,
  GD_BLKX_JS_FAILED    = 6,
};

enum GdBlkxJobKind : uint8_t {
  GD_BLKX_JOB_GENERIC        = 0x00,
  GD_BLKX_JOB_CIM_93LC66_RD  = 0x01,
  GD_BLKX_JOB_CIM_93LC66_WR  = 0x02,
  GD_BLKX_JOB_CIM_FLASH_179K = 0x10,
  GD_BLKX_JOB_IBUS_GBF_FLASH = 0x11,
};

// GdBlkxJobBeginV2Req::flags
static constexpr uint8_t GD_BLKX_JBF_BENCH_OVERRIDE = (1U << 0); // allow VBAT < 10.7V ONLY if !ecmTrafficSeen && RPM==0

// GdBlkxJobDataV2Hdr::flags
static constexpr uint8_t GD_BLKX_JDF_ACK_NOW        = (1U << 0); // emit cumulative GD_RSP_BLKX_JOB ACK now

#pragma pack(push, 1)

struct GdBlkxHelloReq {
  uint8_t  host_ver;         // GD_BLKX_VERSION
  uint8_t  link;             // 0 = USB, 1 = BLE
  uint16_t link_mtu;         // negotiated ATT MTU (BLE) or 0
  uint8_t  phy_2m;           // 1 if LE 2M PHY active
  uint8_t  rsv[3];
};

static constexpr uint16_t GD_BLKX_HELLO_RSP_V1_LEN = 22U;

struct GdBlkxHelloRsp {
  uint8_t  ver;
  uint8_t  features;         // GD_BLKX_FEAT_*
  uint16_t max_chunk;        // max BUF_READ chunk payload the dongle will emit
  uint32_t buf_pool_bytes;   // total C6 SRAM buffer pool
  uint16_t job_max_bytes;    // GDJ1 SRAM job max (4096)
  uint16_t strm_pdu_max;
  uint8_t  strm_window_max;
  uint8_t  vbat_present;     // 1 if OBD2 +12V detected (or no ADC fitted)
  uint16_t vbat_mv;
  uint16_t hold_tp_ms;
  uint16_t host_silence_ms;
  uint32_t stage_max_bytes;  // v2+: blkx_stage capacity up to GD_BLKX_STAGE_MAX_BYTES (2.0 MB)
};

struct GdBlkxIsotpReq {
  uint8_t  bus;              // 0 = P-Bus, 1 = I-Bus
  uint8_t  flags;            // GD_BLKX_RQF_*
  uint16_t tx_id;
  uint16_t rx_id;
  uint16_t func_id;          // e.g. 0x101 (functional requests)
  uint16_t p2_ms;            // first response timeout
  uint32_t p2star_ms;        // total 0x78 ResponsePending budget
  uint8_t  pad_byte;         // ISO-TP padding byte (0x00 GMLAN)
  uint8_t  stmin_floor_x100us; // minimum CF spacing floor in 100 us units (15 = 1.5 ms)
  uint16_t burst_can_id;     // e.g. 0x646
  uint16_t burst_expect_frames; // 0 = until quiet gap after final response
  uint16_t burst_quiet_ms;   // quiet gap (default 30 ms)
  uint16_t burst_max_frames; // hard cap (default 256)
  uint16_t pdu_len;          // followed by pdu[pdu_len]
};

struct GdBlkxIsotpRsp {
  uint8_t  status;           // GdBlkxStatus
  uint8_t  nrc;
  uint16_t pending_count;    // 0x78 count
  uint16_t resp_len;         // full response length
  uint16_t inline_len;       // response bytes that follow this struct
  uint8_t  resp_buf_id;      // != 0 if resp_len > inline_len (pull via BUF_READ)
  uint8_t  burst_buf_id;     // != 0 if burst captured (records = GdBlkxCanRec)
  uint16_t burst_frames;
  uint8_t  burst_flags;      // GD_BLKX_BF_*
  uint8_t  rsv;
  uint32_t burst_crc32;      // IEEE CRC32 over burst buffer bytes
  uint32_t elapsed_ms;
};

struct GdBlkxCanRec {        // burst buffer record (16 B)
  uint8_t  dlc;
  uint8_t  bus;
  uint16_t can_id;
  uint32_t ts_us;
  uint8_t  data[8];
};

struct GdBlkxBufReadReq {
  uint8_t  buf_id;
  uint8_t  window;           // max chunks to emit for this request (1..32)
  uint16_t chunk;            // chunk payload size (host picks MTU-fit size)
  uint32_t offset;
  uint32_t len;              // bytes requested (<= window * chunk)
};

struct GdBlkxChunkHdr {      // GD_EVT_BLKX_CHUNK, followed by data[len]
  uint8_t  buf_id;
  uint8_t  rsv;
  uint16_t seq;              // chunk index within this BUF_READ (0..window-1)
  uint32_t offset;
  uint16_t len;
  uint16_t crc16;            // CRC16/CCITT-FALSE over data
};

struct GdBlkxBufReadRsp {
  uint8_t  status;
  uint8_t  buf_id;
  uint16_t chunks_sent;
  uint32_t buf_len;
  uint32_t buf_crc32;
};

struct GdBlkxBufFreeReq {
  uint8_t  buf_id;           // 0xFF = free all
};

struct GdBlkxJobBeginReq {   // 12 B (v1 SRAM <= 4 KB)
  uint8_t  job_id;
  uint8_t  kind;             // GdBlkxJobKind
  uint16_t total_len;        // <= GD_BLKX_JOB_MAX_BYTES
  uint32_t crc32;            // IEEE CRC32 of the whole job image
  uint16_t key_timeout_ms;   // wait for relayed $27 keys (default 4000)
  uint16_t rsv;
};

struct GdBlkxJobBeginV2Req { // 48 B (v2 blkx_stage NOR flash up to 2.0 MB)
  uint8_t  job_id;
  uint8_t  kind;             // GdBlkxJobKind
  uint8_t  flags;            // GD_BLKX_JBF_*
  uint8_t  rsv;
  uint32_t total_len;        // <= GD_BLKX_STAGE_MAX_BYTES
  uint32_t crc32;            // IEEE CRC32 of entire GDJ2 image
  uint8_t  sha256[32];       // SHA-256 of entire GDJ2 image
  uint16_t key_timeout_ms;   // wait for relayed $27 keys (default 6000)
  uint16_t min_vbat_mv;      // default 10700 mV
};

struct GdBlkxJobDataHdr {    // 8 B (v1 SRAM), followed by data[len]
  uint8_t  job_id;
  uint8_t  rsv;
  uint16_t offset;
  uint16_t len;
  uint16_t crc16;
};

struct GdBlkxJobDataV2Hdr {  // 12 B (v2 blkx_stage), followed by data[len]
  uint8_t  job_id;
  uint8_t  flags;            // GD_BLKX_JDF_ACK_NOW
  uint16_t len;              // <= 1024 B (480 B over BLE)
  uint32_t offset;           // 32-bit byte offset in blkx_stage
  uint16_t crc16;            // CRC16/CCITT-FALSE over data[0..len-1]
  uint16_t seq16;            // chunk sequence number
};

struct GdBlkxJobCtlReq {     // COMMIT / EXEC / QUERY / ABORT
  uint8_t  job_id;
  uint8_t  flags;
};

static constexpr uint16_t GD_BLKX_JOB_RSP_V1_LEN = 56U;

struct GdBlkxJobRsp {        // GD_RSP_BLKX_JOB and GD_EVT_BLKX_JOB_DONE
  uint8_t  status;           // GdBlkxStatus of the last operation / final result
  uint8_t  job_id;
  uint8_t  state;            // GdBlkxJobState
  uint8_t  step;             // script step index (failing step on error)
  uint16_t staged_bytes;     // 16-bit clamped staged bytes (v1 compat)
  uint8_t  nrc;
  uint8_t  fail_op;
  uint16_t result_len;       // captured burst bytes
  uint8_t  result_buf_id;    // burst buffer (GdBlkxCanRec records)
  uint8_t  flags;            // bit0 committed (past COMMIT_POINT), bit1 burst complete, bit2 soft fail seen
  uint32_t crc32;            // staged image CRC32 (or result CRC32 in JOB_DONE)
  uint32_t elapsed_ms;
  uint16_t result_frames;
  uint8_t  soft_nrc;         // NRC of last tolerated (allow-fail) step
  uint8_t  soft_status;
  char     msg[24];
  // v2 32-bit blkx_stage extensions (bytes 56..67)
  uint32_t staged_bytes32;
  uint32_t progress_bytes32;
  uint32_t total_bytes32;
};

struct GdBlkxJobSeedEvt {
  uint8_t  job_id;
  uint8_t  step;
  uint8_t  level;            // $27 odd sub-function
  uint8_t  seed_len;
  uint16_t algo;             // e.g. 0x0365
  uint8_t  seed[6];
};

struct GdBlkxJobKeyReq {
  uint8_t  job_id;
  uint8_t  step;
  uint8_t  status;           // 0 = key valid, else host could not compute -> C6 aborts safely
  uint8_t  key_len;
  uint8_t  key[6];
};

struct GdBlkxStrmOpenReq {
  uint8_t  sess_id;
  uint8_t  bus;
  uint16_t tx_id;
  uint16_t rx_id;
  uint16_t func_id;
  uint8_t  window;           // requested window (1..GD_BLKX_STRM_WINDOW_MAX)
  uint8_t  expect_sid;       // positive response SID (0x76)
  uint16_t pdu_max;
  uint16_t p2_ms;
  uint32_t p2star_ms;
  uint8_t  retries;          // per-block retries on timeout / TX fail (not NRC)
  uint8_t  tp_mode;          // 0 = none, 1 = physical [01 3E], 2 = functional [FE 01 3E] on func_id
  uint16_t tp_interval_ms;   // 2000
  uint32_t hold_alive_max_ms;// max autonomous hold after link loss (e.g. 600000)
  uint16_t retry_backoff_ms;
  uint16_t total_blocks;     // informational (0 = unknown)
};

struct GdBlkxStrmDataHdr {   // followed by pdu[pdu_len]
  uint8_t  sess_id;
  uint8_t  flags;
  uint16_t seq;              // 1..65535
  uint16_t pdu_len;
  uint16_t crc16;            // CRC16/CCITT-FALSE over pdu
};

struct GdBlkxStrmCtlReq {    // QUERY / CLOSE
  uint8_t  sess_id;
  uint8_t  flags;            // CLOSE: bit0 = stop hold-alive immediately
};

struct GdBlkxStrmRsp {       // GD_RSP_BLKX_STRM and GD_EVT_BLKX_STRM_ACK
  uint8_t  status;
  uint8_t  sess_id;
  uint8_t  state;            // GdBlkxStrmState
  uint8_t  nrc;
  uint16_t next_expected_seq;// next seq the C6 will accept
  uint16_t last_ecu_acked_seq;
  uint16_t failed_seq;
  uint8_t  buffered;         // verified blocks queued, not yet ECU-acked
  uint8_t  window;           // granted window
  uint32_t tp_sent;          // autonomous $3E frames sent while holding
  uint32_t tp_acked;         // 0x7E replies seen while holding
  uint32_t hold_ms;          // time spent in HOLD_ALIVE
  uint8_t  last_result;      // GdBlkxStatus of last executed block
  uint8_t  link_drops;
  uint16_t vbat_mv;
};

// ---- Stage-then-execute job images (GDJ1 <= 4 KB SRAM, GDJ2 <= 2.0 MB blkx_stage NOR) -----
static constexpr uint32_t GD_BLKX_JOB_MAGIC    = 0x314A4447UL;   // "GDJ1" little-endian
static constexpr uint32_t GD_BLKX_JOB_MAGIC_V2 = 0x324A4447UL;   // "GDJ2" little-endian

static constexpr uint8_t GDJ_HF_RESTORE_ON_FAIL = (1U << 0);  // run GDJ_OP_RESTORE(abort_settle_ms) on failure
static constexpr uint8_t GDJ_HF_BENCH_OVERRIDE  = (1U << 1);  // bench VBAT override (!ecmTrafficSeen && RPM==0)

struct GdBlkxJobImgHdr {
  uint32_t magic;            // GD_BLKX_JOB_MAGIC ("GDJ1")
  uint8_t  bus;
  uint8_t  flags;            // GDJ_HF_*
  uint16_t tx_id;
  uint16_t rx_id;
  uint16_t func_id;
  uint16_t tp_interval_ms;   // physical [01 3E] while TP enabled
  uint16_t abort_settle_ms;
  uint16_t script_len;
  uint16_t blob_len;
  uint8_t  pad_byte;
  uint8_t  rsv[3];
};

struct GdBlkxJobImgHdrV2 {
  uint32_t magic;            // GD_BLKX_JOB_MAGIC_V2 ("GDJ2")
  uint8_t  bus;              // 0 = P-Bus, 1 = I-Bus
  uint8_t  flags;            // GDJ_HF_*
  uint16_t tx_id;
  uint16_t rx_id;
  uint16_t func_id;
  uint16_t tp_interval_ms;   // 2000 ms
  uint16_t abort_settle_ms;
  uint32_t script_len;       // 32-bit script byte length
  uint32_t blob_len;         // 32-bit blob byte length (up to 2.0 MB)
  uint16_t min_vbat_mv;      // default 10700 mV
  uint8_t  pad_byte;
  uint8_t  rsv;
};

// Persisted C6 blkx_meta (0x3F0000) checkpoint record
static constexpr uint32_t GD_BLKX_STAGE_META_MAGIC = 0x324D4247UL; // "GBM2"

struct GdBlkxStageMetaV2 {
  uint32_t magic;            // GD_BLKX_STAGE_META_MAGIC
  uint16_t version;          // 0x0002
  uint8_t  job_id;
  uint8_t  kind;
  uint8_t  state;            // GdBlkxJobState
  uint8_t  bus;
  uint8_t  committed;        // 1 once GDJ_OP_COMMIT_POINT ($34 erase) reached
  uint8_t  last_nrc;
  uint16_t tx_id;
  uint16_t rx_id;
  uint32_t total_len;
  uint32_t image_crc32;
  uint8_t  image_sha256[32];
  uint32_t progress_bytes;
  uint32_t total_upload_bytes;
  uint8_t  last_step;
  uint8_t  last_status;
  uint16_t rsv;
  uint32_t meta_crc32;       // IEEE CRC32 over preceding bytes
};

// Script op encoding: [op u8][len u16 LE][args len bytes]
enum GdjOp : uint8_t {
  GDJ_OP_END             = 0x00,
  GDJ_OP_ISOTP           = 0x01,  // u8 flags(GDJ_IF_*), u8 expect_sid, u16 p2_ms, u32 p2star_ms, pdu...
  GDJ_OP_FUNC_SF         = 0x02,  // data... (<= 6 B) functional SF [FE len data] on func_id
  GDJ_OP_DRAIN           = 0x03,  // u16 ms (rx discarded, TP serviced)
  GDJ_OP_TP              = 0x04,  // u8 on
  GDJ_OP_SEC27           = 0x05,  // u8 level, u16 algo, u8 flags(GDJ_SF_*)  -> key relayed by host
  GDJ_OP_A5_PROG         = 0x06,  // u16 settle_ms: physical A5 01 -> E5 => physical A5 03, settle
  GDJ_OP_UPLOAD          = 0x07,  // u8 sub, u16 chunk, u32 addr, u16 blob_off, u16 len, u8 expect_sid, u16 p2, u32 p2star
  GDJ_OP_COMMIT_POINT    = 0x08,  // no host interaction required/allowed after this op
  GDJ_OP_RESTORE         = 0x09,  // u16 settle_ms: TP off, drain, 3x functional $20, physical $20
  GDJ_OP_BURST_ARM       = 0x0A,  // u16 can_id, u16 expect_frames, u16 max_frames
  GDJ_OP_BURST_WAIT      = 0x0B,  // u16 quiet_ms, u16 max_wait_ms
  GDJ_OP_UPLOAD32        = 0x0C,  // u8 sub, u16 chunk, u32 addr, u32 blob_off, u32 len, u8 expect_sid, u16 p2, u32 p2star (22 B)
  GDJ_OP_UPLOAD32_NOADDR = 0x0D,  // u8 sub_last, u16 chunk, u32 blob_off, u32 len, u8 expect_sid, u16 p2, u32 p2star (18 B)
  GDJ_OP_VERIFY_A2       = 0x0E,  // u16 p2_ms, u32 p2star_ms (6 B): $A2 == 0xE2 0x00 Stage-C gate
  GDJ_OP_HVWU            = 0x0F,  // u16 pulse_ms, u16 settle_ms (4 B): SW-CAN 12V HVWU wake pulse
  GDJ_OP_UPLOAD32_GBF_STREAM = 0x10, // u8 sub_every, u16 chunk, u32 start_wire_off, u32 blob_off, u32 len, u8 expect_sid, u16 p2, u32 p2star (22 B; 0xFF-padded chunks)
};

static constexpr uint8_t GDJ_IF_FUNCTIONAL      = (1U << 0);
static constexpr uint8_t GDJ_IF_SEND_ONLY       = (1U << 1);
static constexpr uint8_t GDJ_IF_ALLOW_FAIL      = (1U << 2);
static constexpr uint8_t GDJ_IF_FUNC_FALLBACK   = (1U << 3);

static constexpr uint8_t GDJ_SF_TOLERATE_FAIL   = (1U << 0);  // NRC/timeout tolerated (key-relay failure never is)

#pragma pack(pop)

static_assert(sizeof(GdBlkxCanRec) == 16, "GdBlkxCanRec must be 16 bytes");
static_assert(sizeof(GdBlkxJobBeginReq) == 12, "GdBlkxJobBeginReq must be 12 bytes");
static_assert(sizeof(GdBlkxJobBeginV2Req) == 48, "GdBlkxJobBeginV2Req must be 48 bytes");
static_assert(sizeof(GdBlkxJobDataHdr) == 8, "GdBlkxJobDataHdr must be 8 bytes");
static_assert(sizeof(GdBlkxJobDataV2Hdr) == 12, "GdBlkxJobDataV2Hdr must be 12 bytes");
static_assert(sizeof(GdBlkxJobImgHdrV2) == 28, "GdBlkxJobImgHdrV2 must be 28 bytes");
