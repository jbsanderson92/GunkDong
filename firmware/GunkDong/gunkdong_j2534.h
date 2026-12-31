/*
 * GunkDong(TM) v2.0 - SAE J2534-1 (04.04) + GM J2534-2 PassThru Binary RPC Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Implements [0xA5, 0x5A, op, seq, len16_le, payload..., crc16_le] over USB CDC
 * for Windows 32-bit gunkdong_j2534_32.dll (Tech2Win, TIS2000, GlobalTIS, SPS,
 * T8Suite, TrionicCANFlasher):
 *   - Protocols: CAN, ISO15765 (500k P-Bus), SW_CAN_PS, SW_ISO15765_PS (33.3k /
 *     83.3k SW-CAN Pin 1 + SW_CAN_HV_TX 12V wake), ISO9141 / ISO14230 (Pin 7/8)
 *   - On-chip 4,128-byte ISO 15765-2 multi-frame Flow Control
 *   - LOOPBACK support, 16 message filters per channel, 10 periodic timers
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "gunkdong_cobs_proto.h"
#include "gunkdong_twai.h"

void gunkdong_j2534_init();
void gunkdong_j2534_reset();

// Feed one USB byte; returns true if "\rATZ\r" hot-escape to ELM327 detected
bool gunkdong_j2534_feed_byte(uint8_t b);
bool gunkdong_j2534_process_packet(const uint8_t *pkt, size_t len);
bool gunkdong_j2534_take_close_to_idle();
bool gunkdong_j2534_is_open();

void gunkdong_j2534_on_can_rx(const GunkCanMsg &msg);
void gunkdong_j2534_service();
