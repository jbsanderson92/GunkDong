/*
 * GunkDong(TM) v1.0 - Onboard WS2812 RGB Status LED Driver (GPIO8)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_led.h"
#include "gunkdong_pins.h"
#include "esp32-hal-rgb-led.h"

namespace {

volatile bool     s_host_linked = false;
volatile bool     s_hvwu_active = false;
volatile uint32_t s_can_until_ms = 0;
volatile uint32_t s_kline_until_ms = 0;
volatile uint32_t s_err_until_ms = 0;

uint32_t s_last_update_ms = 0;
uint8_t  s_cur_r = 255;
uint8_t  s_cur_g = 255;
uint8_t  s_cur_b = 255;

void apply_rgb(uint8_t r, uint8_t g, uint8_t b) {
  if (r == s_cur_r && g == s_cur_g && b == s_cur_b) {
    return;
  }
  s_cur_r = r;
  s_cur_g = g;
  s_cur_b = b;
  rgbLedWrite(PIN_STATUS_RGB, r, g, b);
}

bool time_before(uint32_t now_ms, uint32_t target_ms) {
  return (target_ms != 0) && ((int32_t)(target_ms - now_ms) > 0);
}

} // namespace

void gunkdong_led_init() {
  s_host_linked = false;
  s_hvwu_active = false;
  s_can_until_ms = 0;
  s_kline_until_ms = 0;
  s_err_until_ms = 0;
  s_last_update_ms = millis();
  // Initial Deep Blue = Idle / Detecting
  apply_rgb(0, 4, 20);
}

void gunkdong_led_set_host_linked(bool linked) {
  s_host_linked = linked;
}

void gunkdong_led_set_hvwu(bool active) {
  s_hvwu_active = active;
  if (active) {
    // Immediate Amber feedback during blocking/timed HVWU pulse
    apply_rgb(28, 14, 0);
  }
}

void gunkdong_led_pulse_can() {
  uint32_t until = millis() + 35U;
  if (until == 0) until = 1;
  s_can_until_ms = until;
}

void gunkdong_led_pulse_kline() {
  uint32_t until = millis() + 45U;
  if (until == 0) until = 1;
  s_kline_until_ms = until;
}

void gunkdong_led_pulse_error(uint32_t hold_ms) {
  uint32_t until = millis() + hold_ms;
  if (until == 0) until = 1;
  s_err_until_ms = until;
}

void gunkdong_led_service() {
  const uint32_t now = millis();
  if ((uint32_t)(now - s_last_update_ms) < 20U) {
    return; // Throttle RMT updates to <= 50 Hz so CAN/K-Line never stall
  }
  s_last_update_ms = now;

  if (s_hvwu_active) {
    apply_rgb(28, 14, 0);     // Amber = 12V HVWU
  } else if (time_before(now, s_err_until_ms)) {
    apply_rgb(28, 0, 0);      // Red = Bus Error
  } else if (time_before(now, s_kline_until_ms)) {
    apply_rgb(24, 0, 22);     // Magenta pulse = K-Line TX/RX
  } else if (time_before(now, s_can_until_ms)) {
    apply_rgb(0, 24, 24);     // Cyan pulse = CAN TX/RX
  } else if (s_host_linked) {
    apply_rgb(0, 22, 6);      // Saab Green = Host Linked
  } else {
    apply_rgb(0, 4, 20);      // Deep Blue = Idle / Detecting
  }
}
