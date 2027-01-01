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
#include "gd_blkx_c6.h"
#include "gunkdong_pins.h"
#include "gunkdong_powerloss.h"
#include "gunkdong_vehicle.h"
#include <Preferences.h>
#include <stdio.h>
#include <string.h>

namespace {

bool            s_diag_lock          = false;
bool            s_flash_safe         = false;
uint32_t        s_last_diag_rx_ms    = 0U;
GdActiveMode    s_active_mode        = GD_MODE_IDLE;

GdClusterHudCfg s_chud               = {};
uint8_t         s_prev_wheel_btn     = 0U;
uint32_t        s_last_hud_tx_ms     = 0U;

void zero_disabled_config(GdAutonomousConfig &c) {
  memset(&c, 0, sizeof(c));
}

bool is_cluster_hud_suspended(uint32_t now_ms) {
  if (s_diag_lock || s_flash_safe) return true;
  if (gunkdong_powerloss_is_armed()) return true;
  if (gdBlkxC6OwnsBus(CAN_BUS_PBUS) || gdBlkxC6OwnsBus(CAN_BUS_IBUS)) return true;
  if (gdBlkxC6HbFlags() != 0U) return true;
  if (s_active_mode == GD_PROTO_J2534 || s_active_mode == GD_PROTO_KLINE) return true;
  if (s_last_diag_rx_ms != 0U && (uint32_t)(now_ms - s_last_diag_rx_ms) < 3500UL) return true;
  return false;
}

void format_chud_preview_20(const GunkDongTelemetryRsp &t) {
  memset(s_chud.hud_line_preview, ' ', 20U);
  s_chud.hud_line_preview[20] = '\0';

  char tmp[32] = {};
  const uint8_t page = (uint8_t)(s_chud.active_page % GD_CHUD_PAGE_COUNT);
  const bool use_f    = (s_chud.units_flags & GD_CHUD_UNIT_FAHRENHEIT) != 0U;
  const bool use_psi  = (s_chud.units_flags & GD_CHUD_UNIT_PSI) != 0U;
  const bool use_lbft = (s_chud.units_flags & GD_CHUD_UNIT_HP_LBFT) != 0U;

  switch (page) {
    case GD_CHUD_PAGE_BOOST_VAC: {
      const float bar = (float)s_chud.live_boost_kpa10 / 1000.0f;
      if (use_psi) {
        const float psi = bar * 14.5038f;
        snprintf(tmp, sizeof(tmp), "%s %+5.1f PSI", (psi >= 0.0f) ? "BOOST" : "VAC  ", (double)psi);
      } else {
        snprintf(tmp, sizeof(tmp), "%s %+5.2f BAR", (bar >= 0.0f) ? "BOOST" : "VAC  ", (double)bar);
      }
      break;
    }
    case GD_CHUD_PAGE_COOLANT_TEMP: {
      const int c_val = (t.coolant_c > -50 && t.coolant_c < 160) ? (int)t.coolant_c : 88;
      const int a_val = (t.ambient_c > -50 && t.ambient_c < 80)  ? (int)t.ambient_c : 20;
      if (use_f) {
        snprintf(tmp, sizeof(tmp), "COOL %3dF  OUT %3dF", (c_val * 9) / 5 + 32, (a_val * 9) / 5 + 32);
      } else {
        snprintf(tmp, sizeof(tmp), "COOL %3dC  OUT %3dC", c_val, a_val);
      }
      break;
    }
    case GD_CHUD_PAGE_BATTERY_VOLT: {
      snprintf(tmp, sizeof(tmp), "BATT %4.1fV %4uRPM",
               (double)t.vbat_mv / 1000.0, (unsigned)t.rpm);
      break;
    }
    case GD_CHUD_PAGE_TORQUE_POWER: {
      if (use_lbft) {
        const int lbft = (int)((float)s_chud.live_torque_nm * 0.73756f);
        snprintf(tmp, sizeof(tmp), "%3d LBFT   %3d HP", lbft, (int)s_chud.live_power_hp);
      } else {
        snprintf(tmp, sizeof(tmp), "%3d NM     %3d HP",
                 (int)s_chud.live_torque_nm, (int)s_chud.live_power_hp);
      }
      break;
    }
    default: {
      if (s_chud.live_dpf_soot_pct > 0U && s_chud.live_ethanol_pct == 0U) {
        snprintf(tmp, sizeof(tmp), "DPF LOAD %3u%%  OK", (unsigned)s_chud.live_dpf_soot_pct);
      } else {
        snprintf(tmp, sizeof(tmp), "ETHANOL E%02u  TRION", (unsigned)s_chud.live_ethanol_pct);
      }
      break;
    }
  }
  const size_t n = strlen(tmp);
  memcpy(s_chud.hud_line_preview, tmp, (n < 20U) ? n : 20U);
}

} // namespace

