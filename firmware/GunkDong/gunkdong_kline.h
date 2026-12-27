/*
 * GunkDong(TM) v1.0 - Optional Dual TLIN1027DRQ1 K-Line Engine (OBD Pin 7 & Pin 8)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Drives two optional TI TLIN1027DRQ1 (SOIC-8, no dominant-state timeout)
 * transceivers on Serial1 (HardwareSerial(1)):
 *   - TLIN1027 #1 -> OBD Pin 7 (EN = GPIO1,  RX = GPIO17, TX = GPIO16)
 *   - TLIN1027 #2 -> OBD Pin 8 (EN = GPIO6,  RX = GPIO7,  TX = GPIO16)
 *
 * Features:
 *   - Glitch-free boot: holds EN7=LOW & EN8=LOW (<12 uA Sleep), pre-drives
 *     GPIO16 TX = HIGH (recessive) before asserting either EN pin, and never
 *     enables both chips simultaneously unless explicitly requested.
 *   - Automatic hardware presence probe via single-wire TX->RX echo so NG9-3
 *     CAN-only builds without TLIN1027 populated return KLINE_UNPOPULATED /
 *     NO DATA cleanly while keeping 100% of CAN features unaffected.
 *   - Full ISO 14230-4 KWP2000 Fast Init (300 ms idle, 25.0 ms T_iniL, 25.0 ms
 *     T_iniH via esp_timer_get_time(), 10400 8N1) and ISO 9141-2 / KWP 5-Baud
 *     Slow Init (200.0 ms/bit 7O1 bit-bang, 0x55 + KW1/KW2 + ~KW2 handshake).
 *   - P4 inter-byte TX spacing (5 ms default) + automatic single-wire local TX
 *     echo stripping.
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
  uint8_t     rx_buf[32];
};

void        gunkdong_kline_boot_init();
bool        gunkdong_kline_probe_pin(uint8_t obd_pin);
bool        gunkdong_kline_is_populated(uint8_t obd_pin, bool reprobe_if_false = true);

KlineStatus gunkdong_kline_select_pin(uint8_t obd_pin,
                                      uint32_t baud = 10400UL,
                                      uint16_t p4_us = 5000U,
                                      bool echo_strip = true,
                                      bool allow_dual = false);
void        gunkdong_kline_close();

uint8_t     gunkdong_kline_get_active_pin();
uint32_t    gunkdong_kline_get_baud();
bool        gunkdong_kline_is_session_open();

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

size_t gunkdong_kline_tx_bytes(const uint8_t *data, size_t len);
size_t gunkdong_kline_rx_read(uint8_t *out_buf, size_t max_len, uint32_t wait_first_ms = 0, uint32_t inter_byte_ms = 25);
int    gunkdong_kline_available();
