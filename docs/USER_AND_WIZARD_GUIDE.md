# Gunk v3.0.0 — Mechanic User, Workspace & Step-Wizard Guide

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.**

---

## 1. True Black AMOLED Interface & Mandatory `[ READ CAR ]` Safety Gate

- **Out-of-the-Box True Black AMOLED:** `GunkDongleSuite_9440.exe` and `Gunk68K.exe` default to **True Black AMOLED** (`#000000` viewport, `#0A0A0E` surfaces, `#14141C` cards) with Windows 10/11 dark window chrome and owner-drawn controls across all 5 selectable cockpit themes (changeable under **Settings & Handheld** alongside the optional **`Technical Hex View: OFF / ON`** developer toggle).
- **Native Windows 10/11 Bluetooth LE & Wired USB-C:** Connect `GunkDong` either over USB-C or wirelessly via built-in Windows 10/11 WinRT Bluetooth LE (auto-discovered in the top bar with a live 4-bar RSSI meter and **zero OS pairing popups**) or paired BLE 5.0 on the `GunkDiag` ESP32-P4 Handheld.
- **Auto-VIN `[ READ CAR ]` & Instant Status Pills:**
  - When `GunkDong` sees vehicle power (`VBAT >= 11.0 V`) with ignition `ON`, `READ CAR` runs automatically in `< 250 ms` (or click **`[ READ CAR ]`** after turning the key to `ON`).
  - All vehicle write tools, key wizards, module settings, SRS light resets, Cluster Info HUD writes, and `[ Start Engine ]` remain safely locked offline until `READ CAR` verifies a live vehicle response.
  - Once unlocked, **Module Upgrades & Options** displays instant mechanic-friendly status pills:
    * **`GUNKED (v3)`** (Emerald) — Custom Gunk upgrade active & synced in `03_CIM` `DID 0xF8`
    * **`STOCK — UPDATE AVAILABLE`** (Amber) — Newer factory stock calibration ready in onboard `.gpack`
    * **`FACTORY STOCK (UPGRADE READY)`** (Blue) — Latest factory software running; Gunk Custom Upgrade ready
    * **`LATEST FACTORY STOCK`** (Neutral) — Up-to-date factory calibration verified

---

## 2. SD-Card-Free Multi-Year `.gpack` (`2003–2011` `9440` & `2006–2010` `9460`)

- Public GitHub releases ship with **zero copyrighted OEM bytes**.
- In `GunkDongleSuite_9440.exe` (**Settings & Handheld**) or the 1-Click Workspace Wizard, point the Suite at your local calibration archive to compile a deduplicated, SHA-256-verified **`gunk_my03_11.gpack`** (`GPK1` XOR-delta container) and push it directly into the ESP32-P4 Handheld's `3.31 MB` internal `spiffs` vault over USB (`--push-gpack-usb`) or Wi-Fi 6 (`--push-gpack-wifi`).
- Inside **Module Upgrades & Options** (`Steering Lock & Keys (CIM)`, `Front Fusebox & Lights (UEC)`, `Rear Fusebox & Lights (REC)`, `Climate & Heated Seats (ACC)`, `Body & Locks (BCM)`, `Driver & Passenger Doors`, `Gauge Cluster (MIU)`), tap any module to choose:
  1. **`Install Custom Upgrade`**
  2. **`Change Module Settings`** (`< 1 s` `$3B` live option coding)
  3. **`Restore / Update Factory Stock Software`** (strictly guarded by Era A `2003–2005`, Era B `2006`, and Era C `2007–2011` / `9460` hardware part-number shields)

---

## 3. `Gunk68K` — 68EC020 Diagnostic Card Emulator & 1-Click Workspace Prep Gate

- **Smart `32 MB` Card Auto-Finder & Mandatory Prep Gate:** Launching `Gunk68K.exe` (either from the Blue Square **`GUNK / 68K`** tile in `GunkDongleSuite_9440.exe` or directly from Windows Explorer) verifies your workspace SHA-256 manifest before booting the 68EC020 VM.
- If unconfigured, the **1-Click Workspace Setup Wizard** automatically scans local folders and USB/SD drives for valid `33,554,432-byte` (`32 MB`) 68EC020 PCMCIA card images by reset-vector signature, clones a read-only protected working image backed by a `< 1 ms`-resettable `.cow` Copy-on-Write overlay (**0-bit mutation** to your master file), indexes your local calibration archive + offline security tables, and optionally syncs your ESP32-P4 Handheld.
- **Seamless Link Handoff & Silent Background Calibrator:** Clicking **`GUNK / 68K`** in the Suite pauses the Suite's USB or WinRT BLE link, hands it directly to `Gunk68K.exe` with zero-click offline security access and hardware-staged module programming, and automatically resumes the Suite link when `Gunk68K.exe` closes.

---

## 4. Guided Step-by-Step Mechanic Wizards & `Cluster Info HUD`

- **Zero-Hex-Code Key Wizards:**
  - **`Add New Blank Key`:** Verifies live car + working Key #1 in `ON`, saves a verified `512 B` `93LC66A` backup, holds the ISM rotation gate unlocked while inhibiting starter crank, guides swapping in blank Key #2 to `ON`, and marries transponder + remote fob cleanly.
  - **`Share Existing Key Across 2–5 Cars`:** Step 1 reads Donor CIM `ISK` + key `IDE` over CAN while Donor Key is `ON`; Step 2 backs up Target Car EEPROM, holds ISM rotation unlocked with crank inhibited, verifies live coil `IDE`, pairs into secondary flash slots `#2..#5` without altering Key #1, and updates `DID 0xF8`.
- **CIM-Native Engine Start (`[ Start Engine ]` & 4th-Button Fob Hold):** When a valid married key is physically seated in ISM at **`ON`** with `RPM == 0`, `Speed == 0`, `Park/Neutral` (or clutch depressed), and `VBAT >= 10.2 V`, `03_CIM` executes a native P-Bus crank sequence (`+54` load-shed, automatic release at `RPM >= 650` for `250 ms` or `3.5 s` timeout).
- **`2007–2011` `9440` & `9460` `Cluster Info HUD`:** Steering-wheel-controlled (`CLR` / `SET` / thumbwheel) in-cluster telemetry displaying live Boost, Coolant Temp, Battery Voltage, Torque/Power, Ethanol/DPF status, and 3-blink comfort turn signals directly on the factory gauge cluster screen.
- **`Airbag & Seatbelt SRS`:** Clear `AIRBAG LIGHT: OFF / ON` banner, live Ohm loop table (`1.8–3.6 Ω [GOOD]`, `> 4.5 Ω [OPEN — CHECK UNDER-SEAT PLUG / CLOCKSPRING]`, `< 1.3 Ω [SHORTED]`, `Not Equipped`), and GMW3110 `$04` reset with post-clear verification.
- **Wireless Firmware Updates:** Update `GunkDong` (`ESP32-C6` Dual-OTA `ota_0 <-> ota_1`) over USB-C or Bluetooth LE (`~22 s`), and update `GunkDiag` (`ESP32-P4`) over USB, Wi-Fi 6 (`~5 s`), or BLE 5.0 with SHA-256 verification and automatic bootloader rollback protection.
