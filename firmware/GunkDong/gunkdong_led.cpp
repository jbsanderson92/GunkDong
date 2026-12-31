/*
 * GunkDong(TM) v2.0 - Custom Idle (PULSING / STATIC) & Per-Protocol RGB LED Engine
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "gunkdong_led.h"
#include "gunkdong_pins.h"
#include "gunkdong_twai.h"
#include "esp32-hal-ledc.h"
#include "esp32-hal-rgb-led.h"
#include <Preferences.h>
#include <math.h>
#include <string.h>

namespace {
// ESP32-C6 SuperMini physical PWM duty ceilings (UI / NVS slider remains 5..100% untouched)
static constexpr uint8_t GD_HW_MAIN_RGB_CAP_PCT   = 65U;
static constexpr uint8_t GD_HW_STROBE_RGB_CAP_PCT = 75U;
static constexpr uint8_t GD_HW_BLE_LED_CAP_PCT    = 30U;
bool s_hw_strobe_boost_active = false;

inline uint8_t gd_cap_rgb_u8(uint8_t v, uint8_t cap_pct) {
  if (v == 0U) return 0U;
  const uint16_t sc = ((uint16_t)v * (uint16_t)cap_pct + 50U) / 100U;
  return (sc == 0U) ? 1U : (uint8_t)(sc > 255U ? 255U : sc);
}

inline void gd_rgb_led_write_capped(uint8_t pin, uint8_t r, uint8_t g, uint8_t b) {
  const uint8_t cap = s_hw_strobe_boost_active ? GD_HW_STROBE_RGB_CAP_PCT : GD_HW_MAIN_RGB_CAP_PCT;
  rgbLedWrite(pin, gd_cap_rgb_u8(r, cap), gd_cap_rgb_u8(g, cap), gd_cap_rgb_u8(b, cap));
}

// ESP32-C6 SuperMini GPIO15 blue LED is Active-HIGH (0 = OFF / 0 mA, >0 scaled to BLE_CAP%)
inline void gd_ble15_ledc_write_capped(uint8_t pin, uint32_t duty) {
  if (duty == 0UL) {
    ledcWrite(pin, 0UL);
    return;
  }
  if (duty > 255UL) duty = 255UL;
  uint32_t sc = (duty * (uint32_t)GD_HW_BLE_LED_CAP_PCT + 50UL) / 100UL;
  if (sc == 0UL) sc = 1UL;
  ledcWrite(pin, sc);
}


static constexpr uint32_t kLedNvsMagicV3      = 0x474C4533UL; // 'GLE3' (40B legacy GdLedConfig)
static constexpr uint32_t kLedNvsMagic        = 0x474C4534UL; // 'GLE4' (44B GdLedConfig w/ txrx_rgb)
static constexpr uint16_t kParkedVbatMinMv    = 9000U;        // >= 9.0V OBD Pin 16 battery power
static constexpr uint32_t kParkedSleepDelayMs = 90000UL;      // 90 s asleep with no host before 0 mA sleep
static constexpr uint32_t kVbatSamplePeriodMs = 500UL;
static constexpr uint32_t kBleLedPwmFreqHz    = 5000UL;       // 5 kHz flicker-free hardware LEDC PWM
static constexpr uint8_t  kBleLedPwmResBits   = 8U;           // 8-bit duty (0..255)

#pragma pack(push, 1)
struct PersistedLedNvsV3 {
  uint32_t magic;
  uint8_t  legacy_cfg[GD_LED_CFG_LEGACY_SIZE];
  uint16_t crc16;
};

struct PersistedLedNvs {
  uint32_t    magic;
  GdLedConfig cfg;
  uint16_t    crc16;
};
#pragma pack(pop)

GdLedConfig       s_cfg{};
GdActiveMode      s_mode                  = GD_MODE_IDLE;
volatile bool     s_host_linked           = false;
volatile bool     s_bus_awake             = true;
volatile bool     s_powerloss_hold        = false;
volatile bool     s_comfort_phase_on      = false;
volatile bool     s_hvwu_active           = false;
volatile uint32_t s_txrx_until_ms          = 0;
volatile uint32_t s_txrx_cooldown_until_ms = 0;
volatile uint32_t s_can_until_ms           = 0;
volatile uint32_t s_kline_until_ms         = 0;
volatile uint32_t s_err_until_ms           = 0;
volatile uint32_t s_preview_until_ms       = 0;
volatile uint32_t s_preview_start_ms       = 0;
volatile uint32_t s_preview_rgb            = 0;
volatile bool     s_preview_strobe         = false;
volatile uint32_t s_ble_until_ms           = 0;
volatile bool     s_ble_linked            = false;
volatile bool     s_usb_active            = false;
volatile bool     s_ble_unpaired          = false;
volatile bool     s_ble_paired_waiting    = false;
volatile bool     s_ble_advertising       = false;
volatile uint32_t s_ble15_flicker_until   = 0;
volatile uint32_t s_ble15_last_flicker_ms = 0;
volatile bool     s_real_can_seen_boot    = false;
bool              s_car_vbat_can_seen     = false;
uint32_t          s_last_vbat_sample_ms   = 0;
uint32_t          s_quiet_since_ms        = 0;

uint32_t s_last_update_ms = 0;
uint32_t s_ble_handshake_quiet_until_ms = 0;
bool     s_prev_ble_linked = false;
bool     s_low_rmt_noise_mode = false;
uint32_t s_cur_ble15_duty = 0xFFFFFFFFUL;
uint8_t  s_cur_r = 255;
uint8_t  s_cur_g = 255;
uint8_t  s_cur_b = 255;
uint32_t s_logical_rgb = 0;
uint8_t  s_freset_override_mode  = 0U;
uint8_t  s_freset_override_phase = 0xFFU;

bool time_before(uint32_t now_ms, uint32_t target_ms) {
  return (target_ms != 0U) && ((int32_t)(target_ms - now_ms) > 0);
}

uint16_t sample_obd_vbat_mv() {
  return gunkdong_read_vbat_adc_only_mv(nullptr);
}

void set_default_cfg(GdLedConfig &c) {
  memset(&c, 0, sizeof(c));
  c.led_enabled        = 1U;
  c.brightness_pct     = 100U;
  c.idle_style         = 0U;         // PULSING breathe + Main BLE FLASH ON TX/RX + BT Status LED ON
  c.blink_with_comfort = 1U;         // 1:1 Amber 0xFF9600 sync
  c.idle_rgb           = 0x0E7A3AUL; // Saab Emerald Idle
  c.proto_rgb[0]       = 0x18D860UL; // COBS USB    - Emerald
  c.proto_rgb[1]       = 0x00C8FFUL; // COBS BLE    - Cyan
  c.proto_rgb[2]       = 0x3B82F6UL; // SAE J2534   - Cobalt Blue
  c.proto_rgb[3]       = 0xF59E0BUL; // SLCAN       - Warm Amber
  c.proto_rgb[4]       = 0xA855F7UL; // ELM327      - Violet
  c.proto_rgb[5]       = 0x14B8A6UL; // GVRET       - Teal
  c.proto_rgb[6]       = 0xEC4899UL; // K-Line      - Magenta
  c.proto_rgb[7]       = 0xEAB308UL; // Passthrough - Gold
  c.txrx_rgb           = 0x00C8FFUL; // Universal TX/RX Strobe - Cyan
}

void sanitize_cfg(GdLedConfig &c) {
  c.led_enabled        = (c.led_enabled != 0U) ? 1U : 0U;
  if (c.brightness_pct < 5U)   c.brightness_pct = 5U;
  if (c.brightness_pct > 100U) c.brightness_pct = 100U;
  c.idle_style        &= (uint8_t)(GD_LED_STYLE_STATIC_BIT | GD_LED_BLE_ALWAYS_BLUE_BIT |
                                   GD_LED_BLE_PIN15_OFF_BIT | GD_LED_MAIN_TXRX_OFF_BIT |
                                   GD_LED_TXRX_TX_ONLY_BIT);
  if ((c.idle_style & GD_LED_MAIN_TXRX_OFF_BIT) != 0U) {
    c.idle_style &= (uint8_t)~(GD_LED_BLE_ALWAYS_BLUE_BIT | GD_LED_TXRX_TX_ONLY_BIT);
  }
  c.blink_with_comfort = (c.blink_with_comfort != 0U) ? 1U : 0U;
  c.idle_rgb          &= 0x00FFFFFFUL;
  for (uint8_t i = 0; i < 8U; ++i) {
    c.proto_rgb[i] &= 0x00FFFFFFUL;
  }
  c.txrx_rgb          &= 0x00FFFFFFUL;
}

void save_cfg_nvs() {
  PersistedLedNvs rec{};
  rec.magic = kLedNvsMagic;
  rec.cfg   = s_cfg;
  rec.crc16 = gunkdong_crc16_ccitt(reinterpret_cast<const uint8_t *>(&rec),
                                   sizeof(rec) - sizeof(uint16_t));
  Preferences p;
  if (p.begin("gd_led", false)) {
    p.putBytes("cfg", &rec, sizeof(rec));
    p.end();
  }
}

void load_cfg_nvs() {
  set_default_cfg(s_cfg);
  bool migrate_v3 = false;
  Preferences p;
  if (p.begin("gd_led", true)) {
    uint8_t raw[64] = {0};
    const size_t n = p.getBytesLength("cfg");
    if (n > 0U && n <= sizeof(raw)) {
      p.getBytes("cfg", raw, n);
    }
    p.end();
    if (n == sizeof(PersistedLedNvs)) {
      PersistedLedNvs rec{};
      memcpy(&rec, raw, sizeof(rec));
      if (rec.magic == kLedNvsMagic) {
        const uint16_t crc = gunkdong_crc16_ccitt(reinterpret_cast<const uint8_t *>(&rec),
                                                  sizeof(rec) - sizeof(uint16_t));
        if (crc == rec.crc16) {
          s_cfg = rec.cfg;
          sanitize_cfg(s_cfg);
        }
      }
    } else if (n >= sizeof(PersistedLedNvsV3) && n <= (sizeof(PersistedLedNvsV3) + 4U)) {
      // Handle both packed (46B) and natural 4-byte aligned (48B) legacy 'GLE3' records
      uint32_t magic = 0;
      memcpy(&magic, raw, sizeof(uint32_t));
      if (magic == kLedNvsMagicV3) {
        const size_t crc_off = n - sizeof(uint16_t);
        uint16_t saved_crc = 0;
        memcpy(&saved_crc, &raw[crc_off], sizeof(uint16_t));
        const uint16_t calc_crc = gunkdong_crc16_ccitt(raw, (uint32_t)crc_off);
        if (calc_crc == saved_crc) {
          memcpy(&s_cfg, &raw[sizeof(uint32_t)], GD_LED_CFG_LEGACY_SIZE);
          s_cfg.txrx_rgb = 0x00C8FFUL;
          // Clear legacy bit1 so migrated devices use universal FLASH TX + RX unless OFF was set
          s_cfg.idle_style &= (uint8_t)~GD_LED_BLE_ALWAYS_BLUE_BIT;
          sanitize_cfg(s_cfg);
          migrate_v3 = true;
        }
      }
    }
  }
  if (migrate_v3) {
    save_cfg_nvs();
  }
}

void trigger_txrx_strobe() {
  const uint32_t now = millis();
  if (!time_before(now, s_txrx_cooldown_until_ms)) {
    const uint32_t on_until = now + 28U;
    const uint32_t cd_until = now + 56U; // 28 ms ON / 28 ms cooldown
    s_txrx_until_ms          = (on_until == 0U) ? 1U : on_until;
    s_txrx_cooldown_until_ms = (cd_until == 0U) ? 1U : cd_until;
  }
}

uint32_t compute_ble15_pwm_duty(uint8_t brightness_pct) {
  uint32_t pct = brightness_pct;
  if (pct < 10U)  pct = 10U;
  if (pct > 100U) pct = 100U;
  // Perceptual quadratic dimming curve: 255 @ 100%, 64 @ 50%, 4 @ 10%
  uint32_t duty = (255UL * pct * pct + 5000UL) / 10000UL;
  if (duty < 4UL)   duty = 4UL;
  if (duty > 255UL) duty = 255UL;
  return duty;
}

void apply_ble15_pwm(uint32_t duty) {
  if (duty == s_cur_ble15_duty) return;
  s_cur_ble15_duty = duty;
  (void)gd_ble15_ledc_write_capped(PIN_BLE_STATUS_LED, duty);
}

uint8_t gamma_scale_u8(uint8_t ch, float gain01) {
  if (ch == 0U || gain01 <= 0.001f) return 0U;
  float lin = (static_cast<float>(ch) / 255.0f) * gain01;
  if (lin > 1.0f) lin = 1.0f;
  // Gamma ~2.2 perceptual curve so low-brightness breathing is silky smooth
  const float corrected = lin * sqrtf(lin);
  int out = static_cast<int>(corrected * 255.0f + 0.5f);
  if (out == 0 && ch >= 8U && gain01 >= 0.06f) out = 1;
  if (out > 255) out = 255;
  return static_cast<uint8_t>(out);
}

void apply_hw_rgb(uint32_t rgb24, float gain01) {
  s_logical_rgb = rgb24 & 0x00FFFFFFUL;
  const uint8_t r = gamma_scale_u8(static_cast<uint8_t>((rgb24 >> 16) & 0xFFU), gain01);
  const uint8_t g = gamma_scale_u8(static_cast<uint8_t>((rgb24 >> 8) & 0xFFU),  gain01);
  const uint8_t b = gamma_scale_u8(static_cast<uint8_t>(rgb24 & 0xFFU),         gain01);
  if (r == s_cur_r && g == s_cur_g && b == s_cur_b) {
    return;
  }
  // During BLE advertising or early 800 ms GATT handshake, skip sub-8 LSB breathing steps
  // so synchronous 2.7 ms RMT WS2812 transfers don't block BLE Slave RX connection events.
  if (s_low_rmt_noise_mode && (r | g | b) != 0U && (s_cur_r | s_cur_g | s_cur_b) != 0U &&
      s_cur_r != 255U) {
    const int dr = (r > s_cur_r) ? (int)(r - s_cur_r) : (int)(s_cur_r - r);
    const int dg = (g > s_cur_g) ? (int)(g - s_cur_g) : (int)(s_cur_g - g);
    const int db = (b > s_cur_b) ? (int)(b - s_cur_b) : (int)(s_cur_b - b);
    if ((dr + dg + db) < 8) {
      return;
    }
  }
  s_cur_r = r;
  s_cur_g = g;
  s_cur_b = b;
  gd_rgb_led_write_capped(PIN_STATUS_RGB, r, g, b);
}

} // namespace

void gunkdong_led_init() {
  (void)ledcAttach(PIN_BLE_STATUS_LED, kBleLedPwmFreqHz, kBleLedPwmResBits);
  (void)gd_ble15_ledc_write_capped(PIN_BLE_STATUS_LED, 0U);
  s_cur_ble15_duty = 0U;
  load_cfg_nvs();
  s_mode                 = GD_MODE_IDLE;
  s_host_linked          = false;
  s_bus_awake            = true;
  s_powerloss_hold       = false;
  s_comfort_phase_on     = false;
  s_hvwu_active          = false;
  s_can_until_ms           = 0;
  s_kline_until_ms         = 0;
  s_txrx_until_ms          = 0;
  s_txrx_cooldown_until_ms = 0;
  s_err_until_ms           = 0;
  s_preview_until_ms       = 0;
  s_preview_start_ms       = 0;
  s_preview_strobe         = false;
  s_ble_until_ms           = 0;
  s_ble_linked           = false;
  s_usb_active           = false;
  s_ble_unpaired         = false;
  s_ble_paired_waiting   = false;
  s_real_can_seen_boot   = false;
  s_car_vbat_can_seen    = false;
  s_last_vbat_sample_ms  = 0;
  s_quiet_since_ms       = 0;
  s_last_update_ms       = 0;
  gunkdong_led_service();
}

void gunkdong_led_get_config(GdLedConfig &out_cfg) {
  out_cfg = s_cfg;
}

void gunkdong_led_set_config(const GdLedConfig &cfg, bool save_nvs) {
  s_cfg = cfg;
  sanitize_cfg(s_cfg);
  if ((s_cfg.idle_style & GD_LED_MAIN_TXRX_OFF_BIT) != 0U) {
    s_ble_until_ms           = 0U;
    s_txrx_until_ms          = 0U;
    s_txrx_cooldown_until_ms = 0U;
  }
  if (save_nvs) {
    save_cfg_nvs();
  }
  s_last_update_ms = 0;
  gunkdong_led_service();
}

void gunkdong_led_reset_defaults(bool save_nvs) {
  set_default_cfg(s_cfg);
  if (save_nvs) {
    save_cfg_nvs();
  }
  s_last_update_ms = 0;
  gunkdong_led_service();
}

void gunkdong_led_factory_reset() {
  set_default_cfg(s_cfg);
  s_cfg.led_enabled        = 1U;
  s_cfg.brightness_pct     = 100U;
  s_cfg.idle_style         = GD_LED_STYLE_STATIC_BIT; // Static idle, BT LED ON, FLASH TX + RX
  s_cfg.blink_with_comfort = 0U;                      // Blink w/ Comfort OFF
  s_ble_until_ms           = 0U;
  s_txrx_until_ms          = 0U;
  s_txrx_cooldown_until_ms = 0U;
  s_preview_until_ms       = 0U;
  s_preview_strobe         = false;
  save_cfg_nvs();
}

void gunkdong_led_set_factory_reset_override(uint8_t mode, bool phase_on) {
  if (mode == 0U) {
    if (s_freset_override_mode != 0U) {
      s_freset_override_mode  = 0U;
      s_freset_override_phase = 0xFFU;
      s_cur_r                 = 255U;
      s_cur_g                 = 255U;
      s_cur_b                 = 255U;
      s_cur_ble15_duty        = 0xFFFFFFFFUL;
      s_last_update_ms        = 0U;
      gunkdong_led_service();
    }
    return;
  }

  const uint8_t ph = phase_on ? 1U : 0U;
  if (s_freset_override_mode == mode && s_freset_override_phase == ph) {
    return;
  }
  s_freset_override_mode  = mode;
  s_freset_override_phase = ph;

  if (mode == 1U) {
    // Unmuted fast Amber countdown warning on GPIO8 + GPIO15 (bypasses Main LED OFF & brightness)
    const uint8_t r = phase_on ? 255U : 0U;
    const uint8_t g = phase_on ? 140U : 0U;
    s_cur_r = r;
    s_cur_g = g;
    s_cur_b = 0U;
    s_logical_rgb = phase_on ? 0xFF8C00UL : 0x000000UL;
    gd_rgb_led_write_capped(PIN_STATUS_RGB, r, g, 0U);
    s_cur_ble15_duty = phase_on ? 255UL : 0UL;
    (void)gd_ble15_ledc_write_capped(PIN_BLE_STATUS_LED, s_cur_ble15_duty);
  } else if (mode == 2U) {
    // Factory Reset Complete — bright Green at full visibility ("Release BOOT Button")
    const uint8_t g = phase_on ? 255U : 0U;
    const uint8_t b = phase_on ? 24U  : 0U;
    s_cur_r = 0U;
    s_cur_g = g;
    s_cur_b = b;
    s_logical_rgb = phase_on ? 0x00FF18UL : 0x000000UL;
    gd_rgb_led_write_capped(PIN_STATUS_RGB, 0U, g, b);
    s_cur_ble15_duty = phase_on ? 255UL : 0UL;
    (void)gd_ble15_ledc_write_capped(PIN_BLE_STATUS_LED, s_cur_ble15_duty);
  } else {
    // Pre-restart blanking once GPIO9 is confirmed HIGH
    s_cur_r = 0U;
    s_cur_g = 0U;
    s_cur_b = 0U;
    s_logical_rgb = 0U;
    gd_rgb_led_write_capped(PIN_STATUS_RGB, 0U, 0U, 0U);
    s_cur_ble15_duty = 0UL;
    (void)gd_ble15_ledc_write_capped(PIN_BLE_STATUS_LED, 0U);
  }
}

void gunkdong_led_set_preview(uint32_t rgb24, uint16_t hold_ms) {
  if (hold_ms == 0U) {
    s_preview_until_ms = 0U;
    s_preview_strobe   = false;
  } else {
    const uint32_t now = millis();
    s_preview_strobe   = ((rgb24 & 0x80000000UL) != 0U);
    s_preview_rgb      = rgb24 & 0x00FFFFFFUL;
    s_preview_start_ms = now;
    uint32_t until     = now + hold_ms;
    s_preview_until_ms = (until == 0U) ? 1U : until;
    s_last_update_ms   = 0U;
  }
}

void gunkdong_led_set_active_mode(GdActiveMode mode) {
  s_mode = mode;
}

void gunkdong_led_set_host_linked(bool linked) {
  s_host_linked = linked;
}

void gunkdong_led_set_bus_awake(bool awake) {
  s_bus_awake = awake;
}

void gunkdong_led_set_powerloss_hold(bool holding) {
  s_powerloss_hold = holding;
}

void gunkdong_led_set_comfort_flash_phase(bool phase_on) {
  s_comfort_phase_on = phase_on;
}

void gunkdong_led_set_hvwu(bool active) {
  s_hvwu_active = active;
  if (active && s_cfg.led_enabled != 0U) {
    apply_hw_rgb(0xFF9600UL, static_cast<float>(s_cfg.brightness_pct) / 100.0f);
  }
}

void gunkdong_led_note_can_seen() {
  s_real_can_seen_boot = true;
}

void gunkdong_led_pulse_tx() {
  if ((s_cfg.idle_style & GD_LED_MAIN_TXRX_OFF_BIT) == 0U) {
    trigger_txrx_strobe();
  }
}

void gunkdong_led_pulse_rx() {
  // Never fire pulse_rx() on unrequested background car CAN broadcasts in passive GD_MODE_IDLE
  if (s_mode == GD_MODE_IDLE) {
    return;
  }
  if ((s_cfg.idle_style & (GD_LED_MAIN_TXRX_OFF_BIT | GD_LED_TXRX_TX_ONLY_BIT)) == 0U) {
    trigger_txrx_strobe();
  }
}

void gunkdong_led_pulse_can() {
  s_real_can_seen_boot = true;
  gunkdong_led_pulse_tx();
}

void gunkdong_led_pulse_kline() {
  uint32_t until = millis() + 45U;
  s_kline_until_ms = (until == 0U) ? 1U : until;
  gunkdong_led_pulse_tx();
}

void gunkdong_led_pulse_ble() {
  const uint32_t now = millis();
  if ((uint32_t)(now - s_ble15_last_flicker_ms) >= 75U) {
    s_ble15_last_flicker_ms = now;
    uint32_t f_until = now + 30U;
    s_ble15_flicker_until = (f_until == 0U) ? 1U : f_until;
  }
}

void gunkdong_led_set_ble_unpaired(bool unpaired_waiting) {
  s_ble_unpaired = unpaired_waiting;
}

void gunkdong_led_set_ble_paired_waiting(bool paired_waiting) {
  s_ble_paired_waiting = paired_waiting;
}

void gunkdong_led_set_ble_advertising(bool radio_advertising) {
  s_ble_advertising = radio_advertising;
}

void gunkdong_led_set_ble_state(bool any_ble_client_connected, bool usb_active) {
  if (any_ble_client_connected && !s_prev_ble_linked) {
    const uint32_t until = millis() + 800UL;
    s_ble_handshake_quiet_until_ms = (until != 0U) ? until : 1U;
  }
  s_prev_ble_linked = any_ble_client_connected;
  s_ble_linked = any_ble_client_connected;
  s_usb_active = usb_active;
}

void gunkdong_led_pulse_error(uint32_t hold_ms) {
  uint32_t until = millis() + hold_ms;
  s_err_until_ms = (until == 0U) ? 1U : until;
}

uint32_t gunkdong_led_get_current_rgb() {
  return s_logical_rgb;
}

void gunkdong_led_service() {
  if (s_freset_override_mode != 0U) {
    return;
  }
  const uint32_t now15 = millis();
  {
    const bool car_parked_sleep = s_car_vbat_can_seen && !s_bus_awake && !s_host_linked &&
                                  !s_ble_linked && s_quiet_since_ms != 0U &&
                                  ((uint32_t)(now15 - s_quiet_since_ms) >= kParkedSleepDelayMs);
    bool led15_on = false;
    const bool pin15_enabled = ((s_cfg.idle_style & GD_LED_BLE_PIN15_OFF_BIT) == 0U);
    if (pin15_enabled && !s_usb_active && !car_parked_sleep) {
      if (s_ble_linked) {
        led15_on = !time_before(now15, s_ble15_flicker_until);
      } else if (s_ble_advertising) {
        if (s_ble_unpaired) {
          led15_on = ((now15 % 1000UL) < 500UL); // 1 Hz blink: unpaired & advertising
        } else {
          const uint32_t ph = now15 % 1400UL;    // Double-blip: paired & advertising
          led15_on = (ph < 75UL) || (ph >= 170UL && ph < 245UL);
        }
      }
    }
    apply_ble15_pwm(led15_on ? compute_ble15_pwm_duty(s_cfg.brightness_pct) : 0U);
  }

  const uint32_t now = millis();
  const bool ble_adv_idle = !s_ble_linked && !s_usb_active &&
                            (s_ble_advertising || s_ble_unpaired || s_ble_paired_waiting);
  const bool ble_hs_quiet = s_ble_linked && !s_usb_active &&
                            time_before(now, s_ble_handshake_quiet_until_ms);
  const bool preview_or_strobe = time_before(now, s_preview_until_ms) ||
                                 time_before(now, s_txrx_until_ms) ||
                                 time_before(now, s_txrx_cooldown_until_ms);
  s_low_rmt_noise_mode = (ble_adv_idle && !preview_or_strobe) || ble_hs_quiet;
  const uint32_t frame_pace_ms = ble_hs_quiet ? 100U : (preview_or_strobe ? 8U : (s_low_rmt_noise_mode ? 100U : 16U));
  if ((uint32_t)(now - s_last_update_ms) < frame_pace_ms) {
    return; // <= 10 Hz (100 ms) while advertising/handshaking so 2.7 ms RMT transfers stay out of BLE events
  }
  s_last_update_ms = now;

  // Latch parked-car eligibility only if OBD Pin 16 VBAT (>= 9.0V) was active alongside real CAN traffic
  if ((s_real_can_seen_boot || !s_host_linked) && !s_car_vbat_can_seen &&
      (s_last_vbat_sample_ms == 0U || (uint32_t)(now - s_last_vbat_sample_ms) >= kVbatSamplePeriodMs)) {
    s_last_vbat_sample_ms = (now != 0U) ? now : 1U;
    if (sample_obd_vbat_mv() >= kParkedVbatMinMv) {
      s_car_vbat_can_seen = true;
    }
  }

  const bool main_ble_off   = ((s_cfg.idle_style & GD_LED_MAIN_BLE_OFF_BIT) != 0U);
  const bool ble_ctx        = s_ble_linked && !s_usb_active;
  const bool unpaired_glow  = !main_ble_off && s_ble_unpaired && !s_usb_active && !s_ble_linked;
  const bool paired_waiting = s_ble_paired_waiting && !s_usb_active && !s_ble_linked;
  const bool no_host_asleep = !s_bus_awake && !s_host_linked && !ble_ctx && !s_usb_active && (s_mode == GD_MODE_IDLE);
  if (!no_host_asleep) {
    s_quiet_since_ms = 0U;
  } else if (s_quiet_since_ms == 0U) {
    s_quiet_since_ms = (now != 0U) ? now : 1U;
  }
  const bool parked_car_sleep =
      s_car_vbat_can_seen && no_host_asleep &&
      (s_quiet_since_ms != 0U) && ((uint32_t)(now - s_quiet_since_ms) >= kParkedSleepDelayMs);

  // Live H/S/V slider preview (with 0x80000000 strobe mode: 32 ms flash / 48 ms idle_rgb)
  if (time_before(now, s_preview_until_ms)) {
    const float g = static_cast<float>(s_cfg.brightness_pct) / 100.0f;
    const float eff_g = (g < 0.15f) ? 0.15f : g;
    if (s_preview_strobe) {
      const uint32_t phase_ms = (uint32_t)(now - s_preview_start_ms) % 80UL;
      if (phase_ms < 32UL) {
        apply_hw_rgb(s_preview_rgb, min(1.0f, eff_g * 1.15f));
      } else {
        apply_hw_rgb(s_cfg.idle_rgb, eff_g);
      }
    } else {
      apply_hw_rgb(s_preview_rgb, eff_g);
    }
    return;
  }

  // Power-Loss Session-Hold Beacon ALWAYS alerts technician (alternating Cobalt/Amber @ ~2.5 Hz)
  if (s_powerloss_hold) {
    const bool phase = ((now / 200UL) & 1UL) != 0UL;
    apply_hw_rgb(phase ? 0x0066FFUL : 0xFF9600UL, 0.55f);
    return;
  }

  if (s_cfg.led_enabled == 0U) {
    apply_hw_rgb(0x000000UL, 0.0f);
    return;
  }

  // Enter 0x000000 0 mA sleep strictly after >= 90 s asleep on a real >= 9.0V car bus with no host.
  if (parked_car_sleep) {
    apply_hw_rgb(0x000000UL, 0.0f);
    return;
  }
  (void)paired_waiting;

  // Unpaired with BLE on and no host (suppressed when Main LED BLE Status == OFF): smooth breathing Blue
  if (unpaired_glow && !s_hvwu_active && !time_before(now, s_err_until_ms)) {
    const float bg = static_cast<float>(s_cfg.brightness_pct) / 100.0f;
    const float ph = (static_cast<float>(now % 2800UL) / 2800.0f) * 6.2831853f;
    const float wv = 0.5f - 0.5f * cosf(ph);
    const uint32_t blue_col = (s_cfg.proto_rgb[1] != 0U) ? s_cfg.proto_rgb[1] : 0x0088FFUL;
    apply_hw_rgb(blue_col, bg * (0.20f + 0.80f * wv));
    return;
  }

  const float base_gain = static_cast<float>(s_cfg.brightness_pct) / 100.0f;

  // 1:1 Comfort Blinker Amber sync when enabled
  if (s_cfg.blink_with_comfort != 0U && s_comfort_phase_on) {
    apply_hw_rgb(0xFF9600UL, min(1.0f, base_gain * 1.25f));
    return;
  }

  if (s_hvwu_active) {
    apply_hw_rgb(0xFF9600UL, base_gain);
    return;
  }
  if (time_before(now, s_err_until_ms)) {
    apply_hw_rgb(0xFF2020UL, min(1.0f, base_gain * 1.2f));
    return;
  }

  // Idle state: PULSING (smooth 60 Hz sine breathe, 3.2 s period) vs STATIC
  auto idle_gain = [&]() -> float {
    if ((s_cfg.idle_style & GD_LED_STYLE_STATIC_BIT) == 0U) {
      const float phase = (static_cast<float>(now % 3200UL) / 3200.0f) * 6.2831853f;
      const float wave  = 0.5f - 0.5f * cosf(phase); // 0..1 smooth cosine bell
      return base_gain * (0.22f + 0.78f * wave);
    }
    return base_gain;
  };

  // Universal 28 ms ON / 28 ms cooldown TX/RX strobe across ALL active modes & autonomous TX
  if ((s_cfg.idle_style & GD_LED_MAIN_TXRX_OFF_BIT) == 0U &&
      time_before(now, s_txrx_until_ms)) {
    const uint32_t strobe_rgb = (s_cfg.txrx_rgb != 0U) ? s_cfg.txrx_rgb : 0x00C8FFUL;
    s_hw_strobe_boost_active = true;
    apply_hw_rgb(strobe_rgb, min(1.0f, base_gain));
    s_hw_strobe_boost_active = false;
    return;
  }

  // Wireless BLE context (COBS BLE handheld or BLE ELM327 phone, USB-C idle)
  const bool ble_mode = (s_mode == GD_PROTO_COBS_BLE) ||
                        (!s_usb_active && s_mode == GD_PROTO_ELM327) ||
                        (ble_ctx && (s_mode == GD_MODE_IDLE || s_mode == GD_PROTO_ELM327 ||
                                     s_mode == GD_PROTO_PASSTHROUGH));
  if (ble_mode) {
    if ((s_cfg.idle_style & GD_LED_BLE_ALWAYS_BLUE_BIT) != 0U || s_mode == GD_PROTO_COBS_BLE) {
      apply_hw_rgb(s_cfg.proto_rgb[1], base_gain);
    } else if (s_mode == GD_PROTO_ELM327) {
      apply_hw_rgb(s_cfg.proto_rgb[4], base_gain);
    } else if (s_mode == GD_PROTO_PASSTHROUGH) {
      apply_hw_rgb(s_cfg.proto_rgb[7], base_gain);
    } else {
      apply_hw_rgb(s_cfg.idle_rgb, idle_gain());
    }
    return;
  }

  // Active wired protocol color vs Idle color
  if (s_mode >= GD_PROTO_COBS_USB && s_mode <= GD_PROTO_PASSTHROUGH) {
    const uint32_t col = s_cfg.proto_rgb[static_cast<uint8_t>(s_mode) - 1U];
    apply_hw_rgb(col, base_gain);
    return;
  }

  apply_hw_rgb(s_cfg.idle_rgb, idle_gain());
}
