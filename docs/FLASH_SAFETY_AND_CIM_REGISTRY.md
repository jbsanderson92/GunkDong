# Gunk v3.0.0 — Anti-Brick Staged Flash, Dual-OTA & On-CIM `DID 0xF8` Registry Architecture

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.**

---

## 1. Dual-MCU 4 MB (`ESP32-C6`) & 16 MB (`ESP32-P4`) Partition Architecture

To prevent a bumped USB-C cord, laptop crash, or dropped Bluetooth LE packet from ever interrupting an active ECU flash—and to enable brick-proof wireless firmware updates—`v3.0.0` pairs a **Dual-OTA + `1.25 MB` `blkx_stage`** layout on `GunkDong` (`ESP32-C6`) with a **Dual-Slot + `3.31 MB` SPIFFS Vault** layout on `GunkDiag` (`ESP32-P4`):

### A. 4 MB `GunkDong` (`ESP32-C6`) Custom Partition Layout (`partitions.csv`)

| Partition | Type / Subtype | Offset | Size | Role |
| :--- | :--- | :---: | :---: | :--- |
| `nvs` | `data` / `nvs` | `0x009000` | `20 KB` (`0x005000`) | Dual BLE host slots (`bhid` Handheld + `pcid` Windows WinRT), LED & `VBAT` trim |
| `otadata` | `data` / `ota` | `0x00E000` | `8 KB` (`0x002000`) | Atomic ESP-IDF Dual-OTA active boot slot selector |
| `app0` | `app` / `ota_0` | `0x010000` | `1.31 MB` (`0x150000`) | Primary `GunkDong` `v3.0.0` firmware (`~924 KB`, `> 450 KB` headroom) |
| `app1` | `app` / `ota_1` | `0x160000` | `1.31 MB` (`0x150000`) | Alternate Dual-OTA firmware slot for brick-proof USB & BLE 5.0 dongle updates |
| `blkx_stage` | `data` / `0x99` | `0x2B0000` | `1.25 MB` (`0x140000`) | On-dongle NOR flash staging partition for complete `GDJ2` ECU flash jobs |
| `blkx_meta` | `data` / `0x9A` | `0x3F0000` | `64 KB` (`0x010000`) | Crash-safe `BLKX` commit journal, SHA-256 digest & autonomous execution state |

### B. 16 MB `GunkDiag` (`ESP32-P4`) Custom Partition Layout (`partitions.csv`)

| Partition | Type / Subtype | Offset | Size | Role |
| :--- | :--- | :---: | :---: | :--- |
| `nvs` | `data` / `nvs` | `0x009000` | `20 KB` (`0x005000`) | Theme, UI settings, BLE peer bond & NVS cross-partition `boot_handoff` token |
| `otadata` | `data` / `ota` | `0x00E000` | `8 KB` (`0x002000`) | Dual-slot boot selector (`app0` Diagnostics <-> `app1` Open-Source Arcade) |
| `app0` | `app` / `ota_0` | `0x010000` | `6.25 MB` (`0x640000`) | `GunkDiag` `v3.0.0` diagnostic, Background Calibrator & wizard firmware |
| `app1` | `app` / `ota_1` | `0x650000` | `6.25 MB` (`0x640000`) | Standalone `GunkArcade_GPL` partition (`0` diagnostic code linked in) |
| `spiffs` | `data` / `spiffs` | `0xC90000` | `3.31 MB` (`0x350000`) | SD-free `gunk_my03_11.gpack`, `512 B` `93LC66A` backups, C6 OTA cache & `/flash_flight.log` |
| `sec_nvs` | `data` / `nvs` | `0xFE0000` | `64 KB` (`0x010000`) | User-imported offline `$27` security table vault (lazy-loaded on cold boot) |
| `coredump` | `data` / `coredump` | `0xFF0000` | `64 KB` (`0x010000`) | Post-mortem crash diagnostics |

---

## 2. Stage-Verify-Commit Autonomous `+12 V` ECU Flashing (`GDJ2` / `blkx_stage`)

