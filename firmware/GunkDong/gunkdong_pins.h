/*
 * GunkDong(TM) v2.0 - Locked ESP32-C6 Hardware Pinout & Configuration
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Clean-room implementation for ESP32-C6 (arduino-esp32 v3.3.0+).
 * Zero third-party libraries required.
 */
#pragma once

#include <stdint.h>

#define GUNKDONG_FW_MAJOR        3
#define GUNKDONG_FW_MINOR        0
#define GUNKDONG_FW_PATCH        0
#define GUNKDONG_FW_VERSION_STR  "3.0.0"
#define GUNKDONG_HW_REV          0x20

// ============================================================================
// 1. REQUIRED CORE TRANSCEIVERS (2003-2011 Saab 9-3 NG P-Bus & I-Bus)
// ============================================================================

// TWAI0: High-Speed P-Bus (ISO 11898-2, default 500 kbps, OBD Pins 6 & 14)
// Transceiver: VP230 (SN65HVD230, 3.3V single-supply) with 120-ohm termination resistor removed.
// NOTE: NXP TJA1040/TJA1050/TJA1051 is the factory HS-CAN transceiver onboard most vehicle P-Bus
// modules (CIM, ECM, TCM, MIU, ESP), which is why TJA1051T/3 is referenced for custom PCB builds;
// TJA1051T/3 requires dual 5V VCC (Pin 3) + 3.3V VIO (Pin 5) supplies and is NOT a 3.3V VP230 drop-in.
static constexpr int PIN_PBUS_TX      = 20;
static constexpr int PIN_PBUS_RX      = 19;
static constexpr uint32_t PBUS_DEFAULT_BITRATE = 500000UL;

// TWAI1: Single-Wire I-Bus (GMW3089 SW-CAN, default 33.333 / 83.333 kbps, OBD Pin 1)
// Transceiver: Melexis TH8056KDC or NCV7356 + 6.49k CANH-LOAD + 10k RXD pull-up to 3V3.
static constexpr int PIN_IBUS_TX      = 18;
static constexpr int PIN_IBUS_RX      = 14;
static constexpr uint32_t IBUS_NORMAL_BITRATE  = 33333UL;
static constexpr uint32_t IBUS_HISPEED_BITRATE = 83333UL;

// TH8056KDC / NCV7356 Mode Control Pins:
//   (M0=0, M1=0) = Sleep
//   (M0=1, M1=0) = 83.333 kbps High-Speed
//   (M0=0, M1=1) = 12V High-Voltage Wake-Up (HVWU) pulse
//   (M0=1, M1=1) = 33.333 kbps Normal
static constexpr int PIN_SWCAN_M0     = 2;
static constexpr int PIN_SWCAN_M1     = 3;

// Official Standard VBAT Analog Sense (Capless 220k / 15k divider from OBD Pin 16 +12V -> GPIO0).
// - GPIO0 = ADC1_CH0 (left-edge pad "0" on ESP32-C6 SuperMini, 3rd pin below TX/RX).
// - Default BOM: R1 = 220 kOhm (+12V -> GPIO0), R2 = 15 kOhm (GPIO0 -> GND), no external capacitor needed.
// - Ratio = (220 + 15) / 15 = 15.667x (15667 milli-ratio, auto-selects ADC_2_5db 0-1300 mV range).
// - Alternate resistor pairs (220k/18k, 220k/10k, 200k/10k, 150k/10k, 100k/10k,
//   or legacy 100k/22k [5.55x — requires external 3.3V Zener clamp on GPIO0])
//   and optional post-Schottky diode drop offset (0..600 mV) are configurable in C6 NVS via Page 3.
// - WARNING: NEVER connect +12V or the divider to the round underside B+/B- LiPo battery charger pads!
// - Honest hardware reporting: returns 0 mV on an unpowered USB-only bench (NO fake 12.6V fallback).
static constexpr int      PIN_VBAT_ADC                 = 0;
static constexpr uint32_t VBAT_DIV_R_TOP_OHM           = 220000UL;
static constexpr uint32_t VBAT_DIV_R_BOT_OHM           = 15000UL;
static constexpr uint32_t VBAT_DEFAULT_RATIO_MILLI     = 15667UL; // (220k + 15k) / 15k * 1000
static constexpr uint16_t VBAT_DEFAULT_DIODE_OFFSET_MV = 0U;      // 0..600 mV post-diode trim
static constexpr uint32_t VBAT_ADC_MIN_VALID_MV        = 120UL;   // < 120 mV on GPIO0 => 0 mV (USB bench)

// Onboard WS2812 RGB Status LED (driven via built-in rgbLedWrite())
static constexpr int PIN_STATUS_RGB   = 8;
// Dedicated Onboard Blue LED ("15" / GPIO15, active-HIGH) - Pure Bluetooth Status
static constexpr int PIN_BLE_STATUS_LED = 15;
// Onboard BOOT Tactile Button (GPIO9, active-LOW, INPUT_PULLUP) - 3.0s Hold Factory Reset
static constexpr int PIN_FACTORY_RESET_BTN = 9;

// ============================================================================
// 2. OPTIONAL DUAL TLIN1027DRQ1 K-LINE STAGE (OBD Pin 7 & Saab Pin 8)
//    Primarily for 1998-2010 Saab 9-5 (incl. 2006-2010 facelift),
//    1998-2003 OG 9-3, and ISO 9141-2 / ISO 14230-4 (KWP2000) vehicles.
// ============================================================================

// Set KLINE_SHARED_RX_PIN to 1 only if a DIY builder ties both open-drain
// TLIN1027DRQ1 Pin 1 (RXD) outputs together onto GPIO17.
#ifndef KLINE_SHARED_RX_PIN
#define KLINE_SHARED_RX_PIN 0
#endif

static constexpr int PIN_KLINE_TX     = 16; // Shared TXD -> Pin 4 of BOTH TLIN1027DRQ1 ICs
static constexpr int PIN_KLINE7_RX    = 17; // TLIN1027 #1 Pin 1 (RXD) - OBD Pin 7
static constexpr int PIN_KLINE7_EN    = 1;  // TLIN1027 #1 Pin 2 (EN, active-HIGH) - OBD Pin 7
#if KLINE_SHARED_RX_PIN
static constexpr int PIN_KLINE8_RX    = 17; // Shared open-drain RXD on GPIO17
#else
static constexpr int PIN_KLINE8_RX    = 7;  // TLIN1027 #2 Pin 1 (RXD) - OBD Pin 8
#endif
static constexpr int PIN_KLINE8_EN    = 6;  // TLIN1027 #2 Pin 2 (EN, active-HIGH) - OBD Pin 8
