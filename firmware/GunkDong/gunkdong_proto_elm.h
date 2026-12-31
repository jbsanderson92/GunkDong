/*
 * GunkDong(TM) v1.0 - Clean-Room ELM327 v1.4b + STN1170 ASCII Interpreter
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Compatible with TrionicCANFlasher (OBDLink SX profile up to 2,000,000 baud),
 * T8Suite, T7Suite, FORScan, and ISO 9141-2 / KWP2000 K-Line diagnostic tools.
 * Includes ATKL 7 / ATKL 8 / ATKL 0 electronic OBD Pin 7 vs Saab Pin 8 switching.
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "gunkdong_twai.h"

enum ElmEscape : uint8_t {
  ELM_ESC_NONE = 0,
  ELM_ESC_GVRET,
  ELM_ESC_COBS,
};

void gunkdong_elm_init();
void gunkdong_elm_reset(bool send_banner = false);
void gunkdong_elm_set_tx_sink(void (*sink_fn)(const uint8_t *data, size_t len));

ElmEscape gunkdong_elm_feed_byte(uint8_t b,
                                 uint8_t *out_cobs_frame = nullptr,
                                 size_t *out_cobs_len = nullptr,
                                 size_t max_cobs = 0);

void gunkdong_elm_execute_line(const char *raw_line);
void gunkdong_elm_on_can_rx(const GunkCanMsg &msg);
void gunkdong_elm_service();
bool gunkdong_elm_is_monitoring();
