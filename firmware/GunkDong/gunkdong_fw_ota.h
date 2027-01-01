/*
 * GunkDong(TM) v3.0.0 - Brick-Proof Dual-OTA Firmware Update Engine (USB-C & BLE 5.0)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "gunkdong_cobs_proto.h"

using GdFwOtaSendFn = bool (*)(uint8_t cmd, uint8_t seq, const void *payload, uint16_t payload_len);

void gunkdong_fw_ota_mark_boot_valid();
bool gunkdong_fw_ota_has_dual_slots();
bool gunkdong_fw_ota_is_active();
void gunkdong_fw_ota_abort_active();
void gunkdong_fw_ota_on_link_drop(uint8_t sink_id);
void gunkdong_fw_ota_service();

bool gunkdong_fw_ota_handle_cmd(uint8_t cmd,
                                uint8_t seq,
                                const uint8_t *payload,
                                uint16_t payload_len,
                                GdFwOtaSendFn send_fn,
                                uint8_t sink_id = 0U);
