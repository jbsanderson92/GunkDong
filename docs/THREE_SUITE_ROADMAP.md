# Gunk v3.0.0 — Three-Suite Platform Architecture & Community Tester Roadmap

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.**

To keep vehicle menus uncluttered, keep onboard `.gpack` calibration containers compact (`~800 KB – 2.2 MB` for SD-card-free ESP32-P4 SPIFFS storage), and enforce strict compile-time isolation between incompatible ECU bootloaders and immobilizer memory maps, the desktop and handheld ecosystem is split into **three platform-code editions** sharing one common `GunkDong` hardware dongle (`v3.0.0`):

---

## 1. Edition Matrix (`include/suite_edition.h`)

| Edition Binary | Target Platform Codes & Years | Physical Buses on `GunkDong` | Security & Flash Architecture | Status |
| :--- | :--- | :--- | :--- | :---: |
| **`GunkDongleSuite_9440.exe`**<br>*(9440 & 9460 Platform Edition)* | **`9440`** (`2003–2014`) & **`9460`** (`2006–2010`) | `500 kbps` HS-CAN (Pins 6/14) + `33.333 / 83.333 kbps` SW-CAN (Pin 1 + `12 V` HVWU) | Renesas M16C `03_CIM` (`512 B` `93LC66A` + Data-Flash `DID 0xF8`), Era A/B/C `.gpack`, `Cluster Info HUD`, `AW55` `64 KB` CAL, `SDM` `$04` SRS | **Active `v3.0.0` Production Release** |
| **`GunkDongleSuite_9400_9600.exe`**<br>*(9400 & 9600 Dual-K-Line Edition)* | **`9600`** (`1998–2010`) & **`9400`** (`1998–2003`) | `500 kbps` P-Bus (`T7`/`T5`) + `47.619 kbps` I-Bus + **Isolated Dual K-Line (`U4` Pin 7 & `U5` Pin 8)** | `10.4 kbps` KWP2000 Fast-Init & `5-baud KW82` (`8192`/`9600`/`10400` baud) across body, immobilizer, climate, instrument, ABS/ESP & headlamp leveling modules (`9440` M16C `$A5`/`$34` compiled out) | **Phase 2 Profile & Hardware Ready Now** |
| **`GunkDongleSuite_EUEpsilon.exe`**<br>*(EU-Epsilon & Gamma Platform Edition)* | **European Epsilon & Gamma** (`2002–2014`) | `500 kbps` HS-CAN + `95.238 kbps` MS-CAN + `33.333 kbps` SW-CAN + K-Line | `1 KB` `93LC76` & `HC912`/`9S12` column modules, body-control immobilizers & 4-digit numeric security PIN workflows (100% isolated from `9440` `512 B` `93LC66A` maps) | **Phase 3 Roadmap — Testers Wanted!** |

---

## 2. Open Call for European Platform (`EU-Epsilon` & `Gamma`) Community Testers

Because European `Epsilon` and `Gamma` vehicles use `1 KB` `93LC76` / `HC912` column modules, `95.238 kbps` mid-speed CAN, and 4-digit security PIN workflows that differ fundamentally from `9440` / `9460` M16C `93LC66A` vehicles, **`GunkDongleSuite_EUEpsilon.exe` will only ship once verified on real European hardware**.

- If you own or wrench on `2002–2014` European `Epsilon` or `Gamma` platform vehicles, have bench modules, or want to help capture bus logs and verify bench builds when Phase 3 begins, please open an issue on **[GitHub Issues](https://github.com/jbsanderson92/GunkDong/issues/new)**!

---

## 3. Upcoming Native Android & iOS (`CoreBluetooth`) Mobile Companion

Built on the exact same portable C++ protocol core (`gunk_virtual_tis`, `gunk_gpack`, `GD_CMD_FAST_CAR_SCAN`) and `GunkDong`'s `1.25 MB` `blkx_stage` autonomous `+12 V` wireless staging engine, native **Android** and **iOS (`CoreBluetooth`)** BLE 5.0 mobile apps are in development for cable-free gauges, fault sweeps, `512 B` EEPROM backups, `Cluster Info HUD` configuration, and anti-brick module updates from a phone or tablet.
