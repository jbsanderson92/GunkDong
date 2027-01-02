/*
 * GunkDong(TM) v2.0 - Passive Universal Vehicle Classifier, Telemetry Snooper & C6 Die Temp
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_vehicle.h"
#include "gunkdong_ble.h"
#include "gunkdong_kline.h"
#include <string.h>
#include <stdio.h>

#if __has_include("driver/temperature_sensor.h")
  #include "driver/temperature_sensor.h"
  #define GD_HAS_TEMP_SENSOR 1
#else
  #define GD_HAS_TEMP_SENSOR 0
#endif

namespace {

GdVehicleProfile s_profile         = VEH_DISCONNECTED;
char             s_label[24]       = "DISCONNECTED";

uint32_t s_first_traffic_ms        = 0;
uint32_t s_last_any_rx_ms          = 0;
uint32_t s_last_pbus_rx_ms         = 0;
uint32_t s_last_ibus_rx_ms         = 0;
uint32_t s_total_frames_window     = 0;

// Saab 9440 33.333k SW-CAN I-Bus signature timestamps
uint32_t s_last_060_ms             = 0;
uint32_t s_last_211_ms             = 0;
uint32_t s_last_320_ms             = 0;
uint32_t s_last_290_310_ms         = 0; // 03-06 ICM/SID fiber-era signature
uint32_t s_last_facelift_ibus_ms   = 0; // 07-14 GMLAN cluster/EHU signature (0x1E5 / 0x1F5 / 0x258)

// Saab 9600 / Trionic 7 P-Bus signature timestamps (0x1A0, 0x280, 0x3B0, 0x300)
uint32_t s_last_t7_1a0_ms          = 0;
uint32_t s_last_t7_280_ms          = 0;
uint32_t s_last_t7_3b0_ms          = 0;

// Passive decoded telemetry
uint16_t s_ign060_word             = 0;
uint16_t s_ibus_vbat_mv            = 0;
uint32_t s_ibus_vbat_ms            = 0;
uint16_t s_rpm                     = 0;
uint16_t s_speed_kph10             = 0;
int16_t  s_coolant_c               = -99;
int16_t  s_ambient_c               = -99;
int8_t   s_fuel_pct                = -1;
uint8_t  s_gear_prndm              = 0;
uint8_t  s_door_mask               = 0;
uint8_t  s_bulb380[8]              = {0};
char     s_vin[18]                 = {0};
uint8_t  s_vin_parts_mask          = 0;
char     s_vin_staging[18]         = {0};

// C6 silicon temperature sensor (1 Hz)
#if GD_HAS_TEMP_SENSOR
temperature_sensor_handle_t s_temp_hdl = nullptr;
#endif
int16_t  s_mcu_temp_c10            = 250;
uint32_t s_last_temp_ms            = 0;

bool is_printable_vin_char(uint8_t c) {
  return (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z');
}

uint16_t decode_vin_year(char c) {
  if (c >= '1' && c <= '9') return (uint16_t)(2000U + (c - '0'));
  switch (c) {
    case 'V': return 1997U;
    case 'W': return 1998U;
    case 'X': return 1999U;
    case 'Y': return 2000U;
    case 'A': return 2010U;
    case 'B': return 2011U;
    case 'C': return 2012U;
    case 'D': return 2013U;
    case 'E': return 2014U;
    default:  return 0U;
  }
}

bool wmi_is_non_saab(const char *v, char *out_make, size_t cap) {
  if (!v || strlen(v) < 3U) return false;
  // Genuine Saab WMIs: YS3, YTN (NEVS/Saab); Saab Cousins: YSC (Cadillac BLS), JF4 (Saab 9-2X)
  if (strncmp(v, "YS3", 3) == 0 || strncmp(v, "YTN", 3) == 0 ||
      strncmp(v, "YSC", 3) == 0 || strncmp(v, "JF4", 3) == 0) {
    return false;
  }
  if (strncmp(v, "W0L", 3) == 0 || strncmp(v, "1G", 2) == 0 ||
      strncmp(v, "2G", 2) == 0  || strncmp(v, "3G", 2) == 0) {
    snprintf(out_make, cap, "UNSUPPORTED: EU-EPSILON");
    return true;
  }
  if (strncmp(v, "1FA", 3) == 0 || strncmp(v, "1FT", 3) == 0 ||
      strncmp(v, "1FM", 3) == 0 || strncmp(v, "WF0", 3) == 0 || strncmp(v, "3FA", 3) == 0) {
    snprintf(out_make, cap, "UNSUPPORTED: FORD");
    return true;
  }
  if (strncmp(v, "JT", 2) == 0 || strncmp(v, "4T", 2) == 0 ||
      strncmp(v, "2T", 2) == 0 || strncmp(v, "5T", 2) == 0) {
    snprintf(out_make, cap, "UNSUPPORTED: TOYOTA");
    return true;
  }
  if (strncmp(v, "WVW", 3) == 0 || strncmp(v, "WAU", 3) == 0 ||
      strncmp(v, "3VW", 3) == 0 || strncmp(v, "1VW", 3) == 0 || strncmp(v, "TRU", 3) == 0) {
    snprintf(out_make, cap, "UNSUPPORTED: VW/AUDI");
    return true;
  }
  if (strncmp(v, "JHM", 3) == 0 || strncmp(v, "1HG", 3) == 0 ||
      strncmp(v, "2HG", 3) == 0 || strncmp(v, "5FN", 3) == 0 || strncmp(v, "19X", 3) == 0) {
    snprintf(out_make, cap, "UNSUPPORTED: HONDA");
    return true;
  }
  if (strncmp(v, "WBA", 3) == 0 || strncmp(v, "WBS", 3) == 0 || strncmp(v, "5UX", 3) == 0) {
    snprintf(out_make, cap, "UNSUPPORTED: BMW");
    return true;
  }
  if (strncmp(v, "WDB", 3) == 0 || strncmp(v, "WDD", 3) == 0 ||
      strncmp(v, "WDC", 3) == 0 || strncmp(v, "4JG", 3) == 0) {
    snprintf(out_make, cap, "UNSUPPORTED: MERCEDES");
    return true;
  }
  if (strncmp(v, "1C", 2) == 0 || strncmp(v, "2C", 2) == 0 || strncmp(v, "3C", 2) == 0) {
    snprintf(out_make, cap, "UNSUPPORTED: CHRYSLER");
    return true;
  }
  if (strncmp(v, "KM", 2) == 0 || strncmp(v, "KN", 2) == 0 ||
      strncmp(v, "5NP", 3) == 0 || strncmp(v, "5XX", 3) == 0) {
    snprintf(out_make, cap, "UNSUPPORTED: HYUNDAI");
    return true;
  }
  if (strncmp(v, "JF1", 3) == 0 || strncmp(v, "JF2", 3) == 0 ||
      strncmp(v, "4S3", 3) == 0 || strncmp(v, "4S4", 3) == 0) {
    snprintf(out_make, cap, "UNSUPPORTED: SUBARU");
    return true;
  }
  if (strncmp(v, "JN", 2) == 0 || strncmp(v, "1N", 2) == 0 || strncmp(v, "3N", 2) == 0) {
    snprintf(out_make, cap, "UNSUPPORTED: NISSAN");
    return true;
  }
  snprintf(out_make, cap, "VEHICLE NOT SUPPORTED");
  return true;
}

void classify_vehicle(uint32_t now_ms) {
  if (s_last_any_rx_ms == 0U || (uint32_t)(now_ms - s_last_any_rx_ms) > 6000UL) {
    s_profile             = VEH_DISCONNECTED;
    s_first_traffic_ms    = 0U;
    s_total_frames_window = 0U;
    s_ign060_word         = 0U;
    s_rpm                 = 0U;
    s_speed_kph10         = 0U;
    snprintf(s_label, sizeof(s_label), "DISCONNECTED");
    return;
  }

  // 1. If a full or WMI-valid VIN was passively observed, classify authoritatively first
  if (s_vin[0] != '\0' && strlen(s_vin) >= 10U) {
    char non_saab_lbl[24] = "";
    if (wmi_is_non_saab(s_vin, non_saab_lbl, sizeof(non_saab_lbl))) {
      s_profile = VEH_NON_SAAB_UNSUPPORTED;
      strncpy(s_label, non_saab_lbl, sizeof(s_label) - 1U);
      s_label[sizeof(s_label) - 1U] = '\0';
      return;
    }
    if (strncmp(s_vin, "YSC", 3) == 0) {
      s_profile = VEH_SAAB_COUSIN;
      const uint16_t my = decode_vin_year(s_vin[9]);
      snprintf(s_label, sizeof(s_label), my ? "9460 (%u)" : "9460 (06-10)", (unsigned)my);
      return;
    }
    if (strncmp(s_vin, "JF4", 3) == 0) {
      s_profile = VEH_SAAB_COUSIN;
      snprintf(s_label, sizeof(s_label), "9-2X / GGA");
      return;
    }
    if (strncmp(s_vin, "YS3", 3) == 0 || strncmp(s_vin, "YTN", 3) == 0) {
      const char line = s_vin[3];
      const uint16_t my = decode_vin_year(s_vin[9]);
      if (line == 'F') {
        if (my > 0U && my <= 2006U) {
          s_profile = VEH_SAAB_93_NG_03_06;
          snprintf(s_label, sizeof(s_label), "9440 (%u)", (unsigned)my);
        } else if (my >= 2007U) {
          s_profile = VEH_SAAB_93_NG_07_14;
          snprintf(s_label, sizeof(s_label), "9440 (%u)", (unsigned)my);
        } else {
          const bool has290 = (s_last_290_310_ms != 0U) && ((now_ms - s_last_290_310_ms) < 8000UL);
          s_profile = has290 ? VEH_SAAB_93_NG_03_06 : VEH_SAAB_93_NG_07_14;
          snprintf(s_label, sizeof(s_label), has290 ? "9440 (03-06)" : "9440 (07-14)");
        }
        return;
      }
      if (line == 'E') {
        s_profile = VEH_SAAB_95_OG;
        snprintf(s_label, sizeof(s_label), my ? "9600 (%u)" : "9600 (98-10)", (unsigned)my);
        return;
      }
      if (line == 'D') {
        s_profile = VEH_SAAB_93_OG_900;
        snprintf(s_label, sizeof(s_label), "9400 / NG900");
        return;
      }
      if (line == 'G') {
        s_profile = VEH_SAAB_95_NG;
        snprintf(s_label, sizeof(s_label), "9650 (10-12)");
        return;
      }
      if (line == 'C') {
        s_profile = VEH_SAAB_9000;
        snprintf(s_label, sizeof(s_label), "9000 (94-98)");
        return;
      }
    }
  }

  // 2. Signature-based passive CAN classification (zero TX)
  const bool seen9440 = (s_last_060_ms != 0U && (now_ms - s_last_060_ms) < 8000UL) &&
                        ((s_last_211_ms != 0U && (now_ms - s_last_211_ms) < 12000UL) ||
                         (s_last_320_ms != 0U && (now_ms - s_last_320_ms) < 12000UL));
  if (seen9440) {
    const bool hasIcm0306 = (s_last_290_310_ms != 0U) && ((now_ms - s_last_290_310_ms) < 8000UL);
    const bool hasFace07  = (s_last_facelift_ibus_ms != 0U) && ((now_ms - s_last_facelift_ibus_ms) < 8000UL);
    if (hasFace07 && !hasIcm0306) {
      s_profile = VEH_SAAB_93_NG_07_14;
      snprintf(s_label, sizeof(s_label), "9440 (07-14)");
    } else {
      s_profile = VEH_SAAB_93_NG_03_06;
      snprintf(s_label, sizeof(s_label), "9440 (03-06)");
    }
    return;
  }

  const bool seenT7 = (s_last_t7_1a0_ms != 0U && (now_ms - s_last_t7_1a0_ms) < 6000UL) &&
                      (s_last_t7_280_ms != 0U && (now_ms - s_last_t7_280_ms) < 6000UL);
  if (seenT7) {
    const bool seen95Cluster = (s_last_t7_3b0_ms != 0U && (now_ms - s_last_t7_3b0_ms) < 8000UL);
    s_profile = seen95Cluster ? VEH_SAAB_95_OG : VEH_SAAB_93_OG_900;
    snprintf(s_label, sizeof(s_label), seen95Cluster ? "9600 (T7)" : "9400 (T7)");
    return;
  }

  // 3. Active CAN traffic running >= 1.5s with ZERO Saab 9440/9600 signatures -> UNSUPPORTED
  if (s_first_traffic_ms != 0U &&
      (uint32_t)(now_ms - s_first_traffic_ms) >= 1500UL &&
      s_total_frames_window >= 15U) {
    s_profile = VEH_NON_SAAB_UNSUPPORTED;
    snprintf(s_label, sizeof(s_label), "VEHICLE NOT SUPPORTED");
  }
}

} // namespace

void gunkdong_vehicle_init() {
  s_profile = VEH_DISCONNECTED;
  snprintf(s_label, sizeof(s_label), "DISCONNECTED");
#if GD_HAS_TEMP_SENSOR
  if (s_temp_hdl == nullptr) {
    temperature_sensor_config_t tcfg = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    if (temperature_sensor_install(&tcfg, &s_temp_hdl) == ESP_OK && s_temp_hdl != nullptr) {
      (void)temperature_sensor_enable(s_temp_hdl);
      float tc = 25.0f;
      if (temperature_sensor_get_celsius(s_temp_hdl, &tc) == ESP_OK) {
        s_mcu_temp_c10 = (int16_t)(tc * 10.0f);
      }
    }
  }
#endif
}

void gunkdong_vehicle_on_can_rx(const GunkCanMsg &msg) {
  if (msg.rtr || msg.dlc == 0U) return;
  const uint32_t now_ms = millis();
  if (s_first_traffic_ms == 0U || (uint32_t)(now_ms - s_last_any_rx_ms) > 5000UL) {
    s_first_traffic_ms    = (now_ms == 0U) ? 1U : now_ms;
    s_total_frames_window = 0U;
  }
  s_last_any_rx_ms = (now_ms == 0U) ? 1U : now_ms;
  if (s_total_frames_window < 1000000UL) s_total_frames_window++;

  if (msg.bus == CAN_BUS_PBUS) {
    s_last_pbus_rx_ms = s_last_any_rx_ms;
  } else if (msg.bus == CAN_BUS_IBUS) {
    s_last_ibus_rx_ms = s_last_any_rx_ms;
  }

  if (msg.extd) return;

  // --- I-Bus (33.333 kbps SW-CAN) Passive Decode ---
  if (msg.bus == CAN_BUS_IBUS) {
    switch (msg.id) {
      case 0x060U:
        s_last_060_ms = now_ms;
        if (msg.dlc >= 2U) {
          s_ign060_word = (uint16_t)(((uint16_t)msg.data[0] << 8) | msg.data[1]);
        }
        if (msg.dlc >= 3U && msg.data[2] > 0U) {
          s_ibus_vbat_mv = (uint16_t)(((uint16_t)msg.data[2] + 30U) * 100U);
          s_ibus_vbat_ms = (now_ms != 0U) ? now_ms : 1U;
          gunkdong_twai_note_can_vbat_mv(s_ibus_vbat_mv);
        }
        break;

      case 0x108U:
        if (msg.dlc >= 3U) {
          const uint16_t r = (uint16_t)(((uint16_t)msg.data[1] << 8) | msg.data[2]);
          if (r <= 8500U) s_rpm = ((msg.data[0] & 0x01U) != 0U || r > 0U) ? r : 0U;
        }
        if (msg.dlc >= 5U) {
          const uint16_t sp = (uint16_t)(((uint16_t)msg.data[3] << 8) | msg.data[4]);
          if (sp <= 3000U) s_speed_kph10 = sp;
        }
        break;

      case 0x170U:
        if (msg.dlc >= 2U && msg.data[1] > 0U && msg.data[1] < 240U) {
          s_coolant_c = (int16_t)msg.data[1] - 40;
        }
        break;

      case 0x211U:
        s_last_211_ms = now_ms;
        break;

      case 0x230U:
        if (msg.dlc >= 1U) {
          s_gear_prndm = (uint8_t)((msg.data[0] >> 4) & 0x07U);
        }
        break;

      case 0x290U:
      case 0x310U:
        s_last_290_310_ms = now_ms;
        break;

      case 0x1E5U:
      case 0x1F5U:
        s_last_facelift_ibus_ms = now_ms;
        break;

      case 0x320U:
        s_last_320_ms = now_ms;
        if (msg.dlc >= 2U) {
          s_door_mask = msg.data[1];
        } else if (msg.dlc >= 1U) {
          s_door_mask = msg.data[0];
        }
        break;

      case 0x380U:
        memcpy(s_bulb380, msg.data, 8U);
        break;

      case 0x445U:
        // Ambient temp broadcast on 9440 I-Bus (0.5 C + 40 offset)
        if (msg.dlc >= 2U && msg.data[1] > 0U && msg.data[1] < 220U) {
          s_ambient_c = (int16_t)(msg.data[1] / 2U) - 40;
        }
        break;

      case 0x490U:
        if (msg.dlc >= 2U && msg.data[1] <= 100U) {
          s_fuel_pct = (int8_t)msg.data[1];
        }
        break;

      case 0x4E0U:
        // Passive 3-segment VIN broadcast on Saab I-Bus / P-Bus
        if (msg.dlc >= 7U && msg.data[0] <= 2U) {
          const uint8_t seg = msg.data[0];
          const size_t off  = (size_t)seg * 6U;
          for (uint8_t i = 0; i < 6U && (off + i) < 17U; ++i) {
            const uint8_t ch = msg.data[1U + i];
            if (is_printable_vin_char(ch)) {
              s_vin_staging[off + i] = (char)ch;
            }
          }
          s_vin_parts_mask |= (uint8_t)(1U << seg);
          if ((s_vin_parts_mask & 0x07U) == 0x07U) {
            s_vin_staging[17] = '\0';
            memcpy(s_vin, s_vin_staging, 18U);
          }
        }
        break;

      default:
        break;
    }
  }

  // --- P-Bus (500 kbps HS-CAN) Passive Decode ---
  if (msg.bus == CAN_BUS_PBUS) {
    if (msg.id == 0x110U && msg.dlc >= 3U) {
      const uint16_t r = (uint16_t)(((uint16_t)msg.data[1] << 8) | msg.data[2]);
      if (r <= 8500U) s_rpm = r;
    } else if (msg.id == 0x1A0U && msg.dlc >= 4U) {
      s_last_t7_1a0_ms = now_ms;
      const uint16_t r = (uint16_t)(((uint16_t)msg.data[0] << 8) | msg.data[1]);
      if (r <= 8500U) s_rpm = r;
    } else if (msg.id == 0x280U) {
      s_last_t7_280_ms = now_ms;
    } else if (msg.id == 0x3B0U) {
      s_last_t7_3b0_ms = now_ms;
    }
  }

  // Passive snoop of OBD Mode $09 PID $02 or GMLAN $5A $90 VIN response frames (zero TX)
  if ((msg.id >= 0x7E8U && msg.id <= 0x7EFU) || (msg.id >= 0x640U && msg.id <= 0x65FU)) {
    if (msg.dlc == 8U && msg.data[0] == 0x10U && msg.data[1] >= 19U &&
        ((msg.data[2] == 0x5AU && msg.data[3] == 0x90U) ||
         (msg.data[2] == 0x49U && msg.data[3] == 0x02U))) {
      const uint8_t startIdx = (msg.data[2] == 0x49U) ? 5U : 4U;
      uint8_t k = 0;
      for (uint8_t i = startIdx; i < 8U && k < 17U; ++i) {
        if (is_printable_vin_char(msg.data[i])) s_vin_staging[k++] = (char)msg.data[i];
      }
      if (k >= 3U) {
        s_vin_staging[k] = '\0';
        // Immediate WMI check even on First Frame!
        char make_lbl[24] = "";
        if (wmi_is_non_saab(s_vin_staging, make_lbl, sizeof(make_lbl))) {
          memcpy(s_vin, s_vin_staging, 18U);
        }
      }
    }
  }
}

void gunkdong_vehicle_on_kline_rx(uint8_t obd_pin, const uint8_t *data, size_t len) {
  (void)data;
  if (len == 0U) return;
  const uint32_t now_ms = millis();
  s_last_any_rx_ms = (now_ms == 0U) ? 1U : now_ms;
  if (s_profile == VEH_DISCONNECTED) {
    s_profile = (obd_pin == 8U) ? VEH_SAAB_95_OG : VEH_SAAB_93_OG_900;
    snprintf(s_label, sizeof(s_label), (obd_pin == 8U) ? "K-LINE 2 (PIN 8)" : "K-LINE 1 (PIN 7)");
  }
}

void gunkdong_vehicle_service() {
  const uint32_t now_ms = millis();
  classify_vehicle(now_ms);

#if GD_HAS_TEMP_SENSOR
  // Only poll TSENS when an active USB or BLE host session is established (>= 5 s cadence):
  // ESP32-C6 TSENS shares SAR_ADC / REGI2C analog bias with the 2.4 GHz BLE transceiver, so
  // keeping it silent during idle BLE advertising prevents REGI2C spinlock glitches on CONNECT_IND.
  const bool host_active = !gunkdong_is_usb_idle() ||
                           gunkdong_ble_is_cobs_active() ||
                           gunkdong_ble_is_elm_active();
  if (s_temp_hdl != nullptr && host_active &&
      (uint32_t)(now_ms - s_last_temp_ms) >= 5000UL) {
    s_last_temp_ms = now_ms;
    float tc = 25.0f;
    if (temperature_sensor_get_celsius(s_temp_hdl, &tc) == ESP_OK) {
      if (tc < -40.0f) tc = -40.0f;
      if (tc > 125.0f) tc = 125.0f;
      s_mcu_temp_c10 = (int16_t)(tc * 10.0f + (tc >= 0.0f ? 0.5f : -0.5f));
    }
  }
#endif
}

GdVehicleProfile gunkdong_vehicle_get_profile() {
  return s_profile;
}

const char *gunkdong_vehicle_get_label() {
  return s_label;
}

bool gunkdong_vehicle_is_bus_awake() {
  const uint32_t now_ms = millis();
  return (s_last_any_rx_ms != 0U) && ((uint32_t)(now_ms - s_last_any_rx_ms) <= 5000UL);
}

bool gunkdong_vehicle_is_verified_saab_9440() {
  if (s_profile == VEH_NON_SAAB_UNSUPPORTED) {
    return false;
  }
  if (s_vin[0] != '\0') {
    char dummy[24];
    if (wmi_is_non_saab(s_vin, dummy, sizeof(dummy))) {
      return false; // Hard-reject Opel W0L / GM 1G / non-Saab WMIs
    }
  }
  const uint32_t now_ms = millis();
  const bool has060 = (s_last_060_ms != 0U) && ((uint32_t)(now_ms - s_last_060_ms) <= 5000UL);
  const bool has211 = (s_last_211_ms != 0U) && ((uint32_t)(now_ms - s_last_211_ms) <= 15000UL);
  const bool has320 = (s_last_320_ms != 0U) && ((uint32_t)(now_ms - s_last_320_ms) <= 15000UL);
  return has060 && has211 && has320 && (gunkdong_swcan_get_mode() == SWCAN_MODE_NORMAL_33K);
}

int16_t gunkdong_read_mcu_temp_c10() {
  return s_mcu_temp_c10;
}

void gunkdong_vehicle_fill_telemetry(GunkDongTelemetryRsp &out_rsp) {
  memset(&out_rsp, 0, sizeof(out_rsp));
  const uint32_t now_ms = millis();
  out_rsp.veh_profile = (uint8_t)s_profile;
  memset(out_rsp.detected_veh_label, 0, sizeof(out_rsp.detected_veh_label));
  strncpy(out_rsp.detected_veh_label, s_label, sizeof(out_rsp.detected_veh_label) - 1U);
  out_rsp.mcu_temp_c10 = s_mcu_temp_c10;

  out_rsp.vbat_mv      = gunkdong_read_vbat_mv(nullptr);
  out_rsp.pbus_active  = (s_last_pbus_rx_ms != 0U && (uint32_t)(now_ms - s_last_pbus_rx_ms) <= 2500UL) ? 1U : 0U;
  out_rsp.ibus_active  = (s_last_ibus_rx_ms != 0U && (uint32_t)(now_ms - s_last_ibus_rx_ms) <= 2500UL) ? 1U : 0U;
  out_rsp.k1_hw_present  = gunkdong_kline_is_populated(7U, false) ? 1U : 0U;
  out_rsp.k2_hw_present  = gunkdong_kline_is_populated(8U, false) ? 1U : 0U;
  out_rsp.pbus_err_flags = gunkdong_twai_get_error_flags(CAN_BUS_PBUS);
  out_rsp.ibus_err_flags = gunkdong_twai_get_error_flags(CAN_BUS_IBUS);
  const bool any_bus_live = (out_rsp.pbus_active != 0U) || (out_rsp.ibus_active != 0U);
  out_rsp.ign060_word  = (out_rsp.ibus_active != 0U) ? s_ign060_word : 0U;
  out_rsp.rpm          = any_bus_live ? s_rpm : 0U;
  out_rsp.speed_kph10  = any_bus_live ? s_speed_kph10 : 0U;
  out_rsp.coolant_c    = s_coolant_c;
  out_rsp.ambient_c    = s_ambient_c;
  out_rsp.fuel_pct     = s_fuel_pct;
  out_rsp.gear_prndm   = s_gear_prndm;
  out_rsp.door_mask    = s_door_mask;
  memcpy(out_rsp.bulb380, s_bulb380, 8U);
  memset(out_rsp.snooped_vin, 0, sizeof(out_rsp.snooped_vin));
  strncpy(out_rsp.snooped_vin, s_vin, sizeof(out_rsp.snooped_vin) - 1U);
}

void gunkdong_vehicle_reset_bus_activity() {
  s_last_pbus_rx_ms = 0U;
  s_last_ibus_rx_ms = 0U;
  s_last_060_ms     = 0U;
  s_last_211_ms     = 0U;
  s_last_320_ms     = 0U;
  s_ign060_word     = 0U;
  s_rpm             = 0U;
  s_speed_kph10     = 0U;
}
