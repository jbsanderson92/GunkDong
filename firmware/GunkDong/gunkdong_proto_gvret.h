/*
 * GunkDong(TM) v1.0 - Clean-Room GVRET Binary Protocol Handler (SavvyCAN)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Exposes num_buses = 2 simultaneously to SavvyCAN:
 *   - Bus 0: TWAI0 P-Bus (500 kbps HS-CAN)
 *   - Bus 1: TWAI1 I-Bus (33.333 kbps SW-CAN)
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "gunkdong_twai.h"

void gunkdong_gvret_init();
void gunkdong_gvret_reset();

// Feed one byte while in GVRET_BINARY mode.
// Returns true if a cross-protocol "\rATZ\r" hot-escape was detected.
bool gunkdong_gvret_feed_byte(uint8_t b);

// Stream an incoming CAN frame from Bus 0 or Bus 1 to SavvyCAN.
void gunkdong_gvret_on_can_rx(const GunkCanMsg &msg);
