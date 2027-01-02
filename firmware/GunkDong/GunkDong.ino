#include <esp_system.h>
/*
 * ============================================================================
 *  GunkDong(TM) v2.0 - Dual-CAN (P-Bus + SW-CAN I-Bus), Dual K-Line, BLE 5.0,
 *  SAE J2534-1/2, Black-Box Power-Loss Session-Hold & Autonomous 9440 Modem
 * ============================================================================
 *  Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 *  All Commercial Rights Reserved.
 *  Firmware License: PolyForm Noncommercial License 1.0.0 (see LICENSE.md)
 *
 *  ARDUINO CLI / IDE 2.x TARGET SETTINGS:
 *    - FQBN : esp32:esp32:esp32c6:CDCOnBoot=enabled,PartitionScheme=huge_app
 *
 *  MULTI-PROTOCOL DISPATCHER (GdActiveMode):
 *    - GD_MODE_IDLE         : Passive 0x00 TX classifier + Autonomous 9440
 *    - GD_PROTO_COBS_USB    : Native GunkDiag COBS over USB-C CDC
 *    - GD_PROTO_COBS_BLE    : Native GunkDiag COBS over BLE 5.0 (2M PHY, 517 MTU)
 *    - GD_PROTO_J2534       : SAE J2534-1 (04.04) + GM J2534-2 Binary RPC [0xA5, 0x5A]
 *    - GD_PROTO_SLCAN       : Lawicel SLCAN ASCII
 *    - GD_PROTO_ELM327      : ELM327 v1.4b + STN1170 (USB or Mobile ELM-BLE 0xFFF0)
 *    - GD_PROTO_GVRET       : SavvyCAN Dual-Bus GVRET Binary [0xE7, 0xE7]
 *    - GD_PROTO_KLINE       : Active ISO 9141-2 / ISO 14230 K-Line (Pin 7 / Pin 8)
 *    - GD_PROTO_PASSTHROUGH : Active Raw CAN Bus Passthrough Streaming
 * ============================================================================
 */

#include <Arduino.h>
#include "soc/usb_serial_jtag_reg.h"
#include "gunkdong_stage_partition.h"
#include "esp_log.h"

#if !defined(CONFIG_IDF_TARGET_ESP32C6)
  #error "Select Board: ESP32C6 Dev Module in Arduino IDE Tools menu"
#endif

#if !ARDUINO_USB_CDC_ON_BOOT
  #error "Enable Tools -> USB CDC On Boot: Enabled in Arduino IDE"
#endif

#include "gunkdong_pins.h"
#include "gunkdong_attest.h"
#include "gunkdong_led.h"
#include "gunkdong_twai.h"
#include "gunkdong_isotp.h"
#include "gunkdong_kline.h"
#include "gunkdong_cobs_proto.h"
#include "gunkdong_proto_cobs.h"
#include "gunkdong_proto_elm.h"
#include "gunkdong_proto_gvret.h"
#include "gunkdong_proto_slcan.h"
#include "gunkdong_j2534.h"
#include "gunkdong_ble.h"
#include "gunkdong_vehicle.h"
#include "gunkdong_powerloss.h"
#include "gunkdong_autonomous.h"
#include "gd_blkx_c6.h"
#include "gunkdong_fw_ota.h"

namespace {

enum HostProtocol : uint8_t {
  PROTO_IDLE_DETECT = 0,
  PROTO_COBS_NATIVE,
  PROTO_J2534_RPC,
  PROTO_ELM327_STN,
  PROTO_GVRET_BINARY,
  PROTO_SLCAN_ASCII,
};

static constexpr uint32_t USB_ASCII_IDLE_TIMEOUT_MS = 15000UL;
static constexpr uint32_t USB_SOF_LIVE_TIMEOUT_MS   = 250UL;

HostProtocol  s_usb_proto             = PROTO_IDLE_DETECT;
bool          s_was_usb_connected     = false;
uint32_t      s_usb_drop_since_ms     = 0;
uint32_t      s_last_usb_rx_ms        = 0;
volatile bool s_usb_bus_reset_flag    = false;

uint16_t      s_last_sof_frame        = 0U;
uint32_t      s_last_sof_advance_ms   = 0U;
bool          s_usb_sof_live          = false;
bool          s_usb_dtr_live          = false;
bool          s_usb_rx_since_dtr      = false;
bool          s_usb_session_claimed   = false;
bool          s_was_usb_dtr_live      = false;
bool          s_usb_saw_dtr_session   = false;

void poll_usb_sof_and_dtr(uint32_t now_ms) {
  const uint32_t nz_now = (now_ms != 0U) ? now_ms : 1U;
  const uint16_t cur_sof = (uint16_t)(REG_READ(USB_SERIAL_JTAG_FRAM_NUM_REG) & 0x7FFU);
  if (cur_sof != s_last_sof_frame) {
    s_last_sof_frame      = cur_sof;
    s_last_sof_advance_ms = nz_now;
  }
  s_usb_sof_live = (s_last_sof_advance_ms != 0U) &&
                   ((uint32_t)(now_ms - s_last_sof_advance_ms) <= USB_SOF_LIVE_TIMEOUT_MS);
  const bool dtr_hw = (REG_READ(USB_SERIAL_JTAG_CHIP_RST_REG) & USB_SERIAL_JTAG_DTR) != 0U;
  s_usb_dtr_live = s_usb_sof_live && dtr_hw;
  if (!s_usb_dtr_live) {
    s_usb_rx_since_dtr = false;
  }
  s_usb_session_claimed = s_usb_dtr_live && s_usb_rx_since_dtr;
}

void on_usb_cdc_event(void *handler_args, esp_event_base_t base, int32_t id, void *event_data) {
  (void)handler_args;
  (void)base;
  (void)event_data;
  if (id == ARDUINO_HW_CDC_BUS_RESET_EVENT) {
    s_usb_bus_reset_flag = true;
  }
}

uint8_t  s_detect_buf[280];
size_t   s_detect_len = 0;
uint32_t s_detect_first_ms = 0;
volatile uint32_t s_loop_max_us = 0;

// 3.0-second hardware BOOT button (GPIO9) Factory Reset state
static constexpr uint32_t FRESET_BOOT_ARM_HIGH_MS = 500UL;
static constexpr uint32_t FRESET_WARN_START_MS    = 500UL;
static constexpr uint32_t FRESET_TRIGGER_HOLD_MS  = 3000UL;
static constexpr uint32_t FRESET_RELEASE_HIGH_MS  = 60UL;

bool     s_freset_armed              = false;
uint32_t s_freset_boot_high_since_ms = 0U;
uint32_t s_freset_hold_since_ms      = 0U;
bool     s_freset_led_overridden     = false;

void service_factory_reset_button() {
  const uint32_t now_ms = millis();
  const uint32_t nz_now = (now_ms != 0U) ? now_ms : 1U;
  const int btn_level = digitalRead(PIN_FACTORY_RESET_BTN);

  // Boot-Arming Guard: require continuous HIGH for >= 500 ms after boot before arming
  if (!s_freset_armed) {
    if (btn_level == HIGH) {
      if (s_freset_boot_high_since_ms == 0U) {
        s_freset_boot_high_since_ms = nz_now;
      } else if ((uint32_t)(now_ms - s_freset_boot_high_since_ms) >= FRESET_BOOT_ARM_HIGH_MS) {
        s_freset_armed = true;
      }
    } else {
      s_freset_boot_high_since_ms = 0U;
    }
    return;
  }

  if (btn_level == HIGH) {
    // Released before 3000 ms -> check for < 400 ms short tap (60s BLE pairing window + wake),
    // otherwise cancel cleanly and restore normal LED state (zero NVS changes).
    if (s_freset_hold_since_ms != 0U) {
      const uint32_t tap_ms = (uint32_t)(now_ms - s_freset_hold_since_ms);
      s_freset_hold_since_ms = 0U;
      if (tap_ms >= 20UL && tap_ms < 400UL) {
        gunkdong_ble_on_boot_button_tap();
      }
    }
    if (s_freset_led_overridden) {
      s_freset_led_overridden = false;
      gunkdong_led_set_factory_reset_override(0U, false);
    }
    return;
  }

  // Active-LOW button held down
  if (s_freset_hold_since_ms == 0U) {
    s_freset_hold_since_ms = nz_now;
    return;
  }

  const uint32_t held_ms = (uint32_t)(now_ms - s_freset_hold_since_ms);
  if (held_ms < FRESET_WARN_START_MS) {
    return;
  }

  if (held_ms < FRESET_TRIGGER_HOLD_MS) {
    // 500 ms .. 3000 ms: fast unmuted Amber warning blink (100 ms ON / 100 ms OFF) on GPIO8 & GPIO15
    s_freset_led_overridden = true;
    const bool amber_on = (((held_ms - FRESET_WARN_START_MS) / 100UL) & 1UL) == 0UL;
    gunkdong_led_set_factory_reset_override(1U, amber_on);
    return;
  }

  // >= 3000 ms continuous hold: execute complete Factory Reset in RAM and NVS
  s_freset_led_overridden = true;
  gunkdong_autonomous_factory_reset();
  gunkdong_led_factory_reset();
  gunkdong_ble_factory_reset();
  gunkdong_vbat_factory_reset();

  // CRITICAL STRAPPING-PIN REBOOT GUARD:
  // GPIO9 is the ESP32-C6 ROM Download Mode strapping pin! NEVER call ESP.restart() while GPIO9
  // is still held LOW. Pulse bright full-visibility Green on GPIO8 ("Factory Reset Complete —
  // Release BOOT Button") until GPIO9 reads HIGH continuously for >= 60 ms, blank GPIO8, then reboot.
  uint32_t release_high_since_ms = 0U;
  while (true) {
    const uint32_t t_ms = millis();
    const bool green_on = ((t_ms / 110UL) % 4UL) != 3UL;
    gunkdong_led_set_factory_reset_override(2U, green_on);

    if (digitalRead(PIN_FACTORY_RESET_BTN) == HIGH) {
      if (release_high_since_ms == 0U) {
        release_high_since_ms = (t_ms != 0U) ? t_ms : 1U;
      } else if ((uint32_t)(t_ms - release_high_since_ms) >= FRESET_RELEASE_HIGH_MS) {
        break;
      }
    } else {
      release_high_since_ms = 0U;
    }
    delay(5);
  }

  gunkdong_led_set_factory_reset_override(3U, false);
  delay(40);
  ESP.restart();
}

} // namespace

