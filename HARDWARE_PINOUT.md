# GunkDong™ v2.1.0 — Complete Hardware Pinout & Wiring Guide

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC. All Commercial Rights Reserved.**  
**Hardware Documentation License:** [`CC BY-NC-SA 4.0`](LICENSE.md) | **Firmware License:** [`PolyForm Noncommercial License 1.0.0`](LICENSE.md)

---

## 1. Master ESP32-C6 Pinout (`gunkdong_pins.h`)

All GPIO assignments are locked in [`firmware/GunkDong/gunkdong_pins.h`](firmware/GunkDong/gunkdong_pins.h) and work identically on 4 MB `ESP32-C6` SuperMini / DevKit boards and 8 MB `ESP32-C6-WROOM-1-N8` custom PCBs.

| Subsystem | Signal / Macro | `ESP32-C6` GPIO | Transceiver / External Circuit | J1962 OBD-II Pin(s) | Build Tier |
| :--- | :--- | :---: | :--- | :--- | :---: |
| **P-Bus HS-CAN (`TWAI0`)** | `PIN_PBUS_TX` | `GPIO20` | `VP230` (`SN65HVD230`) / `TJA1051T/3` `TXD` (**`120 Ω` removed**) | `Pin 6` (`CANH`), `Pin 14` (`CANL`) | **Core (Required)** |
| **P-Bus HS-CAN (`TWAI0`)** | `PIN_PBUS_RX` | `GPIO19` | `VP230` (`SN65HVD230`) / `TJA1051T/3` `RXD` (`3.3 V` logic) | `Pin 6` (`CANH`), `Pin 14` (`CANL`) | **Core (Required)** |
| **I-Bus SW-CAN (`TWAI1`)** | `PIN_IBUS_TX` | `GPIO18` | `TH8056KDC` / `NCV7356` `Pin 1 (TxD)` | `Pin 1` (`SW-CAN`) | **Core (Required)** |
| **I-Bus SW-CAN (`TWAI1`)** | `PIN_IBUS_RX` | `GPIO14` | `TH8056KDC` `Pin 4 (RXD)` + **`10 kΩ` pull-up to `3V3`** | `Pin 1` (+ **`6.49 kΩ`** `Pin 7` ↔ `Pin 6`) | **Core (Required)** |
| **SW-CAN Mode `M0`** | `PIN_SWCAN_M0` | `GPIO2` | `TH8056KDC` `Pin 2 (MODE0)` | Mode / `83.333 kbps` HS control | **Core (Required)** |
| **SW-CAN Mode `M1`** | `PIN_SWCAN_M1` | `GPIO3` | `TH8056KDC` `Pin 3 (MODE1)` | Mode / `12 V` HVWU wake pulse | **Core (Required)** |
| **Status RGB LED** | `PIN_STATUS_RGB` | `GPIO8` | Onboard `WS2812` via built-in `rgbLedWrite()` | Visual bus/link status LED | **Core (Onboard)** |
| **Battery Sense ADC** | `PIN_VBAT_ADC` | `GPIO0` | Official capless **`220 kΩ` / `15 kΩ`** divider (`15.67x`, `ADC_2_5db`; alt presets in NVS) | `Pin 16` (`+12 V`) | **Recommended (`READ_VBATT`)** |
| **Shared K-Line `TXD`** | `PIN_KLINE_TX` | `GPIO16` | Wired to `Pin 4 (TXD)` of **both** `TLIN1027DRQ1` ICs | `Pin 7` & `Pin 8` (via active `EN`) | *Optional (Saab 9-5 / OG 9-3)* |
| **OBD Pin 7 K-Line `RXD`** | `PIN_KLINE7_RX` | `GPIO17` | `TLIN1027DRQ1 #1` `Pin 1 (RXD)` + **`4.7 kΩ` pull-up to `3V3`** | `Pin 7` (`ISO 9141-2 / KWP2000`) | *Optional (Saab 9-5 / OG 9-3)* |
| **OBD Pin 7 K-Line `EN`** | `PIN_KLINE7_EN` | `GPIO1` | `TLIN1027DRQ1 #1` `Pin 2 (EN)` (active-HIGH, boot-LOW) | `Pin 7` transceiver enable | *Optional (Saab 9-5 / OG 9-3)* |
| **Saab Pin 8 K-Line `RXD`** | `PIN_KLINE8_RX` | `GPIO7` | `TLIN1027DRQ1 #2` `Pin 1 (RXD)` + **`4.7 kΩ` pull-up to `3V3`** | `Pin 8` (Saab body/instrument K-Line) | *Optional (Saab 9-5 / OG 9-3)* |
| **Saab Pin 8 K-Line `EN`** | `PIN_KLINE8_EN` | `GPIO6` | `TLIN1027DRQ1 #2` `Pin 2 (EN)` (active-HIGH, boot-LOW) | `Pin 8` transceiver enable | *Optional (Saab 9-5 / OG 9-3)* |

