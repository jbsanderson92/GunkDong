# GunkDong™ (`Gunk Dongle™`) v1.0

[![Firmware License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/Firmware-PolyForm%20Noncommercial%201.0.0-8B0000?style=for-the-badge)](LICENSE.md)
[![Hardware License: CC BY-NC-SA 4.0](https://img.shields.io/badge/Hardware-CC%20BY--NC--SA%204.0-2E5A88?style=for-the-badge)](LICENSE.md)
[![Arduino IDE: ESP32-C6 Zero-Library](https://img.shields.io/badge/Arduino%20IDE%202.x-Zero%20External%20Libraries-00878F?style=for-the-badge&logo=arduino&logoColor=white)](#2-arduino-ide-2x-build--flash-guide-zero-external-libraries)
[![Donate via PayPal](https://img.shields.io/badge/Donate-PayPal-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://www.paypal.com/donate/?business=KK8LANY5RT7ZC&no_recurring=0&item_name=to+support+more+3AM+projects&currency_code=USD)

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC. All Commercial Rights Reserved.**  
**Status:** *Public Clean-Room DIY Firmware & Hardware Pinout Release — Official Pre-Assembled Hardware Exclusively by Sanderson Tech LLC.*

---

<!-- GUNKDONG-PAYPAL-START -->
## Order a Pre-Built Dongle

You can build **GunkDong** yourself for free using the open pinout and firmware in this repository, or order an assembled and tested unit directly through PayPal:

<p align="center">
  <a href="https://www.paypal.com/ncp/payment/KDH75FHN378D2">
    <img src="https://img.shields.io/badge/PayPal-Buy_Now-FFD140?style=for-the-badge&logo=paypal&logoColor=white&labelColor=003087" alt="Buy Now with PayPal" />
  </a>
  <br />
  <a href="https://www.paypal.com/ncp/payment/KDH75FHN378D2">
    <img src="https://www.paypalobjects.com/images/Debit_Credit_APM.svg" alt="Accepted payment cards" />
  </a>
  <br />
  <sub><a href="https://www.paypal.com/ncp/payment/KDH75FHN378D2">Enter shipping details &amp; pay via PayPal Hosted Checkout</a></sub>
</p>
<!-- GUNKDONG-PAYPAL-END -->

<!-- GUNKDONG-GALLERY-START -->
## Hardware & Live 12V Demo

<p align="center">
  <img src="docs/images/working-off-12v.jpg" alt="GunkDong running off 12V power and linked to GunkDiag over USB-C" width="760" />
  <br />
  <em>GunkDong running off 12V power, supplying 5V VBUS and dual-CAN link over USB-C to the GunkDiag handheld.</em>
</p>

| Enclosure â€” Front | Enclosure â€” Back |
| :---: | :---: |
| <img src="docs/images/dongle-frontside.jpg" alt="GunkDong frontside" width="380" /> | <img src="docs/images/dongle-backside.jpg" alt="GunkDong backside" width="380" /> |
| **Internal ESP32-C6 + I-Bus / P-Bus Board** | **Internal J1962M OBD-II Pin Wiring** |
| <img src="docs/images/dongle-board.jpg" alt="GunkDong internal circuit board" width="380" /> | <img src="docs/images/dongle-obd2-inside.jpg" alt="GunkDong internal OBD-II connector view" width="380" /> |
<!-- GUNKDONG-GALLERY-END -->

<!-- GUNKDONG-MASTER-PINOUT-START -->
## Master Wiring Pinout (`ESP32-C6 SuperMini`)

One universal `GunkDong` firmware binary supports both **Saab 9-3 NG (`9440`, 2003â€“2011) Dual-CAN (`P-Bus` + `I-Bus`)** builds and full **Dual-CAN + Dual K-Line** builds. If the optional `TLIN1027DRQ1` K-Line stage is omitted, `GunkDong` detects `KLINE_UNPOPULATED` at boot and operates cleanly in pure Dual-CAN mode with zero firmware changes.

### 1. ESP32-C6 SuperMini Master GPIO Map

With the SuperMini's onboard USB-C port facing **up**, pins `20, 19, 18, 14` sit along the **right edge** with `5V, GND, 3V3`, and pins `0, 1, 2, 3, 6, 7` sit along the **left edge**:

| ESP32-C6 Pin | Firmware Macro | Signal / Bus Role | Destination Connection | Build Scope |
| :--- | :--- | :--- | :--- | :--- |
| **`GPIO20`** (Right) | `PIN_PBUS_TX` | `TWAI0 TX` (`500 kbps` P-Bus) | `VP230` Pin 1 (`D` / `CTX`) **or** `TJA1051T/3` Pin 1 (`TXD`) | **Required (P-Bus)** |
| **`GPIO19`** (Right) | `PIN_PBUS_RX` | `TWAI0 RX` (`500 kbps` P-Bus) | `VP230` Pin 4 (`R` / `CRX`) **or** `TJA1051T/3` Pin 4 (`RXD`) | **Required (P-Bus)** |
| **`GPIO18`** (Right) | `PIN_IBUS_TX` | `TWAI1 TX` (`33.3k / 83.3k` I-Bus) | `TH8056` / `NCV7356` `TxD` (`SOIC-8` Pin 1 / `SOIC-14` Pin 2) | **Required (I-Bus)** |
| **`GPIO14`** (Right) | `PIN_IBUS_RX` | `TWAI1 RX` (`33.3k / 83.3k` I-Bus) | `TH8056` / `NCV7356` `RxD` **+ `4.7 kÎ© â€“ 10 kÎ©` pull-up to `3V3`** | **Required (I-Bus)** |
| **`GPIO2`** (Left) | `PIN_SWCAN_M0` | SW-CAN `MODE0` | `TH8056` / `NCV7356` `MODE0` (`SOIC-8` Pin 2 / `SOIC-14` Pin 3) | **Required (I-Bus)** |
| **`GPIO3`** (Left) | `PIN_SWCAN_M1` | SW-CAN `MODE1` (`12V HVWU`) | `TH8056` / `NCV7356` `MODE1` (`SOIC-8` Pin 3 / `SOIC-14` Pin 4) | **Required (I-Bus)** |
| **`GPIO0`** (Left) | `PIN_VBAT_ADC` | Car battery sense (`ATRV` / guard) | Midpoint of `100 kÎ©` (to `+12V_IN`) and `22 kÎ©` (to `GND`) divider | Recommended |
| **`GPIO8`** (Onboard) | `PIN_STATUS_RGB` | Onboard `WS2812` RGB status LED | Pre-wired onboard â€” leave header pin `8` unconnected (`NC`) | Built-in |
| **`GPIO12 / 13`** | Native USB `D- / D+` | `COBS_NATIVE` / `SLCAN` / `ELM327` | Pre-wired to onboard SuperMini USB-C receptacle | Built-in |
| **`3V3`** (Right) | `3.3V` Logic Rail | Regulated `3.3V` supply | `VP230` Pin 3 `VCC` (or `TJA1051T/3` Pin 5 `VIO`) + `RxD` pull-up | **Required** |
| **`5V`** (Right) | `5V / VBUS` Rail | Shared with USB-C `VBUS` | `5.0V` buck output *(Handheld mode)* **or** `TJA1051T/3` Pin 3 `VCC` | Mode-dependent |
| **`GND`** (Right) | Common Ground | Star ground reference | OBD Pins 4 & 5, transceiver `GND`s, buck `GND`, `22 kÎ©` divider leg | **Required** |
| **`GPIO16`** (Right) | `PIN_KLINE_TX` | Shared K-Line UART `TXD` | `TLIN1027DRQ1` #1 & #2 Pin 4 (`TXD`) *(leave `NC` for CAN-only)* | Optional K-Line |
| **`GPIO17`** (Right) | `PIN_KLINE7_RX` | K-Line #1 UART `RXD` (OBD Pin 7) | `TLIN1027DRQ1` #1 Pin 1 (`RXD`) *(leave `NC` for CAN-only)* | Optional K-Line |
| **`GPIO1`** (Left) | `PIN_KLINE7_EN` | K-Line #1 Enable (OBD Pin 7) | `TLIN1027DRQ1` #1 Pin 2 (`EN`) *(leave `NC` for CAN-only)* | Optional K-Line |
| **`GPIO7`** (Left) | `PIN_KLINE8_RX` | K-Line #2 UART `RXD` (OBD Pin 8) | `TLIN1027DRQ1` #2 Pin 1 (`RXD`) *(leave `NC` for CAN-only)* | Optional K-Line |
| **`GPIO6`** (Left) | `PIN_KLINE8_EN` | K-Line #2 Enable (OBD Pin 8) | `TLIN1027DRQ1` #2 Pin 2 (`EN`) *(leave `NC` for CAN-only)* | Optional K-Line |

---

### 2. J1962M 16-Pin OBD-II Male Plug Pinout

| OBD-II Pin | Saab Vehicle Signal | Internal `GunkDong` Connection | Build Scope |
| :---: | :--- | :--- | :--- |
| **Pin 1** | **I-Bus (`SW-CAN`, `33.333 / 83.333 kbps`)** | `TH8056` / `NCV7356` **`CANH`** (plus `6.49 kÎ©` leg to `LOAD`) | **Required (`NG9-3`)** |
| **Pin 4** | **Chassis Ground** | Bridge directly to **OBD Pin 5** and connect to star **`GND`** | **Required** |
| **Pin 5** | **Signal Ground** | Bridge directly to **OBD Pin 4** and connect to star **`GND`** | **Required** |
| **Pin 6** | **P-Bus `CANH` (`HS-CAN`, `500 kbps`)** | `VP230` / `TJA1051T/3` **Pin 7 (`CANH`)** | **Required (`NG9-3`)** |
| **Pin 14** | **P-Bus `CANL` (`HS-CAN`, `500 kbps`)** | `VP230` / `TJA1051T/3` **Pin 6 (`CANL`)** | **Required (`NG9-3`)** |
| **Pin 16** | **`+12V` Battery (`+30` Constant)** | `1Aâ€“2A` fuse â†’ `SS24` Schottky diode (stripe to `+12V_IN`) | **Required** |
| **Pin 7** | Primary K-Line (`ISO 9141-2` / `KWP2000`) | `TLIN1027DRQ1` #1 `LIN` bus node *(leave `NC` for CAN-only)* | Optional (`9-5` / `OG9-3` / Xenon) |
| **Pin 8** | Secondary Saab Body / Chassis K-Line | `TLIN1027DRQ1` #2 `LIN` bus node *(leave `NC` for CAN-only)* | Optional (`9-5` / `OG9-3` / Xenon) |
| **Pins 2, 3, 9â€“13, 15** | Unused | Leave unconnected (`NC`) | Unused |

---

### 3. P-Bus High-Speed CAN Transceiver (`TWAI0`, `500 kbps`)

> [!IMPORTANT]
> **Remove any `120 Î©` (`121`) termination resistor across `CANH` and `CANL` on breakout modules.** The Saab 9-3 P-Bus is already terminated at `60 Î©` (`2 Ã— 120 Î©`) inside the vehicle harness; adding a third `120 Î©` resistor loads the bus down to `40 Î©`.

| SOIC-8 Pin | Option A: `SN65HVD230` (`VP230`, `3.3V`-Only) | Option B: `TJA1051T/3` (`5V` Drive + `3.3V VIO`) |
| :---: | :--- | :--- |
| **Pin 1** | `D` (`CTX`) â†’ ESP32-C6 **`GPIO20`** | `TXD` â†’ ESP32-C6 **`GPIO20`** |
| **Pin 2** | `GND` â†’ Common **`GND`** | `GND` â†’ Common **`GND`** |
| **Pin 3** | `VCC` â†’ ESP32-C6 **`3V3` ONLY** *(never `5V`!)* + `100 nF` cap to `GND` | `VCC` â†’ **`5V` rail** + `100 nF` ceramic cap to `GND` |
| **Pin 4** | `R` (`CRX`) â†’ ESP32-C6 **`GPIO19`** | `RXD` â†’ ESP32-C6 **`GPIO19`** |
| **Pin 5** | `Vref` â†’ Leave unconnected (`NC`) | `VIO` â†’ ESP32-C6 **`3V3`** + `100 nF` cap to `GND` *(must be `/3` suffix)* |
| **Pin 6** | `CANL` â†’ **OBD-II Pin 14** *(no `120 Î©` termination)* | `CANL` â†’ **OBD-II Pin 14** *(no `120 Î©` termination)* |
| **Pin 7** | `CANH` â†’ **OBD-II Pin 6** *(no `120 Î©` termination)* | `CANH` â†’ **OBD-II Pin 6** *(no `120 Î©` termination)* |
| **Pin 8** | `Rs` â†’ **`GND`** (or breakout's `10 kÎ©` slope resistor to `GND`) | `S` (Silent) â†’ Tie directly to **`GND`** |

---

### 4. I-Bus Single-Wire CAN Transceiver (`TWAI1`, `33.333 / 83.333 kbps` + `12V HVWU`)

> [!WARNING]
> **Verify `SOIC-8` vs. `SOIC-14` package pin numbers before applying `12V`.** On the **8-pin `SOIC-8`** (`TH8056` 8-pin / `NCV7356D1G`), **`VBAT` is Pin 5**. On the **14-pin `SOIC-14`** (`TH8056KDC` / `NCV7356D2G`), **`VBAT` is Pin 10** and Pin 5 is the `3.3V RxD` logic output.

| Signal | `SOIC-8` Pin | `SOIC-14` Pin | Wiring & Required Passive Components |
| :--- | :---: | :---: | :--- |
| **`TxD`** | **Pin 1** | **Pin 2** | ESP32-C6 **`GPIO18`** |
| **`MODE0`** | **Pin 2** | **Pin 3** | ESP32-C6 **`GPIO2`** (`MODE0=1, MODE1=1` Normal; `MODE0=1, MODE1=0` `83.3k` High-Speed) |
| **`MODE1`** | **Pin 3** | **Pin 4** | ESP32-C6 **`GPIO3`** (`MODE0=0, MODE1=1` drives `12V` High-Voltage Wake-Up on `CANH`) |
| **`RxD`** | **Pin 4** | **Pin 5** | ESP32-C6 **`GPIO14`** **+ external pull-up resistor to `3V3`** (`4.7 kÎ© â€“ 10 kÎ©` ideal; `2.2 kÎ© â€“ 15 kÎ©` valid; open-drain output) |
| **`VBAT`** | **Pin 5** | **Pin 10** | Protected **`+12V_IN`** + `100 nF` & `1 ÂµF` (`50V`) ceramic caps to `GND` *(never place a series resistor on `VBAT`; `TH8056` requires full `12V` to transmit SW-CAN dominant bits and `HVWU` pulses)* |
| **`LOAD`** | **Pin 6** | **Pin 11** | **`6.49 kÎ©` (`1%`, `0.25W`; `6.2 kÎ© â€“ 6.8 kÎ©` prototype tolerance) resistor across `LOAD` and `CANH`** *(never ground `LOAD`)* |
| **`CANH`** | **Pin 7** | **Pin 12** | **OBD-II Pin 1** + other leg of `6.49 kÎ©` resistor from `LOAD` *(optional `100â€“220 pF` EMC cap to `GND`)* |
| **`GND`** | **Pin 8** | **Pins 1, 7, 8, 14** | Common **`GND`** *(bridge all four `GND` pins together on `SOIC-14`)* |
| **`INH` / `NC`** | â€” | **Pins 6, 9, 13** | Leave unconnected (`NC`) |

---

### 5. `+12V_IN` Protection, `VBAT` Sense & `5V` Power Configurations

1. **Protected `+12V_IN` Input Stage (All Builds):**
   * **OBD-II Pin 16 (`+12V`)** â†’ `1Aâ€“2A` fuse / polyfuse â†’ **`SS24`** (`2A 40V` Schottky diode, cathode/stripe forms **`+12V_IN`**) â†’ optional **`SMBJ24A`** `24V` load-dump TVS diode to `GND`.
   * **`+12V_IN`** must always feed `TH8056` / `NCV7356` **`VBAT`** (even on laptop-powered builds).
2. **`VBAT` ADC Divider (`GPIO0` â€” Recommended):**
   * **`100 kÎ©`** from `+12V_IN` to **`GPIO0`**, and **`22 kÎ©`** (plus optional `100 nF` filter cap) from **`GPIO0`** to **`GND`**. Scales `12.60V` to `2.27V` (`14.40V` alternator charging to `2.60V`) for live `GunkDiag` voltage telemetry, `ATRV`, and the `11.80V` ECU flasher pre-flight lock.
3. **Select One `5V` Rail Topology:**
   * **Config A â€” Batteryless Handheld Power-Out Build (`GunkDiag` Waveshare ESP32-P4 / `ES3C35P`):** Wire `+12V_IN` and `GND` into a **`12V-to-5V` (`1.5Aâ€“2A`) buck converter**, verify **`5.0V`** output with a multimeter first, and connect buck `5V OUT` to the SuperMini's **`5V`** pin. Because the SuperMini bridges its `5V` pin directly to USB-C `VBUS`, plugging into the car powers both `GunkDong` and the `GunkDiag` handheld over a single passive USB-C 2.0 cable.
   * **Config B â€” Dedicated Windows Laptop Build (`TrionicCANFlasher` / `Tech2Win` / `SavvyCAN`):** Omit the `12V-to-5V` buck converter and leave the SuperMini's `5V` pin disconnected (unless feeding `TJA1051T/3` Pin 3 `VCC`). The laptop powers the ESP32-C6 over USB-C while `+12V_IN` powers `TH8056 VBAT`.

> [!CAUTION]
> **DIY `5V` Buck Backfeed Warning:** On an off-the-shelf ESP32-C6 SuperMini with a `12V-to-5V` buck converter hardwired directly to the `5V` pin, **always unplug `GunkDong` from car `12V` / OBD-II before plugging USB-C into a Windows PC or laptop** so the buck converter and PC USB host never fight over `5V VBUS`. (Custom PCB revisions add an ideal-diode / USB power-mux stage to isolate `VBUS` automatically.)

---

### 6. Arduino IDE Flash Settings (`GunkDong.ino`)

Flash using **`esp32` by Espressif Systems (`v3.3.12+`)** with `12V` OBD power disconnected:

* **Board:** `ESP32C6 Dev Module`
* **USB CDC On Boot:** `Enabled` *(mandatory â€” leaving Disabled routes `Serial` to `GPIO16/17` instead of USB-C)*
* **CPU Frequency:** `160MHz (WiFi)`
* **Flash Size / Mode:** `4MB (32Mb)` / `QIO` / `80MHz`
* **Partition Scheme:** `Default 4MB with spiffs (1.2MB APP/1.5MB SPIFFS)`
* **Core Debug Level:** `None` *(prevents ESP-IDF log text from corrupting binary `COBS_NATIVE` / `J2534` frames)*
<!-- GUNKDONG-MASTER-PINOUT-END -->

## 1. Overview

**GunkDong™ (`Gunk Dongle™`)** is a clean-room **dual-CAN (`TWAI0` + `TWAI1`) + optional dual K-Line (`OBD Pin 7 & Saab Pin 8`)** `ESP32-C6` USB-C vehicle diagnostic and ECU flashing interface built for **[`GunkDiag™`](https://github.com/jbsanderson92/GunkDiag)** touch handhelds and Windows automotive suites:

- **Simultaneous Dual On-Chip Hardware CAN (`esp_twai_onchip.h`):**
  - **`TWAI0` — High-Speed P-Bus (`500 kbps` ISO 11898-2, OBD Pins 6 & 14):** `GPIO20` (`TX`) / `GPIO19` (`RX`) via `VP230` (`SN65HVD230`) or `TJA1051T/3` (`120 Ω` removed) for `Trionic 8`, `Trionic 7`, `TCM`, `ESP`, `CIM`, `AHL`, `EHPS`, and `RDCM`.
  - **`TWAI1` — Single-Wire I-Bus (`33.333 / 83.333 kbps` GMW3089 SW-CAN, OBD Pin 1):** `GPIO18` (`TX`) / `GPIO14` (`RX`) via `TH8056KDC` / `NCV7356` with hardware `GPIO2` (`M0`) + `GPIO3` (`M1`) mode control for **`12 V` High-Voltage Wake-Up (`HVWU`, `0x100` + `150 ms` settle)** and `83.333 kbps` high-speed flashing.
- **Optional Electronic Dual K-Line (`2x TI TLIN1027DRQ1`, OBD Pin 7 & Saab Pin 8):**
  - Dedicated solid-state transceivers (~$0.76/each in quantity) for **OBD Pin 7** (`GPIO1` `EN`, `GPIO17` `RX`) and **Saab OBD Pin 8** (`GPIO6` `EN`, `GPIO7` `RX`) sharing `GPIO16` `TX` on `Serial1` — supporting **KWP2000 Fast Init**, **ISO 9141-2 / KWP 5-Baud Slow Init**, `P4` inter-byte pacing, and automatic half-duplex TX echo stripping.
  - **Completely optional:** Unneeded for 2003–2011 Saab 9-3 NG (`9440`). Intended for **1998–2010 Saab 9-5 (`9600`, including 2006–2010 facelift)**, **1998–2003 OG 9-3 (`9400`)**, and other ISO 9141-2 / KWP2000 cars. Auto-detected at runtime so NG9-3 CAN-only builds remain 100% unaffected.
- **Seamless 4-Protocol USB Auto-Detector (Zero Switches, Zero Re-Flashing):**
  - Automatically detects and hot-switches across **`COBS_NATIVE`** (`GunkDiag™` handhelds & Windows J2534 `.dll` with hardware-timed on-dongle ISO-TP up to `4,095 B`), **`ELM327 v1.4b / STN1170`** (`STPX`, `STBR 2000000`, `STP 61`, `STCSWM 0..3`, `ATKL 7/8/0`), **`GVRET_BINARY`** (`SavvyCAN` simultaneous dual-bus logger), and **`SLCAN_ASCII`** (`Lawicel` + `Just4Trionic` `w` HVWU).
- **Zero External Libraries Required:** Opens and compiles directly in **Arduino IDE 2.x** using only the official Espressif `esp32` core (`v3.3.0+`).

<p align="center">
  <a href="images/gunkdong_wiring_diagram.svg">
    <img src="images/gunkdong_wiring_diagram.svg" width="100%" alt="GunkDong v1.0 Complete ESP32-C6 Dual-CAN + 12V HVWU + Optional Dual TLIN1027DRQ1 K-Line Wiring Schematic">
  </a>
</p>

> **Full Pin-by-Pin Schematics & Passive Values:** See **[`HARDWARE_PINOUT.md`](HARDWARE_PINOUT.md)** for complete `VP230`, `TH8056KDC`, power supply, and optional `2x TLIN1027DRQ1` K-Line tables.

---

## 2. Arduino IDE 2.x Build & Flash Guide (Zero External Libraries)

`GunkDong` is structured as a flat multi-tab Arduino sketch inside [`firmware/GunkDong/`](firmware/GunkDong/) (`GunkDong.ino` + sibling `.h`/`.cpp` tabs) so downloading `GunkDong-main.zip` from GitHub opens directly in **Arduino IDE 2.x** with **zero folder-rename errors**, **zero third-party library installs**, and **zero custom compiler flags**.

### Step-by-Step Compilation & Upload
1. **Install Arduino IDE 2.x** from [arduino.cc/en/software](https://www.arduino.cc/en/software).
2. Open **File → Preferences**, paste the official Espressif Boards Manager URL into **Additional boards manager URLs**, and click **OK**:
   ```text
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```
3. Open **Tools → Board → Boards Manager…**, search for **`esp32`**, and install **`esp32` by Espressif Systems version `3.3.0` or newer** (tested on `v3.3.12`, which includes ESP-IDF v5.5 `esp_twai_onchip.h` dual-TWAI support).
4. Open [`firmware/GunkDong/GunkDong.ino`](firmware/GunkDong/GunkDong.ino) in Arduino IDE 2.x.
5. Configure the **Tools** menu to these exact settings:
   - **Board:** `ESP32C6 Dev Module`
   - **USB CDC On Boot:** `Enabled` *(critical — routes `Serial` over native USB-C `HWCDC` with 8 KB non-blocking buffers)*
   - **Flash Size:** `4MB (32Mb)` *(compatible with both 4 MB `ESP32-C6` SuperMini boards and 8 MB `ESP32-C6-WROOM-1-N8` custom PCBs)*
   - **Partition Scheme:** `Default 4MB with spiffs`
6. Plug your `ESP32-C6` into your computer via USB-C (**disconnected from car `+12 V` if wired with a switchless `5 V` buck!**), select its **Port**, and click **Upload (→)**.

### One-Line CLI Compile (`arduino-cli`) & Prebuilt Release Binary
- **Prebuilt Binary:** [`releases/gunkdong_c6_v1.0.bin`](releases/gunkdong_c6_v1.0.bin)
- **CLI Build Command:**
  ```powershell
  arduino-cli compile --fqbn esp32:esp32:esp32c6:CDCOnBoot=cdc,FlashSize=4M firmware/GunkDong
  ```

---

## 3. Hardware Build Tiers & Power Options Summary

### A. Core NG9-3 Dual-CAN Build (`VP230` + `TH8056KDC`)
Covers 100% of **2003–2011 Saab 9-3 NG (`9440`)** P-Bus + I-Bus modules:
- **`TWAI0` (`P-Bus` `500 kbps`):** `GPIO20` (`TX`), `GPIO19` (`RX`) → `VP230` (**desolder onboard `120 Ω` resistor!**) → OBD `Pins 6 & 14`.
- **`TWAI1` (`I-Bus` `33.333 / 83.333 kbps` + `12 V` HVWU):** `GPIO18` (`TX`), `GPIO14` (`RX` + **`10 kΩ` pull-up to `3V3`**), `GPIO2` (`MODE0`), `GPIO3` (`MODE1`) → `TH8056KDC` (+ **`6.49 kΩ` `1%`** between `Pin 6 CANH` and `Pin 5 LOAD`, `Pin 7 VBAT` via reverse diode to OBD `Pin 16 +12 V`) → OBD `Pin 1`.
- **Switchless `5 V` Buck Handheld Default:** `12 V` → `5 V` (`>= 1.5 A`) buck output wired to `ESP32-C6 5V` powers a `GunkDiag™` handheld directly over USB-C.
  - > **WARNING — NEVER CONNECT CAR `12 V` AND A LAPTOP SIMULTANEOUSLY ON A SWITCHLESS `5 V`-BUCK HANDHELD-WIRED UNIT!**
- **Wiring for Windows Laptop Use Instead:** Omit the `5 V` buck regulator (or isolate it with a `HANDHELD` / `PC` SPDT switch) while keeping `TH8056KDC Pin 7 (VBAT)` fed from OBD `Pin 16` (`+12 V`) via diode. Uses the **exact same `gunkdong_c6_v1.0.bin` firmware**.

### B. Optional Dual K-Line Expansion (`2x TI TLIN1027DRQ1`, OBD Pin 7 & Saab Pin 8)
Optional ~$0.76/chip add-on primarily for **1998–2010 Saab 9-5 (`9600`, incl. 2006–2010 facelift)**, **1998–2003 OG 9-3 (`9400`)**, and ISO 9141-2 / KWP2000 vehicles:
- **`TLIN1027DRQ1 #1` (OBD Pin 7):** `Pin 1 RXD` → `GPIO17` (+ `4.7 kΩ` to `3V3`), `Pin 2 EN` → `GPIO1`, `Pin 4 TXD` → `GPIO16`, `Pin 6 LIN` → OBD `Pin 7` (+ series diode + `510 Ω 0.5 W` to `+12 V`).
- **`TLIN1027DRQ1 #2` (Saab Pin 8):** `Pin 1 RXD` → `GPIO7` (+ `4.7 kΩ` to `3V3`), `Pin 2 EN` → `GPIO6`, `Pin 4 TXD` → `GPIO16`, `Pin 6 LIN` → OBD `Pin 8` (+ series diode + `510 Ω 0.5 W` to `+12 V`).
- Full pinout table in **[`HARDWARE_PINOUT.md`](HARDWARE_PINOUT.md#3-optional-dual-k-line-expansion-2x-ti-tlin1027drq1--obd-pin-7--saab-pin-8)**. Reference build photo placeholders live in [`docs/images/`](docs/images/.gitkeep) (`build_overview.jpg`, `build_internals.jpg`, `build_usb_cutout.jpg`).

---

## 4. Software Compatibility Matrix (Nominative Fair Use)

`GunkDong` auto-detects all 4 wire protocols on USB-C with zero jumpers or mode switches:

| Host Application / Platform | Auto-Detected Protocol | Supported Buses & Capabilities | Recommended Host Profile / Notes |
| :--- | :--- | :--- | :--- |
| **`GunkDiag™` Handhelds** (`ES3C35P` / `Waveshare ESP32-P4-3.5`) | `COBS_NATIVE` (`0xA5 'G' 'D'` + `CRC-16/CCITT`) | Simultaneous `TWAI0` P-Bus + `TWAI1` I-Bus, `12 V` HVWU, on-dongle hardware-timed ISO-TP (`4,095 B`), Dual K-Line (`Pin 7` & `Pin 8`) | Native USB OTG plug-and-play |
| **Sanderson Tech Windows J2534 `.dll`** | `COBS_NATIVE` | Hardware ISO 15765-2 (`STmin` floors `1.5 ms` P-Bus / `5.0 ms` I-Bus), `$3E` TesterPresent offload, SW-CAN + Dual K-Line | Native COBS bulk USB-CDC |
| **`TrionicCANFlasher`** *(Trionic 8 & Trionic 7)* | `ELM327 / STN` (`STPX`, `STBR 2000000`, `ATCRA`) | `500 kbps` P-Bus (`TWAI0`) + `33.3k / 83.3k` I-Bus (`TWAI1`), burst `STPX` `$36` flash blocks | Select **`OBDLink SX`** adapter profile (`2,000,000` baud supported) |
| **`T8Suite` / `T7Suite`** *(Live Tuning & Logging)* | `ELM327 / STN` or `SLCAN_ASCII` | `500 kbps` P-Bus (`S6` / `ATSP 6`) & `33.333 kbps` I-Bus (`S9`) | `OBDLink SX` or `Lawicel CANUSB` serial profile |
| **`SavvyCAN`** | `GVRET_BINARY` (`0xE7, 0xE7`) | **Simultaneous Dual-Bus Capture & Injection:** `Bus 0` = `500 kbps` P-Bus, `Bus 1` = `33.333 kbps` SW-CAN I-Bus | Add **GVRET Serial** connection at any baud |
| **`FORScan` / GMLAN STN Tools** | `ELM327 / STN` (`STP 61/63`, `STCSWM 0..3`) | HS-CAN (`TWAI0`) + electronic SW-CAN (`TWAI1`) mode & `12 V` HVWU control | Standard ELM327 / STN serial auto-detect |
| **`Just4Trionic` / Lawicel SLCAN Tools** | `SLCAN_ASCII` | `S6` (`500k` `TWAI0`), `S9` (`33.333k` `TWAI1`), `S3` (`83.333k` `TWAI1`), `w` (`12 V` HVWU), `O`/`L`/`C`, `t`/`T`/`r`/`R` | Standard `SLCAN` / `CANUSB` ASCII COM port |
| **Saab 9-5 / OG 9-3 / OBD-II K-Line Tools** *(with optional `2x TLIN1027DRQ1`)* | `ELM327 / STN` (`ATSP 3/4/5`, `ATKL 7/8/0`) or `COBS_NATIVE` | Electronic **OBD Pin 7** (`ATKL 7`) & **Saab Pin 8** (`ATKL 8`) switching, KWP2000 Fast Init & 5-Baud Slow Init | Send `ATKL 7` (engine/OBD) or `ATKL 8` (Saab body/MIU/ACC/TWICE/DICE) |

---

## 5. Hardware Attestation, Licensing & Non-Commercial Notice

- **DIY Build Freedom (100% Uncrippled):** `gunkdong_attest.h` checks `ESP32-C6` `EFUSE_BLK3` (`EFUSE_BLK_USER_DATA`) for a Sanderson Tech LLC factory HMAC-SHA256 token bound to `esp_efuse_mac_get_default()`. Unprovisioned personal DIY builds keep **100% of features active** while identifying in `STDI` / `HELLO_INFO` as `"GunkDong DIY PERSONAL BUILD - NOT FOR RESALE"`.
- **Firmware, Source Code & Prebuilt Binaries:** Licensed under the **[`PolyForm Noncommercial License 1.0.0`](LICENSE.md)** (`SPDX: PolyForm-Noncommercial-1.0.0`) for personal, educational, and non-commercial DIY builds only.
- **Pinouts, Wiring Schematics & Enclosure Docs:** Licensed under **[`CC BY-NC-SA 4.0`](LICENSE.md)**.
- **Trademarks & Nominative Fair Use:** `GunkDong™`, `Gunk Dongle™`, `GunkDiag™`, `Gunk Diagnostics™`, and `ICM67™` are trademarks of **John Benjamin Sanderson / Sanderson Tech LLC**. Third-party vehicle and software names (`Saab`, `GM`, `GMLAN`, `Trionic`, `TrionicCANFlasher`, `T8Suite`, `T7Suite`, `SavvyCAN`, `FORScan`, `Just4Trionic`, `OBDLink`) belong to their respective owners and appear strictly under nominative fair use to document clean-room protocol compatibility.