bool gunkdong_is_usb_idle() {
  return !s_usb_session_claimed && (s_usb_proto == PROTO_IDLE_DETECT) && (s_detect_len == 0U);
}

bool gunkdong_is_usb_host_attached() {
  if (!s_usb_sof_live) {
    return false;
  }
  if (s_usb_session_claimed) {
    return true;
  }
  return (s_usb_proto != PROTO_IDLE_DETECT) && Serial.isConnected();
}

uint32_t gunkdong_take_loop_max_us() {
  const uint32_t v = s_loop_max_us;
  s_loop_max_us = 0U;
  return v;
}

GdActiveMode gunkdong_get_effective_mode() {
  if (gunkdong_kline_get_active_pin() != 0U) {
    return GD_PROTO_KLINE;
  }
  switch (s_usb_proto) {
    case PROTO_J2534_RPC:
      return GD_PROTO_J2534;
    case PROTO_SLCAN_ASCII:
      return GD_PROTO_SLCAN;
    case PROTO_ELM327_STN:
      return GD_PROTO_ELM327;
    case PROTO_GVRET_BINARY:
      return GD_PROTO_GVRET;
    case PROTO_COBS_NATIVE:
      return gunkdong_cobs_is_raw_streaming() ? GD_PROTO_PASSTHROUGH : GD_PROTO_COBS_USB;
    case PROTO_IDLE_DETECT:
    default:
      if (gunkdong_ble_is_cobs_active()) {
        return gunkdong_cobs_is_raw_streaming() ? GD_PROTO_PASSTHROUGH : GD_PROTO_COBS_BLE;
      }
      if (gunkdong_ble_is_elm_active()) {
        return GD_PROTO_ELM327;
      }
      return GD_MODE_IDLE;
  }
}

namespace {

uint32_t s_ble_wake_hold_ms = 0U;

void sync_mode_to_subsystems() {
  const GdActiveMode eff = gunkdong_get_effective_mode();
  const bool ble_handshaking = (s_ble_wake_hold_ms != 0U) &&
                               ((uint32_t)(millis() - s_ble_wake_hold_ms) < 3000UL);
  const bool keep_can_on = (eff != GD_MODE_IDLE) ||
                           ble_handshaking ||
                           gunkdong_powerloss_is_armed() ||
                           gdBlkxC6OwnsBus(CAN_BUS_PBUS) ||
                           gdBlkxC6OwnsBus(CAN_BUS_IBUS);
  gunkdong_twai_set_host_active(keep_can_on);
  gunkdong_led_set_active_mode(eff);
  gunkdong_led_set_host_linked(eff != GD_MODE_IDLE);
  gunkdong_autonomous_set_active_mode(eff);
}

void switch_usb_protocol(HostProtocol next_proto) {
  if (next_proto != PROTO_IDLE_DETECT && s_usb_dtr_live) {
    s_usb_rx_since_dtr    = true;
    s_usb_session_claimed = true;
  }
  if (s_usb_proto == next_proto) {
    return;
  }
  const HostProtocol prev_proto = s_usb_proto;
  if (prev_proto == PROTO_IDLE_DETECT && next_proto != PROTO_IDLE_DETECT) {
    // Audit 1.5: Force-disconnect any active BLE link and clear shared ISO-TP / BLE COBS streams
    // BEFORE processing the first USB frame.
    gunkdong_ble_force_disconnect();
    gunkdong_cobs_clear_ble_rx();
    gunkdong_cobs_disable_raw_stream();
    if (!gunkdong_powerloss_is_armed() &&
        !gdBlkxC6OwnsBus(CAN_BUS_PBUS) && !gdBlkxC6OwnsBus(CAN_BUS_IBUS)) {
      gunkdong_isotp_reset();
    }
  }
  s_usb_proto = next_proto;
  s_detect_len = 0;

  if (next_proto == PROTO_IDLE_DETECT) {
    gunkdong_elm_set_tx_sink(nullptr);
    if (!gunkdong_ble_is_cobs_active() && !gunkdong_powerloss_is_armed() &&
        !gdBlkxC6OwnsBus(CAN_BUS_PBUS) && !gdBlkxC6OwnsBus(CAN_BUS_IBUS)) {
      gunkdong_isotp_reset();
      gunkdong_cobs_reset();
      gunkdong_j2534_reset();
      gunkdong_gvret_reset();
      gunkdong_slcan_reset();
      gunkdong_kline_close();
      gunkdong_twai_reconfig(CAN_BUS_PBUS, PBUS_DEFAULT_BITRATE, false, true);
      gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, true);
    }
  } else if (next_proto == PROTO_ELM327_STN) {
    gunkdong_elm_set_tx_sink(nullptr); // Route ELM output to USB Serial
  }
  sync_mode_to_subsystems();
}

