/*
 * GunkDong(TM) v1.0 - Dual On-Chip Hardware TWAI (CAN) + SW-CAN + VBAT Driver
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Simultaneously drives BOTH ESP32-C6 hardware CAN controllers via ESP-IDF 5.5
 * on-chip TWAI node API (arduino-esp32 v3.3.0+):
 *   - Bus 0 (TWAI0): 500 kbps HS-CAN P-Bus (GPIO20 TX / GPIO19 RX)
 *   - Bus 1 (TWAI1): 33.333 / 83.333 kbps SW-CAN I-Bus (GPIO18 TX / GPIO14 RX)
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "gunkdong_cobs_proto.h"

#if __has_include("esp_twai_onchip.h")
  #include "esp_twai.h"
  #include "esp_twai_onchip.h"
#else
  #error "Update esp32 core by Espressif to v3.3.0+ in Arduino Boards Manager"
#endif

static constexpr uint8_t CAN_BUS_PBUS  = 0; // TWAI0 (500k HS-CAN, OBD Pins 6 & 14)
static constexpr uint8_t CAN_BUS_IBUS  = 1; // TWAI1 (33.3k / 83.3k SW-CAN, OBD Pin 1)
static constexpr uint8_t CAN_BUS_COUNT = 2;

// TH8056KDC / NCV7356 SW-CAN Mode Truth Table:
//   M0 = GPIO2 (PIN_SWCAN_M0), M1 = GPIO3 (PIN_SWCAN_M1)
//   (0, 0) = Sleep
//   (1, 0) = 83.333 kbps High-Speed
//   (0, 1) = 12V High-Voltage Wake-Up (HVWU)
//   (1, 1) = 33.333 kbps Normal
enum SwcanMode : uint8_t {
  SWCAN_MODE_SLEEP      = 0, // M0=0, M1=0
  SWCAN_MODE_HS_83K     = 1, // M0=1, M1=0
  SWCAN_MODE_HVWU_12V   = 2, // M0=0, M1=1
  SWCAN_MODE_NORMAL_33K = 3, // M0=1, M1=1
};

struct GunkCanMsg {
  uint8_t  bus;          // 0 = TWAI0 (P-Bus), 1 = TWAI1 (I-Bus)
  bool     extd;         // true = 29-bit ID, false = 11-bit ID
  bool     rtr;          // true = Remote Transmission Request
  uint8_t  dlc;          // 0..8
  uint32_t id;           // 11-bit or 29-bit arbitration ID
  uint32_t timestamp_us; // Microsecond timestamp from esp_timer_get_time()
  uint8_t  data[8];
};

enum GdTwaiTxStatus : uint8_t {
  GD_TWAI_TX_OK        = 0,
  GD_TWAI_TX_BAD_ARG   = 1,
  GD_TWAI_TX_DISABLED  = 2,
  GD_TWAI_TX_BUS_OFF   = 3,
  GD_TWAI_TX_NO_ACK    = 4,
  GD_TWAI_TX_TIMEOUT   = 5,
};

bool gunkdong_twai_init();
void gunkdong_twai_set_host_active(bool active);
bool gunkdong_twai_is_host_active();
bool gunkdong_twai_reconfig(uint8_t bus, uint32_t bitrate, bool listen_only, bool enabled = true);
bool gunkdong_twai_set_filter(uint8_t bus, uint32_t id, uint32_t mask, bool is_ext);

GdTwaiTxStatus gunkdong_twai_tx_ex(uint8_t bus, uint32_t id, bool extd, bool rtr,
                                   const uint8_t *data, uint8_t dlc, int timeout_ms = 25);
bool gunkdong_twai_tx(uint8_t bus, uint32_t id, bool extd, bool rtr,
                      const uint8_t *data, uint8_t dlc, int timeout_ms = 25);
bool gunkdong_twai_rx_pop(GunkCanMsg &out_msg);
void gunkdong_twai_rx_clear(uint8_t bus = 0xFF);
void gunkdong_twai_service();

bool     gunkdong_twai_is_enabled(uint8_t bus);
bool     gunkdong_twai_is_listen_only(uint8_t bus);
uint32_t gunkdong_twai_get_bitrate(uint8_t bus);
uint8_t  gunkdong_twai_get_error_flags(uint8_t bus);
uint32_t gunkdong_twai_get_rx_missed(uint8_t bus);
uint32_t gunkdong_twai_get_err_isr_count();
uint32_t gunkdong_twai_get_rx_count(uint8_t bus);
uint32_t gunkdong_twai_get_tx_count(uint8_t bus);
void     gunkdong_twai_note_synthetic_rx(uint8_t bus);
void     gunkdong_twai_reset_bus_counters();
void     gunkdong_twai_note_can_vbat_mv(uint16_t mv);
uint16_t gunkdong_peek_vbat_mv();
uint16_t gunkdong_get_cached_vbat_mv(bool *out_adc_populated = nullptr);

using GdTwaiHilVirtualTxHook = void (*)(uint8_t bus, uint32_t id, bool extd, bool rtr,
                                        const uint8_t *data, uint8_t dlc);
void     gunkdong_twai_set_hil_storm_mode(bool active, GdTwaiHilVirtualTxHook tx_hook = nullptr);
bool     gunkdong_twai_is_hil_storm_mode();
void     gunkdong_twai_hil_inject_rx(const GunkCanMsg &msg);

void      gunkdong_swcan_set_mode(SwcanMode mode, bool auto_reconfig_bitrate = true);
SwcanMode gunkdong_swcan_get_mode();
bool      gunkdong_swcan_hvwu_pulse(uint32_t wake_id = 0x100,
                                    uint16_t pulse_ms = 5,
                                    uint16_t settle_ms = 150);
uint32_t  gunkdong_swcan_get_hvwu_pulse_count();

uint16_t gunkdong_read_vbat_mv(bool *out_adc_populated = nullptr);
uint16_t gunkdong_read_vbat_adc_only_mv(uint16_t *out_raw_adc_mv = nullptr);
void     gunkdong_vbat_get_cal(GdVbatCalConfig &out_cal);
bool     gunkdong_vbat_set_cal(uint32_t ratio_milli, uint16_t diode_offset_mv, bool persist_nvs = true);
void     gunkdong_vbat_factory_reset();
