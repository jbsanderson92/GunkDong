/*
 * ============================================================================
 *  GunkDong(TM) v1.0 - Dual-CAN (P-Bus + SW-CAN I-Bus) & Optional Dual K-Line
 *  Clean-Room ESP32-C6 USB-C Vehicle Diagnostic & Flashing Firmware
 * ============================================================================
 *  Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 *  All Commercial Rights Reserved.
 *  Firmware License: PolyForm Noncommercial License 1.0.0 (see LICENSE.md)
 *
 *  ARDUINO IDE 2.x TARGET SETTINGS (ZERO EXTERNAL LIBRARIES REQUIRED):
 *    - Core            : esp32 by Espressif Systems v3.3.0+
 *    - Board           : ESP32C6 Dev Module
 *    - USB CDC On Boot : Enabled  (esp32:esp32:esp32c6:CDCOnBoot=cdc)
 *    - Flash Size      : 4MB (32Mb)
 *
 *  SIMULTANEOUS HARDWARE INTERFACES:
 *    - TWAI0 (P-Bus)   : 500 kbps HS-CAN (OBD Pins 6 & 14) on GPIO20 TX / GPIO19 RX
 *    - TWAI1 (I-Bus)   : 33.333 / 83.333 kbps SW-CAN (OBD Pin 1) on GPIO18 TX / GPIO14 RX
 *                        + TH8056KDC Mode/12V HVWU on GPIO2 (M0) / GPIO3 (M1)
 *    - Optional K-Line : 2x TI TLIN1027DRQ1 on Serial1 (GPIO16 TX, GPIO17/GPIO1 Pin 7,
 *                        GPIO7/GPIO6 Saab Pin 8) — auto-detected via TX->RX echo
 *    - Status RGB LED  : Onboard WS2812 on GPIO8 via built-in rgbLedWrite()
 *
 *  SEAMLESS 4-PROTOCOL USB AUTO-DETECTOR:
 *    1. COBS_NATIVE    : [0xA5, 'G', 'D', ver, ...] + CRC-16/CCITT (GunkDiag & J2534)
 *    2. ELM327 / STN   : AT... / ST... + STPX / STCSWM / ATKL 7|8|0 (TrionicCANFlasher)
 *    3. GVRET_BINARY   : 0xE7, 0xE7 dual-bus SavvyCAN logger (Bus 0 + Bus 1)
 *    4. SLCAN_ASCII    : S0..S9, O, C, L, t/T/r/R, w, V, N, F (Lawicel / Just4Trionic)
 * ============================================================================
 */

#include <Arduino.h>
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