// ---- Synthetic 2006 Saab 9-3 CAN-Storm & Virtual 03_CIM HIL Engine (0 external TWAI TX) ----
bool       s_hil_storm_active       = false;
uint32_t   s_hil_storm_fps          = 0UL;
int64_t    s_hil_storm_end_us       = 0LL;
int64_t    s_hil_storm_last_us      = 0LL;
uint64_t   s_hil_storm_accum        = 0ULL;
uint32_t   s_hil_storm_injected     = 0UL;
uint32_t   s_hil_storm_seq          = 0UL;
uint32_t   s_hil_storm_base_notifs  = 0UL;
uint32_t   s_hil_storm_base_drops   = 0UL;
uint32_t   s_hil_storm_virt_tx_cnt  = 0UL;

struct HilPendingCanReply {
  bool       valid;
  int64_t    due_us;
  GunkCanMsg msg;
};
HilPendingCanReply s_hil_reply_q[8] = {};
bool               s_hil_vin_mf_pending = false;

void dispatch_incoming_can_msg(const GunkCanMsg &msg);

void enqueue_hil_can_reply(uint8_t bus, uint32_t id, const uint8_t d[8], uint32_t delay_us) {
  const int64_t now_us = esp_timer_get_time();
  GunkCanMsg m = {};
  m.bus          = bus;
  m.extd         = false;
  m.rtr          = false;
  m.dlc          = 8U;
  m.id           = id;
  m.timestamp_us = (uint32_t)(now_us + (int64_t)delay_us);
  memcpy(m.data, d, 8U);
  if (delay_us == 0UL) {
    gunkdong_twai_hil_inject_rx(m);
    return;
  }
  for (uint8_t i = 0U; i < 8U; ++i) {
    if (!s_hil_reply_q[i].valid) {
      s_hil_reply_q[i].valid  = true;
      s_hil_reply_q[i].due_us = now_us + (int64_t)delay_us;
      s_hil_reply_q[i].msg    = m;
      return;
    }
  }
}

void on_hil_storm_virtual_can_tx(uint8_t bus, uint32_t id, bool extd, bool rtr,
                                 const uint8_t *data, uint8_t dlc) {
  s_hil_storm_virt_tx_cnt++;
  if (extd || rtr || data == nullptr || dlc < 2U) return;
  // Virtual 2006 Saab 9-3 03_CIM (0x245 -> 0x645 on P-Bus) for $1A / $27 / $3E & FAST_CAR_SCAN verification during storm
  if (bus == CAN_BUS_PBUS && id == 0x245U) {
    const uint8_t pci = data[0];
    if ((pci & 0xF0U) == 0x30U && s_hil_vin_mf_pending) {
      s_hil_vin_mf_pending = false;
      const uint8_t cf1[8] = {0x21U, 'H', '4', '9', 'Y', '2', '6', '1'};
      const uint8_t cf2[8] = {0x22U, '1', '2', '3', '4', '5', '6', 0x00U};
      enqueue_hil_can_reply(CAN_BUS_PBUS, 0x645U, cf1, 0UL);
      enqueue_hil_can_reply(CAN_BUS_PBUS, 0x645U, cf2, 0UL);
      return;
    }
    if ((pci & 0xF0U) == 0x00U) {
      const uint8_t sflen = (uint8_t)(pci & 0x0FU);
      if (sflen == 0U || (1U + sflen) > dlc) return;
      const uint8_t sid = data[1];
      if (sid == 0x1AU && sflen >= 2U) {
        const uint8_t did = data[2];
        if (did == 0x90U) {
          // 17-char VIN "YS3FH49Y261123456" -> 19-byte GMLAN payload [5A 90 + 17 chars]
          s_hil_vin_mf_pending = true;
          const uint8_t ff[8] = {0x10U, 0x13U, 0x5AU, 0x90U, 'Y', 'S', '3', 'F'};
          enqueue_hil_can_reply(CAN_BUS_PBUS, 0x645U, ff, 0UL);
        } else if (did == 0xC1U || did == 0xCBU) {
          // 12842079 = 0x00C3F45F
          const uint8_t sf[8] = {0x06U, 0x5AU, did, 0x00U, 0xC3U, 0xF4U, 0x5FU, 0x00U};
          enqueue_hil_can_reply(CAN_BUS_PBUS, 0x645U, sf, 0UL);
        } else if (did == 0xF7U || did == 0xF8U) {
          const uint8_t nrc[8] = {0x03U, 0x7FU, 0x1AU, 0x31U, 0x00U, 0x00U, 0x00U, 0x00U};
          enqueue_hil_can_reply(CAN_BUS_PBUS, 0x645U, nrc, 0UL);
        } else {
          const uint8_t sf[8] = {0x04U, 0x5AU, did, 0x01U, 0x00U, 0x00U, 0x00U, 0x00U};
          enqueue_hil_can_reply(CAN_BUS_PBUS, 0x645U, sf, 0UL);
        }
      } else if (sid == 0x27U && sflen >= 2U) {
        const uint8_t sub = data[2];
        if ((sub & 0x01U) == 0x01U) {
          const uint8_t sf[8] = {0x04U, 0x67U, sub, 0x12U, 0x34U, 0x00U, 0x00U, 0x00U};
          enqueue_hil_can_reply(CAN_BUS_PBUS, 0x645U, sf, 0UL);
        } else if (sflen >= 4U && data[3] == 0xDBU && data[4] == 0x24U) {
          const uint8_t sf[8] = {0x02U, 0x67U, sub, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};
          enqueue_hil_can_reply(CAN_BUS_PBUS, 0x645U, sf, 0UL);
        } else {
          const uint8_t nrc[8] = {0x03U, 0x7FU, 0x27U, 0x35U, 0x00U, 0x00U, 0x00U, 0x00U};
          enqueue_hil_can_reply(CAN_BUS_PBUS, 0x645U, nrc, 0UL);
        }
      } else if (sid == 0x3EU) {
        const uint8_t sf[8] = {0x01U, 0x7EU, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U, 0x00U};
        enqueue_hil_can_reply(CAN_BUS_PBUS, 0x645U, sf, 0UL);
      }
    }
  }
}

void stop_hil_can_storm() {
  s_hil_storm_active      = false;
  s_hil_storm_fps         = 0UL;
  s_hil_vin_mf_pending    = false;
  for (uint8_t i = 0U; i < 8U; ++i) { s_hil_reply_q[i].valid = false; }
  gunkdong_twai_set_hil_storm_mode(false, nullptr);
}

