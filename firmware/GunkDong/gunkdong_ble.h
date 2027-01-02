/*
 * GunkDong(TM) v2.0 - Strict Single-Client BLE 4.0+/5.0 GATT Server (GunkDiag COBS OR Phone ELM327)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Strictly 1 BLE connection at a time (either the P4 handheld OR a phone OBD2 app when
 * the handheld is powered off / Bluetooth OFF / disconnected):
 *   - Native NimBLE synced address mode (CONFIG_BT_NIMBLE_HS_PVCY=1 compatible)
 *   - Open GATT by default (require_bonding == 0 -> zero SMP pairing / zero passkey)
 *   - Never re-advertises while a peer is connected; resumes advertising 150 ms after disconnect
 *   - Paced non-blocking ELM327 TX ring (>= 25 ms post-Write-ACK guard, 20 B chunks @ 15 ms)
 *
 * GATT Services (3 open services, zero SMP security flags):
 *   1. Veepeak / Viecar / Car Scanner Service (0xFFF0): 0xFFF1 (READ|NOTIFY), 0xFFF2 (WRITE|WRITE_NR)
 *   2. HM-10 / LELink Service (0xFFE0): 0xFFE1 (READ|WRITE|WRITE_NR|NOTIFY)
 *   3. GunkDiag COBS Native + ASCII "AT" NUS Fallback (6E400001-B5A3-F393-E0A9-E50E24DCCA9E)
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include "gunkdong_cobs_proto.h"

void     gunkdong_ble_init();
void     gunkdong_ble_get_config(GdBleConfig &out_cfg);
// Returns false if a GD_BLE_BIND_HOST_REQ bind was rejected (dongle bound to another handheld).
bool     gunkdong_ble_set_config(const GdBleConfig &cfg, bool save_nvs = true, bool from_usb = true);
void     gunkdong_ble_factory_reset();

bool     gunkdong_ble_is_connected();          // 1 BLE client connected
bool     gunkdong_ble_is_cobs_connected();     // connected client is GunkDiag COBS handheld
bool     gunkdong_ble_is_cobs_active();        // COBS client has exchanged frames
bool     gunkdong_ble_is_elm_active();         // connected client is 0xFFF0/0xFFE0/0x18F0/NUS ELM327 phone
bool     gunkdong_ble_is_elm_phone_connected();
int8_t   gunkdong_ble_get_rssi();

// 1-to-1 handheld lifetime binding (bound_host_id persisted in "gd_ble" NVS) + Windows Suite PC coexistence
uint32_t gunkdong_ble_get_bound_host_id();
bool     gunkdong_ble_cobs_peer_authorized();  // true ONLY for authenticated BLE COBS peer
void     gunkdong_ble_cobs_try_auth(uint32_t host_bind_id, bool from_usb = false);
void     gunkdong_ble_cobs_try_suite_auth(uint32_t host_bind_id, uint32_t suite_magic, bool from_usb = false);
void     gunkdong_ble_on_boot_button_tap();    // < 400 ms GPIO9 tap: 60s pairing window + wake BLE
void     gunkdong_ble_force_disconnect();      // Immediate BLE disconnect & adv stop on USB takeover
uint16_t gunkdong_ble_get_peer_mtu();          // Negotiated ATT MTU of active BLE peer (23 if none)

int      gunkdong_ble_cobs_available();
int      gunkdong_ble_cobs_read();
void     gunkdong_ble_cobs_write(const uint8_t *data, size_t len);
uint32_t gunkdong_ble_get_cobs_notif_count();
void     gunkdong_ble_reset_cobs_notif_count();

int      gunkdong_ble_elm_available();
int      gunkdong_ble_elm_read();
void     gunkdong_ble_elm_write(const uint8_t *data, size_t len);

// usb_host_active = active wired USB-C host session (COBS/J2534/GVRET or active <=15s ASCII session)
void     gunkdong_ble_service(bool bus_awake, bool usb_host_active);

// Implemented in GunkDong.ino for zero-pollution idle USB serial BLE diagnostics
bool     gunkdong_is_usb_idle();
uint32_t gunkdong_take_loop_max_us();