---

## 2. Core NG9-3 Dual-CAN Hardware Build (`2003–2011 Saab 9-3 NG / 9440`)

For **2003–2011 Saab 9-3 NG (`9440`)** diagnostics, logging, and ECU flashing, **only the Core Dual-CAN stage (`VP230` + `TH8056KDC`) is needed**. Every module in the NG9-3 communicates over `500 kbps` P-Bus (OBD Pins 6 & 14) or `33.333 kbps` Single-Wire CAN I-Bus (OBD Pin 1).

### A. `VP230` (`SN65HVD230`) or `TJA1051T/3` — `500 kbps` P-Bus (`TWAI0`)

| Transceiver Pin | Connect To | Requirement |
| :--- | :--- | :--- |
| `TXD` / `CTX` (`Pin 1`) | `ESP32-C6 GPIO20` | `TWAI0 TX` (`3.3 V` CMOS) |
| `GND` (`Pin 2`) | Common `GND` | Tie to `ESP32-C6 GND` and **OBD-II `Pins 4 + 5`** |
| `VCC` / `3V3` (`Pin 3`) | `ESP32-C6 3V3` (`VCC`=`5V` & `VIO`=`3V3` if `TJA1051T/3`) | Add `100 nF` ceramic decoupling capacitor close to IC |
| `RXD` / `CRX` (`Pin 4`) | `ESP32-C6 GPIO19` | `TWAI0 RX` (`3.3 V` CMOS — **never feed `5 V` RXD directly into ESP32-C6**) |
| `CANL` (`Pin 6`) | **OBD-II `Pin 14`** | High-Speed P-Bus Low |
| `CANH` (`Pin 7`) | **OBD-II `Pin 6`** | High-Speed P-Bus High |
| `Rs` / `S` (`Pin 8`) | Common `GND` | High-speed (unsloped) operating mode |

> [!WARNING]
> **Mandatory Removal of `R2` (`120 Ω` SMD Resistor Labeled `121`):** Commercial blue `SN65HVD230` (`VP230`) breakout boards carry `R2` (`121` = `120 Ω` termination across `CANH` and `CANL`) at the bottom edge. **You MUST desolder `R2` (`121`)** — the vehicle's P-Bus already contains two factory `120 Ω` terminators (`60 Ω` bus impedance). Keep `R1` (`103` = `10 kΩ` `Rs` slope-control resistor) populated. *(Note: the early prototype open-case photo showed `R2` prior to removal.)*

---

### B. `TH8056KDC` / `NCV7356` (`SOIC-8`) — `33.333 / 83.333 kbps` SW-CAN I-Bus + `12 V` HVWU (`TWAI1`)