namespace {

enum HostProtocol : uint8_t {
  PROTO_IDLE_DETECT = 0,
  PROTO_COBS_NATIVE,
  PROTO_ELM327_STN,
  PROTO_GVRET_BINARY,
  PROTO_SLCAN_ASCII,
};

HostProtocol      s_active_proto = PROTO_IDLE_DETECT;
bool              s_was_usb_connected = false;
uint32_t          s_usb_drop_since_ms = 0;
volatile bool     s_usb_bus_reset_flag = false;

void on_usb_cdc_event(void *handler_args, esp_event_base_t base, int32_t id, void *event_data) {
  (void)handler_args;
  (void)base;
  (void)event_data;
  if (id == ARDUINO_HW_CDC_BUS_RESET_EVENT) {
    s_usb_bus_reset_flag = true;
  }
}

// IDLE_DETECT staging buffer
uint8_t  s_detect_buf[256];
size_t   s_detect_len = 0;
uint32_t s_detect_first_ms = 0;

void switch_to_protocol(HostProtocol next_proto) {
  if (s_active_proto == next_proto) {
    return;
  }
  s_active_proto = next_proto;
  s_detect_len = 0;
  gunkdong_led_set_host_linked(next_proto != PROTO_IDLE_DETECT);

  if (next_proto == PROTO_IDLE_DETECT) {
    gunkdong_isotp_reset();
    gunkdong_cobs_reset();
    gunkdong_gvret_reset();
    gunkdong_slcan_reset();
    // Restore default 500k P-Bus + 33.333k Normal I-Bus + sleep K-Line
    gunkdong_kline_close();
    gunkdong_twai_reconfig(CAN_BUS_PBUS, PBUS_DEFAULT_BITRATE, false, true);
    gunkdong_swcan_set_mode(SWCAN_MODE_NORMAL_33K, true);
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
  if (b == 0xE7U) {
    if (s_detect_len == 1U && s_detect_buf[0] == 0xE7U) {
      gunkdong_gvret_reset();
      switch_to_protocol(PROTO_GVRET_BINARY);
      return;
    }
    if (s_detect_len == 0U) {
      s_detect_first_ms = now_ms;
      s_detect_buf[s_detect_len++] = b;
      return;
    }
  }

  // Ignore leading 0x00 COBS delimiter or leading '\n' when detect buffer is empty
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

  // 2. Check COBS_NATIVE frame delimiter (0x00) with [code, 0xA5, 'G', 'D'] signature
  if (b == 0x00U) {
    const size_t enc_len = s_detect_len - 1U;
    if (enc_len >= 10U &&
        s_detect_buf[1] == GD_COBS_MAGIC0 &&
        s_detect_buf[2] == GD_COBS_MAGIC1 &&
        s_detect_buf[3] == GD_COBS_MAGIC2) {
      gunkdong_cobs_reset();
      switch_to_protocol(PROTO_COBS_NATIVE);
      gunkdong_cobs_process_encoded_frame(s_detect_buf, enc_len);
      return;
    }
    s_detect_len = 0;
    return;
  }

  // If accumulating a COBS frame (bytes [1..3] match 0xA5, 'G', 'D'), wait for 0x00
  if (s_detect_len >= 4U &&
      s_detect_buf[1] == GD_COBS_MAGIC0 &&
      s_detect_buf[2] == GD_COBS_MAGIC1 &&
      s_detect_buf[3] == GD_COBS_MAGIC2) {
    return;
  }

  // 3. Check '\r'-terminated ASCII command (ELM327/STN vs SLCAN)
  if (b == '\r') {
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

    const char u0 = (trim[0] >= 'a' && trim[0] <= 'z') ? (char)(trim[0] - 32) : trim[0];
    const char u1 = (trim[1] >= 'a' && trim[1] <= 'z') ? (char)(trim[1] - 32) : trim[1];

    if ((u0 == 'A' && u1 == 'T') || (u0 == 'S' && u1 == 'T')) {
      gunkdong_elm_reset(false);
      switch_to_protocol(PROTO_ELM327_STN);
      gunkdong_elm_execute_line(trim);
      return;
    }

    if (is_slcan_lead_char(trim[0])) {
      gunkdong_slcan_reset();
      switch_to_protocol(PROTO_SLCAN_ASCII);
      gunkdong_slcan_process_line(trim);
      return;
    }
  }
}

void process_usb_rx() {
  int budget = 512;
  while (budget-- > 0 && Serial.available() > 0) {
    const uint8_t b = (uint8_t)Serial.read();

    switch (s_active_proto) {
      case PROTO_IDLE_DETECT: {
        feed_idle_detector(b);
        break;
      }

      case PROTO_COBS_NATIVE: {
        if (gunkdong_cobs_feed_byte(b)) {
          switch_to_protocol(PROTO_ELM327_STN);
          gunkdong_elm_reset(true); // Execute "\rATZ\r" hot-switch
        }
        break;
      }

      case PROTO_ELM327_STN: {
        uint8_t cobs_pkt[128];
        size_t cobs_len = 0;
        const ElmEscape esc = gunkdong_elm_feed_byte(b, cobs_pkt, &cobs_len, sizeof(cobs_pkt));
        if (esc == ELM_ESC_GVRET) {
          gunkdong_gvret_reset();
          switch_to_protocol(PROTO_GVRET_BINARY);
        } else if (esc == ELM_ESC_COBS && cobs_len > 0) {
          gunkdong_cobs_reset();
          switch_to_protocol(PROTO_COBS_NATIVE);
          gunkdong_cobs_process_encoded_frame(cobs_pkt, cobs_len);
        }
        break;
      }

      case PROTO_GVRET_BINARY: {
        if (gunkdong_gvret_feed_byte(b)) {
          switch_to_protocol(PROTO_ELM327_STN);
          gunkdong_elm_reset(true); // Execute "\rATZ\r" hot-switch
        }
        break;
      }

      case PROTO_SLCAN_ASCII: {
        char elm_line[64] = {0};
        const SlcanEscape esc = gunkdong_slcan_feed_byte(b, elm_line, sizeof(elm_line));
        if (esc == SLCAN_ESC_ELM327) {
          gunkdong_elm_reset(false);
          switch_to_protocol(PROTO_ELM327_STN);
          gunkdong_elm_execute_line(elm_line);
        } else if (esc == SLCAN_ESC_GVRET) {
          gunkdong_gvret_reset();
          switch_to_protocol(PROTO_GVRET_BINARY);
        }
        break;
      }
    }
  }
}

void route_incoming_can_frames() {
  // In ELM327 synchronous query mode, execute_can_exchange drains frames directly;
  // here in main loop we route frames for active streaming / async protocols.
  GunkCanMsg msg;
  int budget = 128;
  while (budget-- > 0 && gunkdong_twai_rx_pop(msg)) {
    switch (s_active_proto) {
      case PROTO_COBS_NATIVE:
        gunkdong_cobs_on_can_rx(msg);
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
        break;
    }
  }
}

} // namespace

void setup() {
  // Silence all ESP-IDF log output so zero debug printf noise ever touches USB Serial!
  esp_log_level_set("*", ESP_LOG_NONE);

  // 1. Glitch-free K-Line boot initialization FIRST (holds EN7=LOW & EN8=LOW, TX=HIGH)
  gunkdong_kline_boot_init();

  // 2. Configure ESP32-C6 Hardware USB Serial/JTAG CDC with 8 KB non-blocking buffers
  //    Light/deep sleep remain permanently disabled so USB PHY never drops.
  Serial.setRxBufferSize(8192);
  Serial.setTxBufferSize(8192);
  Serial.setDebugOutput(false);
  Serial.begin(115200);
  Serial.setTxTimeoutMs(0);
  Serial.onEvent(ARDUINO_HW_CDC_BUS_RESET_EVENT, on_usb_cdc_event);

  // 3. Initialize onboard GPIO8 WS2812 RGB status LED (Deep Blue = Idle/Detecting)
  gunkdong_led_init();

  // 4. Verify EFUSE_BLK3 attestation record (100% of features remain active on DIY builds)
  gunkdong_attest_init();

  // 5. Start simultaneous Dual On-Chip TWAI controllers (TWAI0 500k P-Bus + TWAI1 33.3k I-Bus)
  if (!gunkdong_twai_init()) {
    gunkdong_led_pulse_error(1000);
  }

  // 6. Initialize protocol & ISO-TP engines
  gunkdong_isotp_init();
  gunkdong_cobs_init();
  gunkdong_elm_init();
  gunkdong_gvret_init();
  gunkdong_slcan_init();

  s_was_usb_connected = Serial.isConnected();
}

void loop() {
  // Handle genuine USB bus resets or sustained (>400 ms debounced) USB host disconnect
  // while ignoring transient 2-10 ms HWCDC SOF watchdog flaps mid-transfer.
  if (s_usb_bus_reset_flag) {
    s_usb_bus_reset_flag = false;
    s_was_usb_connected = false;
    s_usb_drop_since_ms = 0;
    switch_to_protocol(PROTO_IDLE_DETECT);
  } else {
    const bool usb_connected = Serial.isConnected();
    if (usb_connected) {
      s_was_usb_connected = true;
      s_usb_drop_since_ms = 0;
    } else if (s_was_usb_connected) {
      const uint32_t now_ms = millis();
      if (s_usb_drop_since_ms == 0) {
        s_usb_drop_since_ms = (now_ms == 0) ? 1U : now_ms;
      } else if ((uint32_t)(now_ms - s_usb_drop_since_ms) >= 400U) {
        s_was_usb_connected = false;
        s_usb_drop_since_ms = 0;
        switch_to_protocol(PROTO_IDLE_DETECT);
      }
    }
  }

  // Service Dual TWAI controllers, USB RX parser, CAN frame router, and active protocol timers
  gunkdong_twai_service();
  process_usb_rx();
  route_incoming_can_frames();

  if (s_active_proto == PROTO_COBS_NATIVE) {
    gunkdong_cobs_service();
  } else if (s_active_proto == PROTO_ELM327_STN) {
    gunkdong_elm_service();
  }

  // Update subtle GPIO8 WS2812 RGB status LED
  gunkdong_led_service();
}
