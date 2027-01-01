> [!CAUTION]
> **PRE-CAR VERIFICATION BUILD (`v2.4.6-pretest`) — LIVE IN-VEHICLE RE-TESTING STILL REQUIRED**  
> - **Pre-Car Re-Testing Notice:** `v2.4.6-pretest` has passed offline disassembly, permanent-bootloader address whitelisting (`verifyNoBootloaderOverlap`), 3-stage stock-first + runtime `B1000` CRC proofs, and **22/22 `--selftest --offline` checks (`EXIT_CODE=0`)**, and **still requires live in-vehicle re-testing** before daily-driver reliance.  
> - **"AS IS" No-Warranty & Automotive Safety Disclaimer:** Software, firmware patches, schematics, and documentation are provided strictly **"AS IS" without warranty of any kind**. Modifying ECU/CIM/TCM/ACC/UEC/REC/BCM firmware or coding, actuating windows/relays, altering exterior lighting/brake strobes, or servicing SRS/Airbag systems carries inherent risk of vehicle immobilization, component damage, or personal injury; users assume all responsibility for off-road/local-law compliance, pinch/visibility safety, regulated **`12.5–14.2 V` battery maintainer** support, **wired USB-C flashing** (BLE is hard-blocked for flashing), and saving full EEPROM/flash backups first.  
> - **Dual K-Line Hardware Warning:** **Never** plug a single-transceiver bridged `Pin 7 + Pin 8` K-Line adapter into **Dodge / Plymouth / Chrysler / Mopar** vehicles (which carry switched ignition power / SCI on OBD Pin 8); always use `GunkDong`'s two isolated K-Line transceivers (`U4` Pin 7 + `U5` Pin 8) for safe universal use.  
> - **Trademark Non-Affiliation:** *Independent aftermarket diagnostic and research project compatible with 1998–2011 Saab vehicles. Not affiliated with, sponsored by, or endorsed by Saab AB, Scania CV AB, Hedin Parts & Logistics, or General Motors.* See [`CLEAN_ROOM_AND_SAFETY.md`](CLEAN_ROOM_AND_SAFETY.md).

# GunkDong™ (`Gunk Dongle™`) — ESP32-C6 Dual-CAN (`P-Bus` + `SW-CAN I-Bus` `12 V` HVWU) & Isolated Dual K-Line (`U4` Pin 7 + `U5` Saab Pin 8) Interface (`v2.4.6-pretest`)