void gunkdong_autonomous_init() {
  Preferences prefs;
  if (prefs.begin("gd_auto", true)) {
    const bool already_wiped = (prefs.getUChar("wiped", 0U) == 1U);
    prefs.end();
    if (!already_wiped && prefs.begin("gd_auto", false)) {
      prefs.clear();
      prefs.putUChar("wiped", 1U);
      prefs.end();
    }
  } else if (prefs.begin("gd_auto", false)) {
    prefs.clear();
    prefs.putUChar("wiped", 1U);
    prefs.end();
  }

  memset(&s_chud, 0, sizeof(s_chud));
  if (prefs.begin("gd_chud", true)) {
    s_chud.hud_enable     = prefs.getUChar("en", 0U) ? 1U : 0U;
    s_chud.active_page    = (uint8_t)(prefs.getUChar("pg", 0U) % GD_CHUD_PAGE_COUNT);
    s_chud.comfort_blinks = prefs.getUChar("cb", 0U);
    s_chud.units_flags    = prefs.getUChar("un", 0U);
    prefs.end();
  }
  GunkDongTelemetryRsp t = {};
  gunkdong_vehicle_fill_telemetry(t);
  format_chud_preview_20(t);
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
  Preferences p;
  if (p.begin("gd_chud", false)) {
    p.clear();
    p.end();
  }
  gunkdong_autonomous_init();
}

void gunkdong_autonomous_set_active_mode(GdActiveMode mode) {
  s_active_mode = mode;
}

void gunkdong_autonomous_set_handheld_lock(bool diag_lock, bool flash_safe) {
  s_diag_lock  = diag_lock;
  s_flash_safe = flash_safe;
  s_chud.suspended_by_diag = (s_diag_lock || s_flash_safe) ? 1U : 0U;
}

bool gunkdong_autonomous_is_diag_locked() {
  return s_diag_lock;
}

bool gunkdong_autonomous_is_flash_safe() {
  return s_flash_safe;
}

void gunkdong_cluster_hud_get_cfg(GdClusterHudCfg &out_cfg) {
  GunkDongTelemetryRsp t = {};
  gunkdong_vehicle_fill_telemetry(t);
  s_chud.suspended_by_diag = is_cluster_hud_suspended(millis()) ? 1U : 0U;
  format_chud_preview_20(t);
  out_cfg = s_chud;
}

GunkStatus gunkdong_cluster_hud_set_cfg(const GdClusterHudCfg &cfg, bool save_nvs) {
  s_chud.hud_enable     = cfg.hud_enable ? 1U : 0U;
  s_chud.active_page    = (uint8_t)(cfg.active_page % GD_CHUD_PAGE_COUNT);
  s_chud.comfort_blinks = (cfg.comfort_blinks >= 3U && cfg.comfort_blinks <= 5U) ? cfg.comfort_blinks : 0U;
  s_chud.units_flags    = (uint8_t)(cfg.units_flags & 0x07U);
  if (save_nvs) {
    Preferences p;
    if (p.begin("gd_chud", false)) {
      p.putUChar("en", s_chud.hud_enable);
      p.putUChar("pg", s_chud.active_page);
      p.putUChar("cb", s_chud.comfort_blinks);
      p.putUChar("un", s_chud.units_flags);
      p.end();
    }
  }
  GunkDongTelemetryRsp t = {};
  gunkdong_vehicle_fill_telemetry(t);
  format_chud_preview_20(t);
  return GD_STATUS_OK;
}

void gunkdong_autonomous_notify_hvwu() {}

