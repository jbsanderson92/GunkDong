/*
 * GunkDong(TM) v1.0 - Clean-Room Native COBS Protocol Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "gunkdong_cobs_proto.h"
#include "gunkdong_twai.h"

void gunkdong_cobs_init();
void gunkdong_cobs_reset();

// Feed one raw USB byte into the 0x00-delimited COBS frame receiver.
// Returns true if a hot-escape "\rATZ\r" to ELM327 mode was detected.
bool gunkdong_cobs_feed_byte(uint8_t b);

// Process an already-buffered raw COBS frame (excluding trailing 0x00).
bool gunkdong_cobs_process_encoded_frame(const uint8_t *enc, size_t enc_len);

// Forward incoming raw CAN frames & service ISO-TP / K-Line async RX events.
void gunkdong_cobs_on_can_rx(const GunkCanMsg &msg);
void gunkdong_cobs_service();