[![Pre-Release: v2.4.6-pretest](https://img.shields.io/badge/Pre--Release-v2.4.6--pretest-F59E0B?style=for-the-badge)](https://github.com/jbsanderson92/GunkDong/releases/tag/v2.4.6-pretest)
[![Windows Studio + J2534 + Tech2Win: GunkDongleStudio v2.4.6](https://img.shields.io/badge/Windows%20Studio-GunkDongleStudio%20v2.4.6-0EA5A0?style=for-the-badge)](https://github.com/jbsanderson92/GunkDongleStudio)
[![3.5" Touchscreen Handheld: GunkDiag v2.4.6](https://img.shields.io/badge/3.5%22%20Handheld-GunkDiag%20v2.4.6-14B866?style=for-the-badge)](https://github.com/jbsanderson92/GunkDiag)
[![Firmware License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/Firmware-PolyForm%20Noncommercial%201.0.0-8B0000?style=for-the-badge)](LICENSE.md)
[![Hardware License: CC BY-NC-SA 4.0](https://img.shields.io/badge/Hardware-CC%20BY--NC--SA%204.0-2E5A88?style=for-the-badge)](LICENSE.md)
[![Report an Issue](https://img.shields.io/badge/Report%20Issues-GitHub-D97706?style=for-the-badge&logo=github&logoColor=white)](https://github.com/jbsanderson92/GunkDong/issues/new)
[![Donate via PayPal](https://img.shields.io/badge/Donate-PayPal-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://www.paypal.com/donate/?business=KK8LANY5RT7ZC&no_recurring=0&item_name=to+support+more+3AM+projects&currency_code=USD)

<!-- GUNKWORKS-V2411-HERO-START -->
## Autonomous `2.19 MB` (`blkx_stage`) On-Dongle BLE 5.0 & USB-C Flash Staging + Three Dedicated SD-Free Vehicle Suites (`v2.4.11-pretest`)

> [!IMPORTANT]
> **Pre-Staged On-Dongle Anti-Brick Flashing (`2.19 MB` `blkx_stage`) & Zero-microSD Handheld Operation:**  
> **`GunkDong` (`ESP32-C6`, custom 4 MB flash: `1.69 MB` `app0` + `2.19 MB` `blkx_stage` + `64 KB` `blkx_meta`)** now pre-stages the entire ECU calibration and RAM flash loader onto the dongle's internal NOR flash over **BLE 5.0** or **USB-C** and verifies full **IEEE CRC-32 + SHA-256** digests on-chip (`VBAT >= 10.70 V`, `RPM == 0`, pre-erase `$27` SecurityAccess) **before touching CAN**—completing ECU programming autonomously on vehicle `+12 V` OBD power even if wireless BLE or USB disconnects mid-flash.  
>
> To keep menus focused, isolate incompatible ECU memory maps, and keep each platform's compressed update pack compact (`~450 KB – 1.2 MB`), the PC & handheld ecosystem is now organized into **three dedicated vehicle suites** so the **16 MB `GunkDiag` ESP32-P4 handheld (`6.25 MB` `app0` + `6.25 MB` `app1` + `3.31 MB` internal `spiffs` vault) requires NO microSD card** for core diagnostics, `512 B` `93LC66A` EEPROM backups, flight-recorder logs, or module updates:
> 1. **`DongleSuite93BLS.exe` — Saab 9-3NG (2003–2014) & Cadillac BLS Suite** *(Active Pre-Release Now — Shared Renesas M16C `03_CIM` & `512 B` `93LC66A` Architecture)*
> 2. **`DongleSuite95OG93.exe` — Saab 9-5 (1998–2010) & OG 9-3 (1998–2003) Suite** *(Next Up — Dual Isolated K-Line Pins 7/8 + Trionic T7/T5, TWICE & DICE)*
> 3. **`DongleSuiteOpel.exe` — Opel / Vauxhall Suite (Vectra C, Signum, Astra H, Zafira B, Corsa D)** *(Planned After 9-3 & 9-5 — `1 KB` `93LC76` / HC912 CIM, Corsa BCM & CarPass PIN — **Community Testers Wanted:** if you know Opel/Corsa internals or own an Opel and want to help test when Opel development starts, please reach out via GitHub Issues!)*
<!-- GUNKWORKS-V2411-HERO-END -->

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC. All Commercial Rights Reserved.**

**GunkDong™ v2.4.6** is an OBD-powered ESP32-C6 diagnostic and hardware-timed ISO-TP interface supporting simultaneous `500 kbps` P-Bus (`TWAI0`) + `33.333 / 83.333 kbps` Single-Wire CAN I-Bus (`TWAI1` with `12 V` High-Voltage Wake-Up) + Two Isolated ISO 9141-2 / ISO 14230 (`KWP2000`) / `5-baud KW82` K-Line Transceivers (`U4` OBD Pin 7 + `U5` Saab Pin 8) + Official Capless `GPIO0` `220 kΩ / 15 kΩ` `VBAT` Sense, paired with **[`GunkDongleStudio™`](https://github.com/jbsanderson92/GunkDongleStudio)** on Windows and the **[`GunkDiag™` 3.5" Touchscreen Handheld](https://github.com/jbsanderson92/GunkDiag)**.

---

## 1-Click Direct Downloads (`v2.4.6-pretest` — 0 OEM Bytes) & Official Companion Links

| Release Package (`0` OEM Bytes) | Platform / Target | 1-Click Direct Download |
| :--- | :--- | :--- |
| **`GunkDong_ESP32C6_Firmware_v2.4.6.zip`** | ESP32-C6 (`0x10000` App Update + `0x0` 4 MB Full Flash + `SHA256SUMS.txt`) | **[Download `GunkDong_ESP32C6_Firmware_v2.4.6.zip`](https://github.com/jbsanderson92/GunkDong/releases/download/v2.4.6-pretest/GunkDong_ESP32C6_Firmware_v2.4.6.zip)** |
| **`GunkDongleSetup_v2.4.6.exe`** | Windows 10/11 Setup (`Studio` + 32-bit `J2534` + 32-bit Tech2Win `D-PDU`) | **[Download `GunkDongleSetup_v2.4.6.exe`](https://github.com/jbsanderson92/GunkDongleStudio/releases/download/v2.4.6-pretest/GunkDongleSetup_v2.4.6.exe)** |
| **`GunkDongleStudio_Portable_v2.4.6.zip`** | Windows 10/11 Portable (`GunkDongleStudio.exe` + `J2534`/`DPDU` DLLs) | **[Download `GunkDongleStudio_Portable_v2.4.6.zip`](https://github.com/jbsanderson92/GunkDongleStudio/releases/download/v2.4.6-pretest/GunkDongleStudio_Portable_v2.4.6.zip)** |
| **`GunkDiag_ESP32P4_DIY_v2.4.6.zip`** | Waveshare ESP32-P4 3.5" (`app0 @ 0x10000` + `app1 @ 0x650000` + SD Template) | **[Download `GunkDiag_ESP32P4_DIY_v2.4.6.zip`](https://github.com/jbsanderson92/GunkDiag/releases/download/v2.4.6-pretest/GunkDiag_ESP32P4_DIY_v2.4.6.zip)** |
| **`GunkDiag_Freedoom_SD_Pack.zip`** | `BSD-3-Clause` `freedoom1.wad` + `freedoom2.wad` MicroSD Pack for `app1` | **[Download `GunkDiag_Freedoom_SD_Pack.zip`](https://github.com/jbsanderson92/GunkDiag/releases/download/v2.4.6-pretest/GunkDiag_Freedoom_SD_Pack.zip)** |

**Verified Official Companion Tools, Drivers & Hardware Links:**
- **SavvyCAN (`GVRET` Dual-Bus Sniffer):** https://www.savvycan.com/
- **WCH CH343 Windows USB-UART Driver (for ESP32-P4 Handheld `UART-C` / `GDSYNC`):** https://www.wch-ic.com/downloads/CH343SER_EXE.html
- **ACDelco TDS (`Tech2Win` & GM SPS Subscriptions):** https://www.acdelcotds.com/
- **Hedin Parts & Logistics (Genuine Saab Original Parts):** https://hedinparts.com/en/automotive-parts/saab-original
- **Waveshare `ESP32-P4-WIFI6-Touch-LCD-3.5` Wiki & Docs:** https://docs.waveshare.com/ESP32-P4-WIFI6-Touch-LCD-3.5
- **Open-Source `app1` Arcade Upstreams:** [**Freedoom `v0.13.0`**](https://freedoom.github.io/download.html) • [**ESP-DOOM**](https://github.com/rear16/ESP-DOOM) / [**doomgeneric**](https://github.com/ozkl/doomgeneric) / [**Chocolate Doom**](https://github.com/chocolate-doom/chocolate-doom) • [**OpenLara**](https://github.com/XProger/OpenLara/releases) (1996 classic `.PHD` data on [Steam](https://store.steampowered.com/app/224960/Tomb_Raider_I_1996/) & [GOG](https://www.gog.com/en/game/tomb_raider_123)) • [**gnuboy**](https://github.com/rofl0r/gnuboy) / [**Retro-Go**](https://github.com/ducalex/retro-go) / [**gbdev Homebrew Hub**](https://hh.gbdev.io/)

---

<!-- GUNKDONG-PAYPAL-START -->
## Order a Pre-Built Dongle

You can build **GunkDong** yourself for free using the open schematics, clickable BOM, and firmware in this repository, or order an assembled and bench-tested unit via PayPal:

<p align="center">
  <a href="https://www.paypal.com/ncp/payment/KDH75FHN378D2">
    <img src="https://img.shields.io/badge/PayPal-Buy_Now-FFD140?style=for-the-badge&logo=paypal&logoColor=white&labelColor=003087" alt="Buy Now with PayPal" />
  </a>
</p>
<!-- GUNKDONG-PAYPAL-END -->

<!-- GUNKDONG-GALLERY-START -->
## Hardware & Live 12 V / BLE Demo Gallery

<p align="center">
  <img src="docs/images/working-off-12v.jpg" alt="GunkDong running off 12V OBD-II power and linked over USB-C OTG to the GunkDiag 3.5-inch Touchscreen Handheld" width="760" />
  <br />
  <em>GunkDong running off 12 V OBD-II power, supplying diode-OR'd 5 V VBUS and dual-CAN link over wired USB-C OTG to the GunkDiag 3.5" Touchscreen Handheld.</em>
</p>

| Enclosure — Front | Enclosure — Back |
| :---: | :---: |
| <img src="docs/images/dongle-frontside.jpg" alt="GunkDong frontside" width="380" /> | <img src="docs/images/dongle-backside.jpg" alt="GunkDong backside" width="380" /> |
| **Internal ESP32-C6 + I-Bus / P-Bus Board** | **Internal J1962M OBD-II Pin Wiring** |
| <img src="docs/images/dongle-board.jpg" alt="GunkDong internal circuit board" width="380" /> | <img src="docs/images/dongle-obd2-inside.jpg" alt="GunkDong internal OBD-II connector view" width="380" /> |
| **Native Wireless COBS Link (`BLE -31 dBm` — Gauges & DTCs)** | **Generic BLE 4.0+ ELM327 (`Android Car Scanner`)** |
| <img src="docs/images/handheld-ble-connected.jpg" alt="Gunk Dongle linked wirelessly over BLE to GunkDiag Handheld" width="380" /> | <img src="docs/images/mobile-car-scanner-ble.jpg" alt="Android Car Scanner connected over BLE ELM327" width="300" /> |
<!-- GUNKDONG-GALLERY-END -->

---

## 1. 5-Layer Mid-Flash Cable-Pull & Power-Loss Recovery Architecture

1. **Layer 1 — OBD-Powered `GunkDong` Autonomous `$3E` (`TesterPresent`) Session-Hold:** Because `GunkDong` stays powered directly from the vehicle's OBD-II Pin 16 (`+12 V`), if the USB-C cable is yanked or a laptop crashes mid-flash, `GunkDong` immediately drops any incomplete COBS / IEEE `CRC-32` wire chunk before it can reach CAN and autonomously transmits GMLAN `$3E` (`TesterPresent`) keep-alive heartbeats (`gunkdong_powerloss.cpp`) to hold the ECU's unlocked programming session open until the host reconnects.
2. **Layer 2 — `.wal` Write-Ahead Resume Journal (PC & Handheld SD):** Both `GunkDongleStudio` and `GunkDiag` write a persistent `.wal` Write-Ahead Resume Journal tracking target VIN, ECU ID, `SHA-256` payload digest, and last committed `$36` transfer block so interrupted sessions can resume cleanly.
3. **Layer 3 — Permanent Primary Bootloader Whitelist (`verifyNoBootloaderOverlap`):** Enforced fail-closed in RAM before `$28` / `$34`, permanently protecting `0x0FC000..0x0FFFFF` (`03_CIM` M16C Boot ROM, keeping `02_MOD749` strictly in volatile SRAM `0x000400..0x002BFF`), `0x0000..0x28FF` & `0xF800..0xFFFF` (`05_REC` / `04_UEC` NEC `78K0` bootloader), `0x000000..0x00FFFF` (`02_TCM` `SH7055` bootloader), and `PPAGE 0x3F` (`0xF000..0xFFFF` + EEPROM `0x080A..0x0BE6` on `16_ACC`).
4. **Layer 4 — Wired USB-C Flash Lock (BLE Hard-Blocked for Flashing):** Plugging in USB-C immediately preempts BLE and switches telemetry to `USB`. Every `.gbf` / `.bin` flash and `93LC66A` write is hard-locked to wired USB-C (`BLE` is strictly limited to live gauges, DTC scans, and `<1s` `$3B F7` option toggles).
5. **Layer 5 — 3-Stage Stock-First + Runtime `B1000` CRCs + `$A2` Gate + `1,500 ms` Sweep:** Stage A proves CRC math on unmodified stock `.gbf` first; Stage B independently re-verifies patched RAM bootloader + runtime `B1000` checksums (`CIM` `MCRF4XX`, `REC` `0x36` / `UEC` `0x8A` 8-bit `B1000` + 16-bit GBF, `ACC` 16-bit GBF, `TCM` `64 KB` sum) + `SHA-256` parity; Stage C requires GMLAN `$A2 == 0xE2 0x00` from the ECU bootloader before `$20` reboot plus a `1,500 ms` post-flash `U2105..U2145` neighbor bus DTC sweep (`RPM == 0`).

---

## 2. Vehicle Compatibility & Auto-Detecting Multi-Protocol Matrix

| Vehicle / Tool Ecosystem | Active Buses & Pins on `GunkDong` | Supported Capabilities in `v2.4.6-pretest` |
| :--- | :--- | :--- |
| **`2003–2011` Saab 9-3 (`9440`)** | `500 kbps` P-Bus (Pins 6/14) + `33.333 / 83.333 kbps` SW-CAN I-Bus (Pin 1 + `12 V` HVWU) + OBD Pin 7 | Full 18-ECU DTC scan/clear, MY-filtered `BCM & Doors` (`0x242` + `0x243/0x248/0x24A/0x24B`), `SDM` (`0x250`) live Airbag squib `Ohms` + `B0051`-gated SRS clear, Stock SPS `.zip` flashing, & **Zero-DTC Gunk Custom Firmwares** *(currently targeting `2003–2006` `12842079AA` CIM, `12772126AE` REC, `12783250BE` UEC, `12758248CA` ACC, and `55560820AA` / `55560822AA` AW55 TCM)* |
| **`1998–2010` OG 9-5 (`9600`) & `1998–2002` OG 9-3 (`9400`)** | Isolated `U4` OBD Pin 7 + `U5` Saab Pin 8 (`5-baud KW82` @ `8192` / `9600` / `10400` & `KWP2000` Fast Init) + P-Bus | Electronic Pin 7 (`T7`/Motronic, `TWICE`, `DICE`, `SID`/`OpenSID`, `ACC`, `MIU`, `SRS` `KW82`) & Saab Pin 8 (`ABS/ESP` `0x28`, `AHL` Xenon `0x70`, `0x24`) auto-switching (`FastInitPins = 24:8 28:8 70:8`) |
| **GM `Tech2Win` & 32-Bit SAE `J2534-1/2` (`04.04`)** | Dual-CAN (`HS-CAN` + `0x8008` `SW_CAN_PS` + `12 V` HVWU) + Dual K-Line + `GPIO0` `READ_VBATT` | 1-click auto-registered `GunkDongleDPDU.dll` (ISO 22900-2 `v2.2.0`) & `GunkDongleJ2534.dll` (`GlobalTIS`, `TIS2000`, `TrionicCANFlasher`, `T8Suite`) with `<25 ms` Studio COM auto-yield |
| **Universal Any-Car (`SavvyCAN`, `SLCAN`, `ELM327`)** | Zero-jumper auto-detecting USB-C CDC & BLE 4.0+/5.0 | **SavvyCAN `GVRET`** simultaneous dual-bus (`Bus 0` `500k` + `Bus 1` `33.3k`), **Lawicel `SLCAN`** (`S6`/`S9`/`S3`/`w`, `T7Suite`/`T8Suite`), and **`ELM327 v1.5 / STN1170`** (`Car Scanner`, `Torque`, `FORScan`) |

---

## 3. Ecosystem Feature Summary (`Gunk Modules`, `Extra Factory Gunk`, `SDM` `Ohms` & Handheld Editions)

With autonomous bus-spoofing eliminated from `GunkDong`, all `2003–2006` Saab 9-3 customizations execute cleanly inside target ECU firmware and toggle in `<1s` over GMLAN `$3B F7` via **`GunkDongleStudio`** or **`GunkDiag`**:

- **`03_CIM` (`12842079AA`):**
  - **Default-ON Unplugged-SCL 1st-Insert Unlock:** Unlocks on 1st valid Hitag2 key insert with unplugged Steering Column Lock, **`0%` idle solenoid PWM duty** (zero coil heating/drain), and all **33 SCL fault codes masked** (`B1000` clean).
  - **Pickable `MAUTO` Steering-Wheel Shifters (`0x381` + `M`-Gate `0x290` Mute):** Remap any left/right wheel buttons (with live `0x290` capture) to `AW55` Sentronic `UP`/`DOWN` on `0x381` while muting `0x290` audio/SID commands only when the shifter is in the `M` gate (`P0826` mutual-exclusion protected).
  - **Held-Level `0x380` Fog/Cruise `Sport` & `Winter` Mode:** Clean-room verified `CIM -> AW55 TCM` drive-mode trigger with `[Test MIU Cluster SPORT/WINTER Indicators]`.
  - **`3x–5x` Comfort Tap-to-Pass Blinkers & Toggleable `No-ICM` Clean Delete.**
  - **`5-ISK` (`32-bit IDE + 48-bit ISK`) Multi-Car Ignition Key Pairing (`ISK_VAULT`):** Pair up to 4 additional keys from your other Saabs into M16C flash slots `#2..#5` via `/GUNKYstuff/ISK_VAULT/known_isks.json`, leaving Saab's 512-byte **`93LC66A` EEPROM and `Key #1` 100% untouched**.
- **`16_ACC` (`12758248CA` — 2-Stage Coolant-Driven `ACC Start` in `°F / °C`):**
  - Overrides stock ambient-temperature startup curves once engine is running (`> 900 RPM` + `VBAT >= 12.0 V`).
  - **Stage 1 (Cold Start):** Custom cold-start target temp (`°F/°C`), fan speed, airflow distribution, defogger, and **SRS occupant-aware heated seats**.
  - **Stage 2 (`70–200 °F` / `20–95 °C` `$23A3` Coolant Trigger):** Transitions automatically at your chosen coolant threshold to warmup climate settings + optional **`10–100%` anti-pinch `CPID 0x01` window roll-down** (followed by dual `02 AE 00` bus-control release) + instant **physical ACC faceplate touch-to-cancel**.
- **`05_REC` (`12772126AE`) & `04_UEC` (`12783250BE`):**
  - **`05_REC`:** `3x` CHMSL / `ESS` brake strobe (`0xFE54` gap blanking), **3-Mode Smart LED** (`Halogen Stock` • `Smart LED: Cold-Strobe OFF + ~75 mA Warm Bulb-Out Check ON` • `Full LED`), and RMS battery/relay saver.
  - **`04_UEC`:** `< 28 mph` (`45 km/h`) steering/blinker cornering fogs, **3-Mode Smart LED**, and DRL / night bulb-saver.
- **`02_TCM` (`55560820AA` / `55560822AA`):** `64 KB` CAL-only (`0x070000..0x07FFFF`) shift/lockup/torque editor, `OEM+` presets, `$AE` adaptation reset, and rigid rotation-invariant 360° 3D surface viewer.
- **MY-Filtered `BCM & Doors` (`0x242` + `0x243` / `0x248` / `0x24A` / `0x24B`) & `SDM` (`0x250`) Airbag `Ohms`:** Model-year filtered body/door coding and live `SDM` airbag squib resistance (`~1.8–3.6 Ω` nominal, `> 4.5 Ω` open/clockspring, `< 1.3 Ω` short) with `B0051` crash-deployment clear lockout.
- **Companion [`GunkDiag™` Handheld](https://github.com/jbsanderson92/GunkDiag) — Open-Source DIY (`app0` + `app1`) vs. `Garage & Indie Shop Handheld Edition`:**
  - **Open-Source DIY Edition (`jbsanderson92/GunkDiag`):** 5 synced cockpit themes + `app0` (`0x10000`) Saab diagnostic/Gunk suite (`0` bytes of game code) + standalone `GPL-2.0` `app1` (`0x650000`) Open-Source Arcade (**`Freedoom`**, **`OpenLara`**, **`CubeBoy`**, **`Gunk City 3D`** with full upstream & ESP32 porter credits).
  - **Commercial `Garage & Indie Shop Handheld Edition` (Sanderson Tech LLC):** Turnkey shop handheld adding **(1) OBD2-Port `CIM` Virginization & Remanufacturing With Zero Disassembly** (no steering-wheel pull, no opening CIM, no `93LC66A` desoldering/clipping) and **(2) Unlimited-Car Standalone Offline Security Access** (no laptop, internet, or GlobalTIS subscription required).

---

<!-- GUNKDONG-MASTER-PINOUT-START -->
## 4. Schematics, Master ESP32-C6 Pinout (`gunkdong_pins.h`), LED Palette & Hardware Rules

<p align="center">
  <a href="images/gunkdong_wiring_diagram.svg">
    <img src="images/gunkdong_wiring_diagram.svg" width="100%" alt="GunkDong ESP32-C6 Dual-CAN + 12V HVWU + Isolated Dual TLIN1027DRQ1 K-Line Wiring Schematic">
  </a>
</p>

> **Full Pin-by-Pin Transceiver Tables (`VP230`, `TH8056KDC`, `2x TLIN1027DRQ1` & `VBAT` Divider Presets):** See **[`HARDWARE_PINOUT.md`](HARDWARE_PINOUT.md)**.

### A. ESP32-C6 SuperMini Master GPIO Map (`gunkdong_pins.h`)

| ESP32-C6 Pin | Firmware Macro | Signal / Bus Role | Destination Connection | Build Tier |
| :--- | :--- | :--- | :--- | :--- |
| **`GPIO20`** (Right) | `PIN_PBUS_TX` | `TWAI0 TX` (`500 kbps` P-Bus) | `U2` `SN65HVD230` (`VP230`) Pin 1 (`TXD`, **`R2` `120 Ω` removed!**) → **OBD Pins 6 & 14** | **Required (P-Bus)** |
| **`GPIO19`** (Right) | `PIN_PBUS_RX` | `TWAI0 RX` (`500 kbps` P-Bus) | `U2` `SN65HVD230` (`VP230`) Pin 4 (`RXD`, `3.3 V` logic) | **Required (P-Bus)** |
| **`GPIO18`** (Right) | `PIN_IBUS_TX` | `TWAI1 TX` (`33.3k / 83.3k` I-Bus) | `U3` `TH8056KDC` / `NCV7356` `SOIC-8` Pin 1 (`TxD`) → **OBD Pin 1** | **Required (I-Bus)** |
| **`GPIO14`** (Right) | `PIN_IBUS_RX` | `TWAI1 RX` (`33.3k / 83.3k` I-Bus) | `U3` `TH8056KDC` Pin 4 (`RXD`) **+ `4.7 kΩ–10 kΩ` pull-up to `3V3`** (`6.49 kΩ` Pin 6↔7) | **Required (I-Bus)** |
| **`GPIO2`** (Left) | `PIN_SWCAN_M0` | SW-CAN `MODE0` (`83.3k` HS / Normal) | `U3` `TH8056KDC` Pin 2 (`MODE0`) | **Required (I-Bus)** |
| **`GPIO3`** (Left) | `PIN_SWCAN_M1` | SW-CAN `MODE1` (`12 V` HVWU Pulse) | `U3` `TH8056KDC` Pin 3 (`MODE1`) | **Required (I-Bus)** |
| **`GPIO0`** (Left, pad `0`) | `PIN_VBAT_ADC` | Capless `220 kΩ / 15 kΩ` `VBAT` Sense | `220 kΩ` to `+12V_PROT` (**OBD Pin 16**), `15 kΩ` to `GND` (**NEVER wire to `B+/B-`!**) | **Recommended** |
| **`GPIO8`** (Onboard) | `PIN_STATUS_RGB` | Onboard `WS2812` RGB Status LED | Pre-wired onboard — leave header pin `8` `NC` | Built-in |
| **`GPIO15`** (Onboard) | `PIN_BLE_STATUS_LED` | Dedicated Blue BT Status LED | Pre-wired onboard (`5 kHz` LEDC PWM dimmed) — leave pin `15` `NC` | Built-in |
| **`GPIO9`** (Onboard) | `PIN_FACTORY_RESET_BTN` | Onboard `BOOT` Tactile Button | Active-LOW (`INPUT_PULLUP`); **`3.0 s` hold** triggers hardware Factory Reset | Built-in |
| **`GPIO12 / 13`** | Native USB `D- / D+` | USB-C Serial/JTAG (`VID_303A`) | Pre-wired to onboard SuperMini USB-C receptacle | Built-in |
| **`GPIO16`** | `PIN_KLINE_TX` | Shared `UART1 TX` (`U4` + `U5`) | Pin 4 (`TXD`) of both `TLIN1027DRQ1` / `L9637D` transceivers | Optional (Dual K-Line) |
| **`GPIO17` / `GPIO1`** | `PIN_KLINE7_RX / EN` | `U4` (`K1`) OBD Pin 7 `RXD` / `EN` | `U4` `TLIN1027DRQ1` #1 (`4.7 kΩ` `RXD` pull-up + `D3` `1N4007` + `510 Ω 1/2W`) → **OBD Pin 7** | Optional (Dual K-Line) |
| **`GPIO7` / `GPIO6`** | `PIN_KLINE8_RX / EN` | `U5` (`K2`) Saab Pin 8 `RXD` / `EN` | `U5` `TLIN1027DRQ1` #2 (`4.7 kΩ` `RXD` pull-up + `D4` `1N4007` + `510 Ω 1/2W`) → **Saab Pin 8** | Optional (Dual K-Line) |

### B. Onboard `GPIO8` (`WS2812` RGB) & `GPIO15` (BLE) Status LED Table + `3.0 s` `BOOT` Reset

| LED State / Color | Active Subsystem / Meaning |
| :--- | :--- |
| **Deep Blue (`GPIO8`)** | Idle / Powered — waiting to auto-detect host USB-C or BLE protocol |
| **Saab Green (`GPIO8`)** | Host protocol linked (`COBS_NATIVE`, `J2534` / `D-PDU`, `ELM327`, `SLCAN`, or `GVRET`) |
| **Cyan Pulse (`GPIO8`)** | Dual-CAN `TX`/`RX` frame activity (`TWAI0` `500k` P-Bus or `TWAI1` `33.3k/83.3k` I-Bus) |
| **Magenta Pulse (`GPIO8`)** | Isolated Dual K-Line `TX`/`RX` activity (`U4` OBD Pin 7 or `U5` Saab Pin 8) |
| **Amber (`GPIO8`)** | `12 V` High-Voltage Wake-Up (`HVWU`) pulse active on `TH8056KDC` *(or `0.5–3.0 s` `BOOT` reset countdown)* |
| **Red (`GPIO8`)** | CAN Bus-Off / Transceiver or Bus Error alert |
| **Dimmed Blue (`GPIO15`)** | Dedicated Bluetooth LE status (`5 kHz` PWM; extinguished immediately when wired USB-C preempts BLE) |
| **Bright Green Flash (`3.0 s` `GPIO9`)** | Holding onboard `BOOT` (`GPIO9`) for `3.0 s` restores factory LED/BLE defaults and reboots cleanly on release |
<!-- GUNKDONG-MASTER-PINOUT-END -->

---

## 5. Clickable `GunkDong` DIY Bill of Materials (Amazon, DigiKey & Mouser)

> [!WARNING]
> **Critical DIY Assembly Warnings:**
> 1. **Mopar / Chrysler OBD Pin 8 Hazard:** **Never** build or plug a single-transceiver bridged `Pin 7 + Pin 8` adapter into **Dodge / Plymouth / Chrysler / Mopar** vehicles (which carry switched `+12 V` / SCI on Pin 8). Always populate `U4` (Pin 7) and `U5` (Pin 8) as two isolated transceivers!
> 2. **Dual `1N5822` Schottky Diodes (`D1` & `D2`) + SPDT `5V` Switch:** Install `D1` (`1N5822`) on OBD Pin 16 `+12 V` input and `D2` (`1N5822`) on the `MP1584EN` `5 V` buck output (cathode toward ESP32-C6 `5V` VBUS) in series with the SPDT `5V` isolation switch (`HANDHELD` vs `PC`).
> 3. **Desolder `R2` (`120 Ω` / `121`) on `SN65HVD230` Breakouts & Never Wire `+12 V` to Underside `B+/B-` LiPo Pads!**

| Ref | Qty | Component & Specification | Circuit Role | Clickable Supplier Links (Amazon / DigiKey / Mouser) |
| :--- | :---: | :--- | :--- | :--- |
| **`U1`** | 1 | **`ESP32-C6 SuperMini`** *(or `ESP32-C6-DevKitM-1`)* | Dual `TWAI0` + `TWAI1` + `UART1` + USB-C CDC + BLE 5.0 MCU | [Amazon Search](https://www.amazon.com/s?k=ESP32-C6+SuperMini) • [DigiKey (`ESP32-C6-DEVKITM-1`)](https://www.digikey.com/en/products/result?keywords=ESP32-C6-DEVKITM-1) • [Mouser](https://www.mouser.com/c/?q=ESP32-C6-DEVKITM-1) |
| **`D1, D2`** | 2 | **`1N5822`** (`3 A, 40 V` Schottky Barrier Diode, `DO-201AD`) | `D1`: OBD Pin 16 `+12 V` reverse-polarity input; `D2`: `5 V` buck->`VBUS` backfeed OR-ing | [Amazon](https://www.amazon.com/s?k=1N5822+Schottky+Diode) • [DigiKey (`1N5822`)](https://www.digikey.com/en/products/result?keywords=1N5822) • [Mouser](https://www.mouser.com/c/?q=1N5822) |
| **`D3, D4`** | 2 | **`1N4007`** (`1 A, 1000 V` Rectifier Diode, `DO-41`) | Series reverse-blocking diodes feeding `510 Ω 1/2W` K-Line Pin 7 & Pin 8 master pull-ups | [Amazon](https://www.amazon.com/s?k=1N4007+diode) • [DigiKey (`1N4007`)](https://www.digikey.com/en/products/result?keywords=1N4007) • [Mouser](https://www.mouser.com/c/?q=1N4007) |
| **`PSU1`** | 1 | **`MP1584EN` Fixed/Adj `5 V 3 A` Buck** *(or Murata `OKI-78SR-5/1.5-W36-C`)* | Steps `+12V_PROT` down to `5.0 V` (`VBUS` handheld OTG power via `D2` + `SW1`) | [Amazon (`B01MQGMOKI`)](https://www.amazon.com/dp/B01MQGMOKI) • [Amazon (`B0B779ZYN1`)](https://www.amazon.com/dp/B0B779ZYN1) • [DigiKey (`OKI-78SR-5/1.5-W36-C`)](https://www.digikey.com/en/products/detail/murata-power-solutions-inc/OKI-78SR-5-1-5-W36-C/2259781) |
| **`SW1`** | 1 | **Mini `SPDT` Slide / Toggle Switch** (`5 V` Buck Isolation) | Isolates `5 V` buck output (`CLOSED` = Handheld OTG power, `OPEN` = Laptop USB-C) | [Amazon](https://www.amazon.com/s?k=mini+SPDT+slide+switch) • [DigiKey](https://www.digikey.com/en/products/result?keywords=SPDT+slide+switch+through+hole) • [Mouser](https://www.mouser.com/c/?q=SPDT+slide+switch) |
| **`U2`** | 1 | **`SN65HVD230` (`VP230`)** `3.3 V` HS-CAN Breakout / `SOIC-8` | `TWAI0` `500 kbps` P-Bus (**desolder `R2` `120 Ω` / `121` terminator!**) → OBD Pins 6 & 14 | [Amazon (`B00KM6XMXO`)](https://www.amazon.com/dp/B00KM6XMXO) • [DigiKey (`SN65HVD230DR`)](https://www.digikey.com/en/products/result?keywords=SN65HVD230DR) • [Mouser (`SN65HVD230DR`)](https://www.mouser.com/c/?q=SN65HVD230DR) |
| **`U3`** | 1 | **`TH8056KDC`** *(or `NCV7356D1R2G`)* `SOIC-8` SW-CAN Transceiver | `TWAI1` `33.333 / 83.333 kbps` GMLAN I-Bus + `12 V` HVWU (`6.49 kΩ` Pin 6↔7) → OBD Pin 1 | [DigiKey (`2403135` / `TH8056KDC`)](https://www.digikey.com/en/products/result?keywords=2403135) • [Mouser (`TH8056` / `NCV7356`)](https://www.mouser.com/c/?q=NCV7356) |
| **`U4, U5`** | 2 | **`TLIN1027DRQ1`** *(or `L9637D`)* `SOIC-8` + **`SOIC-8` DIP Adapter** | **2x Isolated K-Line Transceivers:** `U4` = OBD Pin 7, `U5` = Saab Pin 8 *(optional for OG 9-3 / 9-5)* | [DigiKey `TLIN1027DRQ1` (`13563009`)](https://www.digikey.com/en/products/result?keywords=13563009) • [DigiKey `L9637D` (`1663478`)](https://www.digikey.com/en/products/result?keywords=1663478) • [Mouser](https://www.mouser.com/c/?q=TLIN1027DRQ1) • [Amazon `SOIC-8` Adapter (`B0716TB6X3`)](https://www.amazon.com/dp/B0716TB6X3) |
| **`R_KIT`** | Set | **`1/2 W` YAGEO Metal-Film Resistors** (`220 kΩ`, `15 kΩ`, `2x 510 Ω`, `3x 4.7 kΩ`, `6.49 kΩ`) | `220k/15k` `GPIO0` `VBAT` divider; `2x 510 Ω 1/2W` K-Line pull-ups; `4.7k` `RXD` pull-ups; `6.49k` `TH8056` `LOAD` | [DigiKey (`YAGEO 1/2W` Metal Film)](https://www.digikey.com/en/products/result?keywords=YAGEO+MFR-50FTF52) • [Mouser (`YAGEO 1/2W`)](https://www.mouser.com/c/?q=YAGEO+1%2F2W+metal+film) • [Amazon (`1/2W` Metal Film Kit)](https://www.amazon.com/s?k=1%2F2W+1%25+metal+film+resistor+kit) |
| **`J1`** | 1 | **`J1962M` OBD-II 16-Pin Male Plug & Shell** | Vehicle OBD-II connector (populate Pins `1, 4, 5, 6, 7, 8, 14, 16`; bridge `4+5` `GND`) | [Amazon (`J1962M` 16-Pin Male Shell)](https://www.amazon.com/s?k=OBD2+16+pin+male+connector+shell) • [DigiKey](https://www.digikey.com/en/products/result?keywords=J1962+OBD+male) • [Mouser](https://www.mouser.com/c/?q=OBD-II+J1962+male) |

---

## 6. Building from Source (`ESP32-C6`)

```powershell
arduino-cli compile --fqbn esp32:esp32:esp32c6:CDCOnBoot=cdc,PartitionScheme=huge_app firmware/GunkDong
```

---

## 7. Legal, Pre-Car Testing, Safety Disclaimers & Trademark Non-Affiliation

- **Pre-Car Re-Testing Notice (`v2.4.6-pretest`):** `v2.4.6-pretest` passed offline disassembly, permanent-bootloader address whitelisting (`verifyNoBootloaderOverlap`), 3-stage stock-first + runtime `B1000` CRC proofs, and **22/22 `--selftest` checks**, and **still requires live in-vehicle re-testing** before daily-driver reliance.
- **Licenses:** Firmware and prebuilt binaries are licensed under **[`PolyForm Noncommercial License 1.0.0`](LICENSE.md)**; hardware schematics, BOM, and pinout documentation are licensed under **[`CC BY-NC-SA 4.0`](LICENSE.md)**.
- **"AS IS" No-Warranty & Automotive Safety Disclaimer:** Software, firmware patches, schematics, and documentation are provided strictly **"AS IS" without warranty of any kind**. Modifying ECU/CIM/TCM/ACC/UEC/REC/BCM firmware or coding, actuating windows/relays, altering exterior lighting/brake strobes, or servicing SRS/Airbag systems carries inherent risk of vehicle immobilization, component damage, or personal injury; users assume all responsibility for off-road/local-law compliance, pinch/visibility safety, regulated `12.5–14.2 V` battery maintainer support, wired USB-C flashing, and saving full EEPROM/flash backups first.
- **Dual K-Line Hardware Warning:** Never plug a single-transceiver bridged `Pin 7 + Pin 8` K-Line adapter into Dodge / Plymouth / Chrysler / Mopar vehicles (which carry switched power/SCI on Pin 8); use `GunkDong`'s two isolated K-Line transceivers (`U4` Pin 7 + `U5` Pin 8) for safe universal use.
- **Trademark Non-Affiliation Notice:** Independent aftermarket diagnostic and research project compatible with 1998–2011 Saab vehicles. Not affiliated with, sponsored by, or endorsed by Saab AB, Scania CV AB, Hedin Parts & Logistics, or General Motors.

---

## A Quick Note From My Workbench / Support 3AM Projects

Every circuit trace, clean-room protocol driver, bootloader guard, and late-night Saab module patch in the **Gunk** ecosystem was built after hours at the workbench—usually well past 3 AM with the shop rabbit supervising. If `GunkDong`, `GunkDongleStudio`, or `GunkDiag` helped keep your Saab on the road, saved a trip to a dealer tool, or inspired your own DIY hardware build, consider fueling the next round of transceivers, connectors, and late-night coffee:

<p align="center">
  <a href="https://www.paypal.com/donate/?business=KK8LANY5RT7ZC&no_recurring=0&item_name=to+support+more+3AM+projects&currency_code=USD">
    <img src="https://img.shields.io/badge/Donate-PayPal-00457C?style=for-the-badge&logo=paypal&logoColor=white" alt="Donate via PayPal to support more 3AM projects" />
  </a>
</p>

<p align="center">
  <img src="assets/bench-and-bun-collage.jpg" alt="Late-night PCB hardware mods, Saab board experiments, and shop supervisor rabbit" width="580" />
  <br />
  <sub><em>Late-night bench prototypes, PCB/thermal mods &amp; the shop supervisor.</em></sub>
</p>

---

## Dual-MCU Flash Memory & Anti-Brick `BLKX` Staging Architecture

To eliminate the risk of a bumped USB-C cable or dropped Bluetooth LE packet interrupting an active ECU flash, the suite uses a dual-MCU **Stage-Verify-Commit** architecture across `GunkDong` (`ESP32-C6`, 4 MB NOR) and `GunkDiag` (`ESP32-P4`, 16 MB NOR):

### 4 MB `GunkDong` (`ESP32-C6`) Custom Partition Layout

| Partition | Type / Subtype | Offset | Size | Purpose |
| :--- | :--- | :--- | :--- | :--- |
| `nvs` | `data` / `nvs` | `0x009000` | `20 KB` (`0x005000`) | Persistent BLE pairing bond, LED theme & calibration settings |
| `otadata` | `data` / `ota` | `0x00E000` | `8 KB` (`0x002000`) | Bootloader slot selection metadata |
| `app0` | `app` / `ota_0` | `0x010000` | `1.69 MB` (`0x1B0000`) | `GunkDong` v2.4.8+ Hardware ISO-TP (`STmin` & `P3_client` paced) + autonomous `BLKX` engine |
| `blkx_stage` | `data` / `0x99` | `0x1C0000` | `2.19 MB` (`0x230000`) | On-dongle NOR staging vault for complete `GDJ2` scripts, RAM flash drivers & `.gbf` payloads |
| `blkx_meta` | `data` / `0x9A` | `0x3F0000` | `64 KB` (`0x010000`) | Crash-safe `BLKX` commit journal, SHA-256 digest & autonomous progress state |

### 16 MB `GunkDiag` (`ESP32-P4`) Custom Partition Layout

| Partition | Type / Subtype | Offset | Size | Purpose |
| :--- | :--- | :--- | :--- | :--- |
| `nvs` | `data` / `nvs` | `0x009000` | `20 KB` (`0x005000`) | UI preferences, dongle pairing & handheld configuration |
| `otadata` | `data` / `ota` | `0x00E000` | `8 KB` (`0x002000`) | Dual-slot boot selector (`GunkDiag` <-> `GunkArcade_GPL`) |
| `app0` | `app` / `ota_0` | `0x010000` | `6.25 MB` (`0x640000`) | Main `GunkDiag` handheld diagnostic, `Offline GunkSPS` & Virtual TIS firmware |
| `app1` | `app` / `ota_1` | `0x650000` | `6.25 MB` (`0x640000`) | Companion `GunkArcade_GPL` slot |
| `spiffs` | `data` / `spiffs` | `0xC90000` | `3.31 MB` (`0x350000`) | Unique `512 B` `93LC66A` EEPROM backup vault & `/flash_flight.log` crash recorder |
| `sec_nvs` | `data` / `nvs` | `0xFE0000` | `64 KB` (`0x010000`) | User-imported offline `$27` security table cache (auto-loaded on cold boot) |
| `coredump` | `data` / `coredump` | `0xFF0000` | `64 KB` (`0x010000`) | Post-mortem panic & backtrace storage |

### Pre-Flash SHA-256 Staging & Autonomous `+12 V` CAN Execution Flow

1. **Pre-CAN NOR Staging (`GDJ2`):** Before transmitting a single diagnostic session command on CAN, the host (`GunkDiag`, `GunkDongleStudio`, or `Gunk68K`) streams the entire 32-bit `GDJ2` job image (`MOD749` RAM driver + target `.gbf` calibration) into `GunkDong`'s `2.19 MB` `blkx_stage` partition (`480 B` chunks over an 8-chunk BLE 5.0 sliding window or `1024 B` chunks over USB-C).
2. **Cryptographic & Vehicle Pre-Flight Gate:** `GunkDong` verifies both the streaming **IEEE CRC-32** and **SHA-256** digest across `blkx_stage`, confirms live OBD **`VBAT >= 10.70 V`** and **`RPM == 0`**, and completes the GMLAN **`$27` SecurityAccess** challenge-response (including automatic `10.5 s` keepalive recovery on `NRC 0x37` and zero-key abort protection) **before** arming flash erase.
3. **Autonomous `+12 V` Completion:** Once `GDJ_OP_COMMIT_POINT` is recorded in `blkx_meta` and `$34` flash erase begins (tracking multi-frame `NRC 0x78` `ResponsePending` windows up to `45 s`), `GunkDong` streams every `$36` block directly from internal NOR flash on vehicle OBD `+12 V` power, verifies Stage-C **`$A2 == 0xE2 0x00`** (3-bank MCRF4XX checksums), and transmits `3x` functional `0x101` `[FE 01 20 ...]` ReturnToNormal frames autonomously even if BLE or USB disconnects mid-flash.

---

## Standalone `Gunk68K` Tech 2 VM, Automatic Offline SAS & Offline `GunkSPS`

- **Non-Destructive `32 MB` `tech2.bin` Working Clone & `.cow` Overlay:** Importing a user-supplied `32 MB` (`33,554,432 B`) PCMCIA `tech2.bin` validates its header/reset vectors and creates a dedicated working copy (`%LOCALAPPDATA%\GunkSuite\tech2\gunk_tech2_work.bin` backed by a 4 KB Copy-on-Write `.cow` delta on Windows, or `/tech2/gunk_tech2_work.bin` on the ESP32-P4 handheld SD card). Your original master `tech2.bin` is never modified, and card overlays can be reset in under `1 ms`.
- **1-Click `Gunk68K` Launch & Link Handoff:** Click **`[ Launch Gunk68K Tech 2 ]`** in `GunkDongleStudio` to pause Studio's COM/BLE polling, attach `Gunk68K.exe` (`320x240` scaled VFD with Saab Green / Amber / Nordic Blue palettes, mouse + keyboard Tech 2 keypad, and dual-color Amber `TX` / Emerald `RX` `P`/`I`/`K` bus indicators) directly to `GunkDong`, and automatically resume Studio's connection when `Gunk68K.exe` closes.
- **Zero-Click Automatic Offline Security Access (SAS):** The shared C++ **In-Process Virtual TIS Engine** (`gunk_virtual_tis`) hooks the emulated RS-232 (`MC68332` QSM SCI) TIS channel and `0x00FE0000` PCMCIA SAS sector on the working card overlay. Whenever `GunkDong` observes a live vehicle VIN (`$1A 0x90`) with ignition `ON` or Tech 2 requests TIS Security Access, the offline `POST_AUTH` SAS grant is solved and populated in milliseconds without external TIS servers.
- **Offline `GunkSPS` (Windows & ESP32-P4 Handheld):** Replaces online TIS/GlobalTIS programming across P-Bus (`03_CIM`, `01_ECM`, `02_TCM`, `09_ESP`) and I-Bus (`04_UEC`, `05_REC`, `06_BCM`, `08_MIU`, `16_ACC`, `10_ICM`):
  1. **Gather (`Request Info`):** Reads live VIN (`$1A 0x90`) and module `$1A` Hardware/Software/Calibration IDs (`0xCB`, `0xC1`, `0xC2`, `0xCC`) plus dual `$1A 0x45` / `$1A 0x10` ignition-key verification.
  2. **Cross-Flash Shield & Calibration Choice:** Enforces strict hardware compatibility (allowing `2006-2009` `12803037`/`12803038` -> `12842079AA` while hard-blocking `2003-2005` pre-facelift CIMs and `2010+` `12821667BA` downgrades) and lets you choose **`[1] Latest Factory Stock .gbf`** or **`[2] Gunk Enhanced .gbf`** (staged feature options + recomputed 3-bank MCRF4XX CRCs).
  3. **Direct `BLKX` Hardware Flash Handoff:** Pauses 68K bus polling, captures a validated `512 B` `93LC66A` EEPROM backup (`03_CIM`), stages the job into `GunkDong`'s `4 MB` `blkx_stage` partition, executes autonomous hardware flashing, sweeps transient post-flash U-codes, and returns `"Programming Complete"` cleanly.

---

## Upcoming Android & iOS Mobile Companion Integration

Native **Android** and **iOS (`CoreBluetooth`)** BLE 5.0 mobile companion apps are in active development on top of the same portable C++ Virtual TIS / `GunkSPS` core and `GunkDong`'s `4 MB` `blkx_stage` autonomous wireless staging engine—bringing live gauges, DTC sweeps, `93LC66A` EEPROM backups, and cable-free anti-brick module updates directly to phones and tablets.

---

<!-- GUNKWORKS-V2411-PORTABLE-FOOTER-START -->
## Portable USB Mode (`portable_data\`), Dual-App `FullFlash_0x0.bin` (`app0` + `app1`) & `GunkSPS`

- **Zero-Registry Portable Mode & 1-Click `[ Make Portable (.zip) ]` Exporter (`DongleSuite93BLS.exe`):** Place a `portable_data\` folder next to `DongleSuite93BLS.exe` and `Gunk68K.exe` (or click **`[ Make Portable (.zip) ]`** in the suite header / run `DongleSuite93BLS.exe --make-portable <out.zip> [--clean-shareable]`) to keep `sps_cache\`, `tech2\gunk_tech2_work.bin` (+ `.cow` overlay), `vault\`, `backups\`, and `firmware\` self-contained on a USB drive instead of `%LOCALAPPDATA%\GunkSuite\`. You can export either a **Personal Full Portable USB** bundle or a **Clean Shareable Portable** `.zip` containing zero OEM ROMs or vault files.
- **Out-of-the-Box Dual-App `GunkDiag_v2.4.11_FullFlash_0x0.bin` (`app0` + `app1` Merged):** Every `GunkDiag` full-flash image (`> 9.4 MB`) merges both **`0x10000` `GunkDiag.ino.bin` (`ota_0` diagnostic & `GunkSPS` suite)** and **`0x650000` `GunkArcade_GPL.ino.bin` (`ota_1` open-source Arcade partition)** with NVS-authoritative cross-partition boot handoff and automatic bootloader rollback cancellation, so Game Hub titles launch out of the box after a single `0x0` flash.
- **`GunkSPS` (`Gunk Standalone Programming System`) & Trademark Non-Affiliation Notice:** **`GunkSPS`** stands for **Gunk Standalone Programming System**. *Independent clean-room aftermarket diagnostic and programming research project; not affiliated with, sponsored by, or endorsed by Saab AB, NEVS, Hedin Mobility Group, General Motors, Cadillac, Opel Automobile GmbH, Vauxhall, Vetronix, or Bosch. Saab, Cadillac, BLS, Opel, Vauxhall, Tech 2, TIS2000, GlobalTIS, and GMLAN are trademarks of their respective owners, referenced solely to describe vehicle and protocol compatibility.*
<!-- GUNKWORKS-V2411-PORTABLE-FOOTER-END -->

<!-- GUNK_V300_RELEASE_SECTION -->
---

## What's New in `v3.0.0` (`v3.0.0-pretest`) — Commercial Shop-Mechanic UX, Forensic Airbag/SRS Overhaul & 7-ECU Vehicle Bench Verification

### 1. Mechanic-First Interface, ICM2 Visual Uniformity & Silent Background `GunkSPS`
- **Shop-Mechanic Terminology Across Handheld & Windows Suite:** Every menu row, status card, progress step, and wizard prompt in `GunkDiag` (`ESP32-P4`) and `DongleSuite93BLS.exe` (`Windows x64`) now uses clear automotive shop language (`Steering Lock & Keys (CIM)`, `Front Fusebox & Lights (UEC)`, `Rear Fusebox & Lights (REC)`, `Climate & Heated Seats (ACC)`, `Body & Locks (BCM)`, `Driver & Passenger Doors`, `Gauge Cluster (MIU)`, `Airbag & Seatbelt SRS`) with an optional **`Technical Hex View: OFF / ON`** developer toggle in System Info / Top Bar.
- **Unified `Module Upgrades & Options` + Silent Background `GunkSPS`:** The standalone SPS menu item has been retired into the background Virtual TIS service—automatically powering `Tech 2 (Gunk68K)` SPS sessions and giving direct **`Install Custom Upgrade`**, **`Change Module Settings`**, and **`Restore Factory Stock Software`** actions inside each module screen with full Cross-Flash Shield hardware verification.
- **ICM2 Theme & Header Grid Uniformity:** Dynamic top-right HUD title clipping (`USB` / `BT + 4 RSSI bars` + auto-hiding `Battery + 4 bars` + dual-color Amber `TX` / Emerald `RX` `P`/`I`/`K` squares) and theme-matched ICM2 status banners prevent text overlap across every submenu and step wizard.

### 2. Forensic Airbag & Seatbelt SRS (`SDM`) Overhaul & Hard Pyrotechnic Safety Interlock
- **True GMW3110 SW-CAN SRS Diagnostics:** Automatic `160 ms` `12 V` High-Voltage Wake-Up (`HVWU`) into `33.333 kbps` SW-CAN Normal mode, dual-path fault readout capturing **both `0x550` UUDT frames and `0x650` ISO-TP frames**, primary **GMW3110 Service `$04` (`ClearDiagnosticInformation` -> `0x44`)** airbag-light reset with automatic post-clear re-verification, and live Ohm readings across all 10 squib/pretensioner deployment loops + buckle/occupancy switches (`GOOD`, `OPEN — Check Under-Seat Yellow Plug / Clockspring`, `SHORTED`, `Not Equipped`).
- **Hard Compile-Time & Runtime Pyrotechnic Interlock:** Actuation, routine, security, and programming services (`$AE`, `$31`, `$30`, `$2E`, `$3B`, `$34`, `$36`, `$A5`, `$27`) are permanently blocked on `SDM` (`0x250`) across `GunkDong` (`ESP32-C6`), `GunkDiag` (`ESP32-P4`), and `DongleSuite93BLS.exe`.

### 3. Universal `2.19 MB` `blkx_stage` (`GDJ2`) USB-C + BLE 5.0 Staging & 7-ECU 1:1 Virtual Saab 9-3 Verification
- **Zero-Reset `DTR=1, RTS=0` & `64 * N` USB ZLP Hardening:** Verified across 20x COM open/close handoffs with strictly monotonic `ESP32-C6` uptime (`0` resets), 500x exact `64/128/256/512/1024`-byte COBS USB bulk boundary frames (`0` stalls/CRC errors), and `2.19 MB` `blkx_stage` on-chip CRC-32 + SHA-256 staging over **both wired USB-C (`1024 B` chunks) and wireless BLE 5.0 (`480 B` 8-chunk window)**.
- **7-ECU Stateful 1:1 Virtual Saab 9-3 Bench + Live Dual-Silicon (`COM23` + `COM28`) Proof:** Proven end-to-end against stateful virtual `03_CIM` (M16C + `MOD749` + `512 B` `93LC66A`), `04_UEC` (`0xFF00 -> 0x034F` fallback), `05_REC`, `16_ACC` (`~245 KB` with simulated **40% mid-flash USB cord yank** and **60% mid-flash BLE drop** completing autonomously on `+12 V`), `06_BCM` & `DDM/PDM`, `08_MIU` (odometer EEPROM write-protected), and `SDM` Airbag/SRS, plus live physical `ESP32-C6` + `ESP32-P4` hardware endurance testing.
