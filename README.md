> [!CAUTION]
> **PRE-CAR VERIFICATION BUILD (v2.4.6) — LIVE IN-VEHICLE RE-TESTING STILL REQUIRED**  
> Offline Ghidra disassembly, hard bootloader-whitelist (`verifyNoBootloaderOverlap`), 3-stage Stock-First CRCs, and automated bench `--selftest` (`14/14` suites) have passed, **live in-car re-testing is still pending** before daily-driver reliance. Always connect a **`12.5–14.2 V` regulated battery maintainer**, use a **verified wired USB-C data cable** (Bluetooth flashing is hard-blocked), and save full **`93LC66A` / ECU backups** first. See [`CLEAN_ROOM_AND_SAFETY.md`](CLEAN_ROOM_AND_SAFETY.md).

# GunkDong™ (`Gunk Dongle™`) — ESP32-C6 Dual-CAN (`P-Bus` + `SW-CAN I-Bus` `12 V` HVWU) & Dual K-Line (`Pin 7` + `Saab Pin 8`) Interface (v2.4.6)

[![Pre-Release: v2.4.6-pretest](https://img.shields.io/badge/Pre--Release-v2.4.6--pretest-F59E0B?style=for-the-badge)](https://github.com/jbsanderson92/GunkDong/releases/tag/v2.4.6-pretest)
[![Windows Studio + J2534 + Tech2Win: GunkDongleStudio v2.4.6](https://img.shields.io/badge/Windows%20Studio-GunkDongleStudio%20v2.4.6-0EA5A0?style=for-the-badge)](https://github.com/jbsanderson92/GunkDongleStudio)
[![3.5" Touchscreen Handheld: GunkDiag v2.4.6](https://img.shields.io/badge/3.5%22%20Handheld-GunkDiag%20v2.4.6-14B866?style=for-the-badge)](https://github.com/jbsanderson92/GunkDiag)
[![Firmware License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/Firmware-PolyForm%20Noncommercial%201.0.0-8B0000?style=for-the-badge)](LICENSE.md)
[![Hardware License: CC BY-NC-SA 4.0](https://img.shields.io/badge/Hardware-CC%20BY--NC--SA%204.0-2E5A88?style=for-the-badge)](LICENSE.md)

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC. All Commercial Rights Reserved.**

**GunkDong™ v2.4.6** is an ESP32-C6 OBD-II diagnostic and hardware-timed ISO-TP interface supporting simultaneous `500 kbps` P-Bus (`TWAI0`) + `33.333 / 83.333 kbps` Single-Wire CAN I-Bus (`TWAI1` with `12 V` High-Voltage Wake-Up) + Dual ISO 14230 / KW82 K-Line (`OBD Pin 7` + `Saab Pin 8`), paired with **[`GunkDongleStudio™`](https://github.com/jbsanderson92/GunkDongleStudio)** on Windows and the **[`GunkDiag™` 3.5" Touchscreen Handheld](https://github.com/jbsanderson92/GunkDiag)**.

---

<!-- GUNKDONG-PAYPAL-START -->
## Order a Pre-Built Dongle

You can build **GunkDong** yourself using the open pinout and firmware in this repository, or order an assembled and bench-tested unit via PayPal:

<p align="center">
  <a href="https://www.paypal.com/ncp/payment/KDH75FHN378D2">
    <img src="https://img.shields.io/badge/PayPal-Buy_Now-FFD140?style=for-the-badge&logo=paypal&logoColor=white&labelColor=003087" alt="Buy Now with PayPal" />
  </a>
</p>
<!-- GUNKDONG-PAYPAL-END -->

## Hardware & Live 12 V Demo

<p align="center">
  <img src="docs/images/working-off-12v.jpg" alt="GunkDong running off 12V OBD-II power and linked over USB-C OTG to the GunkDiag 3.5-inch Touchscreen Handheld" width="760" />
  <br />
  <em>GunkDong running off 12 V OBD-II power and linked over wired USB-C OTG to the GunkDiag 3.5" Touchscreen Handheld.</em>
</p>

| Enclosure — Front | Enclosure — Back |
| :---: | :---: |
| <img src="docs/images/dongle-frontside.jpg" alt="GunkDong frontside" width="380" /> | <img src="docs/images/dongle-backside.jpg" alt="GunkDong backside" width="380" /> |
| **Internal ESP32-C6 + I-Bus / P-Bus Board** | **Internal J1962M OBD-II Pin Wiring** |
| <img src="docs/images/dongle-board.jpg" alt="GunkDong internal circuit board" width="380" /> | <img src="docs/images/dongle-obd2-inside.jpg" alt="GunkDong internal OBD-II connector view" width="380" /> |

---

## 1. v2.4.6 Safety Architecture & Zero Bus-Spoofing

- **Zero Autonomous Bus Spoofing:** Autonomous dongle CAN frame injection (`ACC Start`, `Comfort Blinkers`, `Warmup Windows`) is stripped/disabled so `GunkDong` never injects unsolicited background frames onto P-Bus or I-Bus; convenience mods run cleanly inside target ECU firmware (`<1s` `$3B F7` option DIDs) with zero DTCs.
- **Wired USB-C Only Flashing Lock:** All ECU/module flashing in `GunkDongleStudio` and `GunkDiag` hard-requires a wired USB-C cable (`VID_303A`) with COBS + IEEE `CRC-32` chunk verification, `verifyNoBootloaderOverlap()` bootloader whitelists, 3-stage Stock-First CRCs, and GMLAN `$A2 == 0xE2 0x00` verification. Bluetooth (`BLE`) is strictly restricted to live gauges, diagnostics, and `<1s` `$3B F7` option toggles.
- **Auto-Detecting Multi-Protocol Transport:** Native `COBS_NATIVE` (`GunkDongleStudio` & `GunkDiag`), `SAE J2534-1/2` + `GM Tech2Win ISO 22900-2 D-PDU` (`GunkDongleDPDU.dll`), `ELM327 / STN1170`, `Lawicel SLCAN`, and `SavvyCAN GVRET`.

---

## 2. Companion `GunkDiag™` 3.5" Touchscreen Handheld & Indie Shop Edition

### A. `GunkDiag™` 3.5" Touchscreen Handheld — Open-Source DIY Edition (`github.com/jbsanderson92/GunkDiag`)
- **`1998–2011` Dual-CAN + Pin 7/8 K-Line 18-ECU DTCs & Live Gauges:** Plug-and-play batteryless 5 V USB-C OTG companion on `Waveshare ESP32-P4-WIFI6-Touch-LCD-3.5`.
- **`SDM` (`0x250`) Airbag Squib `Ω` & Non-Crash SRS Clear:** Live squib resistance (`Ω`) readout across frontal, thorax, curtain, and pretensioner circuits with `B0051` crash-deployment clear lockout.
- **1-Pass `Gunk Modules`, `<1s` `$3B F7` `Extra Factory Options` & `AW55` `OEM+` TCM Flasher:** Steering-Wheel `MAUTO` Sentronic Shifters, PyGhidra-verified `CIM -> AW55` `Sport` & `Winter` Mode (`0x380`), `No-ICM Clean Delete` (stock `93LC66A` untouched), 3-mode Smart LED, and 5 cockpit themes.
- **Standalone `app1` Open-Source Arcade (`0x650000`):** Separate `GPL-2.0` OTA partition (`0` bytes of game code in `app0`) featuring `Freedoom`, `OpenLara (.PHD Engine)`, `CubeBoy (8-Bit Handheld)`, and `Gunk City 3D` with 2-finger `FT6336` multi-touch.

### B. `GunkDiag™` — Garage & Independent Shop Edition (Turnkey Commercial Handheld)
1. **OBD-II Port `CIM` Remanufacturing & Virginization — Zero Disassembly Required:** Reset, virginize, and remarry donor `2003–2011` `9-3` `CIM` modules directly through the OBD-II port without pulling the steering wheel, opening the CIM, or desoldering/clipping the `93LC66A` EEPROM.
2. **Standalone Offline Security Access for Unlimited Vehicles:** Built-in offline security access directly on the handheld for unlimited cars—no laptop, no internet, and no online GlobalTIS / TIS2Web security approval required.

---

## 3. ESP32-C6 SuperMini Master Pinout (`gunkdong_pins.h`)

<p align="center">
  <a href="images/gunkdong_wiring_diagram.svg">
    <img src="images/gunkdong_wiring_diagram.svg" width="100%" alt="GunkDong ESP32-C6 Dual-CAN + 12V HVWU + Optional Dual TLIN1027DRQ1 K-Line Wiring Schematic">
  </a>
</p>

| ESP32-C6 Pin | Firmware Macro | Signal / Bus Role | Destination Connection |
| :--- | :--- | :--- | :--- |
| **`GPIO20` / `GPIO19`** | `PIN_PBUS_TX / RX` | `TWAI0` `500 kbps` P-Bus | `VP230` (`R2` `120 Ω` removed!) or `TJA1051T/3` `TXD` / `RXD` |
| **`GPIO18` / `GPIO14`** | `PIN_IBUS_TX / RX` | `TWAI1` `33.3k / 83.3k` SW-CAN I-Bus | `TH8056` / `NCV7356` `TxD` / `RxD` (`4.7k–10k` pull-up to `3V3`) |
| **`GPIO2` / `GPIO3`** | `PIN_SWCAN_M0 / M1` | SW-CAN `MODE0` / `MODE1` (`12 V` HVWU) | `TH8056` / `NCV7356` `MODE0` & `MODE1` |
| **`GPIO0`** (Pad `0`) | `PIN_VBAT_ADC` | Capless `220 kΩ / 15 kΩ` `VBAT` sense | `220 kΩ` to `+12V_PROT`, `15 kΩ` to `GND` (**NEVER wire `+12 V` to `B+/B-`!**) |
| **`GPIO16`** | `PIN_KLINE_TX` | Shared `UART1 TX` (`K1` + `K2`) | `TLIN1027DRQ1` #1 & #2 Pin 4 (`TXD`) |
| **`GPIO17` / `GPIO1`** | `PIN_KLINE7_RX / EN` | `K1` OBD Pin 7 `RXD` / `EN` | `TLIN1027DRQ1` #1 -> **OBD Pin 7** |
| **`GPIO7` / `GPIO6`** | `PIN_KLINE8_RX / EN` | `K2` Saab Pin 8 `RXD` / `EN` | `TLIN1027DRQ1` #2 -> **Saab OBD Pin 8** |

> **Full Hardware Assembly Details:** See **[`HARDWARE_PINOUT.md`](HARDWARE_PINOUT.md)** (including mandatory `1N5819`/`SS14` Schottky `5V` buck OR-ing diode and `VP230` `120 Ω` terminator removal).

---

## 4. Building from Source (`ESP32-C6`)

```powershell
arduino-cli compile --fqbn esp32:esp32:esp32c6:CDCOnBoot=cdc,PartitionScheme=huge_app firmware/GunkDong
```

---

## 5. Licensing, Liability Disclaimer & Non-Affiliation

- **Licenses:** Firmware is licensed under **[`PolyForm Noncommercial License 1.0.0`](LICENSE.md)**; hardware schematics and pinout documentation are licensed under **[`CC BY-NC-SA 4.0`](LICENSE.md)**.
- **No-Warranty Disclaimer:** PROVIDED **"AS IS"**, WITHOUT WARRANTY OF ANY KIND. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, MODULE BRICKING, ELECTRICAL DAMAGE, OR VEHICLE INCIDENT.
- **Non-Affiliation:** Independent aftermarket diagnostic project compatible with 1998–2011 Saab vehicles. Not affiliated with, sponsored by, or endorsed by Saab AB, Scania CV AB, Hedin Parts & Logistics, or General Motors.
