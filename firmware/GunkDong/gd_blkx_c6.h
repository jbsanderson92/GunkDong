/*
 * GunkDong(TM) ESP32-C6 - BLKX Buffered Block-Transfer Engine (drop-in module)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Self-contained C6 half of gunkdong_blkx_proto.h. Needs only four hooks from the existing
 * GunkDong firmware (see README_INTEGRATION.md):
 *   1. raw TWAI transmit            -> GdBlkxC6Hal::canSend
 *   2. COBS frame to the host       -> GdBlkxC6Hal::hostSend   (USB CDC or BLE notify, whichever is active)
 *   3. host link status             -> GdBlkxC6Hal::hostLinkUp
 *   4. feed RX: gdBlkxC6OnHostFrame() for host commands 0x20..0x2F, gdBlkxC6OnCanRx() for TWAI frames
 *
 * Provides:
 *   - C6-local ISO-TP client (SF/FF/CF/FC, BS/STmin pacing, 0x78 ResponsePending, functional SF)
 *   - 0x646 wire-speed burst capture into SRAM with completeness verification + CRC32
 *   - windowed CRC16 chunk pull of any buffer (MTU-sized GATT packets)
 *   - stage-then-execute jobs (<= 4 KB, CRC32-verified before the first $27 / $A5)
 *   - windowed $36 stream with per-block CRC16 ACKs, and autonomous GMLAN $3E hold-alive every
 *     2,000 ms while OBD2 +12V is present after the host link drops, so the host can resume.
 */
#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>
#include "gunkdong_blkx_proto.h"

struct GdBlkxC6Hal {
  // ---- Required ----
  // Queue one classic CAN frame on bus 0 (P-Bus TWAI0) / 1 (I-Bus TWAI1). Non-blocking; false if TX queue full.
  bool     (*canSend)(uint8_t bus, uint32_t canId, const uint8_t* data, uint8_t dlc);
  // Send one COBS frame (GunkCobsHdr cmd/seq + payload + CRC16) to the host on the active link.
  bool     (*hostSend)(uint8_t cmd, uint8_t seq, const void* payload, uint16_t len);
  // True while a host is attached (BLE central connected or USB CDC DTR asserted).
  bool     (*hostLinkUp)();
  // ---- Optional (may be nullptr) ----
  uint16_t (*vbatMv)();                 // OBD2 pin 16 +12V in mV; 0 / nullptr = unknown (assume present)
  uint32_t (*twaiRxMissed)(uint8_t bus);// TWAI RX overrun / missed counter (burst completeness check)
};

// Start the BLKX engine (creates the "gd_blkx_cmd" and "gd_blkx_exec" tasks).
bool     gdBlkxC6Begin(const GdBlkxC6Hal& hal, uint32_t poolBytes = 49152U,
                       UBaseType_t prio = 12, BaseType_t core = tskNO_AFFINITY);

// Host frame dispatch. Call for every CRC-valid COBS frame from the host. Returns true if consumed
// (cmd 0x20..0x2F). Cheap: copies into a queue, never blocks the link RX path.
bool     gdBlkxC6OnHostFrame(uint8_t cmd, uint8_t seq, const uint8_t* payload, uint16_t len);

// TWAI RX tap. Call for every received frame (task or ISR context). Returns true if BLKX consumed it
// (burst capture or the active ISO-TP rx_id): do NOT forward it as GD_EVT_RAW_CAN_RX and do NOT hand
// it to the native ISO-TP engine.
bool     gdBlkxC6OnCanRx(uint8_t bus, uint32_t canId, const uint8_t* data, uint8_t dlc, bool ext29);

// Optional: call from the BLE (dis)connect / USB DTR callbacks for immediate hold-alive takeover.
void     gdBlkxC6OnHostLinkChange(bool up);

// True while BLKX owns the ISO-TP channel on `bus` (pause native ISO-TP / periodic $3E there).
bool     gdBlkxC6OwnsBus(uint8_t bus);

// True while any BLKX stage, execution, wait-key, or stream session is active (blocks firmware OTA).
bool     gdBlkxC6IsBusyForOta();

// OR into GunkHelloInfoRsp::cap_flags / GunkDongTelemetryRsp::hb_flags.
uint32_t gdBlkxC6CapFlags();
uint8_t  gdBlkxC6HbFlags();
