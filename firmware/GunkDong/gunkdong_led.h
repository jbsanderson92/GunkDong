/*
 * GunkDong(TM) v2.0 - Custom Idle (PULSING / STATIC) & Per-Protocol RGB LED Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "gunkdong_cobs_proto.h"

void     gunkdong_led_init();
void     gunkdong_led_get_config(GdLedConfig &out_cfg);
void     gunkdong_led_set_config(const GdLedConfig &cfg, bool save_nvs = true);
void     gunkdong_led_reset_defaults(bool save_nvs = true);
void     gunkdong_led_factory_reset();
void     gunkdong_led_set_factory_reset_override(uint8_t mode, bool phase_on);
void     gunkdong_led_set_preview(uint32_t rgb24, uint16_t hold_ms);

void     gunkdong_led_set_active_mode(GdActiveMode mode);
void     gunkdong_led_set_host_linked(bool linked);
void     gunkdong_led_set_bus_awake(bool awake);
void     gunkdong_led_set_powerloss_hold(bool holding);
void     gunkdong_led_set_comfort_flash_phase(bool phase_on);
void     gunkdong_led_set_hvwu(bool active);
void     gunkdong_led_note_can_seen();
void     gunkdong_led_pulse_tx();
void     gunkdong_led_pulse_rx();
void     gunkdong_led_pulse_can();
void     gunkdong_led_pulse_kline();
// GPIO15 BT status LED packet flicker
void     gunkdong_led_pulse_ble();
// BLE client link state + whether a wired USB-C host protocol currently owns the modem
void     gunkdong_led_set_ble_unpaired(bool unpaired_waiting);
void     gunkdong_led_set_ble_paired_waiting(bool paired_waiting);
void     gunkdong_led_set_ble_advertising(bool radio_advertising);
void     gunkdong_led_set_ble_state(bool any_ble_client_connected, bool usb_active);
void     gunkdong_led_pulse_error(uint32_t hold_ms = 250);

uint32_t gunkdong_led_get_current_rgb();
void     gunkdong_led_service();
