/*
 * GunkDong(TM) v2.0 - Autonomous ACC START/SET (openACC 12758248CA),
 * Comfort & Extra Blinkers, 3rd Brake 3-Pulse & Passive Diagnostic Auto-Pause
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_autonomous.h"
#include "gd_blkx_c6.h"
#include "gunkdong_vehicle.h"
#include "gunkdong_powerloss.h"
#include "gunkdong_led.h"
#include <Preferences.h>
#include <string.h>

namespace {

static constexpr uint32_t NVS_AUTO_MAGIC = 0x47444132UL; // "GDA2"
static constexpr uint32_t DIAG_SNIFF_HOLDOFF_MS = 15000UL;
static constexpr uint32_t BUS_SILENCE_HOLDOFF_MS = 30000UL;
static constexpr uint32_t POST_DIAG_COOLDOWN_MS = 5000UL;

GdAutonomousConfig s_cfg;
GdActiveMode       s_active_mode = GD_MODE_IDLE;
bool               s_handheld_diag_lock = false;
bool               s_handheld_flash_safe = false;

// Kill-Switch Layer 3..5 Timers
uint32_t s_sniff_holdoff_until_ms = 0;
uint32_t s_silence28_until_ms     = 0;
uint32_t s_cooldown_until_ms      = 0;
bool     s_was_hard_locked        = false;

// Passive Saab 9440 State for ACC Start & Comfort Blinkers
bool     s_ign_on           = false;
uint16_t s_cur_rpm          = 0;
uint16_t s_prev_rpm         = 0;
uint16_t s_speed_kph10      = 0;
int16_t  s_coolant_c        = -99;
int16_t  s_ambient_c        = -99;
uint8_t  s_acc_drv_half_c   = 44; // 22.0 C default
uint8_t  s_acc_pas_half_c   = 44;
bool     s_acc_status_seen  = false;

// openACC (12758248CA) 3.0s 0 -> >900 RPM Start Engine
bool     s_zero_rpm_seen    = false;
uint32_t s_rpm_above_900_ms = 0;
bool     s_acc_fired_cycle  = false;
bool     s_acc_warmup_armed = false;
bool     s_acc_warmup_done  = false;
uint8_t  s_acc_tx_step      = 0;   // 0 = idle, 1..12 = scheduled 0x310 steps
uint32_t s_acc_next_step_ms = 0;
bool     s_acc_stage_warmup = false;

// Comfort Blinkers (0x211 -> 0x300 / 0x370)
uint8_t  s_stalk_dir        = 0;   // 0=none, 1=left, 2=right
uint8_t  s_prev_stalk_dir   = 0;
uint32_t s_stalk_press_ms   = 0;
bool     s_stalk_latched    = false;
bool     s_hazard_on        = false;

uint8_t  s_comfort_dir      = 0;   // 0=idle, 1=left, 2=right
uint8_t  s_comfort_rem_half = 0;   // Remaining half-cycles (ON + OFF = 2 per flash)
bool     s_comfort_phase_on = false;
uint32_t s_comfort_next_ms  = 0;

// 3rd Brake Light (CHMSL) 3-Pulse + Hold (0x091 / 0x300)
bool     s_brake_pressed    = false;
bool     s_prev_brake       = false;
uint8_t  s_chmsl_step       = 0;   // 0=idle, 1..6=3 fast pulses, 7=solid hold
uint32_t s_chmsl_next_ms    = 0;
uint32_t s_last_brake_rel_ms = 0;

void load_default_config(GdAutonomousConfig &c) {
  memset(&c, 0, sizeof(c));
  c.acc_master_enable  = 0U;
  c.acc_zone_sync      = 1U;
  c.acc_driver_temp    = 44U; // 22.0 C
  c.acc_passenger_temp = 44U;
  c.acc_start_fan      = 1U;  // AUTO
  c.acc_start_airflow  = 1U;  // AUTO
  c.acc_ac_mode        = 0U;  // KEEP
  c.acc_recirc_mode    = 0U;  // KEEP
  c.acc_warmup_enable  = 0U;
  c.acc_warmup_half_c  = 120U; // 60.0 C
  c.acc_warmup_fan     = 1U;
  c.acc_warmup_airflow = 1U;
  c.acc_cold_defrost   = 0U;
  c.acc_seat_heat      = 0U;
  c.temp_unit_f        = 1U;

  c.comfort_enable     = 0U;
  c.comfort_flashes    = 3U;
  c.tap_window_mode    = 0U;  // 350 ms
  c.opp_tap_cancel     = 1U;
  c.highway_plus2      = 0U;
  c.hazard_abort       = 1U;
  c.extra_flags        = 0U;
  c.trigger_test_acc   = 0U;
}

uint16_t tap_window_ms() {
  if (s_cfg.tap_window_mode == 1U) return 250U;
  if (s_cfg.tap_window_mode == 2U) return 450U;
  return 350U;
}

bool is_non_cobs_protocol_locked() {
  if (gunkdong_powerloss_is_armed() || gdBlkxC6OwnsBus(CAN_BUS_PBUS) || gdBlkxC6OwnsBus(CAN_BUS_IBUS)) {
    return true;
  }
  return (s_active_mode == GD_PROTO_J2534 ||
          s_active_mode == GD_PROTO_SLCAN ||
          s_active_mode == GD_PROTO_ELM327 ||
          s_active_mode == GD_PROTO_GVRET ||
          s_active_mode == GD_PROTO_KLINE ||
          s_active_mode == GD_PROTO_PASSTHROUGH);
}

void abort_active_outputs(bool silent_zero_tx) {
  const bool had_active = (s_comfort_dir != 0U || s_chmsl_step != 0U || s_acc_tx_step != 0U);
  s_acc_tx_step = 0U;
  s_comfort_dir = 0U;
  s_comfort_rem_half = 0U;
  s_comfort_phase_on = false;
  s_chmsl_step = 0U;
  gunkdong_led_set_comfort_flash_phase(false);

  // Layer 4: On normal diag entry (non-$28, non-flash_safe), send one clean release frame;
  // on $28 DisableNormalCommunication or FLASH_SAFE, halt in 0 ms with ZERO extra frames!
  if (had_active && !silent_zero_tx && gunkdong_vehicle_is_verified_saab_9440()) {
    const uint8_t rel[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    gunkdong_twai_tx(CAN_BUS_IBUS, 0x370U, false, false, rel, 8U, 5);
  }
}

uint8_t evaluate_kill_switch(uint32_t now_ms) {
  uint8_t hard_layer = 0U;

  // Layer 4 ($28 / $A5 immediate 0 ms silence) takes highest priority
  if (s_silence28_until_ms != 0 && (int32_t)(s_silence28_until_ms - now_ms) > 0) {
    hard_layer = 4U;
  } else if (s_handheld_flash_safe) {
    hard_layer = 4U;
  } else if (is_non_cobs_protocol_locked()) {
    // Layer 1: J2534, SLCAN, ELM327, GVRET, KLINE, PASSTHROUGH, or Power-Loss Armed
    hard_layer = 1U;
  } else if (s_handheld_diag_lock) {
    // Layer 2: Handheld GD_CMD_SET_DIAG_LOCK
    hard_layer = 2U;
  } else if (s_sniff_holdoff_until_ms != 0 && (int32_t)(s_sniff_holdoff_until_ms - now_ms) > 0) {
    // Layer 3: Passive CAN diagnostic traffic sniffer (15s holdoff)
    hard_layer = 3U;
  }

  if (hard_layer != 0U) {
    if (!s_was_hard_locked) {
      abort_active_outputs(hard_layer == 4U);
    }
    s_was_hard_locked = true;
    // Keep pushing Layer 5 5.0s post-diag cooldown forward while locked
    s_cooldown_until_ms = now_ms + POST_DIAG_COOLDOWN_MS;
    if (s_cooldown_until_ms == 0U) s_cooldown_until_ms = 1U;
    return hard_layer;
  }

  // Transition from hard-locked -> Layer 5 5s post-diag cooldown + RPM re-seed!
  if (s_was_hard_locked) {
    s_was_hard_locked = false;
    s_prev_rpm = s_cur_rpm;
    if (s_cur_rpm > 400U) {
      // Engine is already running: prevent ACC START from false-firing after diagnostics!
      s_acc_fired_cycle = true;
      s_rpm_above_900_ms = 0U;
    }
  }

  if (s_cooldown_until_ms != 0U) {
    if ((int32_t)(s_cooldown_until_ms - now_ms) > 0) {
      // Continuously re-seed RPM during Layer 5 cooldown
      s_prev_rpm = s_cur_rpm;
      if (s_cur_rpm > 400U) {
        s_acc_fired_cycle = true;
      }
      return 5U;
    }
    s_cooldown_until_ms = 0U;
    s_prev_rpm = s_cur_rpm;
  }

  return 0U;
}

void inspect_passive_diag_sniffer(const GunkCanMsg &msg, uint32_t now_ms) {
  if (msg.rtr || msg.extd) {
    return;
  }
  const uint32_t id = msg.id;
  const bool is_diag_id = (id == 0x101U ||
                           (id >= 0x220U && id <= 0x26FU) ||
                           id == 0x7DFU ||
                           (id >= 0x7E0U && id <= 0x7EFU));
  if (!is_diag_id) {
    return;
  }

  // Extract service ID from ISO-TP Single Frame or First Frame
  uint8_t sid = 0U;
  if (msg.dlc >= 2U) {
    const uint8_t pci = (uint8_t)(msg.data[0] >> 4);
    if (pci == 0x00U) {
      sid = msg.data[1];
    } else if (pci == 0x01U && msg.dlc >= 3U) {
      sid = msg.data[2];
    }
  }

  // Layer 4 + 30s holdoff on $28 DisableNormalCommunication or $A5 ProgrammingMode
  if (sid == 0x28U || sid == 0xA5U) {
    abort_active_outputs(true); // 0 ms immediate halt, zero extra TX
    s_silence28_until_ms = now_ms + BUS_SILENCE_HOLDOFF_MS;
    s_sniff_holdoff_until_ms = s_silence28_until_ms;
    return;
  }

  // Layer 3: 15s holdoff on any diagnostic tester traffic or $10/$27/$34/$36/$3B/$AE
  if (is_diag_id || sid == 0x10U || sid == 0x27U || sid == 0x34U ||
      sid == 0x36U || sid == 0x3BU || sid == 0xAEU) {
    abort_active_outputs(false);
    s_sniff_holdoff_until_ms = now_ms + DIAG_SNIFF_HOLDOFF_MS;
  }
}

// Send a Saab 9440 ICM -> ACC 0x310 normal-mode climate command frame on 33.3k I-Bus
void send_acc_310_frame(uint8_t cmd_b0, uint8_t cmd_b1, uint8_t drv_delta,
                        uint8_t pas_delta, uint8_t fan_cmd, uint8_t air_cmd,
                        uint8_t seat_cmd) {
  if (!gunkdong_vehicle_is_verified_saab_9440()) {
    return;
  }
  if (gunkdong_twai_is_listen_only(CAN_BUS_IBUS)) {
    return;
  }
  // OpenACC (12758248CA) normal-mode 0x310 8-byte payload layout
  uint8_t d[8] = {
    cmd_b0,       // [0] Change/Apply trigger & mode flags
    cmd_b1,       // [1] AC / Recirc / Defrost button bits
    drv_delta,    // [2] Target driver half-C / step code
    pas_delta,    // [3] Target passenger half-C / step code
    fan_cmd,      // [4] Fan speed (1=AUTO, 2..11=10..100%)
    air_cmd,      // [5] Airflow distribution & cold defrost
    seat_cmd,     // [6] Driver seat heat request
    0x00U
  };
  if (gunkdong_twai_tx(CAN_BUS_IBUS, 0x310U, false, false, d, 8U, 15)) {
    gunkdong_led_pulse_can();
  }
}

void trigger_acc_sequence(bool is_warmup_stage, uint32_t now_ms) {
  s_acc_stage_warmup = is_warmup_stage;
  s_acc_tx_step = 1U;
  s_acc_next_step_ms = now_ms + 40UL;
}

void service_acc_steps(uint32_t now_ms) {
  if (s_acc_tx_step == 0U || (int32_t)(now_ms - s_acc_next_step_ms) < 0) {
    return;
  }

  const uint8_t fan = s_acc_stage_warmup ? s_cfg.acc_warmup_fan : s_cfg.acc_start_fan;
  uint8_t air = s_acc_stage_warmup ? s_cfg.acc_warmup_airflow : s_cfg.acc_start_airflow;
  uint8_t b1_flags = 0U;

  // Cold Defrost assist when ambient <= 3 C (38 F)
  const bool cold_outside = (s_ambient_c > -50 && s_ambient_c <= 3);
  if (!s_acc_stage_warmup && s_cfg.acc_cold_defrost && cold_outside) {
    b1_flags |= 0x20U; // Front/Rear defrost assist bit
    air = 2U;          // Defrost distribution
  }
  if (s_cfg.acc_ac_mode == 1U) b1_flags |= 0x01U;      // AC ON
  else if (s_cfg.acc_ac_mode == 2U) b1_flags |= 0x02U; // ECON / AC OFF

  if (s_cfg.acc_recirc_mode == 1U) b1_flags |= 0x04U;      // RECIRC ON
  else if (s_cfg.acc_recirc_mode == 2U) b1_flags |= 0x08U; // FRESH AIR

  uint8_t seat = 0U;
  if (!s_acc_stage_warmup) {
    if (s_cfg.acc_seat_heat == 1U) seat = 0x10U; // Force OFF
    else if (s_cfg.acc_seat_heat == 2U) seat = 0x20U; // OEM AUTO
    else if (s_cfg.acc_seat_heat == 3U && cold_outside) seat = 0x23U; // High heat <= 3C
  }

  const uint8_t drv_t = s_cfg.acc_driver_temp;
  const uint8_t pas_t = s_cfg.acc_zone_sync ? drv_t : s_cfg.acc_passenger_temp;

  // 4-step spaced 0x310 transmission (120 ms between steps so ACC controller latches cleanly)
  switch (s_acc_tx_step) {
    case 1U: // Step 1: Wake / AUTO baseline or mode flags
      send_acc_310_frame(0x81U, b1_flags, 0U, 0U, (fan == 1U) ? 1U : 0U, 0U, 0U);
      s_acc_tx_step = 2U;
      s_acc_next_step_ms = now_ms + 120UL;
      break;
    case 2U: // Step 2: Driver & Passenger temperature setpoints
      if (drv_t != 0U || pas_t != 0U) {
        send_acc_310_frame(0x82U, 0U, drv_t, pas_t, 0U, 0U, 0U);
      }
      s_acc_tx_step = 3U;
      s_acc_next_step_ms = now_ms + 120UL;
      break;
    case 3U: // Step 3: Fan speed & Airflow distribution
      if (fan > 1U || air != 0U) {
        send_acc_310_frame(0x84U, b1_flags, drv_t, pas_t, fan, air, 0U);
      }
      s_acc_tx_step = 4U;
      s_acc_next_step_ms = now_ms + 120UL;
      break;
    case 4U: // Step 4: Seat heater & release latch
    default:
      send_acc_310_frame(0x88U, 0U, drv_t, pas_t, fan, air, seat);
      s_acc_tx_step = 0U;
      break;
  }
}

void send_comfort_lamp_frame(uint8_t dir, bool phase_on, bool chmsl_on) {
  if (!gunkdong_vehicle_is_verified_saab_9440() || gunkdong_twai_is_listen_only(CAN_BUS_IBUS)) {
    return;
  }
  uint8_t d[8] = {0, 0, 0, 0, 0, 0, 0, 0};
  if (phase_on && dir != 0U) {
    d[0] = (dir == 1U) ? 0x20U : 0x40U; // Left vs Right turn command
    const bool allow_fog = ((s_cfg.extra_flags & 0x20U) == 0U) || (s_speed_kph10 < 450U);
    if ((s_cfg.extra_flags & 0x01U) && allow_fog) d[1] |= (dir == 1U) ? 0x01U : 0x02U; // Front fog cornering
    if (s_cfg.extra_flags & 0x02U) d[1] |= 0x04U; // Rear fog accompaniment
    if (s_cfg.extra_flags & 0x04U) d[1] |= 0x08U; // Rear brake accompaniment
    if (s_cfg.extra_flags & 0x08U) d[1] |= 0x10U; // Reverse lamp accompaniment
  }
  if (chmsl_on) {
    d[2] |= 0x80U; // 3rd Brake Light (CHMSL) pulse bit
  }
  gunkdong_twai_tx(CAN_BUS_IBUS, 0x370U, false, false, d, 8U, 10);
}

void service_comfort_blinkers_and_chmsl(uint32_t now_ms) {
  // 1. Comfort Blinkers state machine (380 ms ON / 380 ms OFF OEM cadence)
  if (s_comfort_dir != 0U) {
    if (s_cfg.hazard_abort && s_hazard_on) {
      s_comfort_dir = 0U;
      s_comfort_rem_half = 0U;
      s_comfort_phase_on = false;
      gunkdong_led_set_comfort_flash_phase(false);
      send_comfort_lamp_frame(0U, false, false);
    } else if ((int32_t)(now_ms - s_comfort_next_ms) >= 0) {
      if (s_comfort_rem_half == 0U) {
        s_comfort_dir = 0U;
        s_comfort_phase_on = false;
        gunkdong_led_set_comfort_flash_phase(false);
        send_comfort_lamp_frame(0U, false, s_chmsl_step == 7U);
      } else {
        s_comfort_phase_on = !s_comfort_phase_on;
        s_comfort_rem_half--;
        s_comfort_next_ms = now_ms + 380UL;
        gunkdong_led_set_comfort_flash_phase(s_comfort_phase_on);
        send_comfort_lamp_frame(s_comfort_dir, s_comfort_phase_on, (s_chmsl_step & 1U) != 0U);
      }
    }
  }

  // 2. 3rd Brake Light (CHMSL) 3-Blink + Solid Hold on fresh brake press
  if (s_chmsl_step != 0U) {
    if (!s_brake_pressed) {
      s_chmsl_step = 0U;
      s_last_brake_rel_ms = now_ms;
      send_comfort_lamp_frame(s_comfort_dir, s_comfort_phase_on, false);
    } else if (s_chmsl_step < 7U && (int32_t)(now_ms - s_chmsl_next_ms) >= 0) {
      const bool pulse_on = ((s_chmsl_step & 1U) == 1U);
      send_comfort_lamp_frame(s_comfort_dir, s_comfort_phase_on, pulse_on);
      s_chmsl_step++;
      s_chmsl_next_ms = now_ms + 95UL;
    }
  }
}

} // namespace

void gunkdong_autonomous_init() {
  load_default_config(s_cfg);

  Preferences prefs;
  if (prefs.begin("gd_auto", true)) {
    if (prefs.getUInt("magic", 0) == NVS_AUTO_MAGIC &&
        prefs.getBytesLength("cfg") == sizeof(GdAutonomousConfig)) {
      prefs.getBytes("cfg", &s_cfg, sizeof(GdAutonomousConfig));
      s_cfg.trigger_test_acc = 0U;
    }
    prefs.end();
  }
}

void gunkdong_autonomous_get_config(GdAutonomousConfig &out_cfg) {
  out_cfg = s_cfg;
  out_cfg.trigger_test_acc = 0U;
}

GunkStatus gunkdong_autonomous_set_config(const GdAutonomousConfig &cfg, bool save_nvs) {
  const GdVehicleProfile vp = gunkdong_vehicle_get_profile();

  // Hard "VEHICLE NOT SUPPORTED" safety gate!
  // Allow desk NVS pre-config ONLY when VEH_DISCONNECTED; reject non-Saab or non-9440!
  const bool enabling_any = (cfg.acc_master_enable != 0U ||
                             cfg.comfort_enable != 0U ||
                             (cfg.extra_flags & 0x10U) != 0U ||
                             cfg.trigger_test_acc != 0U);
  if (enabling_any && vp != VEH_DISCONNECTED &&
      vp != VEH_SAAB_93_NG_03_06 && vp != VEH_SAAB_93_NG_07_14) {
    return GD_STATUS_VEH_UNSUPPORTED;
  }

  const bool run_test = (cfg.trigger_test_acc != 0U);
  s_cfg = cfg;
  s_cfg.trigger_test_acc = 0U;
  if (s_cfg.comfort_flashes < 2U || s_cfg.comfort_flashes > 7U) {
    s_cfg.comfort_flashes = 3U;
  }

  if (save_nvs) {
    Preferences prefs;
    if (prefs.begin("gd_auto", false)) {
      prefs.putUInt("magic", NVS_AUTO_MAGIC);
      prefs.putBytes("cfg", &s_cfg, sizeof(GdAutonomousConfig));
      prefs.end();
    }
  }

  if (run_test) {
    if (!gunkdong_vehicle_is_verified_saab_9440()) {
      return GD_STATUS_VEH_UNSUPPORTED;
    }
    const uint32_t now_ms = millis();
    if (evaluate_kill_switch(now_ms) == 0U) {
      trigger_acc_sequence(false, now_ms);
    }
  }

  return GD_STATUS_OK;
}

void gunkdong_autonomous_factory_reset() {
  abort_active_outputs(false);
  load_default_config(s_cfg);
  s_cfg.acc_master_enable = 0U;
  s_cfg.comfort_enable    = 0U;
  s_cfg.extra_flags       = 0U;
  s_cfg.trigger_test_acc  = 0U;

  Preferences prefs;
  if (prefs.begin("gd_auto", false)) {
    prefs.clear();
    prefs.putUInt("magic", NVS_AUTO_MAGIC);
    prefs.putBytes("cfg", &s_cfg, sizeof(GdAutonomousConfig));
    prefs.end();
  }
}

void gunkdong_autonomous_set_active_mode(GdActiveMode mode) {
  s_active_mode = mode;
  (void)evaluate_kill_switch(millis());
}

void gunkdong_autonomous_set_handheld_lock(bool diag_lock, bool flash_safe) {
  s_handheld_diag_lock = diag_lock;
  s_handheld_flash_safe = flash_safe;
  (void)evaluate_kill_switch(millis());
}

void gunkdong_autonomous_notify_hvwu() {
  const uint32_t now_ms = millis();
  abort_active_outputs(false);
  s_sniff_holdoff_until_ms = now_ms + DIAG_SNIFF_HOLDOFF_MS;
}

void gunkdong_autonomous_on_can_rx(const GunkCanMsg &msg) {
  const uint32_t now_ms = millis();

  // Layer 3 & Layer 4 Passive Diagnostic Traffic Sniffer (both P-Bus & I-Bus)
  inspect_passive_diag_sniffer(msg, now_ms);

  if (msg.rtr || msg.extd) {
    return;
  }

  // Decode Saab 9440 I-Bus / P-Bus state passively
  if (msg.bus == CAN_BUS_IBUS) {
    switch (msg.id) {
      case 0x060U: { // ISM Ignition & Key Position
        if (msg.dlc >= 2U) {
          const bool ign = ((msg.data[0] & 0xC0U) != 0U) || ((msg.data[1] & 0x03U) >= 2U);
          if (!ign && s_ign_on) {
            // Reset per-ignition-cycle ACC Start latches on Key OFF
            s_zero_rpm_seen = false;
            s_rpm_above_900_ms = 0U;
            s_acc_fired_cycle = false;
            s_acc_warmup_armed = false;
            s_acc_warmup_done = false;
            s_acc_tx_step = 0U;
          }
          s_ign_on = ign;
        }
        break;
      }
      case 0x108U: { // Engine RPM & Speed on I-Bus
        if (msg.dlc >= 6U) {
          s_cur_rpm = (uint16_t)(((uint16_t)msg.data[1] << 8) | msg.data[2]) / 4U;
          s_speed_kph10 = (uint16_t)(((uint16_t)msg.data[4] << 8) | msg.data[5]) / 10U;
        }
        break;
      }
      case 0x170U: { // Coolant & Ambient Temp
        if (msg.dlc >= 4U) {
          s_coolant_c = (int16_t)msg.data[1] - 40;
          s_ambient_c = (int16_t)(msg.data[3] / 2U) - 40;
        }
        break;
      }
      case 0x290U: { // ACC Current Status
        if (msg.dlc >= 4U) {
          s_acc_drv_half_c = msg.data[1];
          s_acc_pas_half_c = msg.data[2];
          s_acc_status_seen = true;
        }
        break;
      }
      case 0x211U: { // CIM Turn Signal Stalk & Hazard Switch
        if (msg.dlc >= 3U) {
          s_hazard_on = ((msg.data[2] & 0x20U) != 0U);
          uint8_t dir = 0U;
          if (msg.data[2] & 0x04U) dir = 1U;      // Left stalk contact
          else if (msg.data[2] & 0x08U) dir = 2U; // Right stalk contact
          const bool full_latch = ((msg.data[2] & 0x30U) != 0U);

          if (dir != 0U && s_prev_stalk_dir == 0U) {
            s_stalk_dir = dir;
            s_stalk_press_ms = now_ms;
            s_stalk_latched = full_latch;
            // Opposite stalk tap cancels active comfort blinkers
            if (s_comfort_dir != 0U && s_comfort_dir != dir && s_cfg.opp_tap_cancel) {
              s_comfort_dir = 0U;
              s_comfort_rem_half = 0U;
              s_comfort_phase_on = false;
              gunkdong_led_set_comfort_flash_phase(false);
              if (evaluate_kill_switch(now_ms) == 0U) {
                send_comfort_lamp_frame(0U, false, false);
              }
              s_stalk_dir = 0U;
            }
          } else if (dir != 0U && full_latch) {
            s_stalk_latched = true;
            if (s_comfort_dir != 0U && s_cfg.hazard_abort) {
              s_comfort_dir = 0U;
              s_comfort_rem_half = 0U;
              gunkdong_led_set_comfort_flash_phase(false);
            }
          } else if (dir == 0U && s_prev_stalk_dir != 0U && s_stalk_dir != 0U) {
            const uint32_t held_ms = (uint32_t)(now_ms - s_stalk_press_ms);
            if (s_cfg.comfort_enable && !s_stalk_latched && !s_hazard_on &&
                held_ms >= 30UL && held_ms <= tap_window_ms() &&
                gunkdong_vehicle_is_verified_saab_9440() &&
                evaluate_kill_switch(now_ms) == 0U) {
              uint8_t flashes = s_cfg.comfort_flashes;
              if (s_cfg.highway_plus2 && s_speed_kph10 >= 885U) {
                flashes = (uint8_t)(flashes + 2U);
              }
              // First flash was already started by the brief stalk tap -> run remaining flashes
              const uint8_t rem_flashes = (flashes > 1U) ? (uint8_t)(flashes - 1U) : 1U;
              s_comfort_dir = s_stalk_dir;
              s_comfort_rem_half = (uint8_t)(rem_flashes * 2U);
              s_comfort_phase_on = false;
              s_comfort_next_ms = now_ms + 180UL;
            }
            s_stalk_dir = 0U;
          }
          s_prev_stalk_dir = dir;
        }
        break;
      }
      case 0x091U: { // Brake Pedal Switch (3rd Brake CHMSL 3-Pulse + Hold)
        if (msg.dlc >= 2U) {
          s_brake_pressed = ((msg.data[1] & 0x10U) != 0U);
          if (s_brake_pressed && !s_prev_brake) {
            // Re-arm anti-spam: require >= 2.5s since last brake release
            if ((s_cfg.extra_flags & 0x10U) != 0U &&
                (uint32_t)(now_ms - s_last_brake_rel_ms) >= 2500UL &&
                gunkdong_vehicle_is_verified_saab_9440() &&
                evaluate_kill_switch(now_ms) == 0U) {
              s_chmsl_step = 1U;
              s_chmsl_next_ms = now_ms;
            }
          }
          s_prev_brake = s_brake_pressed;
        }
        break;
      }
      default:
        break;
    }
  }
}

void gunkdong_autonomous_service() {
  const uint32_t now_ms = millis();
  const uint8_t kill_layer = evaluate_kill_switch(now_ms);
  if (kill_layer != 0U) {
    return;
  }

  // Hard verification gate: NEVER transmit autonomous frames unless verified Saab 9440!
  if (!gunkdong_vehicle_is_verified_saab_9440()) {
    return;
  }

  // openACC (12758248CA) 3.0-second 0 -> >900 RPM start detection
  if (s_cfg.acc_master_enable && s_ign_on) {
    if (s_cur_rpm == 0U) {
      s_zero_rpm_seen = true;
      s_rpm_above_900_ms = 0U;
    } else if (s_zero_rpm_seen && !s_acc_fired_cycle && s_cur_rpm > 900U) {
      if (s_rpm_above_900_ms == 0U) {
        s_rpm_above_900_ms = (now_ms == 0U) ? 1U : now_ms;
      } else if ((uint32_t)(now_ms - s_rpm_above_900_ms) >= 3000UL) {
        s_acc_fired_cycle = true;
        trigger_acc_sequence(false, now_ms);
        const int16_t thresh_c = (int16_t)(s_cfg.acc_warmup_half_c / 2U);
        if (s_cfg.acc_warmup_enable && s_coolant_c > -50 && s_coolant_c < thresh_c) {
          s_acc_warmup_armed = true;
        }
      }
    } else if (s_cur_rpm <= 900U) {
      s_rpm_above_900_ms = 0U;
    }

    // Second-stage Warmup Transition once coolant reaches threshold
    if (s_acc_fired_cycle && s_acc_warmup_armed && !s_acc_warmup_done && s_acc_tx_step == 0U) {
      const int16_t thresh_c = (int16_t)(s_cfg.acc_warmup_half_c / 2U);
      if (s_coolant_c >= thresh_c) {
        s_acc_warmup_done = true;
        trigger_acc_sequence(true, now_ms);
      }
    }
  }
  s_prev_rpm = s_cur_rpm;

  service_acc_steps(now_ms);
  service_comfort_blinkers_and_chmsl(now_ms);
}

uint8_t gunkdong_autonomous_get_kill_layer() {
  return evaluate_kill_switch(millis());
}

uint8_t gunkdong_autonomous_get_cooldown_sec() {
  const uint32_t now_ms = millis();
  if (s_silence28_until_ms != 0 && (int32_t)(s_silence28_until_ms - now_ms) > 0) {
    return (uint8_t)(((s_silence28_until_ms - now_ms) + 999UL) / 1000UL);
  }
  if (s_sniff_holdoff_until_ms != 0 && (int32_t)(s_sniff_holdoff_until_ms - now_ms) > 0) {
    return (uint8_t)(((s_sniff_holdoff_until_ms - now_ms) + 999UL) / 1000UL);
  }
  if (s_cooldown_until_ms != 0 && (int32_t)(s_cooldown_until_ms - now_ms) > 0) {
    return (uint8_t)(((s_cooldown_until_ms - now_ms) + 999UL) / 1000UL);
  }
  return 0U;
}