bool try_handle_hiltest_ascii(const char *trim) {
  if (strncmp(trim, "hiltest ", 8) != 0 && strcmp(trim, "hiltest") != 0) {
    return false;
  }
  const char *arg = (strlen(trim) > 8U) ? (trim + 8) : "";
  while (*arg == ' ') ++arg;

  if (strncmp(arg, "can_storm_stat", 14) == 0) {
    const uint32_t cur_notifs = gunkdong_ble_get_cobs_notif_count();
    const uint32_t cur_drops  = gunkdong_cobs_get_raw_drop_count();
    const uint32_t ptx        = gunkdong_twai_get_tx_count(CAN_BUS_PBUS);
    const uint32_t itx        = gunkdong_twai_get_tx_count(CAN_BUS_IBUS);
    const uint32_t ktx        = gunkdong_kline_get_tx_count();
    const uint32_t hvwu       = gunkdong_swcan_get_hvwu_pulse_count();
    GunkDongTelemetryRsp tel  = {};
    gunkdong_vehicle_fill_telemetry(tel);
    Serial.printf("[HIL_CAN_STORM_STAT] active=%u fps=%lu injected=%lu virt_tx=%lu "
                  "c6_can_tx=%lu c6_kline_tx=%lu c6_hvwu_pulses=%lu pbus_active=%u ibus_active=%u vbat_mv=%u "
                  "pbus_rx=%lu ibus_rx=%lu ble_notifs=%lu storm_notifs=%lu "
                  "raw_drops=%lu storm_drops=%lu stream_raw=%u ble_cobs=%u usb_claimed=%u\r\n",
                  s_hil_storm_active ? 1U : 0U,
                  (unsigned long)s_hil_storm_fps,
                  (unsigned long)s_hil_storm_injected,
                  (unsigned long)s_hil_storm_virt_tx_cnt,
                  (unsigned long)(s_hil_storm_virt_tx_cnt + ptx + itx),
                  (unsigned long)ktx,
                  (unsigned long)hvwu,
                  (unsigned)tel.pbus_active,
                  (unsigned)tel.ibus_active,
                  (unsigned)tel.vbat_mv,
                  (unsigned long)gunkdong_twai_get_rx_count(CAN_BUS_PBUS),
                  (unsigned long)gunkdong_twai_get_rx_count(CAN_BUS_IBUS),
                  (unsigned long)cur_notifs,
                  (unsigned long)(cur_notifs - s_hil_storm_base_notifs),
                  (unsigned long)cur_drops,
                  (unsigned long)(cur_drops - s_hil_storm_base_drops),
                  gunkdong_cobs_is_raw_streaming() ? 1U : 0U,
                  gunkdong_ble_is_cobs_connected() ? 1U : 0U,
                  s_usb_session_claimed ? 1U : 0U);
    return true;
  }

  if (strncmp(arg, "parked_car", 10) == 0) {
    unsigned long dur_ms = 25000UL;
    (void)sscanf(arg + 10, "%lu", &dur_ms);
    if (dur_ms == 0UL) {
      stop_hil_can_storm();
      Serial.println("[HIL_PARKED_CAR] stopped=1");
      return true;
    }
    if (dur_ms > 180000UL) dur_ms = 180000UL;
    const int64_t now_us    = esp_timer_get_time();
    s_hil_storm_fps         = 0UL; // 0 FPS: VBAT=12.6V with pbus_active=0 & ibus_active=0!
    s_hil_storm_end_us      = now_us + (int64_t)dur_ms * 1000LL;
    s_hil_storm_last_us     = now_us;
    s_hil_storm_accum       = 0ULL;
    s_hil_storm_injected    = 0UL;
    s_hil_storm_virt_tx_cnt = 0UL;
    s_hil_storm_base_notifs = gunkdong_ble_get_cobs_notif_count();
    s_hil_storm_base_drops  = gunkdong_cobs_get_raw_drop_count();
    s_hil_vin_mf_pending    = false;
    for (uint8_t i = 0U; i < 8U; ++i) { s_hil_reply_q[i].valid = false; }
    gunkdong_twai_reset_bus_counters();
    gunkdong_vehicle_reset_bus_activity();
    gunkdong_cobs_reset_pik_state();
    s_hil_storm_base_drops  = 0UL;
    gunkdong_twai_set_hil_storm_mode(true, on_hil_storm_virtual_can_tx);
    s_hil_storm_active      = true;
    Serial.printf("[HIL_PARKED_CAR] started vbat_mv=12600 fps=0 ms=%lu pbus_active=0\r\n",
                  (unsigned long)dur_ms);
    return true;
  }

  if (strncmp(arg, "can_storm", 9) == 0) {
    unsigned long fps = 0UL, dur_ms = 0UL;
    const int n = sscanf(arg + 9, "%lu %lu", &fps, &dur_ms);
    if (n < 2 || fps == 0UL || dur_ms == 0UL) {
      stop_hil_can_storm();
      Serial.printf("[HIL_CAN_STORM] stopped injected=%lu\r\n", (unsigned long)s_hil_storm_injected);
      return true;
    }
    if (fps > 4000UL) fps = 4000UL;
    if (dur_ms > 120000UL) dur_ms = 120000UL;
    const int64_t now_us = esp_timer_get_time();
    s_hil_storm_fps         = (uint32_t)fps;
    s_hil_storm_end_us      = now_us + (int64_t)dur_ms * 1000LL;
    s_hil_storm_last_us     = now_us;
    s_hil_storm_accum       = 0ULL;
    s_hil_storm_injected    = 0UL;
    s_hil_storm_virt_tx_cnt = 0UL;
    s_hil_storm_base_notifs = gunkdong_ble_get_cobs_notif_count();
    s_hil_storm_base_drops  = gunkdong_cobs_get_raw_drop_count();
    s_hil_vin_mf_pending    = false;
    for (uint8_t i = 0U; i < 8U; ++i) { s_hil_reply_q[i].valid = false; }
    gunkdong_twai_set_hil_storm_mode(true, on_hil_storm_virtual_can_tx);
    s_hil_storm_active      = true;
    Serial.printf("[HIL_CAN_STORM] started fps=%lu ms=%lu ext_twai_tx=0 ble_cobs=%u\r\n",
                  (unsigned long)s_hil_storm_fps,
                  (unsigned long)dur_ms,
                  gunkdong_ble_is_cobs_connected() ? 1U : 0U);
    return true;
  }

  if (strncmp(arg, "sanitize", 8) == 0) {
    stop_hil_can_storm();
    gunkdong_cobs_disable_raw_stream();
    gunkdong_twai_reset_bus_counters();
    gunkdong_vehicle_reset_bus_activity();
    gunkdong_cobs_reset_pik_state();
    Serial.printf("[HIL_SANITIZE] ok=1 storm=0 stream_raw=0 ble_cobs=%u\r\n",
                  gunkdong_ble_is_cobs_connected() ? 1U : 0U);
    return true;
  }

  Serial.printf("[HIL_ERR] unknown hiltest cmd: %s\r\n", arg);
  return true;
}

