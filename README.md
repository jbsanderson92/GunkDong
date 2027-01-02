# GunkDong™ v3.0.0 — ESP32-C6 Dual-CAN (`500k` HS-CAN + `33.3k/83.3k` SW-CAN `12 V` HVWU), Isolated Dual K-Line & Autonomous BLE 5.0 Staged-Flash Interface

[![Official Release: v3.0.0](https://img.shields.io/badge/Release-v3.0.0-00E599?style=for-the-badge)](https://github.com/jbsanderson92/GunkDong/releases/tag/v3.0.0)
[![Windows Suite: GunkDongleSuite_9440 v3.0.0](https://img.shields.io/badge/Windows%20Suite-GunkDongleSuite__9440%20v3.0.0-0A58CA?style=for-the-badge)](https://github.com/jbsanderson92/GunkDongleStudio/releases/tag/v3.0.0)
[![3.5" Handheld: GunkDiag v3.0.0](https://img.shields.io/badge/3.5%22%20Handheld-GunkDiag%20v3.0.0-14B866?style=for-the-badge)](https://github.com/jbsanderson92/GunkDiag/releases/tag/v3.0.0)
[![Firmware License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/Firmware-PolyForm%20Noncommercial%201.0.0-8B0000?style=for-the-badge)](LICENSE.md)
[![Hardware License: CC BY-NC-SA 4.0](https://img.shields.io/badge/Hardware-CC%20BY--NC--SA%204.0-2E5A88?style=for-the-badge)](LICENSE.md)
[![Report an Issue](https://img.shields.io/badge/Report%20Issues-GitHub-D97706?style=for-the-badge&logo=github&logoColor=white)](https://github.com/jbsanderson92/GunkDong/issues/new)
[![Donate via PayPal](https://img.shields.io/badge/Donate-PayPal-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://www.paypal.com/donate/?business=KK8LANY5RT7ZC&no_recurring=0&item_name=to+support+more+3AM+projects&currency_code=USD)

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC. All Commercial Rights Reserved.**

> [!IMPORTANT]
> **"AS IS" Automotive Safety Notice & Non-Affiliation:** Software, schematics, and documentation are provided **"AS IS" without warranty of any kind**. Always use a regulated `12.5–14.2 V` battery maintainer during module programming and verify local road-law compliance.  
> **Independent Aftermarket Compatibility & Non-Affiliation Notice:** *GunkDong™, GunkDiag™, Gunk Dongle Suite™, and Gunk68K™ are independent clean-room diagnostic and hardware research products by John Benjamin Sanderson / Sanderson Tech LLC. Not affiliated with, sponsored by, or endorsed by General Motors, Saab Automobile AB, Saab AB, NEVS, Scania CV AB, Hedin Mobility Group, Opel Automobile GmbH, Vauxhall, Vetronix, or Bosch. Vehicle chassis/platform codes (9440, 9460, 9600, 9400, Epsilon, Gamma) and historical brand or protocol names are referenced strictly for factual nominative compatibility identification.*

---

## `v3.0.0` Major Architecture Highlights

1. **On-Dongle `1.25 MB` `blkx_stage` BLE 5.0 & USB-C Anti-Brick Flash Engine + Dual-OTA (`ota_0` / `ota_1`):**
   - Custom 4 MB `ESP32-C6` flash layout (`ota_0` `1.31 MB` + `ota_1` `1.31 MB` + `blkx_stage` `1.25 MB` @ `0x2B0000` + `blkx_meta` `64 KB` @ `0x3F0000`) pre-stages the entire RAM loader and calibration image over **wireless BLE 5.0 (`480 B` 8-chunk window, `MTU 517`)** or **USB-C (`1024 B` chunks, `DTR=1, RTS=0` zero-reset)** and verifies full **IEEE CRC-32 + SHA-256** on-chip (`VBAT >= 10.70 V`, `RPM == 0`, pre-erase `$27` unlock) **before touching CAN**—finishing autonomously on OBD `+12 V` power even if BLE or USB drops mid-flash.
   - Supports **22-second wireless Bluetooth LE 5.0 (and USB) Dongle Firmware Updates** into the inactive `ota_0`/`ota_1` slot with on-chip `ESP32-C6` chip-ID (`0x000D`) + SHA-256 verification before boot switch.
2. **Split-Second `< 250 ms` `READ CAR` (`GD_CMD_FAST_CAR_SCAN`) & On-CIM `DID 0xF8` Gunk Car Registry:**
   - Reads VIN, Hardware/Software IDs, and the 24-byte M16C Data-Flash **`DID 0xF8` Gunk Registry** in `< 25 ms` on `500k` HS-CAN plus `~200 ms` pipelined SW-CAN live verification—auto-detecting `2003–2011` (`9440`) and `2006–2010` (`9460`) configurations, flagging outdated stock calibrations, and auto-healing `DID 0xF8` after module swaps without ever modifying `93LC66A` security blocks.
3. **Native Windows 10/11 WinRT BLE + ESP32-P4 Handheld Dual-Host BLE 5.0 Coexistence:**
   - Dedicated NVS host slots (`bhid` for `GunkDiag` ESP32-P4 Handheld + `pcid` for `GunkDongleSuite_9440.exe` / `Gunk68K.exe` Windows WinRT BLE) allow zero-popup Windows Bluetooth LE connections while keeping your handheld's saved BLE 5.0 bond intact.
4. **SD-Card-Free `2003–2011` (`9440` / `9460`) `.gpack` Stock Updates & Custom Upgrades + 3-Suite Split:**
   - Paired with **[`GunkDongleSuite_9440.exe`](https://github.com/jbsanderson92/GunkDongleStudio)** (`Gunk Dongle Suite — 9440 & 9460 Platform Edition`), standalone **[`Gunk68K.exe`](https://github.com/jbsanderson92/GunkDongleStudio)** (`68EC020 Diagnostic Card Emulator`), and **[`GunkDiag`](https://github.com/jbsanderson92/GunkDiag)** (`ESP32-P4` 3.5" Touchscreen Handheld), plus roadmap profiles for **`9400 & 9600 Dual-K-Line`** and **`EU-Epsilon & Gamma`** (*European platform testers wanted!*).
5. **In-Car `1,500 FPS` BLE CAN-Storm Freeze Fix, Direct 4-Button Handheld Home Launcher & [`[EXPERIMENTAL] The Overly Uncomplicated-Complicated Saab 9-3NG Remote Starter Guide (SINGLE WIRE RELAY-TO-RELAY UEC MOD)`](docs/UEC_R5_REMOTE_START_WIRING_GUIDE.md):**
   - Silence-by-default BLE raw streaming (`stream_raw = 0` on boot/connect/stage), compact `4 Hz` (`96 B/s`) `GD_EVT_PIK_HEARTBEAT`, `MTU >= 247` single-notification `16 Hz` `GD_EVT_RAW_CAN_BATCH` token-bucket coalescing (`0` drops across `1,500 FPS` P-Bus + I-Bus vehicle traffic), companion `GunkDiag` **Direct 4-Button Home Launcher**, and default-`OFF` (`2003–2006` `9440` Automatic only, zero cabin / untouched stock `ISM`) cooperative `03_CIM` + `04_UEC` parked remote start (`Fuse 24` + `Relay R5` + `15 A, >= 45 V Schottky, e.g. 15SQ045 / MBR1545 -> R11 Pin 86`).

---

## Official `v3.0.0` Downloads (`0` OEM Bytes)

| Package (`0` OEM Bytes) | Target Hardware / OS | Direct GitHub Release Link |
| :--- | :--- | :--- |
| **`GunkDong_ESP32C6_v3.0.0.zip`** | 4 MB `ESP32-C6` (`FullFlash_0x0.bin` + `Update_ota.bin` + `SHA256SUMS.txt`) | **[Download `GunkDong_ESP32C6_v3.0.0.zip`](https://github.com/jbsanderson92/GunkDong/releases/download/v3.0.0/GunkDong_ESP32C6_v3.0.0.zip)** |
| **`GunkDongleSuite_9440_Setup_v3.0.0.exe`** | Windows 10/11 x64 Suite + `Gunk68K.exe` + 32-bit `J2534` & `ISO 22900-2 D-PDU` | **[Download `GunkDongleSuite_9440_Setup_v3.0.0.exe`](https://github.com/jbsanderson92/GunkDongleStudio/releases/download/v3.0.0/GunkDongleSuite_9440_Setup_v3.0.0.exe)** |
| **`GunkDongleSuite_9440_Windows_x64_v3.0.0.zip`** | Windows 10/11 x64 Standalone Bundle (`GunkDongleSuite_9440.exe` + `Gunk68K.exe` + DLLs) | **[Download `GunkDongleSuite_9440_Windows_x64_v3.0.0.zip`](https://github.com/jbsanderson92/GunkDongleStudio/releases/download/v3.0.0/GunkDongleSuite_9440_Windows_x64_v3.0.0.zip)** |
| **`GunkDiag_ESP32P4_v3.0.0.zip`** | 16 MB `ESP32-P4` 3.5" Handheld (`FullFlash_0x0.bin` `app0+app1` + `Update_app0.bin`) | **[Download `GunkDiag_ESP32P4_v3.0.0.zip`](https://github.com/jbsanderson92/GunkDiag/releases/download/v3.0.0/GunkDiag_ESP32P4_v3.0.0.zip)** |


> [!IMPORTANT]
> **One Active Controller at a Time (`USB-C` Priority + Direct Windows Bluetooth LE):**  
> - `GunkDong` serves **one active controller at once**: either **`GunkDongleSuite_9440.exe` / `Gunk68K.exe`** on Windows (USB-C or Bluetooth LE) **or** the **`GunkDiag` Handheld** (USB-C OTG or BLE 5.0). Both host bindings (`pcid` + `bhid`) stay saved in NVS, **one active at a time**—disconnect the Handheld or close the PC USB port (`DTR=0`) before switching hosts. An open USB-C port (`DTR=1` with live USB `SOF`) immediately preempts Bluetooth LE and resumes BLE advertising within `250 ms` of port close or cable unplug.  
> - **Windows 10/11 Bluetooth LE:** Simply turn **Bluetooth ON** in Windows Quick Settings and click **Connect** inside `GunkDongleSuite_9440.exe` or `Gunk68K.exe`. **Do NOT pair `GunkDong` in *Windows Settings › Bluetooth & devices***—the Suite connects directly over WinRT GATT, and an OS-level pairing can hold the link in the background and hide the dongle from the Suite.  
> - **Why NXP `TJA` (`TJA1040` / `TJA1050` / `TJA1051T/3`) Is Mentioned Alongside `SN65HVD230` (`VP230`):** NXP `TJA`-series transceivers are the factory `500 kbps` P-Bus HS-CAN transceivers soldered onboard most vehicle modules (`CIM`, `ECM`, `TCM`, `MIU`, `ESP`). The DIY `GunkDong` BOM specifies `3.3 V` single-supply **`SN65HVD230` (`VP230`)** for simple `3.3 V`-only `ESP32-C6` wiring; if building a custom PCB with **`TJA1051T/3`** to match the vehicle modules' transceiver family, note it is **not** pin-equivalent to a `3.3 V` `VP230` breakout (`TJA1051T/3` requires **`5 V` on `Pin 3 VCC`**, **`3.3 V` on `Pin 5 VIO`**, and `Pin 8 S = GND`).

---

<!-- GUNKDONG-PAYPAL-START -->
## Build It Yourself for Free — Or Order an Assembled & Bench-Tested `GunkDong`

You can build **GunkDong** yourself using the verified schematic, pinout tables, clickable BOM, and firmware in this repository, or order an assembled and bench-tested unit via PayPal:

<p align="center">
  <a href="https://www.paypal.com/ncp/payment/KDH75FHN378D2">
    <img src="https://img.shields.io/badge/PayPal-Buy_Now-FFD140?style=for-the-badge&logo=paypal&logoColor=white&labelColor=003087" alt="Buy Now with PayPal" />
  </a>
</p>
<!-- GUNKDONG-PAYPAL-END -->

## Complete `/docs` Technical & Builder Reference Library

| Reference Document | What It Covers |
| :--- | :--- |
| **[`docs/HARDWARE_PINOUT_AND_BUILD_GUIDE.md`](docs/HARDWARE_PINOUT_AND_BUILD_GUIDE.md)** | Forensic `ESP32-C6` SuperMini silkscreen & GPIO pinout (`TX`=`GPIO 16`, `RX`=`GPIO 17`), `SN65HVD230`, `TH8056KDC`, `220 kΩ / 15 kΩ` `GPIO 0` `VBAT`, and **`TI TLIN1027DRQ1` (`Pin 5 = GND`) vs. `L9637D` footprint incompatibility warning** |
| **[`docs/FLASH_SAFETY_AND_CIM_REGISTRY.md`](docs/FLASH_SAFETY_AND_CIM_REGISTRY.md)** | 4 MB C6 Dual-OTA (`ota_0`/`ota_1`) + `1.25 MB` `blkx_stage` autonomous `+12 V` staged flashing, M16C Data-Flash **`DID 0xF8` Gunk Car Registry**, `< 250 ms` `READ CAR` swap-healing, and hard `0x250` SRS pyrotechnic interlock |
| **[`docs/USER_AND_WIZARD_GUIDE.md`](docs/USER_AND_WIZARD_GUIDE.md)** | True Black AMOLED UI, Auto-VIN `[ READ CAR ]` lock & status pills, SD-card-free `.gpack` Stock Updates & Custom Upgrades, `Gunk68K` 1-Click Workspace Prep, Zero-Hex Key Wizards, CIM Engine Start, `Cluster Info HUD` & BLE/Wi-Fi OTA |
| **[`docs/THREE_SUITE_ROADMAP.md`](docs/THREE_SUITE_ROADMAP.md)** | **`GunkDongleSuite_9440.exe`** (`9440` & `9460`), **`GunkDongleSuite_9400_9600.exe`** (`9400` & `9600` Dual-K-Line), **`GunkDongleSuite_EUEpsilon.exe`** (European `Epsilon`/`Gamma` + **Open Call for Testers**), and Android/iOS BLE 5.0 roadmap |
| **[`[EXPERIMENTAL] The Overly Uncomplicated-Complicated Saab 9-3NG Remote Starter Guide (SINGLE WIRE RELAY-TO-RELAY UEC MOD)`](docs/UEC_R5_REMOTE_START_WIRING_GUIDE.md)** | `[EXPERIMENTAL]` · Default `OFF` · `2003–2006` `9440` Automatic only · Zero cabin / untouched stock `ISM`: underhood `UEC` `Fuse 24` + `Relay R5` + `15 A, >= 45 V Schottky, e.g. 15SQ045 / MBR1545` (`-> R11 Pin 86`), stock-fob `5x LOCK` / `4th-Btn Hold`, `750 ms` watchdog, `32-min` hard ceiling & zero-stall key takeover |

---

<!-- GUNKDONG-GALLERY-START -->
## Hardware & Live 12 V / BLE 5.0 Gallery

<p align="center">
  <img src="docs/images/working-off-12v.jpg" alt="GunkDong running off 12V OBD-II power and linked over USB-C OTG to the GunkDiag 3.5-inch Touchscreen Handheld" width="760" />
  <br />
  <em>GunkDong running off 12 V OBD-II power, supplying diode-OR'd 5 V VBUS and dual-CAN link to the GunkDiag 3.5" Touchscreen Handheld.</em>
</p>

| Enclosure — Front | Enclosure — Back |
| :---: | :---: |
| <img src="docs/images/dongle-frontside.jpg" alt="GunkDong frontside" width="380" /> | <img src="docs/images/dongle-backside.jpg" alt="GunkDong backside" width="380" /> |
| **Internal ESP32-C6 + SW-CAN / HS-CAN Board** | **Internal J1962M OBD-II Pin Wiring** |
| <img src="docs/images/dongle-board.jpg" alt="GunkDong internal circuit board" width="380" /> | <img src="docs/images/dongle-obd2-inside.jpg" alt="GunkDong internal OBD-II connector view" width="380" /> |
| **Wireless BLE 5.0 Link to `GunkDiag` Handheld** | **Universal BLE 4.0+ ELM327 Mobile Mode** |
| <img src="docs/images/handheld-ble-connected.jpg" alt="Gunk Dongle linked wirelessly over BLE to GunkDiag Handheld" width="380" /> | <img src="docs/images/mobile-car-scanner-ble.jpg" alt="Mobile OBD app connected over BLE ELM327" width="300" /> |
<!-- GUNKDONG-GALLERY-END -->

### DIY `30×70 mm` Perfboard Build Reference & `v3.0.0` Ecosystem Showcase

<p align="center">
  <img src="docs/images/gunk-v3-ecosystem-and-diy-collage.jpg" alt="Gunk v3.0.0 DIY ESP32-C6 Dual-CAN Perfboard Build and GunkDiag 3.5-inch Wireless BLE 5.0 Handheld Menus" width="820" />
  <br />
  <em><code>GunkDong</code> DIY <code>30×70 mm</code> Dual-CAN perfboard build (top component placement &amp; underside wiring) alongside the <code>GunkDiag</code> <code>v3.0.0</code> wireless BLE 5.0 Handheld menus.</em>
</p>

| DIY `30×70 mm` Perfboard — Top Component Placement | DIY `30×70 mm` Perfboard — Underside Wiring & Passives |
| :---: | :---: |
| <img src="docs/images/gunkdong-diy-perfboard-top.jpg" alt="GunkDong DIY perfboard top side showing ESP32-C6 SuperMini, 1N5822 diode, 5V buck, SN65HVD230 VP230 with R2 120-ohm removed, and TH8056KDC SOIC-8 adapter" width="400" /> | <img src="docs/images/gunkdong-diy-perfboard-underside.jpg" alt="GunkDong DIY perfboard underside point-to-point wiring and 220k/15k VBAT, 6.49k LOAD, and 10k RXD pull-up resistors" width="400" /> |
| *`ESP32-C6 SuperMini`, `D1` `1N5822`, `5 V` buck, blue `SN65HVD230` (`VP230`) **with `R2` `120 Ω` desoldered**, and `TH8056KDC` `SOIC-8` adapter* | *Point-to-point underside routing with `1/2 W` metal-film `220 kΩ / 15 kΩ` `GPIO 0` `VBAT` divider, `6.49 kΩ` `LOAD`, and `10 kΩ` `RXD` pull-up* |
| **Companion `GunkDongleSuite_9440.exe` (True Black AMOLED + WinRT BLE)** | **Live `Gunk68K` `32 MB` Card Emulator over `GunkDong`** |
| <img src="docs/images/suite-v3-amoled-module-upgrades.png" alt="GunkDongleSuite_9440 v3.0.0 True Black AMOLED Module Upgrades & READ CAR safety gate" width="400" /> | <img src="docs/images/suite-v3-gunk68k-live-emulator.png" alt="Gunk68K 32 MB live card emulator running inside GunkDongleSuite_9440 over GunkDong" width="400" /> |


---

## Verified Master Pinout Summary (`ESP32-C6 SuperMini` — `gunkdong_pins.h`)

<p align="center">
  <a href="images/gunkdong_wiring_diagram.svg">
    <img src="images/gunkdong_wiring_diagram.svg" width="100%" alt="GunkDong ESP32-C6 Dual-CAN + 12V HVWU + Isolated Dual TLIN1027DRQ1 K-Line Wiring Schematic">
  </a>
</p>

| SuperMini Silkscreen / GPIO | Macro | Connected Transceiver Pin & Passive | J1962 OBD-II Pin(s) |
| :--- | :--- | :--- | :--- |
| **`20`** (`GPIO 20`) / **`19`** (`GPIO 19`) | `PIN_PBUS_TX` / `PIN_PBUS_RX` | `U2` `SN65HVD230` `Pin 1 (TXD)` / `Pin 4 (RXD)` (**remove `R2` `120 Ω`!**) | **Pins `6` (`CANH`) & `14` (`CANL`)** (`500 kbps` HS-CAN) |
| **`18`** (`GPIO 18`) / **`14`** (`GPIO 14`) | `PIN_IBUS_TX` / `PIN_IBUS_RX` | `U3` `TH8056KDC` `Pin 1 (TxD)` / `Pin 4 (RXD)` **+ `10 kΩ` pull-up to `3.3 V`** + **`6.49 kΩ` `Pin 6 ↔ Pin 7`** | **Pin `1` (`SW-CAN`)** (`33.3k / 83.3k` + `12 V` HVWU) |
| **`2`** (`GPIO 2`) / **`3`** (`GPIO 3`) | `PIN_SWCAN_M0` / `PIN_SWCAN_M1` | `U3` `TH8056KDC` `Pin 2 (MODE0)` / `Pin 3 (MODE1)` | SW-CAN mode & `12 V` HVWU control |
| **`0`** (`GPIO 0`, 3rd pad below `TX`/`RX`) | `PIN_VBAT_ADC` | **`220 kΩ`** from `+12V_PROT`, **`15 kΩ`** to `GND` (**never wire to underside `B+/B-`!**) | **Pin `16` (`+12 V` Battery)** |
| **`TX`** (`GPIO 16`) | `PIN_KLINE_TX` | Shared `UART1 TXD` → **`Pin 4 (TXD)`** of both `U4` & `U5` (`TI TLIN1027DRQ1`) | **Pins `7` & `8`** *(optional Dual K-Line)* |
| **`RX`** (`GPIO 17`) + **`1`** (`GPIO 1`) | `PIN_KLINE7_RX` / `PIN_KLINE7_EN` | `U4` `TLIN1027DRQ1 #1` `Pin 1 (RXD)` **+ `4.7 kΩ` to `3.3 V`**, `Pin 2 (EN)`, `Pin 5 (GND)`, `Pin 6 (LIN)` + `1N4007` + `510 Ω 1/2 W` | **Pin `7`** (`K-Line 1`) |
| **`7`** (`GPIO 7`) + **`6`** (`GPIO 6`) | `PIN_KLINE8_RX` / `PIN_KLINE8_EN` | `U5` `TLIN1027DRQ1 #2` `Pin 1 (RXD)` **+ `4.7 kΩ` to `3.3 V`**, `Pin 2 (EN)`, `Pin 5 (GND)`, `Pin 6 (LIN)` + `1N4007` + `510 Ω 1/2 W` | **Pin `8`** (`K-Line 2`) |
| **`GND`** | Common Ground | Tie `ESP32-C6 GND` and all IC `GND` pins (`Pin 5` on `TLIN1027DRQ1`!) | **Pins `4` & `5`** |

Full IC pinouts & `TLIN1027DRQ1` vs. `L9637D` footprint warning: **[`docs/HARDWARE_PINOUT_AND_BUILD_GUIDE.md`](docs/HARDWARE_PINOUT_AND_BUILD_GUIDE.md)**.

---

## Clickable `GunkDong` DIY Bill of Materials (Amazon, DigiKey & Mouser)

> [!WARNING]
> **Three Non-Negotiable DIY Hardware Rules:**
> 1. **Desolder `R2` (`120 Ω` / `121`)** on pre-made `SN65HVD230` (`VP230`) breakouts, and **never** apply `+12 V` to the ESP32-C6 SuperMini's underside `B+ / B-` LiPo pads (wire the `220 kΩ / 15 kΩ` `VBAT` divider strictly to pad **`0` / `GPIO 0`**).
> 2. **Use `TI TLIN1027DRQ1` (`SOIC-8`) for `U4` & `U5`:** **`L9637D` is NOT pin-compatible** with the `TLIN1027DRQ1` footprint (`Pin 2` is `EN` input on `TLIN1027DRQ1` vs `LO` output on `L9637D`; `Pin 3` is `NC` vs `VCC`; `Pin 5` is `GND`). Never bridge OBD Pin 7 and Pin 8 onto a single transceiver.
> 3. **Diode-OR & Switch `5 V` Buck Output:** Install `1N5822` Schottky diodes on OBD Pin 16 (`D1`) and `5 V` buck output (`D2`, cathode toward `5V` pad) with `SW1` (`HANDHELD` vs `PC`) so vehicle `+12 V` and laptop USB never clash.

| Ref | Qty | Component & Specification | Circuit Role | Clickable Supplier Links |
| :--- | :---: | :--- | :--- | :--- |
| **`U1`** | 1 | **`ESP32-C6 SuperMini`** *(4 MB Flash)* | Dual `TWAI0` + `TWAI1` + `UART1` + USB-C + BLE 5.0 MCU | [Amazon](https://www.amazon.com/s?k=ESP32-C6+SuperMini) • [DigiKey (`ESP32-C6-DEVKITM-1`)](https://www.digikey.com/en/products/result?keywords=ESP32-C6-DEVKITM-1) • [Mouser](https://www.mouser.com/c/?q=ESP32-C6-DEVKITM-1) |
| **`U2`** | 1 | **`SN65HVD230` (`VP230`)** `3.3 V` HS-CAN | `TWAI0` `500 kbps` HS-CAN (`GPIO 20/19`, **remove `R2` `120 Ω`!**) → OBD Pins 6 & 14 | [Amazon (`B00KM6XMXO`)](https://www.amazon.com/dp/B00KM6XMXO) • [DigiKey (`SN65HVD230DR`)](https://www.digikey.com/en/products/result?keywords=SN65HVD230DR) • [Mouser](https://www.mouser.com/c/?q=SN65HVD230DR) |
| **`U3`** | 1 | **`TH8056KDC`** *(or `NCV7356`)* `SOIC-8` | `TWAI1` `33.3k/83.3k` SW-CAN + `12 V` HVWU (`GPIO 18/14/2/3`) → OBD Pin 1 | [DigiKey (`2403135`)](https://www.digikey.com/en/products/result?keywords=2403135) • [Mouser (`NCV7356`)](https://www.mouser.com/c/?q=NCV7356) |
| **`U4, U5`** | 2 | **`TI TLIN1027DRQ1`** `SOIC-8` + DIP Adapter | **2x Isolated K-Line ICs:** `U4` (`GPIO 16/17/1`) → Pin 7; `U5` (`GPIO 16/7/6`) → Pin 8 | [DigiKey (`13563009`)](https://www.digikey.com/en/products/result?keywords=13563009) • [Mouser (`TLIN1027DRQ1`)](https://www.mouser.com/c/?q=TLIN1027DRQ1) • [Amazon `SOIC-8` Adapter (`B0716TB6X3`)](https://www.amazon.com/dp/B0716TB6X3) |
| **`D1, D2`** | 2 | **`1N5822`** (`3 A, 40 V` Schottky Diode) | `D1`: OBD Pin 16 `+12 V` protection; `D2`: `5 V` buck → `VBUS` OR-ing | [Amazon](https://www.amazon.com/s?k=1N5822+Schottky+Diode) • [DigiKey (`1N5822`)](https://www.digikey.com/en/products/result?keywords=1N5822) • [Mouser](https://www.mouser.com/c/?q=1N5822) |
| **`D3, D4`** | 2 | **`1N4007`** (`1 A` Reverse-Blocking Diode) | Series diodes feeding `2x 510 Ω 1/2 W` K-Line Pin 7 & Pin 8 master pull-ups | [Amazon](https://www.amazon.com/s?k=1N4007+diode) • [DigiKey (`1N4007`)](https://www.digikey.com/en/products/result?keywords=1N4007) • [Mouser](https://www.mouser.com/c/?q=1N4007) |
| **`PSU1, SW1`** | 1+1 | **`MP1584EN` `5 V 3 A` Buck** + **`SPDT` Switch** | Optional OBD `+12 V → 5 V` handheld OTG supply + `HANDHELD / PC` isolation | [Amazon (`B01MQGMOKI`)](https://www.amazon.com/dp/B01MQGMOKI) • [DigiKey (`OKI-78SR-5/1.5-W36-C`)](https://www.digikey.com/en/products/detail/murata-power-solutions-inc/OKI-78SR-5-1-5-W36-C/2259781) • [Amazon `SPDT`](https://www.amazon.com/s?k=mini+SPDT+slide+switch) |
| **`R_KIT, J1`** | Set | **`1/2 W` Metal-Film Resistors** + **`J1962M` Plug** | `220k/15k` `GPIO 0` `VBAT`, `6.49k` `LOAD`, `10k`+`2x 4.7k` `RXD`, `2x 510 Ω` K-Line | [DigiKey (`YAGEO 1/2W`)](https://www.digikey.com/en/products/result?keywords=YAGEO+MFR-50FTF52) • [Amazon `J1962M` Male Shell](https://www.amazon.com/s?k=OBD2+16+pin+male+connector+shell) |

---

## Building & Flashing from Source (`4 MB Dual-OTA Custom Partition`)

```powershell
arduino-cli compile --fqbn esp32:esp32:esp32c6:CDCOnBoot=cdc,PartitionScheme=custom firmware/GunkDong

# Flash bootloader (0x0), Dual-OTA partitions.bin (0x8000), boot_app0 (0xe000) & ota_0 app (0x10000), preserving 0x9000 NVS:
esptool --chip esp32c6 --port COM23 --baud 921600 write-flash -z 0x0 build/GunkDong.ino.bootloader.bin 0x8000 build/GunkDong.ino.partitions.bin 0xe000 boot_app0.bin 0x10000 build/GunkDong.ino.bin
```

---

## A Quick Note From My Workbench / Support 3AM Projects

Every circuit trace, clean-room protocol driver, Dual-OTA anti-brick flash guard, and late-night module upgrade in the **Gunk v3.0.0** ecosystem was built after hours at the workbench—usually well past 3 AM with the shop rabbit supervising. If `GunkDong`, `Gunk Dongle Suite`, or `GunkDiag` helped keep your car on the road, saved a trip to a dealer tool, or inspired your own DIY hardware build, consider fueling the next round of transceivers, connectors, and late-night coffee:

<p align="center">
  <a href="https://www.paypal.com/donate/?business=KK8LANY5RT7ZC&no_recurring=0&item_name=to+support+more+3AM+projects&currency_code=USD">
    <img src="https://img.shields.io/badge/Donate-PayPal-00457C?style=for-the-badge&logo=paypal&logoColor=white" alt="Donate via PayPal to support more 3AM projects" />
  </a>
</p>

<p align="center">
  <img src="assets/bench-and-bun-collage.jpg" alt="Late-night PCB hardware mods, board experiments, and shop supervisor rabbit" width="580" />
  <br />
  <sub><em>Late-night bench prototypes, PCB/thermal mods &amp; the shop supervisor.</em></sub>
</p>
