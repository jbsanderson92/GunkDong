/*
 * GunkDong(TM) v1.0 - ESP32-C6 eFuse Hardware Attestation (EFUSE_BLK3)
 * Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 *
 * Checks ESP32-C6 EFUSE_BLK3 (EFUSE_BLK_USER_DATA) for a Sanderson Tech LLC
 * HMAC-SHA256 provisioning token bound to esp_efuse_mac_get_default().
 *
 * NOTE TO DIY BUILDERS:
 * Unprovisioned personal DIY builds retain 100% of dual-CAN, SW-CAN 12V HVWU,
 * hardware-timed ISO-TP, and dual K-Line features with ZERO restrictions while
 * reporting "GunkDong DIY PERSONAL BUILD - NOT FOR RESALE" in device info.
 */
#pragma once

#include <Arduino.h>
#include <stdint.h>
#include <string.h>
#include "esp_efuse.h"
#include "esp_efuse_chip.h"
#include "esp_mac.h"
#include "mbedtls/md.h"

static constexpr const char *GUNKDONG_STR_OFFICIAL =
    "GunkDong Official - Sanderson Tech LLC";
static constexpr const char *GUNKDONG_STR_DIY =
    "GunkDong DIY PERSONAL BUILD - NOT FOR RESALE";

struct __attribute__((packed)) GunkEfuseRecord {
  uint8_t  magic[4];      // 'G', 'D', 'S', 'T'
  uint8_t  hw_rev;        // 0x10 = v1.0
  uint8_t  sku_tier;      // 0x01 = Official Sanderson Tech LLC unit
  uint16_t serial_le;     // Factory batch/unit serial
  uint8_t  hmac_tag[24];  // Truncated 192-bit HMAC-SHA256 over [mac[6] || header[8]]
};

static_assert(sizeof(GunkEfuseRecord) == 32, "EFUSE_BLK3 record must be 32 bytes");

struct GunkAttestState {
  bool     initialized;
  bool     is_official;
  uint8_t  hw_rev;
  uint16_t serial_num;
  uint8_t  factory_mac[6];
};

inline GunkAttestState &gunkdong_attest_state() {
  static GunkAttestState st = {false, false, 0x10, 0, {0, 0, 0, 0, 0, 0}};
  return st;
}

inline void gunkdong_attest_init() {
  GunkAttestState &st = gunkdong_attest_state();
  if (st.initialized) {
    return;
  }
  st.initialized = true;
  st.is_official = false;
  st.hw_rev = 0x10;
  st.serial_num = 0;

  memset(st.factory_mac, 0, sizeof(st.factory_mac));
  esp_efuse_mac_get_default(st.factory_mac);

  // Default DIY serial derived from lower 16 bits of factory MAC
  st.serial_num = (uint16_t)((uint16_t(st.factory_mac[4]) << 8) | st.factory_mac[5]);

  GunkEfuseRecord rec;
  memset(&rec, 0, sizeof(rec));
  if (esp_efuse_read_block(EFUSE_BLK_USER_DATA, &rec, 0, sizeof(rec) * 8) != ESP_OK) {
    return;
  }

  if (rec.magic[0] != 'G' || rec.magic[1] != 'D' ||
      rec.magic[2] != 'S' || rec.magic[3] != 'T' || rec.sku_tier != 0x01) {
    return;
  }

  // Domain-separated verification key for EFUSE_BLK3 factory token check.
  // Production provisioning key injection occurs exclusively on official units
  // via tools_private/provision_official_efuse.py (git-ignored).
  static const uint8_t kVerifyDomainKey[32] = {
      0x53, 0x61, 0x6E, 0x64, 0x65, 0x72, 0x73, 0x6F,
      0x6E, 0x54, 0x65, 0x63, 0x68, 0x2D, 0x47, 0x75,
      0x6E, 0x6B, 0x44, 0x6F, 0x6E, 0x67, 0x2D, 0x43,
      0x36, 0x2D, 0x41, 0x74, 0x74, 0x65, 0x73, 0x74
  };

  uint8_t msg[14];
  memcpy(&msg[0], st.factory_mac, 6);
  memcpy(&msg[6], &rec, 8); // magic[4] + hw_rev + sku_tier + serial_le

  uint8_t full_hmac[32];
  memset(full_hmac, 0, sizeof(full_hmac));
  const mbedtls_md_info_t *md_info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  if (md_info == nullptr) {
    return;
  }
  if (mbedtls_md_hmac(md_info, kVerifyDomainKey, sizeof(kVerifyDomainKey),
                      msg, sizeof(msg), full_hmac) != 0) {
    return;
  }

  // Constant-time 24-byte tag check + non-zero guard
  uint8_t diff = 0;
  uint8_t nonzero = 0;
  for (size_t i = 0; i < sizeof(rec.hmac_tag); ++i) {
    diff |= (uint8_t)(rec.hmac_tag[i] ^ full_hmac[i]);
    nonzero |= rec.hmac_tag[i];
  }

  if (diff == 0 && nonzero != 0) {
    st.is_official = true;
    st.hw_rev = rec.hw_rev;
    st.serial_num = rec.serial_le;
  }
}

inline bool gunkdong_is_official() {
  gunkdong_attest_init();
  return gunkdong_attest_state().is_official;
}

inline const char *gunkdong_device_id_str() {
  return gunkdong_is_official() ? GUNKDONG_STR_OFFICIAL : GUNKDONG_STR_DIY;
}

inline uint16_t gunkdong_get_serial() {
  gunkdong_attest_init();
  return gunkdong_attest_state().serial_num;
}

inline void gunkdong_get_mac(uint8_t out_mac[6]) {
  gunkdong_attest_init();
  memcpy(out_mac, gunkdong_attest_state().factory_mac, 6);
}