void service_hil_can_storm() {
  if (!s_hil_storm_active) return;
  const int64_t now_us = esp_timer_get_time();

  // Deliver any scheduled virtual 03_CIM ISO-TP response frames first
  for (uint8_t i = 0U; i < 8U; ++i) {
    if (s_hil_reply_q[i].valid && now_us >= s_hil_reply_q[i].due_us) {
      GunkCanMsg rmsg = s_hil_reply_q[i].msg;
      s_hil_reply_q[i].valid = false;
      gunkdong_twai_note_synthetic_rx(rmsg.bus);
      if (!gdBlkxC6OnCanRx(rmsg.bus, rmsg.id, rmsg.data, rmsg.dlc, rmsg.extd)) {
        dispatch_incoming_can_msg(rmsg);
      }
    }
  }

  if (now_us >= s_hil_storm_end_us) {
    stop_hil_can_storm();
    return;
  }
  if (s_hil_storm_fps == 0UL) {
    s_hil_storm_last_us = now_us;
    return;
  }

  int64_t dt_us = now_us - s_hil_storm_last_us;
  if (dt_us <= 0) return;
  if (dt_us > 50000LL) dt_us = 50000LL;
  s_hil_storm_last_us = now_us;

  s_hil_storm_accum += (uint64_t)dt_us * (uint64_t)s_hil_storm_fps;
  uint32_t to_emit = (uint32_t)(s_hil_storm_accum / 1000000ULL);
  s_hil_storm_accum %= 1000000ULL;
  if (to_emit > 128U) to_emit = 128U;

  // Realistic 2006 Saab 9-3 9440 P-Bus (75%) + I-Bus (25%) arbitration schedule (0 external TWAI TX)
  static const struct { uint8_t bus; uint16_t id; } kSaab93Schedule[16] = {
    {CAN_BUS_PBUS, 0x110U}, {CAN_BUS_PBUS, 0x1A0U}, {CAN_BUS_PBUS, 0x128U}, {CAN_BUS_IBUS, 0x060U},
    {CAN_BUS_PBUS, 0x0C1U}, {CAN_BUS_PBUS, 0x1E5U}, {CAN_BUS_PBUS, 0x280U}, {CAN_BUS_IBUS, 0x170U},
    {CAN_BUS_PBUS, 0x110U}, {CAN_BUS_PBUS, 0x300U}, {CAN_BUS_PBUS, 0x380U}, {CAN_BUS_IBUS, 0x290U},
    {CAN_BUS_PBUS, 0x1A0U}, {CAN_BUS_PBUS, 0x430U}, {CAN_BUS_IBUS, 0x320U}, {CAN_BUS_IBUS, 0x460U},
  };

  for (uint32_t k = 0U; k < to_emit; ++k) {
    const uint32_t seq = s_hil_storm_seq++;
    const auto &slot = kSaab93Schedule[seq & 0x0FU];
    GunkCanMsg m = {};
    m.bus          = slot.bus;
    m.extd         = false;
    m.rtr          = false;
    m.dlc          = 8U;
    m.id           = slot.id;
    m.timestamp_us = (uint32_t)now_us;
    if (slot.id == 0x060U) {
      // CIM ignition ON + 12.6V
      m.data[0] = 0x40U; m.data[1] = 0x04U; m.data[2] = 0x7EU; m.data[3] = (uint8_t)(seq & 0xFFU);
    } else if (slot.id == 0x110U) {
      // ECM 850 RPM idle (850 * 4 = 3400 = 0x0D48)
      const uint16_t rpm4 = (uint16_t)(3380U + (seq & 0x1FU));
      m.data[0] = 0x00U; m.data[1] = (uint8_t)(rpm4 >> 8); m.data[2] = (uint8_t)(rpm4 & 0xFFU);
      m.data[3] = (uint8_t)(seq & 0xFFU);
    } else if (slot.id == 0x170U) {
      // Coolant 88 C (88 + 40 = 128)
      m.data[0] = 128U; m.data[1] = 62U; m.data[7] = (uint8_t)(seq & 0xFFU);
    } else {
      m.data[0] = (uint8_t)(slot.id & 0xFFU);
      m.data[1] = (uint8_t)((seq >> 8) & 0xFFU);
      m.data[2] = (uint8_t)(seq & 0xFFU);
      m.data[7] = (uint8_t)((seq * 17U) & 0xFFU);
    }
    s_hil_storm_injected++;
    gunkdong_twai_note_synthetic_rx(m.bus);
    if (!gdBlkxC6OnCanRx(m.bus, m.id, m.data, m.dlc, m.extd)) {
      dispatch_incoming_can_msg(m);
    }
  }
}

bool is_slcan_lead_char(char c) {
  return (c == 'S' || c == 'O' || c == 'C' || c == 'L' ||
          c == 't' || c == 'T' || c == 'r' || c == 'R' ||
          c == 'w' || c == 'V' || c == 'v' || c == 'N' ||
          c == 'F' || c == 'Z' || c == 'M' || c == 'm');
}

void feed_idle_detector(uint8_t b) {
  const uint32_t now_ms = millis();
  if (s_detect_len > 0 && (uint32_t)(now_ms - s_detect_first_ms) > 500U) {
    s_detect_len = 0;
  }

  // 1. Immediate GVRET 0xE7, 0xE7 detection
  if (b == 0xE7U && s_detect_len <= 1U) {
    if (s_detect_len == 1U && s_detect_buf[0] == 0xE7U) {
      gunkdong_gvret_reset();
      switch_usb_protocol(PROTO_GVRET_BINARY);
      return;
    }
    if (s_detect_len == 0U) {
      s_detect_first_ms = now_ms;
      s_detect_buf[s_detect_len++] = b;
      return;
    }
  }

  // Ignore leading 0x00 COBS delimiter or '\n' when detect buffer is empty
  if (s_detect_len == 0U && (b == 0x00U || b == '\n')) {
    return;
  }

  if (s_detect_len == 0U) {
    s_detect_first_ms = now_ms;
  }

  if (s_detect_len < sizeof(s_detect_buf)) {
    s_detect_buf[s_detect_len++] = b;
  } else {
    s_detect_len = 0;
    return;
  }

  // 2. Check SAE J2534 Binary RPC [0xA5, 0x5A, op, seq, len_lo, len_hi, payload..., crc16]
  if (s_detect_len >= 2U &&
      s_detect_buf[0] == GD_J2534_MAGIC0 &&
      s_detect_buf[1] == GD_J2534_MAGIC1) {
    if (s_detect_len >= sizeof(GdJ2534Hdr)) {
      GdJ2534Hdr jh;
      memcpy(&jh, s_detect_buf, sizeof(jh));
      const size_t expected = sizeof(GdJ2534Hdr) + jh.payload_len + sizeof(uint16_t);
      if (expected > sizeof(s_detect_buf)) {
        // Large first packet: switch to J2534 and feed buffered bytes directly
        gunkdong_j2534_reset();
        const size_t buffered = s_detect_len;
        switch_usb_protocol(PROTO_J2534_RPC);
        for (size_t i = 0; i < buffered; ++i) {
          gunkdong_j2534_feed_byte(s_detect_buf[i]);
        }
        return;
      }
      if (s_detect_len == expected) {
        gunkdong_j2534_reset();
        switch_usb_protocol(PROTO_J2534_RPC);
        gunkdong_j2534_process_packet(s_detect_buf, expected);
        return;
      }
    }
    return;
  }

  // 3. Check COBS_NATIVE frame delimiter (0x00) with [code, 0xA5, 'G', 'D'] signature
  if (b == 0x00U) {
    const size_t enc_len = s_detect_len - 1U;
    for (size_t k = 0U; k + 10U <= enc_len; ++k) {
      if (s_detect_buf[k + 1U] == GD_COBS_MAGIC0 &&
          s_detect_buf[k + 2U] == GD_COBS_MAGIC1 &&
          s_detect_buf[k + 3U] == GD_COBS_MAGIC2) {
        gunkdong_cobs_reset();
        switch_usb_protocol(PROTO_COBS_NATIVE);
        gunkdong_twai_set_host_active(true);
        gunkdong_cobs_process_encoded_frame(&s_detect_buf[k], enc_len - k, GD_COBS_SINK_USB);
        return;
      }
    }
    s_detect_len = 0;
    return;
  }

  // Wait for 0x00 if accumulating a COBS frame anywhere in s_detect_buf
  for (size_t k = 0U; k + 4U <= s_detect_len; ++k) {
    if (s_detect_buf[k + 1U] == GD_COBS_MAGIC0 &&
        s_detect_buf[k + 2U] == GD_COBS_MAGIC1 &&
        s_detect_buf[k + 3U] == GD_COBS_MAGIC2) {
      return;
    }
  }

  // 4. Check '\r'-terminated ASCII command (strictly pure printable ASCII — reject binary noise)
  if (b == '\r') {
    for (size_t i = 0U; i + 1U < s_detect_len; ++i) {
      const uint8_t ch = s_detect_buf[i];
      if ((ch < 0x20U && ch != '\t' && ch != '\n' && ch != '\r') || ch > 0x7EU) {
        s_detect_len = 0;
        return;
      }
    }
    char ascii_line[128];
    size_t alen = 0;
    for (size_t i = 0; i + 1U < s_detect_len && alen + 1U < sizeof(ascii_line); ++i) {
      const uint8_t ch = s_detect_buf[i];
      if (ch >= 0x20U && ch <= 0x7EU) {
        ascii_line[alen++] = (char)ch;
      }
    }
    ascii_line[alen] = '\0';
    s_detect_len = 0;

    const char *trim = ascii_line;
    while (*trim == ' ' || *trim == '\t') trim++;
    if (*trim == '\0') {
      return;
    }

    // Non-preempting HIL diagnostic commands (do NOT claim USB host session or disconnect BLE!)
    if (try_handle_hiltest_ascii(trim)) {
      return;
    }

    const char u0 = (trim[0] >= 'a' && trim[0] <= 'z') ? (char)(trim[0] - 32) : trim[0];
    const char u1 = (trim[1] >= 'a' && trim[1] <= 'z') ? (char)(trim[1] - 32) : trim[1];

    if ((u0 == 'A' && u1 == 'T') || (u0 == 'S' && u1 == 'T')) {
      gunkdong_elm_set_tx_sink(nullptr);
      gunkdong_elm_reset(false);
      switch_usb_protocol(PROTO_ELM327_STN);
      gunkdong_elm_execute_line(trim);
      return;
    }

    if (is_slcan_lead_char(trim[0])) {
      gunkdong_slcan_reset();
      switch_usb_protocol(PROTO_SLCAN_ASCII);
      gunkdong_slcan_process_line(trim);
      return;
    }
  }
}

