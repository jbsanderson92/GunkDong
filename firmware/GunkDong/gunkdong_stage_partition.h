#pragma once
/*
 * gunkdong_stage_partition.h - WDT-Safe 4 MB Dual-OTA Flash Staging & Digest Verifier
 * Partition layout:
 *   app0       : 0x010000 (1,376,256 B / 1.3125 MB, ota_0)
 *   app1       : 0x160000 (1,376,256 B / 1.3125 MB, ota_1)
 *   blkx_stage : 0x2B0000 (1,310,720 B / 1.2500 MB, 4 KB sector aligned)
 *   blkx_meta  : 0x3F0000 (   65,536 B / 64.000 KB, 4 KB sector aligned)
 */
#include <Arduino.h>
#include <esp_partition.h>
#include <mbedtls/sha256.h>
#include <stddef.h>
#include <stdint.h>
#include <cstring>

struct GdStagePartitions {
  const esp_partition_t* stage = nullptr;
  const esp_partition_t* meta  = nullptr;
  uint32_t               erasedBytes = 0U;
};

inline GdStagePartitions& gdStageState() {
  static GdStagePartitions s;
  return s;
}

inline bool gdStageInitPartitions() {
  GdStagePartitions& s = gdStageState();
  if (!s.stage) {
    s.stage = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "blkx_stage");
  }
  if (!s.meta) {
    s.meta = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "blkx_meta");
  }
  return (s.stage != nullptr) && (s.meta != nullptr);
}

inline uint32_t gdStageCapacityBytes() {
  return gdStageInitPartitions() ? static_cast<uint32_t>(gdStageState().stage->size) : 0U;
}

// Sector-aligned (4,096 B) chunked erase with 1-tick yields every 64 KB so BLE/USB/TWDT stay healthy
inline bool gdStageEraseForBytes(uint32_t neededBytes) {
  if (!gdStageInitPartitions() || neededBytes == 0U) return false;
  GdStagePartitions& s = gdStageState();
  const uint32_t aligned = (neededBytes + 0xFFFUL) & ~0xFFFUL;
  if (aligned > s.stage->size) return false;

  static constexpr uint32_t kEraseSlice = 0x10000UL; // 64 KB per slice
  uint32_t off = 0U;
  while (off < aligned) {
    uint32_t step = aligned - off;
    if (step > kEraseSlice) step = kEraseSlice;
    if (esp_partition_erase_range(s.stage, off, step) != ESP_OK) {
      s.erasedBytes = 0U;
      return false;
    }
    off += step;
    if (off < aligned) {
      delay(1);
    }
  }
  s.erasedBytes = aligned;
  return true;
}

inline bool gdStageWriteChunk(uint32_t dstOffset, const void* src, size_t len) {
  if (!gdStageInitPartitions() || !src || len == 0U) return false;
  GdStagePartitions& s = gdStageState();
  if ((static_cast<uint64_t>(dstOffset) + len) > s.stage->size) return false;
  if ((dstOffset + len) > s.erasedBytes) return false;
  return esp_partition_write(s.stage, dstOffset, src, len) == ESP_OK;
}

inline bool gdStageReadChunk(uint32_t srcOffset, void* dst, size_t len) {
  if (!gdStageInitPartitions() || !dst || len == 0U) return false;
  const esp_partition_t* p = gdStageState().stage;
  if ((static_cast<uint64_t>(srcOffset) + len) > p->size) return false;
  return esp_partition_read(p, srcOffset, dst, len) == ESP_OK;
}

inline uint32_t gdStageCrc32Update(uint32_t crc, const uint8_t* buf, size_t len) {
  uint32_t c = ~crc;
  for (size_t i = 0U; i < len; ++i) {
    c ^= buf[i];
    for (uint8_t b = 0U; b < 8U; ++b) {
      c = (c >> 1U) ^ (0xEDB88320UL & (0UL - (c & 1UL)));
    }
  }
  return ~c;
}

// On-chip streaming IEEE CRC-32 + SHA-256 verification over blkx_stage BEFORE any CAN erase/flash
inline bool gdStageVerifyDigests(uint32_t totalLen,
                                 uint32_t expectedCrc32,
                                 const uint8_t* expectedSha256OrNull,
                                 uint32_t* outActualCrc32 = nullptr,
                                 uint8_t* outActualSha256_32 = nullptr) {
  if (!gdStageInitPartitions() || totalLen == 0U) return false;
  const esp_partition_t* p = gdStageState().stage;
  if (totalLen > p->size) return false;

  uint8_t chunk[1024];
  uint32_t crc = 0U;
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  if (mbedtls_sha256_starts(&sha, 0) != 0) {
    mbedtls_sha256_free(&sha);
    return false;
  }

  uint32_t off = 0U;
  uint32_t sinceYield = 0U;
  while (off < totalLen) {
    const uint32_t take = ((totalLen - off) > sizeof(chunk)) ? static_cast<uint32_t>(sizeof(chunk)) : (totalLen - off);
    if (esp_partition_read(p, off, chunk, take) != ESP_OK) {
      mbedtls_sha256_free(&sha);
      return false;
    }
    crc = gdStageCrc32Update(crc, chunk, take);
    if (mbedtls_sha256_update(&sha, chunk, take) != 0) {
      mbedtls_sha256_free(&sha);
      return false;
    }
    off += take;
    sinceYield += take;
    if (sinceYield >= 0x10000UL) {
      sinceYield = 0U;
      delay(1);
    }
  }

  uint8_t digest[32]{};
  const int rcFin = mbedtls_sha256_finish(&sha, digest);
  mbedtls_sha256_free(&sha);
  if (rcFin != 0) return false;

  if (outActualCrc32) *outActualCrc32 = crc;
  if (outActualSha256_32) memcpy(outActualSha256_32, digest, 32U);

  if (crc != expectedCrc32) return false;
  if (expectedSha256OrNull != nullptr) {
    bool nonZeroSha = false;
    for (size_t i = 0U; i < 32U; ++i) {
      if (expectedSha256OrNull[i] != 0U) { nonZeroSha = true; break; }
    }
    if (nonZeroSha && memcmp(digest, expectedSha256OrNull, 32U) != 0) return false;
  }
  return true;
}

inline bool gdStageWriteMetaSector0(const void* meta, size_t len) {
  if (!gdStageInitPartitions() || !meta || len == 0U || len > 4096U) return false;
  const esp_partition_t* m = gdStageState().meta;
  if (esp_partition_erase_range(m, 0U, 4096U) != ESP_OK) return false;
  return esp_partition_write(m, 0U, meta, len) == ESP_OK;
}

inline bool gdStageReadMetaSector0(void* outMeta, size_t len) {
  if (!gdStageInitPartitions() || !outMeta || len == 0U || len > 4096U) return false;
  return esp_partition_read(gdStageState().meta, 0U, outMeta, len) == ESP_OK;
}

inline bool gdStageClearMetaSector0() {
  if (!gdStageInitPartitions()) return false;
  return esp_partition_erase_range(gdStageState().meta, 0U, 4096U) == ESP_OK;
}
