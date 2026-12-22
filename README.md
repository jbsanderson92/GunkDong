# GunkDong™ — Gunk Dongle

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC. All Commercial Rights Reserved.**  
**Status:** *Public DIY Community Release Staging — Official Pre-Assembled Hardware Exclusively by Sanderson Tech LLC.*

---

## Overview

**GunkDong™ (`Gunk Dongle™`)** is a purpose-built dual-CAN `ESP32-C6` USB-C vehicle diagnostic interface designed for Saab 9-3 NG (`9440`) handhelds (**[`GunkDiag™`](https://github.com/jbsanderson92/GunkDiag)**) and Windows diagnostic/logging tools.

### Hardware & Bus Capabilities
- **Channel 1 — High-Speed P-Bus (`500 kbps` ISO 11898-2):** OBD-II `Pins 6 & 14` differential CAN transceiver for `ECM` (`Trionic 8`), `TCM`, `ESP`/`TCS`, `CIM`, `AHL`, `EHPS`, and `RDCM`.
- **Channel 2 — Single-Wire I-Bus (`33.333 / 83.333 kbps` GMW3089 SW-CAN):** OBD-II `Pin 1` mode-controlled SW-CAN transceiver with integrated **`12 V` High-Voltage Wake-Up (`HVWU`, `0x100`)** generation.
- **Host Interface:** Native USB-C framed packet bridge (`COBS` / multiplexed dual-bus streaming) for `GunkDiag™` handhelds and desktop tools.

---

## License & Strict Non-Commercial Restriction

- **Firmware & Host Drivers:** [`PolyForm Noncommercial License 1.0.0`](LICENSE.md) (`SPDX: PolyForm-Noncommercial-1.0.0`). Free for personal, hobbyist, and non-commercial DIY home builds.
- **Schematics, Pinouts & Enclosures:** [`CC BY-NC-SA 4.0`](LICENSE.md).
- **Commercial Hardware Exclusivity:** Official pre-assembled `GunkDong™` hardware is manufactured and sold exclusively by **Sanderson Tech LLC**. Commercial cloning, kit bundling, or third-party resale is strictly prohibited.