1. **Full NOR Pre-Staging Before Touching CAN:** Whether connected via wired USB-C (`1024 B` chunks, `DTR=1, RTS=0` zero-reset) or wireless BLE 5.0 (`480 B` chunks over an 8-chunk sliding window / `MaxPduSize = 517`), the host uploads the entire RAM flash driver + target `.gbf` calibration into `GunkDong`'s `1.25 MB` `blkx_stage` partition first.
2. **On-Chip Cryptographic & Live-Vehicle Gate:** Before any `$28` communication-disable or `$34` erase frame is transmitted on CAN, `GunkDong` verifies streaming **IEEE CRC-32 + SHA-256** across NOR flash, confirms **`VBAT >= 10.70 V`**, **`RPM == 0`**, **`Vehicle Speed == 0`**, permanent bootloader address exclusion (`verifyNoBootloaderOverlap`), mandatory `512 B` `93LC66A` backup (for `03_CIM`), and completes the **`$27` SecurityAccess** handshake (with `10.5 s` keepalive retry on `NRC 0x37` and zero-key pre-TX abort).
3. **Autonomous OBD `+12 V` Completion:** Once `GDJ_OP_COMMIT_POINT` is journaled to `blkx_meta` and `$34` erase starts (tracking multi-frame `7F 34 78` `ResponsePending` windows up to `45 s`), `GunkDong` streams every `$36` block (`STmin >= 1,200 µs` on `500k` HS-CAN; `STmin >= 5,000 µs` on `33.333k` SW-CAN; `P3_client >= 12–20 ms`), verifies Stage-C **`$A2 == 0xE2 0x00`** (including 3-bank `MCRF4XX` CRCs), and broadcasts `3x` `[FE 01 20 ...]` ReturnToNormal + `U21xx` cleanup autonomously on OBD `+12 V` power even if the USB cord or BLE link drops mid-flash.

---

## 3. On-CIM Vehicle Gunk Registry (`DID 0xF8`) & `< 250 ms` `READ CAR` Auto-Heal

- **M16C Data-Flash `DID 0xF8` (`GunkCarRegistry`, 24 Bytes — Zero `93LC66A` Mutation):**
  - Gunk-upgraded `03_CIM` firmware implements fast read **`$1A 0xF8`** and `$27`-authenticated write **`$3B 0xF8`** storing `magic` (`0x474B` `"GK"`), `schemaVer` (`1`), `vinTailCrc16` (17-character VIN CRC-16 to detect a swapped CIM immediately), `gunkedMask16` (`CIM`, `UEC`, `REC`, `ACC`, `BCM`, `MIU/IPC`, `DDM`, `PDM`, `ECM`, `TCM`), `moduleRevAndOpts[10]`, and `crc16`.
  - Stored strictly in wear-leveled append slots inside **Renesas M16C internal Data Flash**—**never** touching or shifting any of the 24 factory `512 B` `93LC66A` immobilizer/ISK/VIN EEPROM blocks.
- **Two-Stage `< 250 ms` `GD_CMD_FAST_CAR_SCAN` (`READ CAR`):**
  - **Stage 1 (`< 25 ms` on `500k` P-Bus):** Reads `03_CIM` `$1A 0x90` (VIN), `$1A 0xCB/C1` (HW/SW PN), `$1A 0xF7` (CIM options), and `$1A 0xF8` (Car Registry) in one burst—instantly decoding Model Year (`2003–2011`), Platform (`9440` vs `9460`), and cached `GUNKED` / `STOCK` badges.
  - **Stage 2 (`~200 ms` Pipelined Verification & Auto-Sync):** Wakes SW-CAN once if quiet, verifies live `$1A` HW/SW/Gunk signatures across all body and powertrain modules, flags any module with a newer factory stock update in `.gpack`, and auto-heals `03_CIM` `$3B 0xF8` if a module was swapped or freshly programmed.

---

## 4. Hard SRS Pyrotechnic Safety Interlock (`0x250`)

Compile-time and runtime guards across `GunkDong`, `GunkDiag`, and `GunkDongleSuite_9440.exe` permanently block `$AE` (`DeviceControl`), `$31` (`RoutineControl`), `$30`, `$2E`, `$3B`, `$27`, `$34`, `$36`, and `$A5` on `0x250` (`SDM` Airbag/SRS). Only safe read-only diagnostics (`$1A`, `$22` squib loop Ohms, `$A9 81` on `0x550` UUDT + `0x650` ISO-TP, `$3E`) and `RPM == 0` / `B0051`-gated fault clear (**GMW3110 Service `$04 -> 0x44`**) are permitted.
