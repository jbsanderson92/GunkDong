/*
 * GunkDong(TM) v2.0 - Clean-Room Native COBS Protocol Engine (USB + BLE 5.0)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "gunkdong_cobs_proto.h"
#include "gunkdong_twai.h"

enum GdCobsSink : uint8_t {
  GD_COBS_SINK_USB = 0,
  GD_COBS_SINK_BLE = 1,
};

void gunkdong_cobs_init();
void gunkdong_cobs_reset();
void gunkdong_cobs_clear_ble_rx();
void gunkdong_cobs_disable_raw_stream();
uint32_t gunkdong_cobs_get_raw_drop_count();
void gunkdong_cobs_reset_raw_drop_count();
void gunkdong_cobs_reset_pik_state();

// Feed one raw USB byte into the 0x00-delimited COBS frame receiver.
// Returns true if a hot-escape "\rATZ\r" to ELM327 mode was detected.
bool gunkdong_cobs_feed_byte(uint8_t b, GdCobsSink sink = GD_COBS_SINK_USB);

// Returns true if USB COBS received a clean disconnect burst (0x00 x 6) or non-COBS protocol header
// and should return immediately to PROTO_IDLE_DETECT (optionally replaying buffered non-COBS bytes).
bool gunkdong_cobs_take_idle_handoff(uint8_t *out_replay, size_t *out_len, size_t cap);

// Process an already-buffered raw COBS frame (excluding trailing 0x00).
bool gunkdong_cobs_process_encoded_frame(const uint8_t *enc, size_t enc_len,
                                         GdCobsSink sink = GD_COBS_SINK_USB);

bool gunkdong_cobs_is_raw_streaming();

// Forward incoming raw CAN frames & service ISO-TP / K-Line async RX events.
void gunkdong_cobs_on_can_rx(const GunkCanMsg &msg);
void gunkdong_cobs_service();

bool gunkdong_cobs_send_packet(uint8_t cmd, uint8_t seq, const void *payload, uint16_t payload_len);
bool gunkdong_cobs_is_host_link_up();