void gunkdong_autonomous_on_can_rx(const GunkCanMsg &msg) {
  if (msg.extd) return;

  // Pause Cluster Info HUD automatically whenever physical/functional diagnostic frames appear
  if ((msg.id >= 0x240U && msg.id <= 0x25FU) ||
      (msg.id >= 0x640U && msg.id <= 0x65FU) ||
      (msg.id >= 0x7DFU && msg.id <= 0x7EFU) ||
      msg.id == 0x101U) {
    const uint32_t nw = millis();
    s_last_diag_rx_ms = (nw != 0U) ? nw : 1U;
    return;
  }

  // Passive P-Bus Trionic 8 / EDC16 engine telemetry snoop for Cluster Info HUD
  if (msg.bus == CAN_BUS_PBUS && msg.dlc >= 6U) {
    if (msg.id == 0x1A0U || msg.id == 0x110U) {
      // Engine torque & boost summary
      const int16_t trq = (int16_t)(((uint16_t)msg.data[2] << 8) | msg.data[3]) / 16;
      if (trq >= -150 && trq <= 750) {
        s_chud.live_torque_nm = trq;
        GunkDongTelemetryRsp t = {};
        gunkdong_vehicle_fill_telemetry(t);
        const int32_t hp = ((int32_t)(trq > 0 ? trq : 0) * (int32_t)t.rpm) / 7121;
        s_chud.live_power_hp = (int16_t)((hp > 650) ? 650 : hp);
      }
    } else if (msg.id == 0x300U || msg.id == 0x3A0U) {
      // Absolute manifold pressure in kPa -> relative boost in 0.1 kPa (-100.0 .. +250.0 kPa)
      const int16_t map_kpa = (int16_t)msg.data[1];
      s_chud.live_boost_kpa10 = (int16_t)((map_kpa - 100) * 10);
      if (msg.dlc >= 7U && msg.data[6] <= 85U) {
        s_chud.live_ethanol_pct = msg.data[6];
      }
    }
    return;
  }

  // SW-CAN I-Bus 0x290 steering-wheel CLR / SET / thumbwheel page cycling
  if (msg.bus == CAN_BUS_IBUS && msg.id == 0x290U && msg.dlc >= 4U) {
    const uint8_t sid_lo = (uint8_t)(msg.data[1] & 0x0FU);
    const uint8_t btn    = (sid_lo != 0U) ? (uint8_t)(0x80U | sid_lo) : msg.data[3];
    s_chud.wheel_btn_last = btn;
    if (s_chud.hud_enable != 0U && btn != 0U && s_prev_wheel_btn == 0U) {
      // 0x8B (SID_UP) or 0x8A (SET) -> next page; 0x8D (SID_DN) or 0x81 (CLR) -> previous page
      if (sid_lo == 0x0BU || sid_lo == 0x0AU) {
        s_chud.active_page = (uint8_t)((s_chud.active_page + 1U) % GD_CHUD_PAGE_COUNT);
        s_last_hud_tx_ms   = 0U;
      } else if (sid_lo == 0x0DU || sid_lo == 0x01U) {
        s_chud.active_page = (uint8_t)((s_chud.active_page + GD_CHUD_PAGE_COUNT - 1U) % GD_CHUD_PAGE_COUNT);
        s_last_hud_tx_ms   = 0U;
      }
    }
    s_prev_wheel_btn = btn;
  }
}

void gunkdong_autonomous_service() {
  const uint32_t now_ms = millis();
  const bool suspended  = is_cluster_hud_suspended(now_ms);
  s_chud.suspended_by_diag = suspended ? 1U : 0U;

  // Strictly ZERO CAN TX whenever Cluster Info HUD is OFF or any flash/wizard/diag is active!
  if (s_chud.hud_enable == 0U || suspended) {
    return;
  }
  if ((uint32_t)(now_ms - s_last_hud_tx_ms) < 250UL) {
    return;
  }

  bool adc_pop = false;
  const uint16_t mv = gunkdong_read_vbat_mv(&adc_pop);
  if (adc_pop && mv < 10200U) {
    return;
  }

  GunkDongTelemetryRsp t = {};
  gunkdong_vehicle_fill_telemetry(t);
  if (!t.ibus_active || !gunkdong_twai_is_enabled(CAN_BUS_IBUS) ||
      gunkdong_twai_is_listen_only(CAN_BUS_IBUS) ||
      gunkdong_swcan_get_mode() != SWCAN_MODE_NORMAL_33K) {
    return;
  }

  format_chud_preview_20(t);
  s_last_hud_tx_ms = (now_ms != 0U) ? now_ms : 1U;

  // Facelift 2007-2011 9440 & 2006-2010 9460 IPC auxiliary display text stream (0x328 3-part 20-char line)
  for (uint8_t seg = 0U; seg < 3U; ++seg) {
    uint8_t d[8] = { (uint8_t)(0x20U | seg), 0x01U, ' ', ' ', ' ', ' ', ' ', ' ' };
    const size_t base = (size_t)seg * 6U;
    for (uint8_t k = 0U; k < 6U && (base + k) < 20U; ++k) {
      d[2U + k] = (uint8_t)s_chud.hud_line_preview[base + k];
    }
    (void)gunkdong_twai_tx(CAN_BUS_IBUS, 0x328U, false, false, d, 8U, 4);
  }
}

uint8_t gunkdong_autonomous_get_kill_layer() {
  return (s_chud.hud_enable != 0U && s_chud.suspended_by_diag == 0U) ? 0U : 1U;
}

uint8_t gunkdong_autonomous_get_cooldown_sec() {
  return 0U;
}

uint8_t gunkdong_autonomous_get_native_gunk_fw_mask() {
  return 0U;
}
