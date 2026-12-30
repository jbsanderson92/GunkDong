/*
 * GunkDong(TM) v2.4.5 - Zero Bus-Spoofing Stub (Autonomous CAN Injection Permanently Disabled)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * All Saab 9-3 (9440) Comfort Blinkers, ACC Start, Warmup Windows, Smart LED, and Steering-Wheel
 * MAUTO Sentronic features run natively inside Gunked ECU firmware ($1A F7 / $3B F7).
 * GunkDong NEVER injects autonomous 0x300 / 0x310 / 0x320 / 0x370 / 0x380 CAN spoofing frames.
 */
#include "gunkdong_autonomous.h"
#include <Preferences.h>
#include <string.h>

namespace {

void zero_disabled_config(GdAutonomousConfig &c) {
  memset(&c, 0, sizeof(c));
}

} // namespace

void gunkdong_autonomous_init() {
  Preferences prefs;
  if (prefs.begin("gd_auto", true)) {
    const bool already_wiped = (prefs.getUChar("wiped", 0U) == 1U);
    prefs.end();
    if (already_wiped) { return; }
  }
  if (prefs.begin("gd_auto", false)) {
    prefs.clear();
    prefs.putUChar("wiped", 1U);
    prefs.end();
  }
}

void gunkdong_autonomous_get_config(GdAutonomousConfig &out_cfg) {
  zero_disabled_config(out_cfg);
}

GunkStatus gunkdong_autonomous_set_config(const GdAutonomousConfig &cfg, bool save_nvs) {
  (void)cfg;
  (void)save_nvs;
  return GD_STATUS_OK;
}

void gunkdong_autonomous_factory_reset() {
  gunkdong_autonomous_init();
}

void gunkdong_autonomous_set_active_mode(GdActiveMode mode) {
  (void)mode;
}

void gunkdong_autonomous_set_handheld_lock(bool diag_lock, bool flash_safe) {
  (void)diag_lock;
  (void)flash_safe;
}

void gunkdong_autonomous_notify_hvwu() {}

void gunkdong_autonomous_on_can_rx(const GunkCanMsg &msg) {
  (void)msg;
}

void gunkdong_autonomous_service() {
  // Strictly zero autonomous CAN frame injection in v2.4.5+
}

uint8_t gunkdong_autonomous_get_kill_layer() {
  return 1U; // Permanently inhibited (zero autonomous TX)
}

uint8_t gunkdong_autonomous_get_cooldown_sec() {
  return 0U;
}

uint8_t gunkdong_autonomous_get_native_gunk_fw_mask() {
  return 0U;
}