| `SOIC-8` Pin | Name | Connect To | Required External Passive |
| :---: | :--- | :--- | :--- |
| **`1`** | `TxD` | `ESP32-C6 GPIO18` | `TWAI1 TX` (`3.3 V` logic) |
| **`2`** | `MODE0` | `ESP32-C6 GPIO2` | Mode bit `M0` (`PIN_SWCAN_M0`) |
| **`3`** | `MODE1` | `ESP32-C6 GPIO3` | Mode bit `M1` (`PIN_SWCAN_M1`) |
| **`4`** | `RXD` | `ESP32-C6 GPIO14` | **Required `10 kΩ` pull-up resistor from `Pin 4` to `ESP32-C6 3V3`** (open-drain output) |
| **`5`** | `VBAT` | **OBD-II `Pin 16` (`+12 V`)** | Series reverse-blocking diode (`1N5822` / `SS14` / `1N5819` / `1N4007`) + `100 nF` (`>= 25 V`) cap to `GND` |
| **`6`** | `LOAD` | `6.49 kΩ` load resistor | **Required `6.49 kΩ` (`1%`, `0.25 W`–`0.5 W`) resistor between `Pin 6 (LOAD)` and `Pin 7 (CANH)`** |
| **`7`** | `CANH` | **OBD-II `Pin 1`** | Single-Wire CAN I-Bus + other end of the `6.49 kΩ` resistor from `Pin 6` |
| **`8`** | `GND` | Common `GND` | Tie to `ESP32-C6 GND` and **OBD-II `Pins 4 + 5`** |

#### `TH8056KDC` / `NCV7356` Hardware Mode Truth Table

| `GPIO2` (`M0`) | `GPIO3` (`M1`) | Firmware Enum | Transceiver Mode | Function |
| :---: | :---: | :--- | :--- | :--- |
| `0` | `0` | `SWCAN_MODE_SLEEP (0)` | **Sleep Mode** | Low-current standby |
| `1` | `0` | `SWCAN_MODE_HS_83K (1)` | **High-Speed (`83.333 kbps`)** | Disables wave shaping for fast `$36` block transfers |
| `0` | `1` | `SWCAN_MODE_HVWU_12V (2)` | **`12 V` High-Voltage Wake-Up** | Drives `~12 V` wake pulse (`0x100` + `150 ms` settle) to wake sleeping I-Bus ECUs |
| `1` | `1` | `SWCAN_MODE_NORMAL_33K (3)` | **Normal (`33.333 kbps`)** | Standard GMW3089 Single-Wire CAN diagnostics |

---

### C. Power Supply Wiring: Handheld Default vs. Windows Laptop Wiring

#### Option 1 — Switchless `5 V` Buck Handheld Power-Out Wiring (Default for `GunkDiag™` Handhelds)
To power a connected **`GunkDiag™`** touchscreen handheld (`ES3C35P` or `Waveshare ESP32-P4-3.5`) directly over a single USB-C cable from the car's OBD-II port:
1. Route **OBD-II `Pin 16` (`+12 V`)** through a reverse-polarity Schottky diode (`SS14` / `1N5819`, `>= 40 V`) to the `+12V_PROT` node.
2. Feed `+12V_PROT` into **both** `TH8056KDC Pin 5 (VBAT)` and a **`12 V` → `5 V` (`>= 1.5 A`) automotive buck converter `IN+`**.
3. **Mandatory Schottky Diode OR-ing (`1N5819` / `SS14`) on `5 V` Buck Output:** Place a `1N5819` or `SS14` Schottky diode in series between the buck converter's **`+5 V OUT`** (anode) and the `ESP32-C6` **`5V` (`VBUS`)** pad (**cathode toward SuperMini `5V` pad**), in addition to or replacing any buck cutoff switch, so simultaneous Car `+12 V` + Laptop USB-C (`Tech2Win` / `J2534`) cannot backfeed either way even if a switch isn't flipped. (Bridge `J1962 Pins 4 + 5` to common `GND`.)

> [!CAUTION]
> **NEVER Connect Car `+12 V` and a Laptop/PC Simultaneously on a Switchless `5 V`-Buck Handheld-Wired Unit!**  
> On most compact `ESP32-C6` dev boards, the `5V` pin is tied directly to the USB-C `VBUS` rail. Plugging a switchless `5 V`-buck unit into both the vehicle's `+12 V` OBD-II port and a Windows laptop at the same time will back-feed the buck regulator's `+5 V` straight into your laptop's USB port and can damage the computer or regulator!