void process_usb_rx() {
  int budget = 1024;
  while (budget-- > 0 && Serial.available() > 0) {
    const uint8_t b = (uint8_t)Serial.read();
    const uint32_t now_rx = millis();
    s_last_usb_rx_ms = (now_rx != 0U) ? now_rx : 1U;
    if (s_usb_proto != PROTO_IDLE_DETECT && s_usb_dtr_live && !s_usb_rx_since_dtr) {
      s_usb_rx_since_dtr    = true;
      s_usb_session_claimed = true;
    }

    switch (s_usb_proto) {
      case PROTO_IDLE_DETECT:
        feed_idle_detector(b);
        break;

      case PROTO_COBS_NATIVE: {
        if (gunkdong_cobs_feed_byte(b, GD_COBS_SINK_USB)) {
          switch_usb_protocol(PROTO_ELM327_STN);
          gunkdong_elm_reset(true);
        } else {
          uint8_t replay[64];
          size_t replay_len = 0;
          if (gunkdong_cobs_take_idle_handoff(replay, &replay_len, sizeof(replay))) {
            if (replay_len == 0U) {
              // Explicit 6x 0x00 Studio/Suite COM port release burst -> release bench DTR claim too
              s_usb_rx_since_dtr    = false;
              s_usb_session_claimed = false;
              s_was_usb_dtr_live    = false;
            }
            switch_usb_protocol(PROTO_IDLE_DETECT);
            for (size_t i = 0; i < replay_len; ++i) {
              feed_idle_detector(replay[i]);
            }
          }
        }
        break;
      }

      case PROTO_J2534_RPC:
        if (gunkdong_j2534_feed_byte(b)) {
          switch_usb_protocol(PROTO_ELM327_STN);
          gunkdong_elm_reset(true);
        } else if (gunkdong_j2534_take_close_to_idle()) {
          switch_usb_protocol(PROTO_IDLE_DETECT);
        }
        break;

      case PROTO_ELM327_STN: {
        uint8_t cobs_pkt[128];
        size_t cobs_len = 0;
        const ElmEscape esc = gunkdong_elm_feed_byte(b, cobs_pkt, &cobs_len, sizeof(cobs_pkt));
        if (esc == ELM_ESC_GVRET) {
          gunkdong_gvret_reset();
          switch_usb_protocol(PROTO_GVRET_BINARY);
        } else if (esc == ELM_ESC_COBS && cobs_len > 0) {
          gunkdong_cobs_reset();
          switch_usb_protocol(PROTO_COBS_NATIVE);
          gunkdong_cobs_process_encoded_frame(cobs_pkt, cobs_len, GD_COBS_SINK_USB);
        }
        break;
      }

      case PROTO_GVRET_BINARY:
        if (gunkdong_gvret_feed_byte(b)) {
          switch_usb_protocol(PROTO_ELM327_STN);
          gunkdong_elm_reset(true);
        }
        break;

      case PROTO_SLCAN_ASCII: {
        char elm_line[64] = {0};
        const SlcanEscape esc = gunkdong_slcan_feed_byte(b, elm_line, sizeof(elm_line));
        if (esc == SLCAN_ESC_ELM327) {
          gunkdong_elm_set_tx_sink(nullptr);
          gunkdong_elm_reset(false);
          switch_usb_protocol(PROTO_ELM327_STN);
          gunkdong_elm_execute_line(elm_line);
        } else if (esc == SLCAN_ESC_GVRET) {
          gunkdong_gvret_reset();
          switch_usb_protocol(PROTO_GVRET_BINARY);
        }
        break;
      }
    }
  }
}

void process_ble_rx() {
  // Wired USB-C protocols and claimed SOF+DTR+1-frame COM sessions hold exclusive bus & ISO-TP ownership
  if (s_usb_session_claimed || s_usb_proto != PROTO_IDLE_DETECT) {
    return;
  }
  // 1. Native GunkDiag COBS over BLE 5.0 (strictly gated by gunkdong_ble_cobs_peer_authorized()
  // inside GD_COBS_SINK_BLE so unauthorized peers can ONLY exchange HELLO / auth handshakes)
  if (gunkdong_ble_cobs_available() > 0) {
    const uint32_t nw = millis();
    s_ble_wake_hold_ms = (nw != 0U) ? nw : 1U;
    gunkdong_twai_set_host_active(true);
  }
  int budget = 4096;
  while (budget-- > 0 && gunkdong_ble_cobs_available() > 0) {
    const int ch = gunkdong_ble_cobs_read();
    if (ch >= 0) {
      gunkdong_cobs_feed_byte((uint8_t)ch, GD_COBS_SINK_BLE);
    }
  }

  // 2. Toggleable Mobile ELM-BLE (0xFFF0) when no USB protocol or BLE COBS session is active
  if (s_usb_proto == PROTO_IDLE_DETECT && !gunkdong_ble_is_cobs_active() &&
      gunkdong_ble_elm_available() > 0) {
    const uint32_t nw = millis();
    s_ble_wake_hold_ms = (nw != 0U) ? nw : 1U;
    gunkdong_twai_set_host_active(true);
    gunkdong_elm_set_tx_sink(gunkdong_ble_elm_write);
    int ebudget = 256;
    while (ebudget-- > 0 && gunkdong_ble_elm_available() > 0) {
      const int ch = gunkdong_ble_elm_read();
      if (ch >= 0) {
        (void)gunkdong_elm_feed_byte((uint8_t)ch, nullptr, nullptr, 0);
      }
    }
  }
}

void dispatch_incoming_can_msg(const GunkCanMsg &msg) {
  // Always feed passive classifier, diagnostic auto-pause sniffer, and power-loss tracker
  gunkdong_vehicle_on_can_rx(msg);
  gunkdong_autonomous_on_can_rx(msg);
  gunkdong_powerloss_on_can_rx(msg);

  switch (s_usb_proto) {
    case PROTO_COBS_NATIVE:
      gunkdong_cobs_on_can_rx(msg);
      break;
    case PROTO_J2534_RPC:
      gunkdong_j2534_on_can_rx(msg);
      break;
    case PROTO_GVRET_BINARY:
      gunkdong_gvret_on_can_rx(msg);
      break;
    case PROTO_SLCAN_ASCII:
      gunkdong_slcan_on_can_rx(msg);
      break;
    case PROTO_ELM327_STN:
      gunkdong_elm_on_can_rx(msg);
      break;
    case PROTO_IDLE_DETECT:
    default:
      if (gunkdong_ble_is_cobs_active()) {
        gunkdong_cobs_on_can_rx(msg);
      } else if (gunkdong_ble_is_elm_active()) {
        gunkdong_elm_on_can_rx(msg);
      }
      break;
  }
}

