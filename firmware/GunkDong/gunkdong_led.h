/*
 * GunkDong(TM) v1.0 - Onboard WS2812 RGB Status LED Driver (GPIO8)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Uses Arduino-ESP32 built-in rgbLedWrite() — zero external libraries!
 * Subtle dimmed automotive palette:
 *   - Deep Blue     : Idle / Auto-Detecting host protocol
 *   - Saab Green    : Host Linked (COBS / ELM327 / GVRET / SLCAN)
 *   - Cyan Pulse    : CAN TX/RX activity (TWAI0 P-Bus or TWAI1 I-Bus)
 *   - Magenta Pulse : K-Line TX/RX activity (OBD Pin 7 or Saab Pin 8)
 *   - Amber         : 12V High-Voltage Wake-Up (HVWU) active on TH8056KDC
 *   - Red           : CAN Bus-Off / Bus Error indicator
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>

void gunkdong_led_init();
void gunkdong_led_set_host_linked(bool linked);
void gunkdong_led_set_hvwu(bool active);
void gunkdong_led_pulse_can();
void gunkdong_led_pulse_kline();
void gunkdong_led_pulse_error(uint32_t hold_ms = 250);
void gunkdong_led_service();