#### Option 2 — Wiring for Windows Laptop Use Instead (Same Firmware `.bin`!)
If you are building `GunkDong` for **Windows PC / Laptop use** (`TrionicCANFlasher`, `T8Suite`, `T7Suite`, `SavvyCAN`, `FORScan`, J2534) — or want safe dual-use:
- **Dedicated Laptop Build:** **Omit the `12 V` → `5 V` buck converter completely.** Leave the `ESP32-C6` `5V` pin unconnected so the ESP32-C6 and `VP230` draw power solely from your laptop's USB-C cable. **Keep OBD-II `Pin 16` (`+12 V`) wired through the reverse-blocking diode to `TH8056KDC Pin 5 (VBAT)`** (and to the optional `TLIN1027DRQ1 Pin 7 VSUP` / `510 Ω` pull-ups if building K-Line), and tie OBD-II `Pins 4 + 5` to common `GND`.
- **Dual-Use Handheld + Laptop Build:** Insert an **SPDT isolation switch (`HANDHELD` / `PC`)** in series between the `5 V` buck output and `ESP32-C6 5V` (`OPEN` in `PC` mode).
- **Zero Firmware Changes Needed:** Both power options run the **exact same `GunkDongle_v2.1.0_Update.bin` firmware**!

---

### D. Official `GPIO0` `220 kΩ / 15 kΩ` `VBAT` Analog Sense Standard & Onboard `WS2812` RGB Status LED (`GPIO8`)

- **Official `GPIO0` Capless Battery Divider (`220 kΩ` Top + `15 kΩ` Bottom = `15.667x`, `ADC_2_5db`):**
  - Wire **`R1 = 220 kΩ`** from `+12V_PROT` (**OBD `Pin 16`**) to **`GPIO0`** (`ADC1_CH0`, left-edge pad labeled **`0`** on the ESP32-C6 SuperMini, 3rd pad below `TX`/`RX`) and **`R2 = 15 kΩ`** from **`GPIO0`** to **`GND`** (capless — no external filter capacitor required).
  - **Strict Hardware Honesty:** Firmware performs 1 dummy pre-charge read + 32 rapid reads (`~100 µs` apart), sorts and averages the middle 24 samples, and reports **`0 mV` (`0.00 V`)** honestly on an unpowered USB bench (`< 120 mV` at `GPIO0`) and real battery voltage in the vehicle — **NO fake `12.6 V` fallback**.
  - **NVS Calibration & Alternate Resistor Presets (Configurable on Page 3 of `GunkDongleStudio.exe`):**

| Preset Name | `R1` (`+12V` → `GPIO0`) | `R2` (`GPIO0` → `GND`) | Ratio (`vbat_ratio_milli`) | Auto `GPIO0` Attenuation | `GPIO0` Voltage @ `14.4 V` |
| :--- | :---: | :---: | :---: | :---: | :---: |
| **`220k / 15k` *(Official Default)*** | **`220 kΩ`** | **`15 kΩ`** | **`15.667x` (`15667`)** | `ADC_2_5db` (`>= 15000`) | `919 mV` |
| `220k / 18k` | `220 kΩ` | `18 kΩ` | `13.222x` (`13222`) | `ADC_6db` (`10000..14999`) | `1089 mV` |
| `220k / 10k` | `220 kΩ` | `10 kΩ` | `23.000x` (`23000`) | `ADC_2_5db` (`>= 15000`) | `626 mV` |
| `200k / 10k` | `200 kΩ` | `10 kΩ` | `21.000x` (`21000`) | `ADC_2_5db` (`>= 15000`) | `686 mV` |
| `150k / 10k` | `150 kΩ` | `10 kΩ` | `16.000x` (`16000`) | `ADC_2_5db` (`>= 15000`) | `900 mV` |
| `100k / 10k` | `100 kΩ` | `10 kΩ` | `11.000x` (`11000`) | `ADC_6db` (`10000..14999`) | `1309 mV` |
| `100k / 22k` *(Legacy v1.0/v2.0)* | `100 kΩ` | `22 kΩ` | `5.545x` (`5545`) | `ADC_11db` (`< 10000`) | `2597 mV` |
| `Custom R1 / R2` + `Diode Offset` | Custom `R1` | Custom `R2` | `2000..50000` + `0..600 mV` | Auto (`2.5 / 6 / 11 dB`) | `< 3100 mV` |