void route_incoming_can_frames() {
  GunkCanMsg msg;
  int budget = 256;
  while (budget-- > 0 && gunkdong_twai_rx_pop(msg)) {
    dispatch_incoming_can_msg(msg);
  }
}

bool hal_blkx_can_send(uint8_t bus, uint32_t can_id, const uint8_t *data, uint8_t dlc) {
  if (bus < CAN_BUS_COUNT && (!gunkdong_twai_is_enabled(bus) || gunkdong_twai_is_listen_only(bus))) {
    const uint32_t br = gunkdong_twai_get_bitrate(bus);
    gunkdong_twai_reconfig(bus, br ? br : ((bus == CAN_BUS_PBUS) ? PBUS_DEFAULT_BITRATE : IBUS_NORMAL_BITRATE), false, true);
  }
  return gunkdong_twai_tx(bus, can_id, false, false, data, dlc, 20);
}

uint16_t hal_blkx_vbat_mv() {
  bool adc_pop = false;
  const uint16_t mv = gunkdong_read_vbat_mv(&adc_pop);
  return adc_pop ? mv : 0U;
}

void boot_diag_rgb(uint8_t r, uint8_t g, uint8_t b, uint32_t hold_ms) {
  static constexpr uint8_t GD_BOOT_RGB_CAP_PCT = 65U;
  auto cap8 = [](uint8_t v) -> uint8_t {
    if (v == 0U) return 0U;
    const uint16_t sc = ((uint16_t)v * (uint16_t)GD_BOOT_RGB_CAP_PCT + 50U) / 100U;
    return (sc == 0U) ? 1U : (uint8_t)sc;
  };
  rgbLedWrite(PIN_STATUS_RGB, cap8(r), cap8(g), cap8(b));
  if (hold_ms > 0U) { delay(hold_ms); }
}

void boot_diag_check_reset_reason() {
  const esp_reset_reason_t rr = esp_reset_reason();
  if (rr == ESP_RST_PANIC || rr == ESP_RST_INT_WDT || rr == ESP_RST_TASK_WDT || rr == ESP_RST_WDT) {
    for (uint8_t i = 0; i < 8U; ++i) {
      boot_diag_rgb(200, 0, 0, 120);
      boot_diag_rgb(0, 40, 220, 120);
    }
  } else if (rr == ESP_RST_BROWNOUT) {
    for (uint8_t i = 0; i < 8U; ++i) {
      boot_diag_rgb(200, 0, 0, 120);
      boot_diag_rgb(180, 180, 180, 120);
    }
  }
}

} // namespace

SET_LOOP_TASK_STACK_SIZE(16384);

void setup() {
  (void)gdStageInitPartitions();
  // Silence ESP-IDF log output so zero debug printf noise ever touches USB Serial!
  esp_log_level_set("*", ESP_LOG_NONE);
  pinMode(PIN_SWCAN_M0, OUTPUT);
  pinMode(PIN_SWCAN_M1, OUTPUT);
  digitalWrite(PIN_SWCAN_M0, LOW);
  digitalWrite(PIN_SWCAN_M1, LOW);
  boot_diag_rgb(160, 0, 0, 300);
  boot_diag_check_reset_reason();
  boot_diag_rgb(160, 0, 0, 0);

  // 1. Glitch-free Dual K-Line boot init FIRST (holds EN7=LOW & EN8=LOW, TX=HIGH)
  gunkdong_kline_boot_init();
  pinMode(PIN_FACTORY_RESET_BTN, INPUT_PULLUP);

  // 2. Configure ESP32-C6 Hardware USB Serial/JTAG CDC with 8 KB non-blocking buffers
  Serial.setRxBufferSize(8192);
  Serial.setTxBufferSize(8192);
  Serial.setDebugOutput(false);
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  Serial.onEvent(ARDUINO_HW_CDC_BUS_RESET_EVENT, on_usb_cdc_event);

  // 3. Initialize Custom Idle/Protocol WS2812 RGB LED ("gd_led" NVS)
  gunkdong_led_init();

  // 4. Verify EFUSE_BLK3 attestation record
  gunkdong_attest_init();

  // 5. Start simultaneous Dual On-Chip TWAI controllers (TWAI0 500k P-Bus + TWAI1 33.3k I-Bus)
  if (!gunkdong_twai_init()) {
    gunkdong_led_pulse_error(1000);
  }

  // 6. Initialize Passive Vehicle Classifier, Power-Loss Guardian, Autonomous 9440 & BLE 5.0
  gunkdong_vehicle_init();
  gunkdong_isotp_init();
  gunkdong_powerloss_init();
  gunkdong_autonomous_init();
  gunkdong_cobs_init();
  gunkdong_j2534_init();
  gunkdong_elm_init();
  gunkdong_gvret_init();
  gunkdong_slcan_init();
  boot_diag_rgb(160, 95, 0, 250);
  gunkdong_ble_init();

  GdBlkxC6Hal blkx_hal = {};
  blkx_hal.canSend      = hal_blkx_can_send;
  blkx_hal.hostSend     = gunkdong_cobs_send_packet;
  blkx_hal.hostLinkUp   = gunkdong_cobs_is_host_link_up;
  blkx_hal.vbatMv       = hal_blkx_vbat_mv;
  blkx_hal.twaiRxMissed = gunkdong_twai_get_rx_missed;
  gdBlkxC6Begin(blkx_hal, 41248U);
  gunkdong_fw_ota_mark_boot_valid();

  s_last_sof_frame      = (uint16_t)(REG_READ(USB_SERIAL_JTAG_FRAM_NUM_REG) & 0x7FFU);
  s_last_sof_advance_ms = 0U;
  s_usb_rx_since_dtr    = false;
  s_usb_session_claimed = false;
  poll_usb_sof_and_dtr(millis());
  s_was_usb_dtr_live    = false;
  s_usb_saw_dtr_session = false;
  s_was_usb_connected   = false;
  sync_mode_to_subsystems();
  boot_diag_rgb(0, 170, 0, 110);
  boot_diag_rgb(0, 0, 0, 80);
  boot_diag_rgb(0, 170, 0, 110);
  boot_diag_rgb(0, 0, 0, 50);
}

