/*
 * GunkDong(TM) v1.0 - Clean-Room SLCAN (Lawicel ASCII) + Just4Trionic Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Channel & Speed Mapping:
 *   - S6 (500 kbps)       -> TWAI0 (P-Bus HS-CAN)
 *   - S9 (33.333 kbps)    -> TWAI1 (I-Bus SW-CAN, TH8056KDC Normal Mode 1,1)
 *   - S3 (83.333 kbps)    -> TWAI1 (I-Bus SW-CAN, TH8056KDC High-Speed Mode 1,0)
 *   - S0..S2, S4..S5, S7..S8 -> TWAI0 (10k, 20k, 50k, 125k, 250k, 800k, 1M)
 *   - w                   -> Timed 12V HVWU wake-up pulse on TWAI1 (TH8056KDC)
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "gunkdong_twai.h"

void gunkdong_slcan_init();
void gunkdong_slcan_reset();

// Feed one ASCII byte. Returns true if host escaped to ELM327 ("AT...") or GVRET (0xE7 0xE7).
enum SlcanEscape : uint8_t {
  SLCAN_ESC_NONE = 0,
  SLCAN_ESC_ELM327,
  SLCAN_ESC_GVRET,
};

SlcanEscape gunkdong_slcan_feed_byte(uint8_t b, char *out_elm_line, size_t max_elm_len);
void gunkdong_slcan_process_line(const char *line);
void gunkdong_slcan_on_can_rx(const GunkCanMsg &msg);
bool gunkdong_slcan_is_open();
