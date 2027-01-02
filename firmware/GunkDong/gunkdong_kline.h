/*
 * GunkDong(TM) v2.1.0 - Dual TLIN1027DRQ1 K-Line Engine (OBD Pin 7 & Saab Pin 8)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Drives two optional TI TLIN1027DRQ1 (SOIC-8, no dominant-state timeout)
 * transceivers on Serial1 (HardwareSerial(1)):
 *   - TLIN1027 #1 (K1) -> OBD Pin 7 (EN = GPIO1,  RX = GPIO17, TX = GPIO16)
 *   - TLIN1027 #2 (K2) -> OBD Pin 8 (EN = GPIO6,  RX = GPIO7,  TX = GPIO16)
 *
 * Native GM Tech2Win ISO 22900-2 (GunkDongleDPDU.dll) & SAE J2534-1/2 v2.1.0 Compliance:
 *   - Glitch-free boot: holds EN7=LOW & EN8=LOW, TX=HIGH (recessive), mutual-exclusive
 *     K-only routing (0x0700 / 0x0708 -> K1 Pin 7; 0x0800 -> K2 Pin 8; L-line nibble ignored
 *     so Saab Pin 8 ABS is never pulsed as an L-line).
 *   - Live TX->RX single-wire loopback echo verification & stripping: confirms TLIN1027
 *     hardware is physically populated & powered on every init/TX; fails fast with
 *     KLINE_ERR_UNPOPULATED -> J2534 ERR_TIMEOUT ("K-Line transceiver not populated")
 *     on CAN-only boards while keeping 100% of dual-CAN features unaffected.
 *   - Configurable J2534-1 TIDLE (incl. 0 / 1 ms for Tech2Win ISO_P2MAX), TINIL (25 ms),
 *     TWUP (50 ms -> 25 ms HIGH), P1..W5, W0, PARITY, DATA_BITS, and FIVE_BAUD_MOD.
 *   - 5-Baud Init (FIVE_BAUD_INIT) with microsecond 0x55 sync-byte pulse-width auto-baud
 *     detection (snapping cleanly to 8192, 9600, 10400, etc.) + FIVE_BAUD_MOD == 0 (wait ~addr)
 *     and FIVE_BAUD_MOD == 1 (Saab SRS KW82 @ 8192 baud: immediate return after ~KB2 with
 *     continuous UART1 RX buffering so early ECU frames are preserved).
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>

enum KlineStatus : uint8_t {
  KLINE_OK = 0,
  KLINE_ERR_UNPOPULATED,
  KLINE_ERR_BAD_PIN,
  KLINE_ERR_INIT_TIMEOUT,
  KLINE_ERR_HANDSHAKE,
};

struct KlineInitResult {
  KlineStatus status;
  uint8_t     obd_pin;
  uint8_t     kw1;
  uint8_t     kw2;
  uint8_t     rx_len;
  uint32_t    detected_baud;
  uint8_t     rx_buf[64];
};

struct KlineJ2534Params {
  uint16_t p1_min_ms;      // Default 0 ms
  uint16_t p1_max_ms;      // Default 20 ms
  uint16_t p2_min_ms;      // Default 25 ms
  uint16_t p2_max_ms;      // Default 50 ms
  uint16_t p3_min_ms;      // Default 55 ms
  uint16_t p3_max_ms;      // Default 5000 ms
  uint16_t p4_min_us;      // Default 5000 us
  uint16_t p4_max_us;      // Default 20000 us
  uint16_t w0_ms;          // Default 300 ms
  uint16_t w1_ms;          // Default 300 ms
  uint16_t w2_ms;          // Default 20 ms
  uint16_t w3_ms;          // Default 20 ms
  uint16_t w4_ms;          // Default 30 ms
  uint16_t w5_ms;          // Default 300 ms
  uint16_t tidle_ms;       // Default 300 ms (accepts 0 or 1 ms!)
  uint16_t tinil_ms;       // Default 25 ms
  uint16_t twup_ms;        // Default 50 ms (T_iniH = twup_ms - tinil_ms = 25 ms)
  uint8_t  parity;         // 0 = NO_PARITY, 1 = ODD_PARITY, 2 = EVEN_PARITY
  uint8_t  data_bits;      // 8 (default) or 7
  uint8_t  five_baud_mod;  // 0 = wait ~addr (KW2000/ISO9141), 1 = no ~addr (KW82/KW81)
};

void        gunkdong_kline_boot_init();
bool        gunkdong_kline_probe_pin(uint8_t obd_pin);
bool        gunkdong_kline_is_populated(uint8_t obd_pin, bool reprobe_if_false = true);

KlineStatus gunkdong_kline_select_pin(uint8_t obd_pin,
                                      uint32_t baud = 10400UL,
                                      uint16_t p4_us = 5000U,
                                      bool echo_strip = true,
                                      bool allow_dual = false,
                                      bool require_probe = true);
void        gunkdong_kline_close();

uint8_t     gunkdong_kline_get_active_pin();
uint32_t    gunkdong_kline_get_baud();
bool        gunkdong_kline_is_session_open();

void        gunkdong_kline_reset_j2534_params();
void        gunkdong_kline_get_j2534_params(KlineJ2534Params &out_p);
void        gunkdong_kline_set_j2534_params(const KlineJ2534Params &p);

void        gunkdong_kline_set_timing(uint16_t p1_max_ms, uint16_t p2_max_ms,
                                      uint16_t p3_min_ms, uint16_t p4_min_us);
void        gunkdong_kline_get_timing(uint16_t &p1_max_ms, uint16_t &p2_max_ms,
                                      uint16_t &p3_min_ms, uint16_t &p4_min_us);
uint8_t     gunkdong_kline_calc_checksum(const uint8_t *data, size_t len);

KlineInitResult gunkdong_kline_fast_init(uint8_t obd_pin,
                                         uint32_t baud,
                                         const uint8_t *start_req,
                                         uint8_t start_req_len);

KlineInitResult gunkdong_kline_slow_init_5baud(uint8_t obd_pin,
                                               uint8_t addr_7bit,
                                               uint32_t baud,
                                               bool iso9141_mode);

size_t      gunkdong_kline_tx_bytes(const uint8_t *data, size_t len);
KlineStatus gunkdong_kline_tx_bytes_checked(const uint8_t *data, size_t len, size_t *out_sent = nullptr);
size_t      gunkdong_kline_rx_read(uint8_t *out_buf, size_t max_len, uint32_t wait_first_ms = 0, uint32_t inter_byte_ms = 25);
size_t      gunkdong_kline_poll_frame(uint8_t *out_buf, size_t max_len, uint32_t *out_start_us = nullptr);
void        gunkdong_kline_clear_rx();
int         gunkdong_kline_available();
uint32_t    gunkdong_kline_get_rx_count();
uint32_t    gunkdong_kline_get_tx_count();
void        gunkdong_kline_reset_counters();