void loop() {
  const uint32_t loop_t0_us = (uint32_t)esp_timer_get_time();
  const uint32_t now_loop_ms = millis();
  poll_usb_sof_and_dtr(now_loop_ms);

  // Audit 1.2: Expire partial USB idle-detect buffer after 500 ms even if no further USB byte arrives
  if (s_detect_len > 0U && (uint32_t)(now_loop_ms - s_detect_first_ms) > 500UL) {
    s_detect_len = 0U;
  }

  // Instant USB disconnect / bench-power-friendly SOF+DTR+1-frame preemption & release catch
  if (s_usb_bus_reset_flag) {
    s_usb_bus_reset_flag  = false;
    s_detect_len          = 0U;
    s_was_usb_connected   = false;
    s_usb_rx_since_dtr    = false;
    s_usb_session_claimed = false;
    s_was_usb_dtr_live    = false;
    s_usb_saw_dtr_session = false;
    s_usb_drop_since_ms   = 0U;
    gunkdong_fw_ota_on_link_drop((uint8_t)GD_COBS_SINK_USB);
    if (!gunkdong_ble_is_cobs_active()) {
      gunkdong_powerloss_on_host_disconnect();
      gdBlkxC6OnHostLinkChange(false);
    }
    switch_usb_protocol(PROTO_IDLE_DETECT);
  } else if (s_usb_session_claimed) {
    if (!s_was_usb_dtr_live) {
      s_was_usb_dtr_live    = true;
      s_usb_saw_dtr_session = true;
      (void)Serial.isConnected();
      gunkdong_ble_force_disconnect();
      gunkdong_cobs_clear_ble_rx();
      gunkdong_cobs_disable_raw_stream();
    }
    s_was_usb_connected = true;
    s_usb_drop_since_ms = 0U;
  } else if (s_was_usb_dtr_live) {
    // Host closed COM port (DTR=0) OR yanked USB cable (SOF stopped > 250 ms) -> release within <= 250 ms!
    s_was_usb_dtr_live    = false;
    s_usb_saw_dtr_session = false;
    s_was_usb_connected   = false;
    s_usb_drop_since_ms   = 0U;
    s_detect_len          = 0U;
    gunkdong_fw_ota_on_link_drop((uint8_t)GD_COBS_SINK_USB);
    if (!gunkdong_ble_is_cobs_active()) {
      gunkdong_powerloss_on_host_disconnect();
      gdBlkxC6OnHostLinkChange(false);
    }
    switch_usb_protocol(PROTO_IDLE_DETECT);
  } else if (!s_usb_sof_live && (s_was_usb_connected || s_usb_proto != PROTO_IDLE_DETECT)) {
    // Non-DTR USB session lost live USB SOFs (cable unplugged) -> release immediately
    s_was_usb_connected   = false;
    s_usb_saw_dtr_session = false;
    s_usb_drop_since_ms   = 0U;
    s_detect_len          = 0U;
    gunkdong_fw_ota_on_link_drop((uint8_t)GD_COBS_SINK_USB);
    if (!gunkdong_ble_is_cobs_active()) {
      gunkdong_powerloss_on_host_disconnect();
      gdBlkxC6OnHostLinkChange(false);
    }
    switch_usb_protocol(PROTO_IDLE_DETECT);
  }

  gunkdong_twai_service();
  process_usb_rx();
  // Release DTR=0 bench stray ASCII latch (15 s) or DTR=0 COBS latch (5 s);
  // NEVER drop while s_usb_session_claimed is true (PC COM port actively held open with live SOF + DTR=1 + >=1 frame)!
  const bool slcan_listening = (s_usb_proto == PROTO_SLCAN_ASCII) && gunkdong_slcan_is_open() && s_usb_sof_live;
  const bool elm_listening   = (s_usb_proto == PROTO_ELM327_STN)  && gunkdong_elm_is_monitoring() && s_usb_sof_live;
  if (!s_usb_session_claimed) {
    if ((s_usb_proto == PROTO_ELM327_STN || s_usb_proto == PROTO_SLCAN_ASCII) &&
        !slcan_listening && !elm_listening &&
        s_last_usb_rx_ms != 0U &&
        (uint32_t)(millis() - s_last_usb_rx_ms) > USB_ASCII_IDLE_TIMEOUT_MS) {
      switch_usb_protocol(PROTO_IDLE_DETECT);
    } else if (s_usb_proto == PROTO_COBS_NATIVE && !gunkdong_powerloss_is_armed() &&
               !gdBlkxC6OwnsBus(CAN_BUS_PBUS) && !gdBlkxC6OwnsBus(CAN_BUS_IBUS) &&
               !gunkdong_fw_ota_is_active() &&
               s_last_usb_rx_ms != 0U &&
               (uint32_t)(millis() - s_last_usb_rx_ms) > 5000UL) {
      s_was_usb_connected = false;
      s_usb_drop_since_ms = 0U;
      switch_usb_protocol(PROTO_IDLE_DETECT);
    }
  }
  { // gunkdong_ble_pre_rx_tick: flush pending ELM->COBS handover disconnects before ELM TX
    const bool pre_awake = gunkdong_vehicle_is_bus_awake() || s_hil_storm_active ||
                           gdBlkxC6OwnsBus(CAN_BUS_PBUS) || gdBlkxC6OwnsBus(CAN_BUS_IBUS);
    const bool pre_ascii = slcan_listening || elm_listening || ((s_last_usb_rx_ms != 0U) &&
                           ((uint32_t)(millis() - s_last_usb_rx_ms) <= USB_ASCII_IDLE_TIMEOUT_MS));
    const bool pre_usb = s_usb_session_claimed ||
                         (s_usb_proto == PROTO_COBS_NATIVE ||
                          s_usb_proto == PROTO_J2534_RPC   ||
                          s_usb_proto == PROTO_GVRET_BINARY) ||
                         (s_usb_proto != PROTO_IDLE_DETECT && gunkdong_kline_get_active_pin() != 0U) ||
                         ((s_usb_proto == PROTO_ELM327_STN || s_usb_proto == PROTO_SLCAN_ASCII) && pre_ascii);
    gunkdong_ble_service(pre_awake, pre_usb);
  }
  process_ble_rx();
  route_incoming_can_frames();
  service_hil_can_storm();

  if (s_usb_proto == PROTO_J2534_RPC) {
    gunkdong_j2534_service();
  } else if (s_usb_proto == PROTO_COBS_NATIVE) {
    gunkdong_cobs_service();
  } else if (s_usb_proto == PROTO_ELM327_STN) {
    gunkdong_elm_service();
  } else if (!s_usb_session_claimed && s_usb_proto == PROTO_IDLE_DETECT) {
    if (gunkdong_ble_is_cobs_active()) {
      gunkdong_cobs_service();
    } else if (gunkdong_ble_is_elm_active()) {
      gunkdong_elm_service();
    }
  }

  gunkdong_vehicle_service();
  gunkdong_powerloss_service();
  gunkdong_autonomous_service();
  gunkdong_fw_ota_service();
  const bool bus_awake = gunkdong_vehicle_is_bus_awake() || s_hil_storm_active ||
                         gdBlkxC6OwnsBus(CAN_BUS_PBUS) || gdBlkxC6OwnsBus(CAN_BUS_IBUS);
  const bool usb_ascii_active = slcan_listening || elm_listening || ((s_last_usb_rx_ms != 0U) &&
                                ((uint32_t)(millis() - s_last_usb_rx_ms) <= USB_ASCII_IDLE_TIMEOUT_MS));
  const bool usb_host_active =
      s_usb_session_claimed ||
      (s_usb_proto == PROTO_COBS_NATIVE ||
       s_usb_proto == PROTO_J2534_RPC   ||
       s_usb_proto == PROTO_GVRET_BINARY) ||
      (s_usb_proto != PROTO_IDLE_DETECT && gunkdong_kline_get_active_pin() != 0U) ||
      ((s_usb_proto == PROTO_ELM327_STN || s_usb_proto == PROTO_SLCAN_ASCII) && usb_ascii_active);
  gunkdong_ble_service(bus_awake, usb_host_active);

  sync_mode_to_subsystems();
  gunkdong_led_set_bus_awake(bus_awake);
  service_factory_reset_button();
  gunkdong_led_service();
  const uint32_t loop_dt_us = (uint32_t)esp_timer_get_time() - loop_t0_us;
  if (loop_dt_us > s_loop_max_us) {
    s_loop_max_us = loop_dt_us;
  }
  // idle_ble_cpu_yield: yield 1 tick when idle so single-core C6 BLE handshake has zero contention
  if (!usb_host_active && !gunkdong_ble_is_cobs_active() && Serial.available() == 0 &&
      gunkdong_ble_cobs_available() == 0 && gunkdong_ble_elm_available() == 0) {
    delay(1);
  }
}
