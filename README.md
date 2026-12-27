# GunkDong™ (`Gunk Dongle™`) v2.0.1

[![Release: v2.0.1](https://img.shields.io/badge/Release-v2.0.1-14B866?style=for-the-badge)](https://github.com/jbsanderson92/GunkDong/releases/tag/v2.0.1)
[![Companion App: GunkDongleStudio v2.0.1](https://img.shields.io/badge/Windows%20Studio%20%2B%20J2534-GunkDongleStudio%20v2.0.1-0EA5A0?style=for-the-badge)](https://github.com/jbsanderson92/GunkDongleStudio)
[![Firmware License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/Firmware-PolyForm%20Noncommercial%201.0.0-8B0000?style=for-the-badge)](LICENSE.md)
[![Hardware License: CC BY-NC-SA 4.0](https://img.shields.io/badge/Hardware-CC%20BY--NC--SA%204.0-2E5A88?style=for-the-badge)](LICENSE.md)
[![Report an Issue](https://img.shields.io/badge/Report%20Issues-GitHub-D97706?style=for-the-badge&logo=github&logoColor=white)](https://github.com/jbsanderson92/GunkDong/issues/new)
[![Donate via PayPal](https://img.shields.io/badge/Donate-PayPal-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://www.paypal.com/donate/?business=KK8LANY5RT7ZC&no_recurring=0&item_name=to+support+more+3AM+projects&currency_code=USD)

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC. All Commercial Rights Reserved.**  
**Status:** *v2.0.1 ("Roffe Bandaid") Diagnostics / Bench Safety & BLE Security Patch — Official Pre-Assembled Hardware Exclusively by Sanderson Tech LLC.*

> [!CAUTION]
> **Do Not Flash ECUs Yet — Diagnostics / Bench Release (`v2.0.1 SAFETY NOTE`)**
> **`v2.0.1 SAFETY NOTE: Do NOT use for ECU flashing until live in-car J2534 stress testing is completed.`**  
> `v2.0.1` fixes raw CAN / ISO-TP TX ACK verification, removes the `12.6 V` desk `READ_VBATT` fallback, locks down BLE COBS & BLE ELM327 security, and eliminates `COM1..COM64` blind probing. Use strictly for **diagnostics, logging, and bench/in-car testing** while J2534 error-path validation is being road-tested. See [`RELEASE_NOTES_v2.0.1.md`](RELEASE_NOTES_v2.0.1.md).

> [!IMPORTANT]
> **Repository Ecosystem, Bug Reports & Unreleased Handheld Notice**
> - **ESP32-C6 Hardware & Firmware (This Repository):** **[`github.com/jbsanderson92/GunkDong`](https://github.com/jbsanderson92/GunkDong)**
> - **Windows Companion App (`GunkDongleStudio.exe`) & 32-Bit SAE J2534 Driver (`GunkDongleJ2534.dll`):** **[`github.com/jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)**
> - **Report Bugs & Testing Issues:** Please report any firmware, hardware, J2534, or Studio issues at **[`https://github.com/jbsanderson92/GunkDong/issues/new`](https://github.com/jbsanderson92/GunkDong/issues/new)**
> - **Upcoming `GunkDiag™` Handheld:** `Gunk Dongle v2.0` already includes native wire compatibility for the upcoming **`GunkDiag™` Handheld**, an *upcoming, currently unreleased standalone touchscreen diagnostic handheld* in private development. Only **Gunk Dongle v2.0** and **Gunk Dongle Studio v2.0** are part of this public release.

> [!TIP]
> **1-Click Firmware Update (`.bin` + `GunkDongleStudio.exe`)**
> - **[`firmware/bin/GunkDongle_v2.0.1_Update.bin`](firmware/bin/GunkDongle_v2.0.1_Update.bin)** — *Standard `0x10000` firmware update via `GunkDongleStudio.exe` (preserves your saved LED & vehicle settings)*
> - **[`firmware/bin/GunkDongle_v2.0.1_FullFlash_0x0.bin`](firmware/bin/GunkDongle_v2.0.1_FullFlash_0x0.bin)** — *Full `0x00000` 4 MB factory flash image for brand-new blank ESP32-C6 SuperMini boards*  
>   *(Checksums: [`firmware/bin/SHA256SUMS.txt`](firmware/bin/SHA256SUMS.txt))*
> - **Windows Updater App:** Download **[`GunkDongleStudio.exe`](https://github.com/jbsanderson92/GunkDongleStudio/releases/latest)** from **[`jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)**
>   1. Plug `Gunk Dongle` into your Windows 10/11 PC over USB-C *(unplugged from car 12 V)* and open **`GunkDongleStudio.exe`**.
>   2. Click **`[ 3. DRIVERS & FIRMWARE ]`** at the top.
>   3. Click **`UPDATE DONGLE FIRMWARE (.BIN)...`** and select either `.bin` file above *(Studio inspects the binary header bytes to auto-detect `0x10000` vs `0x00000` automatically)*.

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

## Critical Vehicle Scope, Wireless Flashing & K-Line Warnings

> [!WARNING]
> **1. Current Saab Vehicle Feature Coverage: `2003–2006 Saab 9-3` ONLY (`IN DEBUGGING / EXPERIMENTAL`)**  
> Saab-specific standalone vehicle features (**Comfort Blinkers** and **ACC Start** on Page 2 of `GunkDongleStudio.exe`) currently target **2003–2006 Saab 9-3 (`33.3 kbps` I-Bus) ONLY** and are marked **`IN DEBUGGING (EXPERIMENTAL)`**. They pause automatically in `0 ms` whenever USB-C or any diagnostic scan tool is active, and can be wiped to `OFF` anytime via USB-C in `GunkDongleStudio.exe` or via the **3-second `BOOT` button (`GPIO9`) hardware factory reset**.

> [!CAUTION]
> **2. Bluetooth = Generic BLE ELM327 Diagnostics ONLY — DO NOT Flash ECUs Over Bluetooth!**  
> Third-party phone/tablet Bluetooth (`Gunk Dongle-##`) provides **Generic BLE ELM327 v1.5 OBD-II diagnostics ONLY** (live sensor telemetry, gauges, and DTC read/clear in apps such as *Car Scanner ELM OBD2* and *Torque*).  
> **NEVER attempt ECU or module flashing over Bluetooth.** Always use a verified USB-C data cable tested with the built-in 200-frame USB-C Cable Tester for ECU/module programming. Anyone attempting wireless flashing or experimental writes over Bluetooth does so strictly at their own risk; **John Benjamin Sanderson / Sanderson Tech LLC is NOT responsible** for bricked modules, interrupted flashes, or vehicle damage.

> [!NOTE]
> **3. K-Line Transceivers (OBD Pins 7 & 8) — Not Yet Functional**  
> Dual K-Line transceivers (**OBD Pins 7 & 8**) are **not worked out 100% yet — do not expect K-Line to work until a future firmware update.** Dual-CAN (`500 kbps` P-Bus on OBD Pins 6/14 + `33.3 kbps / 83.3 kbps` Single-Wire CAN I-Bus on OBD Pin 1) is active today.

---

## 1. What's New in Gunk Dongle™ v2.0

**Gunk Dongle™ (`GunkDong™`) v2.0** upgrades the ESP32-C6 dual-CAN OBD-II hardware interface into a **USB-First + Open Single-Client BLE 4.0+/5.0 multi-protocol automotive adapter**, paired with the standalone 3-page Windows companion app (**[`GunkDongleStudio.exe`](https://github.com/jbsanderson92/GunkDongleStudio)**) and a 32-bit **`GunkDongleJ2534.dll`** Pass-Thru driver:

- **Prebuilt All-in-One v2.0.1 Bundle:** [`dist/GunkDongle_v2.0.1_Release.zip`](dist/GunkDongle_v2.0.1_Release.zip)
  - `GunkDongleStudio.exe` — Standalone x64 Win32 C++17 3-page companion utility (preinstalled Windows `Bahnschrift` ICM2 dark UI, embedded 32-bit J2534 DLL + 32-bit WOW64 live self-test probe; zero Python, .NET, or external runtime DLLs required).
  - `GunkDongleJ2534.dll` — 32-bit `__stdcall` SAE J2534-1 / GM J2534-2 (`04.04`) Pass-Thru driver (`VID_303A`-only enumeration, strict RPC `seq` checking, truthful CAN/ISO-TP ACK & `READ_VBATT` error reporting).
  - `firmware/GunkDongle_v2.0.1.merged.bin` (`0x0` full 4 MB flash image) & `firmware/GunkDongle_v2.0.1.app.bin` (`0x10000` app update image).
- **Strict USB-First Priority + Automatic Open BLE 4.0+/5.0 Switching:** Wired USB-C immediately preempts Bluetooth with zero wireless contention, then automatically re-arms open **`Gunk Dongle-##`** BLE advertising `150 ms` after USB-C is closed or unplugged.
- **Instant Zero-Reset COM Port Auto-Yield & Protocol Handoff:** When `GunkDongleStudio.exe` yields or closes the COM port (automatically on J2534 `PassThruOpen()` or window unfocus), the ESP32-C6 returns to `PROTO_IDLE_DETECT` in `< 1 ms` without pressing `RST` or unplugging USB-C—allowing immediate handoff to `TrionicCANFlasher`, `Tech2Win`, `SavvyCAN`, `FORScan`, or terminal tools.
- **Custom Idle & Per-Protocol RGB LED Engine + Shared PWM Brightness:** Independent `Main LED` (`GPIO8` WS2812) and `BT Status LED` (`GPIO15`), shared `10%–100%` gamma/quadratic dimming, 3-state BLE LED behavior (`FLASH ON TX/RX`, `ALWAYS BLUE`, or stealth `OFF`), and 90-second `0 mA` parked-car deep LED blanking.
- **Built-In 200-Frame USB-C Cable Tester & Live 32-Bit J2534 Self-Test:** Verifies USB-C data pairs (`32 B .. 1024 B`, `CRC-16` + `CRC-32`, RTT latency & throughput) and validates the registered 32-bit `WOW6432Node` J2534 Pass-Thru chain live on hardware before ECU work.
- **3-Second Internal `BOOT` Button (`GPIO9`) Hardware Factory Reset:** Wipes experimental vehicle features (`Comfort Blinkers` & `ACC Start`) to `OFF`, restores factory LEDs and open Bluetooth (`ON`), and guards against the ESP32-C6 `GPIO9` strapping pin until button release.

---

## 2. USB-First Priority & Commercial Open BLE 4.0+ Switching

`Gunk Dongle v2.0` runs on a 160 MHz `ESP32-C6` and enforces **strict wired USB-C priority** over 2.4 GHz Bluetooth LE across every operating scenario:

| Connection Scenario | USB-C State | Bluetooth LE (`Gunk Dongle-##`) Behavior | Active Bus & CPU Owner |
| :--- | :--- | :--- | :--- |
| **1. Plugged into Windows / Linux / macOS PC (Active App)** | Active in any USB protocol (`Studio COBS`, `J2534`, `ELM327`, `SLCAN`, `GVRET`) | **Immediate Mute:** Stops BLE advertising & disconnects any connected phone (`LL_TERMINATE_IND`) | **100% PC USB-C CDC** (Exclusive bus & CPU priority for diagnostics and ECU/SPS flashing) |
| **2. Plugged into Upcoming `GunkDiag™` Handheld (USB-C OTG)** | Active (`PROTO_COBS_NATIVE`) | **Immediate Mute:** Stops BLE advertising & disconnects any active BLE client | **100% USB-C OTG** (Native COBS, sub-ms latency, zero RF interrupts) |
| **3. Unplugged in Car OBD-II `12 V` (or USB Session Closed)** | Idle (`PROTO_IDLE_DETECT`) | **Auto Re-Arm (`150 ms`):** Resumes open single-client BLE advertising as **`Gunk Dongle-XX`** (when `ble_enabled == 1`) | **Phone OBD-II App** (`0xFFF0` / `0xFFE0` Generic BLE ELM327 Diagnostics) *or upcoming GunkDiag Handheld* |

- **Zero Passkey / Zero OS Pairing Friction:** Broadcasts standard commercial BLE 4.0+ OBD-II GATT services (`0xFFF0` Veepeak/Car Scanner, `0xFFE0` HM-10/LELink, and `6E400001-B5A3-F393-E0A9-E50E24DCCA9E` COBS / NUS) using the factory public Bluetooth MAC so **Android (*Car Scanner ELM OBD2*, *Torque*)** and **iOS** apps connect directly inside the app without OS PIN popups.
- **Strictly 1 Wireless Client at a Time:** Advertising stops as soon as one BLE client connects and resumes `150 ms` after disconnect.
- **Zero Idle USB Serial Noise:** `[C6-BLE]` diagnostics are compiled out in production (`GD_BLE_SERIAL_DIAG = 0`) so zero stray bytes ever appear on USB-C Serial while waiting for host commands.

---

## 3. Auto-Detecting USB-C & BLE Protocol Matrix

`Gunk Dongle v2.0` classifies incoming host traffic automatically with **zero physical switches, jumpers, or firmware re-flashing**:

| # | Protocol Mode | Wire Signature / Transport | Supported Buses & Hardware Status | Compatible Software |
| :---: | :--- | :--- | :--- | :--- |
| **1** | **Native COBS Control & Telemetry** | `[COBS(0xA5 'G' 'D' ... CRC16)] + 0x00` over **USB-C CDC** (and BLE `6E400001-...`) | Simultaneous `TWAI0` `500k` P-Bus + `TWAI1` `33.3k/83.3k` SW-CAN (`12 V` HVWU), hardware `4,128 B` ISO-TP, 200-frame Cable Tester, NVS config | **[`GunkDongleStudio.exe`](https://github.com/jbsanderson92/GunkDongleStudio)** *(+ upcoming `GunkDiag™` Handheld)* |
| **2** | **SAE J2534-1 / GM J2534-2 (`04.04`)** | `[0xA5, 0x5A, op, seq, len16, ..., CRC16]` over **USB-C CDC** via 32-bit `GunkDongleJ2534.dll` | `CAN`, `ISO15765` (`500k`), `SW_CAN_PS` & `SW_ISO15765_PS` (`33.3k`/`83.3k` + `SW_CAN_HV_TX` `12 V` wake), 16 hardware/ISO-TP filters, 10 periodic timers | **`Tech2Win`**, **`GlobalTIS` / `TIS2000` SPS**, **`TrionicCANFlasher`**, **`T8Suite`** |
| **3** | **ELM327 v1.5 + STN1170** | `AT...` / `ST...` ASCII (`\r`) over **USB-C CDC** or **Open BLE 4.0+** (`0xFFF0`, `0xFFE0`, NUS) | **USB-C:** `STPX` burst CAN, `STP 61/63` & `STCSWM 0..3` SW-CAN + `12 V` HVWU.<br>**BLE:** **Generic OBD-II telemetry & DTCs ONLY (NO ECU flashing over BLE!)** | **BLE:** **`Car Scanner ELM OBD2`**, **`Torque`** (Diagnostics Only)<br>**USB-C:** **`TrionicCANFlasher`** (`OBDLink SX`), **`FORScan`** |
| **4** | **Lawicel SLCAN** | `S6`/`S9`/`S3`/`O`/`L`/`C`/`t`/`T`/`w`/`V` ASCII (`\r`) over **USB-C CDC** | `S6` (`500 kbps` P-Bus), `S9` (`33.333 kbps` I-Bus), `S3` (`83.333 kbps` I-Bus), `w` (`12 V` HVWU pulse), raw CAN TX/RX | **`T7Suite`**, **`T8Suite`**, **`Just4Trionic`**, **`CANable` / `CANUSB` tools** |
| **5** | **SavvyCAN GVRET Binary** | `0xE7, 0xE7` (`0xF1 ...`) binary framing over **USB-C CDC** | **Simultaneous Dual-Bus Capture & Injection:** `Bus 0` = `500 kbps` P-Bus, `Bus 1` = `33.333 kbps` SW-CAN I-Bus | **`SavvyCAN`** (*Add New Connection → GVRET Serial*) |
| **6** | **Dual K-Line (`ISO 9141-2` / `KWP2000`)** | OBD `Pin 7` & `Pin 8` (`2x TLIN1027DRQ1`) | **IN DEVELOPMENT — NOT FUNCTIONAL YET:** Hardware & protocol plumbing are still being finalized; do not expect K-Line to work until a future update. | *Planned for future firmware update (`9-5` / `OG9-3` / K-Line ECUs)* |

---

## 4. `GunkDongleStudio.exe` v2.0 (3-Page Windows Companion & Smart COM Auto-Yield)

Full Windows C++17 source code and standalone releases live in **[`github.com/jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)** (and are bundled ready-to-run inside [`dist/GunkDongle_v2.0.1_Release.zip`](dist/GunkDongle_v2.0.1_Release.zip)).

### Smart Dual COM Port Auto-Yield (Zero Cable Unplugging Between Apps)
Windows allows only one program at a time to hold a `COMxx` handle. `GunkDongleStudio.exe` and `GunkDongleJ2534.dll` cooperate automatically so you never have to close Studio or unplug USB-C before launching another diagnostic tool:

1. **Cooperative J2534 Preemption (`Local\GunkDongleYieldComPort`):** The instant any 32-bit J2534 app (`Tech2Win`, `TrionicCANFlasher`, `GlobalTIS SPS`) calls `PassThruOpen()`, `GunkDongleJ2534.dll` signals `Local\GunkDongleYieldComPort`. `GunkDongleStudio.exe` drops its `COM` handle in **`< 25 ms`** (returning the ESP32-C6 to `PROTO_IDLE_DETECT` in `< 1 ms`) and displays **`YIELDED TO J2534 DRIVER — CLICK CONNECT TO RESUME`**.
2. **Smart Auto-Yield When Unfocused (`[✓] Auto-Yield COM`, `ON` by default):** Switching focus away from or minimizing `GunkDongleStudio.exe` (while no Cable Test or `.bin` flash is running) automatically closes the COM port (`IDLE (COM PORT FREE FOR OTHER TOOLS)`) so `SavvyCAN`, `FORScan`, or `PuTTY` can open `COMxx` immediately. Clicking back into Studio silently reconnects—or shows **`COMxx IN USE BY ANOTHER APP`** without annoying popups if another tool is still connected.

---

### Page 1 — `[ 1. DONGLE LEDS & TOOLS ]`

<p align="center">
  <img src="docs/images/studio-page1-leds-tools.png" alt="GunkDongleStudio v2.0 Page 1 - Dongle LEDs, BLE ELM327 Warning & 200-Frame USB-C Cable Tester" width="900" />
</p>

- **Dongle LEDs:** Configure `Main LED` (`ON/OFF`), `BT Status LED` (`ON/OFF` on `GPIO15`), 3-way `Main LED BLE Status` (`FLASH ON TX/RX` | `ALWAYS BLUE` | stealth `OFF`), shared `10%–100%` brightness dimming, `#RRGGBB` `Main LED Idle Color` with live preview, `STATIC` vs `PULSING` mode, `Blink w/ Comfort`, and 8-slot `Protocol LEDs`.
- **Standalone Wireless & Pairing (`Open Single-Client BLE ELM327`):** Master `Dongle Bluetooth` (`ON/OFF`) toggle for standalone OBD-II use, `UNPAIR ALL PHONES`, and prominent BLE ELM327 diagnostics-only / no-wireless-flashing warning.
- **Built-In 200-Frame USB-C Cable Tester:** Streams 200 ascending COBS echo frames (`32 B` to `1024 B`) with `CRC-16` and `IEEE CRC-32` verification, reporting `Min / Avg / Max` RTT latency, `KB/s` throughput, and a `PASS / WARN / FAIL` ECU/SPS flashing verdict.

---

### Page 2 — `[ 2. VEHICLE FEATURES ]` (`2003–2006 Saab 9-3 ONLY` • `[IN DEBUGGING]`)

<p align="center">
  <img src="docs/images/studio-page2-vehicle.png" alt="GunkDongleStudio v2.0 Page 2 - 2003-2006 Saab 9-3 Vehicle Features [IN DEBUGGING]" width="900" />
</p>

- **Strictly `2003–2006 Saab 9-3` (`33.3 kbps` I-Bus) ONLY — `[IN DEBUGGING / EXPERIMENTAL]`:**
  - **Comfort Blinkers (`[IN DEBUGGING]`):** Tap-to-blink lane-change flash count (`2–7`), tap window (`250 / 350 / 450 ms`), opposite-tap cancel, highway `+2` flashes, hazard/latch abort, and exterior accompaniment / CHMSL options.
  - **ACC Start (`[IN DEBUGGING]`):** Experimental `33.3 kbps` I-Bus climate startup presets (driver/passenger setpoints in `°F` or `°C`, fan speed, airflow, A/C, recirculation, cold defrost assist, seat heater, and coolant warmup stage).
  - Automatically pauses in `0 ms` whenever USB-C is plugged into a computer or any diagnostic scan tool traffic is detected on the bus.

---

### Page 3 — `[ 3. DRIVERS & FIRMWARE ]` (32-Bit J2534 Installer, Live J2534 Tester & `.bin` Updater)

<p align="center">
  <img src="docs/images/studio-page3-drivers-firmware.png" alt="GunkDongleStudio v2.0 Page 3 - 32-Bit J2534 Driver Live Self-Test & ESP32-C6 Firmware Updater" width="900" />
</p>

- **32-Bit SAE J2534-1/-2 (`04.04`) Driver Manager & Live Tester:**
  - Displays live `HKLM\Software\WOW6432Node\PassThruSupport.04.04\Gunk Dongle` registry status, installed `FunctionLibrary` path, and DLL version.
  - **`INSTALL / REGISTER J2534 DRIVER`** & **`UNREGISTER J2534`** handle UAC elevation cleanly and install `GunkDongleJ2534.dll` into `%ProgramFiles(x86)%\GunkDiag\J2534\`.
  - **How to Test J2534 (Two Safe Methods):**
    1. **Built-In Live Self-Test (`TEST J2534 DRIVER (LIVE SELF-TEST)` on Page 3):** Studio auto-yields `COMxx` and launches 32-bit WOW64 `GunkDongleJ2534Probe32.exe`, which loads the registered `WOW6432Node` `GunkDongleJ2534.dll` exactly like `Tech2Win` and `TrionicCANFlasher` and verifies `PassThruOpen` → `PassThruReadVersion` → `PassThruIoctl(READ_VBATT)` → `PassThruConnect(CAN, 500000)` → `PassThruConnect(ISO15765, 500000)` → `PassThruStartMsgFilter(FLOW_CONTROL)` → `PassThruDisconnect` → `PassThruClose`.
    2. **Read-Only ECU Check in `TrionicCANFlasher`:** Open `TrionicCANFlasher` → set **Adapter Type** to **`J2534`** → select **`Gunk Dongle`** → click **`Get ECU Info`** (safe read-only verification).
- **Zero-Dependency ESP32-C6 `.bin` Firmware Updater:** Flashes `.app.bin` (`0x10000`) or `.merged.bin` (`0x00000`) over USB-C directly from C++ with automatic reboot and post-flash verification.

---

## 5. 3-Second `BOOT` Button (`GPIO9`) Hardware Factory Reset

To wipe experimental vehicle features to `OFF` or recover open Bluetooth / LED defaults without a PC:

1. **Power the Dongle:** Plug `Gunk Dongle` into `5 V` USB-C power or vehicle OBD-II (`+12 V`) and wait at least **`0.5 seconds`** after boot (`500 ms` boot-arming guard).
2. **Hold `BOOT` (`GPIO9`) for `3.0 Seconds`:** Open the case and hold the ESP32-C6 SuperMini's onboard **`BOOT`** tactile button (`GPIO9`, active-LOW):
   - **`0.5 s – 3.0 s`:** Both `GPIO8` (WS2812 RGB) and `GPIO15` (BT LED) blink a **fast unmuted Amber warning** (bypassing any user LED mute). Releasing before `3.0 s` cancels cleanly.
3. **Wait for Bright Green (`3.0 s`):** At `3.0 seconds`, NVS resets to safe out-of-box factory defaults:
   - **`Comfort Blinkers = OFF`** & **`ACC Start = OFF`** (all autonomous vehicle timers halted immediately).
   - **Dongle LEDs Restored:** `Main LED = ON`, `BT Status LED = ON`, `Main LED BLE Status = Flash on TX/RX`, `Brightness = 100%`, `Idle Mode = Static`, factory emerald/protocol colors.
   - **Bluetooth Restored:** `Dongle Bluetooth = ON`, open single-client mode, saved BLE bonds cleared (`ble_store_clear()`).
4. **Release `BOOT` to Reboot (`GPIO9` Strapping-Pin Guard):** `GPIO8` pulses **bright Green** until you release `BOOT` (`GPIO9 == HIGH` continuously for `60 ms`), ensuring the ESP32-C6 never accidentally enters ROM Download Mode on restart.

---

<!-- GUNKDONG-MASTER-PINOUT-START -->
## 6. Hardware Pinout (`gunkdong_pins.h`), BOM & RF Assembly Guidelines

One universal `GunkDong v2.0.0` firmware binary runs on **Dual-CAN (`P-Bus` + `I-Bus`)** hardware builds as well as boards populated with optional `TLIN1027DRQ1` K-Line transceivers *(note: K-Line firmware/transceiver support is still in development and not yet functional)*.

<p align="center">
  <a href="images/gunkdong_wiring_diagram.svg">
    <img src="images/gunkdong_wiring_diagram.svg" width="100%" alt="GunkDong ESP32-C6 Dual-CAN + 12V HVWU + Optional Dual TLIN1027DRQ1 K-Line Wiring Schematic">
  </a>
</p>

> **Full Pin-by-Pin Schematics & Passive Values:** See **[`HARDWARE_PINOUT.md`](HARDWARE_PINOUT.md)** for complete `VP230` / `TJA1051T/3`, `TH8056KDC` / `NCV7356`, and power protection tables.

### A. ESP32-C6 SuperMini Master GPIO Map (`gunkdong_pins.h`)

| ESP32-C6 Pin | Firmware Macro | Signal / Bus Role | Destination Connection | Build Status |
| :--- | :--- | :--- | :--- | :--- |
| **`GPIO20`** (Right) | `PIN_PBUS_TX` | `TWAI0 TX` (`500 kbps` P-Bus) | `VP230` Pin 1 (`D` / `CTX`) **or** `TJA1051T/3` Pin 1 (`TXD`) | **Required (P-Bus)** |
| **`GPIO19`** (Right) | `PIN_PBUS_RX` | `TWAI0 RX` (`500 kbps` P-Bus) | `VP230` Pin 4 (`R` / `CRX`) **or** `TJA1051T/3` Pin 4 (`RXD`) | **Required (P-Bus)** |
| **`GPIO18`** (Right) | `PIN_IBUS_TX` | `TWAI1 TX` (`33.3k / 83.3k` I-Bus) | `TH8056` / `NCV7356` `TxD` (`SOIC-8` Pin 1 / `SOIC-14` Pin 2) | **Required (I-Bus)** |
| **`GPIO14`** (Right) | `PIN_IBUS_RX` | `TWAI1 RX` (`33.3k / 83.3k` I-Bus) | `TH8056` / `NCV7356` `RxD` **+ `4.7 kΩ – 10 kΩ` pull-up to `3V3`** | **Required (I-Bus)** |
| **`GPIO2`** (Left) | `PIN_SWCAN_M0` | SW-CAN `MODE0` | `TH8056` / `NCV7356` `MODE0` (`SOIC-8` Pin 2 / `SOIC-14` Pin 3) | **Required (I-Bus)** |
| **`GPIO3`** (Left) | `PIN_SWCAN_M1` | SW-CAN `MODE1` (`12 V HVWU`) | `TH8056` / `NCV7356` `MODE1` (`SOIC-8` Pin 3 / `SOIC-14` Pin 4) | **Required (I-Bus)** |
| **`GPIO0`** (Left) | `PIN_VBAT_ADC` | Car battery sense (`ATRV` / guard) | Midpoint of `100 kΩ` (to `+12V_IN`) and `22 kΩ` (to `GND`) divider | Recommended |
| **`GPIO8`** (Onboard) | `PIN_STATUS_RGB` | Onboard `WS2812` RGB status LED | Pre-wired onboard — leave header pin `8` unconnected (`NC`) | Built-in |
| **`GPIO15`** (Onboard) | `PIN_BLE_STATUS_LED` | Dedicated `GPIO15` Blue BT Status LED | Pre-wired onboard (`5 kHz` LEDC PWM dimmed) — leave pin `15` `NC` | Built-in |
| **`GPIO9`** (Onboard) | `PIN_FACTORY_RESET_BTN` | Onboard `BOOT` Tactile Button | Active-LOW (`INPUT_PULLUP`); `3.0 s` hold triggers hardware Factory Reset | Built-in |
| **`GPIO12 / 13`** | Native USB `D- / D+` | USB-C Serial/JTAG (`VID_303A`) | Pre-wired to onboard SuperMini USB-C receptacle | Built-in |
| **`3V3`** (Right) | `3.3V` Logic Rail | Regulated `3.3 V` supply | `VP230` Pin 3 `VCC` (or `TJA1051T/3` Pin 5 `VIO`) + `RxD` pull-up | **Required** |
| **`5V`** (Right) | `5V / VBUS` Rail | Shared with USB-C `VBUS` | `5.0 V` buck output **or** `TJA1051T/3` Pin 3 `VCC` | Mode-dependent |
| **`GND`** (Right) | Common Ground | Star ground reference | OBD Pins 4 & 5, transceiver `GND`s, buck `GND`, `22 kΩ` divider leg | **Required** |
| **`GPIO16, 17, 1, 7, 6`** | `PIN_KLINE_*` | Dual K-Line (`OBD Pins 7 & 8`) | Optional `2x TLIN1027DRQ1` *(leave `NC` for CAN-only; **in development / not yet functional**)* | In Development |

> [!IMPORTANT]
> **Mandatory Hardware Build Rules (Read Before Powering On!)**
> 1. **Mandatory Schottky Diode OR-ing (`1N5819` / `SS14`) on `5V` Buck Output:** Place a `1N5819` or `SS14` Schottky diode in series on the `5V` buck converter output (**cathode toward the ESP32-C6 SuperMini `5V` pad**, in addition to or replacing the top-right buck cutoff switch) so simultaneous Car `+12 V` + Laptop USB-C (`Tech2Win` / `J2534`) **cannot backfeed either way** even if a switch isn't flipped.
> 2. **Mandatory Removal of `R2` (`120 Ω` SMD Resistor Labeled `121`) on `SN65HVD230` (`VP230`) Breakouts:** Desolder `R2` (`121` = `120 Ω` bus terminator across `CANH`/`CANL`) at the bottom of blue `SN65HVD230` (`VP230`) breakout boards—the car's P-Bus already has two `120 Ω` terminators (`60 Ω` nominal). *(Note: the early prototype open-case photo above showed `R2` prior to removal, while `R1` labeled `103` (`10 kΩ` slope-control resistor) stays populated.)*
> 3. **Populate the `100 kΩ / 22 kΩ` `VBAT` Divider (`OBD Pin 16 -> GPIO0`):** Populate the `100 kΩ` (top, from protected OBD `Pin 16` `+12 V`) / `22 kΩ` (bottom, to `GND`) divider feeding `GPIO0` if using J2534 tools that enforce `READ_VBATT` voltage interlocks (`0.00 V` is reported honestly in `v2.0.1` when unpopulated or on USB desk power).

### B. 2.4 GHz BLE RF & SuperMini Mechanical Assembly Guidelines
1. **`6–10 mm` Ceramic Chip Antenna Keep-Out Zone:** Keep ground pours, `12V-to-5V` buck inductors, and OBD wires at least `6–10 mm` clear of the SuperMini's onboard `C3` 2.4 GHz ceramic chip antenna.
2. **`31 mm` Quarter-Wave Monopole Wire Option:** In tight OBD-II shells, the SMD chip antenna can be replaced with a `31.0 mm` (`λ/4` @ 2.44 GHz) insulated `26–30 AWG` wire routed along the plastic shell perimeter away from magnetics.
3. **Protect the `40.000 MHz` Crystal Near the Charger LED:** To mute the SuperMini's always-on charger LED, dab it with opaque black acrylic/liquid electrical tape rather than prying or overheating next to the adjacent `40.000 MHz` crystal can.
<!-- GUNKDONG-MASTER-PINOUT-END -->

---

## 7. Planned Future Updates & Vehicle Roadmap

Active ongoing development for upcoming **Gunk Dongle** & **Gunk Dongle Studio** updates includes:

- **Expanded Saab Platform Coverage:**
  - **2007–2014 Saab 9-3** *(facelift NG9-3 interior/instrument bus architecture)*
  - **1998–2003 Saab 9-3 (OG9-3)**
  - **1998–2010 Saab 9-5**
- **EXTRA SID UNIT FUNCTIONALITY ON 9-3 2007–2014 *(and Cadillac BLS)*:**
  - Clean-room, plug-and-play OBD-II integration surfacing hidden internal vehicle telemetry (boost, coolant/intake temperatures, battery/charging data, torque/power readouts, DPF/regeneration metrics on diesel models, and live diagnostic values) directly on the factory dashboard **SID (Saab Information Display)** with zero wiring modifications.
- **2007–2014 Convenience Features Coming Soon:**
  - **Comfort Turn Signals**
  - **High Middle Brake — 3 Blink Hold**
  - **ACC Start**
- **Dual K-Line (`ISO 9141-2` / `KWP2000`) Completion:** Finishing and validating OBD Pin 7 & Saab Pin 8 K-Line transceiver communication across legacy modules.
- **Upcoming `GunkDiag™` Handheld Launch:** Standalone touchscreen diagnostic handheld currently in private development (`Gunk Dongle v2.0` already speaks its native wire protocol).

---

## 8. Building from Source

### A. ESP32-C6 Firmware (`firmware/GunkDong/GunkDong.ino`)
Compiles directly in **Arduino IDE 2.x** or **`arduino-cli`** with **zero third-party libraries** using **`esp32` by Espressif Systems (`v3.3.12+`)**:
```powershell
arduino-cli compile --fqbn esp32:esp32:esp32c6:CDCOnBoot=cdc,PartitionScheme=huge_app firmware/GunkDong
```

### B. Windows Companion App & 32-Bit J2534 Driver
Clone **[`github.com/jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)** and run `build_windows.ps1` with `LLVM-MinGW` (`x86_64-w64-mingw32-g++` + `i686-w64-mingw32-gcc`).

---

## 9. Legal, Licensing, Liability Limitation & Trademark Non-Affiliation Notice

- **Non-Commercial Software & Firmware License:** All firmware, companion software, and prebuilt binaries in this repository are licensed under the **[`PolyForm Noncommercial License 1.0.0`](LICENSE.md)** (`SPDX: PolyForm-Noncommercial-1.0.0`) for personal, educational, and non-commercial DIY use only. Commercial manufacturing, resale, or commercial shop distribution requires written authorization from **Sanderson Tech LLC**.
- **Hardware Pinouts & Schematics License:** Wiring diagrams and pinout documentation are licensed under **[`CC BY-NC-SA 4.0`](LICENSE.md)**. Unprovisioned personal DIY builds remain **100% functional and uncrippled** while identifying in `HELLO_INFO` / `STDI` as `"GunkDong DIY PERSONAL BUILD - NOT FOR RESALE"`.
- **"AS IS" No-Warranty & Automotive Liability Disclaimer:** THIS FIRMWARE, HARDWARE DESIGN, AND SOFTWARE ARE PROVIDED **"AS IS"**, WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED. INTERFACING WITH VEHICLE CAN/OBD NETWORKS, AUTONOMOUS CONVENIENCE FUNCTIONS, OR ECU PROGRAMMING CARRIES INHERENT RISK. IN NO EVENT SHALL **JOHN BENJAMIN SANDERSON** OR **SANDERSON TECH LLC** BE LIABLE FOR ANY CLAIM, MODULE BRICKING, INTERRUPTED FLASH, ELECTRICAL DAMAGE, SAFETY INCIDENT, OR INCIDENTAL/CONSEQUENTIAL DAMAGES ARISING FROM THE USE OR MISUSE OF THIS HARDWARE OR SOFTWARE—INCLUDING ANY ATTEMPT TO FLASH MODULES OVER BLUETOOTH OR USE EXPERIMENTAL `[IN DEBUGGING]` FEATURES ON PUBLIC ROADS.
- **Trademarks & Non-Affiliation:** `GunkDong™`, `Gunk Dongle™`, `Gunk Dongle Studio™`, `GunkDiag™`, and `Gunk Diagnostics™` are trademarks of **John Benjamin Sanderson / Sanderson Tech LLC**. This project is an independent clean-room engineering effort and is **not affiliated with, endorsed by, or sponsored by** Saab Automobile AB, Orio AB / Hedin Parts, General Motors (GM), Cadillac, Bosch, Drew Technologies, or the authors of `Tech2Win`, `GlobalTIS`, `TIS2000`, `TrionicCANFlasher`, `T8Suite`, `T7Suite`, `SavvyCAN`, `FORScan`, `Car Scanner`, `Torque`, `Just4Trionic`, or `OBDLink`. All third-party product and vehicle names belong to their respective owners and are referenced strictly under nominative fair use to describe protocol compatibility.

---

<p align="center">
  <img src="docs/images/bench-and-bun-collage.jpg" alt="Late-night PCB hardware mods, Saab board experiments, and shop supervisor rabbit" width="560" />
  <br />
  <sub><em>Late-night bench prototypes, PCB/thermal mods &amp; the shop supervisor.</em></sub>
</p>
