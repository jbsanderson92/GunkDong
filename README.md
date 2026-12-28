# GunkDong™ (`Gunk Dongle™`) v2.1.0

[![Release: v2.1.0](https://img.shields.io/badge/Release-v2.1.0-14B866?style=for-the-badge)](https://github.com/jbsanderson92/GunkDong/releases/tag/v2.1.0)
[![Companion App: GunkDongleStudio v2.1.0](https://img.shields.io/badge/Windows%20Studio%20%2B%20J2534%20%2B%20Tech2Win-GunkDongleStudio%20v2.1.0-0EA5A0?style=for-the-badge)](https://github.com/jbsanderson92/GunkDongleStudio)
[![Firmware License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/Firmware-PolyForm%20Noncommercial%201.0.0-8B0000?style=for-the-badge)](LICENSE.md)
[![Hardware License: CC BY-NC-SA 4.0](https://img.shields.io/badge/Hardware-CC%20BY--NC--SA%204.0-2E5A88?style=for-the-badge)](LICENSE.md)
[![Report an Issue](https://img.shields.io/badge/Report%20Issues-GitHub-D97706?style=for-the-badge&logo=github&logoColor=white)](https://github.com/jbsanderson92/GunkDong/issues/new)
[![Donate via PayPal](https://img.shields.io/badge/Donate-PayPal-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://www.paypal.com/donate/?business=KK8LANY5RT7ZC&no_recurring=0&item_name=to+support+more+3AM+projects&currency_code=USD)

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC. All Commercial Rights Reserved.**  
**Status:** *v2.1.0 — Native GM Tech2Win ISO 22900-2 D-PDU (`GunkDongleDPDU.dll`), Official `GPIO0` `220k / 15k` VBAT Standard, Zero-Loss Async J2534 RX Demuxer & Hardware-Aware Dual K-Line (`Pin 7` + `Saab Pin 8`).*

> [!CAUTION]
> **Do Not Flash ECUs Yet — Diagnostics & Tech2Win Validation Release (`v2.1.0 SAFETY NOTE`)**
> **`v2.1.0 SAFETY NOTE: Do NOT use for ECU flashing until live in-car Tech2Win / J2534 stress testing is completed.`**  
> `v2.1.0` adds native 1-click GM Tech2Win ISO 22900-2 v2.2.0 D-PDU support (`GunkDongleDPDU.dll`), the official capless `GPIO0` `220 kΩ / 15 kΩ` battery voltage sense standard (`0 mV` honest USB bench readout + NVS divider presets), an asynchronous J2534 RX demuxer (`J2534_EVT_RX_MSG = 0xE5`), concurrent raw `HS-CAN` (`500k`) + `SW-CAN` (`33.3k`/`83.3k` `0x8008` + `0x100` `DLC=0` `12 V` HVWU + clean `0x030B` MS-CAN rejection), and Dual K-Line (`K1` Pin 7 + `K2` Saab Pin 8, `KW2000` Fast Init + Saab SRS `KW82` `8192` baud 5-Baud Init). Use strictly for **Tech2Win / Tech3Win diagnostics, logging, and bench/in-car validation** while full programming stress testing continues. See [`RELEASE_NOTES_v2.1.0.md`](RELEASE_NOTES_v2.1.0.md).

> [!IMPORTANT]
> **Repository Ecosystem, Bug Reports & Unreleased Handheld Notice**
> - **ESP32-C6 Hardware & Firmware (This Repository):** **[`github.com/jbsanderson92/GunkDong`](https://github.com/jbsanderson92/GunkDong)**
> - **Windows Companion App (`GunkDongleStudio.exe`), 32-Bit J2534 (`GunkDongleJ2534.dll`) & Native Tech2Win D-PDU (`GunkDongleDPDU.dll`):** **[`github.com/jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)**
> - **Report Bugs & Testing Issues:** Please report any firmware, hardware, Tech2Win, J2534, or Studio issues at **[`https://github.com/jbsanderson92/GunkDong/issues/new`](https://github.com/jbsanderson92/GunkDong/issues/new)**
> - **Upcoming `GunkDiag™` Handheld:** `Gunk Dongle v2.1.0` includes native wire compatibility for the upcoming **`GunkDiag™` Handheld**, an *upcoming, currently unreleased standalone touchscreen diagnostic handheld* in private development.

> [!TIP]
> **1-Click Firmware Update & Commercial Windows Setup (`GunkDongleSetup_v2.1.0.exe` / `GunkDongleStudio.exe`)**
> - **[`firmware/bin/GunkDongle_v2.1.0_Update.bin`](firmware/bin/GunkDongle_v2.1.0_Update.bin)** — *Standard `0x10000` firmware update via `GunkDongleStudio.exe` (preserves your saved LED, VBAT & vehicle settings)*
> - **[`firmware/bin/GunkDongle_v2.1.0_FullFlash_0x0.bin`](firmware/bin/GunkDongle_v2.1.0_FullFlash_0x0.bin)** — *Full `0x00000` 4 MB factory flash image for brand-new blank ESP32-C6 SuperMini boards*  
>   *(Checksums: [`firmware/bin/SHA256SUMS.txt`](firmware/bin/SHA256SUMS.txt))*
> - **Windows Updater & 1-Click Tech2Win Installer:** Open **`GunkDongleStudio.exe`** → click **`[ 3. DRIVERS, TECH2WIN & FIRMWARE ]`**:
>   1. Click **`UPDATE DONGLE FIRMWARE (.BIN)...`** and select `GunkDongle_v2.1.0_Update.bin`.
>   2. Click **`INSTALL APP & DRIVERS TO WINDOWS`** to install `GunkDongleStudio.exe` (`C:\Program Files (x86)\Sanderson Tech\Gunk Dongle Studio\`) plus 32-bit `GunkDongleJ2534.dll` + 32-bit `GunkDongleDPDU.dll` + `gunk_pdu_root.xml` into `C:\ProgramData\GunkDongle\` (`41/129` chars) with Saab Pin 7 / Pin 8 auto-switching enabled out of the box!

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
  <img src="docs/images/working-off-12v.jpg" alt="GunkDong running off 12V power and linked over USB-C" width="760" />
  <br />
  <em>GunkDong running off 12V OBD-II power, supplying 5V VBUS and dual-CAN link over USB-C to the upcoming GunkDiag Handheld prototype.</em>
</p>

| Enclosure — Front | Enclosure — Back |
| :---: | :---: |
| <img src="docs/images/dongle-frontside.jpg" alt="GunkDong frontside" width="380" /> | <img src="docs/images/dongle-backside.jpg" alt="GunkDong backside" width="380" /> |
| **Internal ESP32-C6 + I-Bus / P-Bus Board** | **Internal J1962M OBD-II Pin Wiring** |
| <img src="docs/images/dongle-board.jpg" alt="GunkDong internal circuit board" width="380" /> | <img src="docs/images/dongle-obd2-inside.jpg" alt="GunkDong internal OBD-II connector view" width="380" /> |

### Live Wireless BLE 4.0+ / 5.0 Operation (When Unplugged from USB-C)

| Native Wireless COBS Link (`BLE -31 dBm`) | Open BLE 4.0+ Generic ELM327 (`Android Car Scanner`) |
| :---: | :---: |
| <img src="docs/images/handheld-ble-connected.jpg" alt="Gunk Dongle glowing blue linked wirelessly over BLE (-31 dBm) to the upcoming GunkDiag Handheld" width="410" /> | <img src="docs/images/mobile-car-scanner-ble.jpg" alt="Android Car Scanner connected over open BLE 4.0+ Generic ELM327 on ISO 15765-4 CAN 500 kbaud" width="320" /> |
| *Wireless native COBS link (`BLE -31 dBm`) with the **GunkDiag™ Handheld** (upcoming standalone touchscreen companion — currently in private development / not yet released).* | *Open BLE 4.0+ Generic ELM327 mode connected in **Car Scanner** on Android (`ISO 15765-4 CAN 11-bit, 500 kbaud`). **Reminder:** Bluetooth is for generic ELM327 OBD-II telemetry & DTCs only — do **not** flash ECUs over Bluetooth.* |
<!-- GUNKDONG-GALLERY-END -->

---

## Critical Vehicle Scope, Wireless Flashing & K-Line Hardware Notes

> [!WARNING]
> **1. Standalone Page 2 Convenience Features: `2003–2006 Saab 9-3` ONLY (`IN DEBUGGING / EXPERIMENTAL`)**  
> Saab-specific standalone convenience features (**Comfort Blinkers** and **ACC Start** on Page 2 of `GunkDongleStudio.exe`) target **2003–2006 Saab 9-3 (`33.3 kbps` I-Bus) ONLY** and are marked **`IN DEBUGGING (EXPERIMENTAL)`**. They pause automatically in `0 ms` whenever USB-C or any diagnostic scan tool is active, and can be wiped to `OFF` anytime via USB-C or via the **3-second `BOOT` button (`GPIO9`) hardware factory reset**.

> [!CAUTION]
> **2. Bluetooth = Generic BLE ELM327 Diagnostics ONLY — DO NOT Flash ECUs Over Bluetooth!**  
> Third-party phone/tablet Bluetooth (`Gunk Dongle-##`) provides **Generic BLE ELM327 v1.5 OBD-II diagnostics ONLY** (live sensor telemetry, gauges, and DTC read/clear in apps such as *Car Scanner ELM OBD2* and *Torque*). **NEVER attempt ECU or module flashing over Bluetooth.** Always use a verified USB-C data cable tested with the built-in 200-frame USB-C Cable Tester.

> [!NOTE]
> **3. Hardware-Aware Dual K-Line (`OBD Pin 7` + `Saab Pin 8` via `2x TLIN1027DRQ1`)**  
> `v2.1.0` activates full J2534-1 / J2534-2 Dual K-Line (`ISO9141`, `ISO14230`, `ISO9141_PS`, `ISO14230_PS`) including KWP2000 Fast Init (`TIDLE = 0/1 ms`) and 5-Baud Init with `0x55` pulse-width auto-baud (`8192` baud Saab SRS `KW82`, `9600`, `10400`). On **CAN-only v2.0 boards** where `TLIN1027DRQ1` ICs are unpopulated, live TX→RX echo verification fails fast cleanly with `ERR_TIMEOUT` (`"K-Line transceiver not populated"`) while keeping Dual-CAN (`500 kbps` P-Bus + `33.3 / 83.3 kbps` SW-CAN I-Bus) 100% unaffected.

---

## 1. What's New in Gunk Dongle™ v2.1.0 & GM Tech2Win Native D-PDU

<p align="center">
  <img src="docs/images/tech2win-gunk-dongle.jpg" alt="GM Tech2Win connected natively to Gunk_Dongle via 32-bit GunkDongleDPDU.dll" width="760" />
  <br />
  <em>GM Tech2Win enumerating and connecting natively to <strong>Gunk_Dongle</strong> via Sanderson Tech LLC's 32-bit ISO 22900-2 v2.2.0 <code>GunkDongleDPDU.dll</code>.</em>
</p>

- **Prebuilt All-in-One v2.1.0 Bundle:** [`dist/GunkDongle_v2.1.0_Release.zip`](dist/GunkDongle_v2.1.0_Release.zip)
  - `GunkDongleSetup_v2.1.0.exe` / `GunkDongleStudio.exe` — Standalone x64 Win32 C++17 companion utility & commercial Windows installer embedding 32-bit `GunkDongleJ2534.dll`, 32-bit `GunkDongleDPDU.dll`, and 32-bit `GunkDongleJ2534Probe32.exe` (zero external runtime DLLs).
  - `GunkDongleJ2534.dll` — 32-bit `__stdcall` SAE J2534-1 / J2534-2 (`04.04`) Pass-Thru driver with zero-loss async RX demuxing (`0xE5`), concurrent `HS-CAN` (`500k`) + `SW-CAN` (`33.3k`/`83.3k` `0x8008` + `0x100` `DLC=0` `12 V` HVWU), clean `0x030B` MS-CAN rejection, and Dual K-Line.
  - `GunkDongleDPDU.dll` — Original Sanderson Tech LLC 32-bit static ISO 22900-2 (`v2.2.0`) MVCI D-PDU API driver for GM Tech2Win (`29` `__stdcall` exports).
  - `firmware/GunkDongle_v2.1.0_Update.bin` (`0x10000` app update) & `firmware/GunkDongle_v2.1.0_FullFlash_0x0.bin` (`0x00000` full 4 MB flash).
- **1-Click GM Tech2Win & SAE J2534 Setup (`C:\ProgramData\GunkDongle\`):**
  - Installs `GunkDongleJ2534.dll`, `GunkDongleDPDU.dll`, and `gunk_pdu_root.xml` (`43` chars, safely under Tech2Win's `129`-char `Root File` buffer limit), backs up any existing GM MDI `D-PDU API\Root File` entry (restoring it on uninstall), and writes `C:\ProgramData\GunkDongle\gunkdongle.ini` with **Dual K-Line Pin 7 + Saab Pin 8 Auto-Switch (`FastInitPins = 24:8 28:8 70:8`)** enabled out of the box.
  - Works out of the box with **GM Tech2Win** (pick **`Gunk_Dongle`** in *"Select Vehicle Communication Interface"* and dismiss Tech2Win's normal one-time *"unvalidated vehicle communication device"* notice) and any **32-bit SAE J2534-1 / J2534-2 Pass-Thru tool** (pick **`Gunk Dongle`** under J2534).

---

## 2. Saab K-Line Pin 7 / Pin 8 Auto-Switching (`FastInitPins` in `gunkdongle.ini`)

On `1998–2003 OG 9-3` and `1998–2010 OG 9-5`:
- **OBD Pin 7 (`K1` — `GPIO17` RX / `GPIO1` EN):** Engine (`T7`/`Motronic`), `DICE`, `TWICE`, `SID`, `ACC`, `MIU`, and `SRS` (`KW82` 5-baud init @ `8192` baud).
- **OBD Pin 8 (`K2` — `GPIO7` RX / `GPIO6` EN):** `ABS / TC / ESP` (`0x28`), `AHL` Headlamp Leveling (`0x70`), and `0x24`.

Out of the box, `GunkDongleStudio.exe` and `/install` default to **Profile #2 (`Dual K-Line Build: Pin 7 + Saab Pin 8 Auto-Switch`)**, configuring `C:\ProgramData\GunkDongle\gunkdongle.ini` with `Pin7=7`, `Pin8=8`, `Pin7and8=7` (K-only on `K1` so Pin 8 ABS is never pulsed as an L-line), `FastInitPins=24:8 28:8 70:8`, and J2534 `ISO9141`/`ISO14230` registry flags = `1`. Page 3 also includes presets for **`Bridged Pins 7+8 OBD Cable`** (`All -> Pin 7`, empty `FastInitPins`), **`CAN-Only Build`** (`ISO9141/14230` registry flags = `0`), and **`Custom Pin Map & FastInitPins`** + `C:\ProgramData\GunkDongle\dpdu_debug.log` viewer.

---

## 3. Auto-Detecting USB-C & BLE Protocol Matrix

`Gunk Dongle v2.1.0` classifies incoming host traffic automatically with **zero physical switches, jumpers, or firmware re-flashing**:

| # | Protocol Mode | Wire Signature / Transport | Supported Buses & Hardware Status | Compatible Software |
| :---: | :--- | :--- | :--- | :--- |
| **1** | **Native COBS Control & Telemetry** | `[COBS(0xA5 'G' 'D' ... CRC16)] + 0x00` over **USB-C CDC** (and BLE `6E400001-...`) | Simultaneous `TWAI0` `500k` P-Bus + `TWAI1` `33.3k/83.3k` SW-CAN (`12 V` HVWU), hardware `4,128 B` ISO-TP, 200-frame Cable Tester, NVS config | **[`GunkDongleStudio.exe`](https://github.com/jbsanderson92/GunkDongleStudio)** *(+ upcoming `GunkDiag™` Handheld)* |
| **2** | **SAE J2534-1 / J2534-2 (`04.04`) + Native Tech2Win D-PDU (`GunkDongleDPDU.dll`)** | `[0xA5, 0x5A, op, seq, len16, ..., CRC16]` + `0xE5` async RX stream over **USB-C CDC** | Concurrent `CAN`/`CAN_PS` (`500k` Pins 6/14) + `SW_CAN_PS` (`0x8008` `33.3k`/`83.3k` Pin 1 + `0x100` `DLC=0` `12 V` HVWU), clean `0x030B` MS-CAN reject, `ISO15765`, and Dual K-Line (`0x03`/`0x04`/`0x8002`/`0x8003`) | **`Tech2Win`** (via **`GunkDongleDPDU.dll`**), **`GlobalTIS` / `TIS2000`**, **`TrionicCANFlasher`**, **`T8Suite`** |
| **3** | **ELM327 v1.5 + STN1170** | `AT...` / `ST...` ASCII (`\r`) over **USB-C CDC** or **Open BLE 4.0+** (`0xFFF0`, `0xFFE0`, NUS) | **USB-C:** `STPX` burst CAN, `STP 61/63` & `STCSWM 0..3` SW-CAN + `12 V` HVWU.<br>**BLE:** **Generic OBD-II telemetry & DTCs ONLY (NO ECU flashing over BLE!)** | **BLE:** **`Car Scanner ELM OBD2`**, **`Torque`** (Diagnostics Only)<br>**USB-C:** **`TrionicCANFlasher`** (`OBDLink SX`), **`FORScan`** |
| **4** | **Lawicel SLCAN** | `S6`/`S9`/`S3`/`O`/`L`/`C`/`t`/`T`/`w`/`V` ASCII (`\r`) over **USB-C CDC** | `S6` (`500 kbps` P-Bus), `S9` (`33.333 kbps` I-Bus), `S3` (`83.333 kbps` I-Bus), `w` (`12 V` HVWU pulse), raw CAN TX/RX | **`T7Suite`**, **`T8Suite`**, **`Just4Trionic`**, **`CANable` / `CANUSB` tools** |
| **5** | **SavvyCAN GVRET Binary** | `0xE7, 0xE7` (`0xF1 ...`) binary framing over **USB-C CDC** | **Simultaneous Dual-Bus Capture & Injection:** `Bus 0` = `500 kbps` P-Bus, `Bus 1` = `33.333 kbps` SW-CAN I-Bus | **`SavvyCAN`** (*Add New Connection → GVRET Serial*) |
| **6** | **Dual K-Line (`ISO 9141-2` / `KWP2000` / `KW82`)** | OBD `Pin 7` (`K1`) & `Saab Pin 8` (`K2`) (`2x TLIN1027DRQ1`) | KWP2000 Fast Init (`TIDLE = 0/1 ms`) + 5-Baud Init with `0x55` auto-baud (`8192` SRS `KW82`, `9600`, `10400`) + TX→RX echo presence check | **`Tech2Win`**, **SAE J2534 K-Line tools** (`OG9-3` / `OG9-5` modules when `TLIN1027DRQ1` populated) |

---

## 4. `GunkDongleStudio.exe` v2.1.0 Walkthrough & Smart COM Auto-Yield

1. **Cooperative J2534 / Tech2Win Preemption (`Local\GunkDongleYieldComPort`):** When `Tech2Win` (`GunkDongleDPDU.dll`), `GlobalTIS`, or `TrionicCANFlasher` calls `PassThruOpen()`, `GunkDongleStudio.exe` drops its `COM` handle in **`< 25 ms`** and displays **`YIELDED TO J2534 DRIVER — CLICK CONNECT TO RESUME`**.
2. **Smart Auto-Yield When Unfocused (`[✓] Auto-Yield COM`, `ON` by default):** Switching focus away from or minimizing `GunkDongleStudio.exe` frees `COMxx` automatically for other tools.

| Page 1 — LEDs, BLE & 200-Frame Cable Tester | Page 2 — 2003–2006 NG9-3 `[IN DEBUGGING]` | Page 3 — J2534 + Tech2Win D-PDU & Firmware |
| :---: | :---: | :---: |
| <img src="docs/images/studio-page1-leds-tools.png" width="290" alt="Page 1" /> | <img src="docs/images/studio-page2-vehicle.png" width="290" alt="Page 2" /> | <img src="docs/images/studio-page3-drivers-firmware.png" width="290" alt="Page 3" /> |

---

## 5. 3-Second `BOOT` Button (`GPIO9`) Hardware Factory Reset

Hold the ESP32-C6 SuperMini's onboard **`BOOT`** tactile button (`GPIO9`, active-LOW) for **`3.0 seconds`** while powered (`0.5 s – 3.0 s` fast Amber warning blink → `3.0 s` bright Green) to wipe experimental Page 2 vehicle features (`Comfort Blinkers` & `ACC Start`) to `OFF`, restore factory LEDs and open Bluetooth (`ON`), and reboot cleanly upon release (`GPIO9` strapping-pin guard).

---

<!-- GUNKDONG-MASTER-PINOUT-START -->
## 6. Hardware Pinout (`gunkdong_pins.h`), BOM & RF Assembly Guidelines

One universal `GunkDong v2.1.0` firmware binary runs on **Dual-CAN (`P-Bus` + `I-Bus`)** hardware builds as well as boards populated with `2x TLIN1027DRQ1` K-Line transceivers (`K1` OBD Pin 7 + `K2` Saab Pin 8).

<p align="center">
  <a href="images/gunkdong_wiring_diagram.svg">
    <img src="images/gunkdong_wiring_diagram.svg" width="100%" alt="GunkDong ESP32-C6 Dual-CAN + 12V HVWU + Optional Dual TLIN1027DRQ1 K-Line Wiring Schematic">
  </a>
</p>

> **Full Pin-by-Pin Schematics & Passive Values:** See **[`HARDWARE_PINOUT.md`](HARDWARE_PINOUT.md)** for complete `VP230` / `TJA1051T/3`, `TH8056KDC` / `NCV7356`, `TLIN1027DRQ1`, and power protection tables.

### A. ESP32-C6 SuperMini Master GPIO Map (`gunkdong_pins.h`)

| ESP32-C6 Pin | Firmware Macro | Signal / Bus Role | Destination Connection | Build Status |
| :--- | :--- | :--- | :--- | :--- |
| **`GPIO20`** (Right) | `PIN_PBUS_TX` | `TWAI0 TX` (`500 kbps` P-Bus) | `VP230` Pin 1 (`D` / `CTX`) **or** `TJA1051T/3` Pin 1 (`TXD`) | **Required (P-Bus)** |
| **`GPIO19`** (Right) | `PIN_PBUS_RX` | `TWAI0 RX` (`500 kbps` P-Bus) | `VP230` Pin 4 (`R` / `CRX`) **or** `TJA1051T/3` Pin 4 (`RXD`) | **Required (P-Bus)** |
| **`GPIO18`** (Right) | `PIN_IBUS_TX` | `TWAI1 TX` (`33.3k / 83.3k` I-Bus) | `TH8056` / `NCV7356` `TxD` (`SOIC-8` Pin 1 / `SOIC-14` Pin 2) | **Required (I-Bus)** |
| **`GPIO14`** (Right) | `PIN_IBUS_RX` | `TWAI1 RX` (`33.3k / 83.3k` I-Bus) | `TH8056` / `NCV7356` `RxD` **+ `4.7 kΩ – 10 kΩ` pull-up to `3V3`** | **Required (I-Bus)** |
| **`GPIO2`** (Left) | `PIN_SWCAN_M0` | SW-CAN `MODE0` | `TH8056` / `NCV7356` `MODE0` (`SOIC-8` Pin 2 / `SOIC-14` Pin 3) | **Required (I-Bus)** |
| **`GPIO3`** (Left) | `PIN_SWCAN_M1` | SW-CAN `MODE1` (`12 V HVWU`) | `TH8056` / `NCV7356` `MODE1` (`SOIC-8` Pin 3 / `SOIC-14` Pin 4) | **Required (I-Bus)** |
| **`GPIO0`** (Left, pad `0`) | `PIN_VBAT_ADC` | Car battery sense (`READ_VBATT`) | Midpoint of capless **`220 kΩ`** (to `+12V_IN`) and **`15 kΩ`** (to `GND`) divider (`15.67x`) | **Recommended** |
| **`GPIO8`** (Onboard) | `PIN_STATUS_RGB` | Onboard `WS2812` RGB status LED | Pre-wired onboard — leave header pin `8` unconnected (`NC`) | Built-in |
| **`GPIO15`** (Onboard) | `PIN_BLE_STATUS_LED` | Dedicated `GPIO15` Blue BT Status LED | Pre-wired onboard (`5 kHz` LEDC PWM dimmed) — leave pin `15` `NC` | Built-in |
| **`GPIO9`** (Onboard) | `PIN_FACTORY_RESET_BTN` | Onboard `BOOT` Tactile Button | Active-LOW (`INPUT_PULLUP`); `3.0 s` hold triggers hardware Factory Reset | Built-in |
| **`GPIO12 / 13`** | Native USB `D- / D+` | USB-C Serial/JTAG (`VID_303A`) | Pre-wired to onboard SuperMini USB-C receptacle | Built-in |
| **`GPIO16`** | `PIN_KLINE_TX` | Shared `UART1 TX` (`K1` + `K2`) | Pin 4 (`TXD`) of both `TLIN1027DRQ1` transceivers | Optional (K-Line) |
| **`GPIO17 / GPIO1`** | `PIN_KLINE7_RX / EN` | `K1` OBD Pin 7 `RXD` / `EN` | `TLIN1027DRQ1` #1 Pin 1 (`RXD`) & Pin 2 (`EN`) → **OBD Pin 7** | Optional (K-Line) |
| **`GPIO7 / GPIO6`** | `PIN_KLINE8_RX / EN` | `K2` Saab Pin 8 `RXD` / `EN` | `TLIN1027DRQ1` #2 Pin 1 (`RXD`) & Pin 2 (`EN`) → **Saab OBD Pin 8** | Optional (K-Line) |

> [!IMPORTANT]
> **Mandatory Hardware Build Rules (Read Before Powering On!)**
> 1. **Mandatory Schottky Diode OR-ing (`1N5819` / `SS14`) on `5V` Buck Output:** Place a `1N5819` or `SS14` Schottky diode in series on the `5V` buck converter output (**cathode toward the ESP32-C6 SuperMini `5V` pad**) so simultaneous Car `+12 V` + Laptop USB-C (`Tech2Win` / `J2534`) **cannot backfeed either way**.
> 2. **Mandatory Removal of `R2` (`120 Ω` SMD Resistor Labeled `121`) on `SN65HVD230` (`VP230`) Breakouts:** Desolder `R2` (`121` = `120 Ω` bus terminator across `CANH`/`CANL`) at the bottom of blue `SN65HVD230` (`VP230`) breakouts (`R1` `103` `10 kΩ` slope control stays populated).
> 3. **Official `GPIO0` `220 kΩ / 15 kΩ` Capless `VBAT` Divider (`OBD Pin 16 -> GPIO0`):** Wire `R1 = 220 kΩ` from `+12V_PROT` to left-edge pad **`0` (`GPIO0`)** and `R2 = 15 kΩ` from `GPIO0` to `GND` (`15.667x`, `ADC_2_5db`; `0 mV` reported honestly on USB bench, alternate presets `220k/18k`, `220k/10k`, `200k/10k`, `150k/10k`, `100k/10k`, `100k/22k` + `0..600 mV` diode offset configurable in NVS on Page 3). **WARNING: NEVER connect `+12 V` to the round underside `B+/B-` LiPo charger pads!**
<!-- GUNKDONG-MASTER-PINOUT-END -->

---

## 7. Building from Source

### A. ESP32-C6 Firmware (`firmware/GunkDong/GunkDong.ino`)
```powershell
arduino-cli compile --fqbn esp32:esp32:esp32c6:CDCOnBoot=cdc,PartitionScheme=huge_app firmware/GunkDong
```

### B. Windows Companion App, 32-Bit J2534 & Native `GunkDongleDPDU.dll`
Clone **[`github.com/jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)** and run `build_windows.ps1` with `LLVM-MinGW` (`x86_64-w64-mingw32-g++` + `i686-w64-mingw32-gcc`).

---

## 8. Legal, Licensing, Liability Limitation & Trademark Non-Affiliation Notice

- **Non-Commercial Software & Firmware License:** All firmware, companion software, and prebuilt binaries in this repository are licensed under the **[`PolyForm Noncommercial License 1.0.0`](LICENSE.md)** (`SPDX: PolyForm-Noncommercial-1.0.0`) for personal, educational, and non-commercial DIY use only.
- **Hardware Pinouts & Schematics License:** Wiring diagrams and pinout documentation are licensed under **[`CC BY-NC-SA 4.0`](LICENSE.md)**.
- **"AS IS" No-Warranty & Automotive Liability Disclaimer:** THIS FIRMWARE, HARDWARE DESIGN, AND SOFTWARE ARE PROVIDED **"AS IS"**, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED. IN NO EVENT SHALL **JOHN BENJAMIN SANDERSON** OR **SANDERSON TECH LLC** BE LIABLE FOR ANY CLAIM, MODULE BRICKING, INTERRUPTED FLASH, ELECTRICAL DAMAGE, SAFETY INCIDENT, OR INCIDENTAL/CONSEQUENTIAL DAMAGES ARISING FROM USE OR MISUSE OF THIS HARDWARE OR SOFTWARE.
- **Trademarks & Non-Affiliation:** `GunkDong™`, `Gunk Dongle™`, `Gunk Dongle Studio™`, `GunkDiag™`, and `Gunk Diagnostics™` are trademarks of **John Benjamin Sanderson / Sanderson Tech LLC**. Not affiliated with, endorsed by, or sponsored by Saab Automobile AB, Orio AB / Hedin Parts, General Motors (GM), Cadillac, Bosch, or Drew Technologies.

---

<p align="center">
  <img src="docs/images/bench-and-bun-collage.jpg" alt="Late-night PCB hardware mods, Saab board experiments, and shop supervisor rabbit" width="560" />
  <br />
  <sub><em>Late-night bench prototypes, PCB/thermal mods &amp; the shop supervisor.</em></sub>
</p>