> [!CAUTION]
> **DO NOT Wire `+12 V` or the `VBAT` Divider to the Underside `B+ / B-` Pads!**  
> The round **`B+` / `B-`** solder pads on the underside of the ESP32-C6 SuperMini connect directly to a `4.2 V` single-cell LiPo charger IC — **NOT** to `GPIO0` or a `12 V` input! Applying `+12 V` to `B+` will immediately destroy the SuperMini board. Always wire the `220 kΩ / 15 kΩ` divider midpoint strictly to left-edge header pad **`0` (`GPIO0`)**.
- **Onboard `GPIO8` `WS2812` Status LED Palette (Dimmed Automotive Brightness):**
  - **Deep Blue:** Idle / Waiting to auto-detect host USB protocol
  - **Saab Green:** Host protocol linked (`COBS_NATIVE`, `ELM327/STN`, `GVRET`, or `SLCAN`)
  - **Cyan Pulse:** CAN bus `TX`/`RX` activity (`TWAI0` P-Bus or `TWAI1` I-Bus)
  - **Magenta Pulse:** K-Line `TX`/`RX` activity (`OBD Pin 7` or `Saab Pin 8`)
  - **Amber:** `12 V` High-Voltage Wake-Up (`HVWU`) pulse active on `TH8056KDC`
  - **Red:** CAN Bus-Off / Bus Error alert

---

## 3. Optional Dual K-Line Expansion (`2x TI TLIN1027DRQ1` — OBD Pin 7 & Saab Pin 8)

> [!IMPORTANT]
> **Completely Optional Expansion (~$0.76/chip in qty):**  
> These two TI `TLIN1027DRQ1` (`SOIC-8`, automotive LIN/K-Line transceiver with **no dominant-state timeout** so 5-baud `200 ms/bit` slow-init pulses never cut off) chips are **NOT required for 2003–2011 Saab 9-3 NG (`9440`)**.  
> Populate them only if you also want electronic dual-pin K-Line diagnostics on **1998–2010 Saab 9-5 (`9600`, including 2006–2010 "Dame Edna" facelift models)**, **1998–2003 OG 9-3 (`9400`)**, and other **ISO 9141-2 / ISO 14230-4 (`KWP2000`)** vehicles that split engine/OBD K-Line (**OBD Pin 7**) and Saab body/MIU/SID/ACC/TWICE/DICE/Xenon diagnostics (**Saab OBD Pin 8**).

If left unpopulated, `GunkDong` holds `GPIO1` and `GPIO6` `LOW`, auto-detects the missing local TX→RX echo, reports `KLINE_UNPOPULATED` / `NO DATA` cleanly on K-Line commands, and keeps 100% of dual-CAN features unaffected.

### Dual `TLIN1027DRQ1` (`SOIC-8`) Pin-by-Pin Wiring Table

| `TLIN1027DRQ1` Pin | Name | Chip #1 (**OBD Pin 7**) | Chip #2 (**Saab OBD Pin 8**) | Required External Passives & Notes |
| :---: | :--- | :--- | :--- | :--- |
| **`1`** | `RXD` | `ESP32-C6 GPIO17` | `ESP32-C6 GPIO7` *(or `GPIO17` w/ `KLINE_SHARED_RX_PIN 1`)* | Open-drain output: fit **`4.7 kΩ` pull-up resistor to `3.3 V`** on each `RXD` line |
| **`2`** | `EN` | `ESP32-C6 GPIO1` | `ESP32-C6 GPIO6` | Active-`HIGH` enable (`LOW` at boot = `< 12 µA` Sleep, high-Z bus) |
| **`3`** | `GND` | Common `GND` | Common `GND` | Tie to `ESP32-C6 GND` and **OBD-II `Pins 4 + 5`** |
| **`4`** | `TXD` | `ESP32-C6 GPIO16` | `ESP32-C6 GPIO16` *(shared)* | Pre-driven `HIGH` (recessive) by firmware before either `EN` pin asserts |
| **`5`** | `NC` | Unconnected | Unconnected | Do not connect |
| **`6`** | `LIN` *(K-Line)* | **OBD-II `Pin 7`** | **OBD-II `Pin 8`** | Each line requires its own **series diode + `510 Ω` (`0.5 W`) pull-up to `+12 V`** *(see below)* |
| **`7`** | `VSUP` | `+12V_PROT` | `+12V_PROT` | Feed from **OBD `Pin 16` (`+12 V`) via reverse-blocking diode** + **`100 nF` (`>= 25 V`) cap to `GND`** close to each IC |
| **`8`** | `NC` | Unconnected | Unconnected | Do not connect |

### K-Line Master Pull-Up Network (Required by ISO 9141-2 / ISO 14230-4 Tester Spec)
Because `TLIN1027DRQ1` has an internal `30 kΩ` LIN slave pull-up rather than an ISO 9141 `510 Ω` master tester pull-up, add one master pull-up branch on **OBD Pin 7** and one on **OBD Pin 8**:
```text
OBD Pin 16 (+12V) ──►|── (1N4148 / SS14 Reverse-Blocking Diode) ──[ 510 Ω, 0.5 W ]──┬──► TLIN1027 #1 Pin 6 (LIN) ──► OBD Pin 7
                                                                                    
OBD Pin 16 (+12V) ──►|── (1N4148 / SS14 Reverse-Blocking Diode) ──[ 510 Ω, 0.5 W ]──┴──► TLIN1027 #2 Pin 6 (LIN) ──► OBD Pin 8
```
*(The series diode in each pull-up branch prevents back-feeding from the bus into `VSUP` if `+12 V` drops, per ISO 9141-2 / TI `TLIN1027-Q1` master node guidelines.)*

### Switching Between OBD Pin 7 & Saab Pin 8 in Software
- **In `ELM327 / STN` ASCII Mode:**
  - `ATKL 7` → Enables `TLIN1027 #1` (**OBD Pin 7**) and disables `#2` (`OK` or `KLINE_UNPOPULATED`)
  - `ATKL 8` → Enables `TLIN1027 #2` (**Saab OBD Pin 8**) and disables `#1` (`OK` or `KLINE_UNPOPULATED`)
  - `ATKL 0` → Places both K-Line transceivers in `< 12 µA` Sleep (`OK`)
  - `ATKL?` → Reports active pin and live hardware presence flags (`PIN=7 K7=1 K8=1`)
  - Combine with `ATSP 5` (KWP2000 Fast Init), `ATSP 4` (KWP 5-Baud), or `ATSP 3` (ISO 9141-2 5-Baud), `ATIB 10` (`10,400` baud) / `ATIB 96` (`9,600` baud), and `ATIIA xx` (target address).
- **In `COBS_NATIVE` Binary Mode (`GunkDiag™` & Windows J2534 `.dll`):**
  - Use `GD_CMD_KLINE_CFG` / `GD_CMD_KLINE_INIT` (`obd_pin = 7` or `8`, `GD_KLINE_INIT_KWP_FAST`, `GD_KLINE_INIT_ISO9141_5BAUD`, `GD_KLINE_INIT_KWP_5BAUD`, or `GD_KLINE_INIT_RAW_UART`) and `GD_CMD_KLINE_TX` / `GD_EVT_KLINE_RX`.
