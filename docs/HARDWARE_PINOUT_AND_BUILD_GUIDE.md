# GunkDong™ v3.0.0 — Forensic Hardware Pinout & DIY Build Guide

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.**  
**Hardware Documentation License:** `CC BY-NC-SA 4.0` | **Firmware License:** `PolyForm Noncommercial 1.0.0`

Every GPIO, transceiver IC pin, passive resistor, and J1962 OBD-II connection below is verified directly against [`firmware/GunkDong/gunkdong_pins.h`](../firmware/GunkDong/gunkdong_pins.h) and manufacturer IC datasheets.

---

## 1. Master ESP32-C6 SuperMini Silkscreen & GPIO Map (`gunkdong_pins.h`)

| `ESP32-C6` GPIO | SuperMini Silkscreen Pad | Firmware Macro | Transceiver / External Connection | J1962 OBD-II Pin(s) | Build Tier |
| :---: | :---: | :--- | :--- | :--- | :---: |
| **`GPIO 20`** | Right header **`20`** | `PIN_PBUS_TX` | `U2` `SN65HVD230` (`VP230`) `Pin 1 (TXD)` (**desolder `R2` `120 Ω`!**) | **Pins `6` (`CANH`) & `14` (`CANL`)** | **Required (`500k` HS-CAN)** |
| **`GPIO 19`** | Right header **`19`** | `PIN_PBUS_RX` | `U2` `SN65HVD230` (`VP230`) `Pin 4 (RXD)` (`3.3 V` logic) | **Pins `6` (`CANH`) & `14` (`CANL`)** | **Required (`500k` HS-CAN)** |
| **`GPIO 18`** | Right header **`18`** | `PIN_IBUS_TX` | `U3` `TH8056KDC` / `NCV7356` `Pin 1 (TxD)` | **Pin `1` (`SW-CAN`)** | **Required (`33.3k/83.3k` SW-CAN)** |
| **`GPIO 14`** | Right header **`14`** *(between `15` and `9`)* | `PIN_IBUS_RX` | `U3` `TH8056KDC` `Pin 4 (RXD)` + **`10 kΩ` pull-up to `3.3 V`** | **Pin `1`** (+ **`6.49 kΩ`** `Pin 6 ↔ Pin 7`) | **Required (`33.3k/83.3k` SW-CAN)** |
| **`GPIO 2`** | Left header **`2`** | `PIN_SWCAN_M0` | `U3` `TH8056KDC` `Pin 2 (MODE0)` | SW-CAN mode bit `M0` (`83.333k` HS / Normal) | **Required (`SW-CAN`)** |
| **`GPIO 3`** | Left header **`3`** | `PIN_SWCAN_M1` | `U3` `TH8056KDC` `Pin 3 (MODE1)` | SW-CAN mode bit `M1` (`12 V` HVWU wake pulse) | **Required (`SW-CAN`)** |
| **`GPIO 0`** | Left header **`0`** *(3rd pad below `TX`/`RX`)* | `PIN_VBAT_ADC` | Capless **`220 kΩ`** (`+12V_PROT` → `GPIO 0`) / **`15 kΩ`** (`GPIO 0` → `GND`) | **Pin `16` (`+12 V` Battery)** | **Required (`VBAT` Interlock)** |
| **`GPIO 16`** | Left header **`TX`** | `PIN_KLINE_TX` | Shared K-Line `UART1 TXD` → `Pin 4 (TXD)` of **both** `U4` & `U5` (`TLIN1027DRQ1`) | **Pin `7` & Pin `8`** (selected by active `EN`) | *Optional (Dual K-Line)* |
| **`GPIO 17`** | Left header **`RX`** | `PIN_KLINE7_RX` | K-Line 1 `RXD` → `U4` `TLIN1027DRQ1 #1 Pin 1 (RXD)` + **`4.7 kΩ` pull-up to `3.3 V`** | **Pin `7`** (`ISO 9141-2 / KWP2000`) | *Optional (Dual K-Line)* |
| **`GPIO 1`** | Left header **`1`** | `PIN_KLINE7_EN` | K-Line 1 `EN` (active-`HIGH`, boot-`LOW`) → `U4` `TLIN1027DRQ1 #1 Pin 2 (EN)` | **Pin `7`** transceiver enable | *Optional (Dual K-Line)* |
| **`GPIO 7`** | Left header **`7`** | `PIN_KLINE8_RX` | K-Line 2 `RXD` → `U5` `TLIN1027DRQ1 #2 Pin 1 (RXD)` + **`4.7 kΩ` pull-up to `3.3 V`** | **Pin `8`** (Secondary chassis/body K-Line) | *Optional (Dual K-Line)* |
| **`GPIO 6`** | Left header **`6`** | `PIN_KLINE8_EN` | K-Line 2 `EN` (active-`HIGH`, boot-`LOW`) → `U5` `TLIN1027DRQ1 #2 Pin 2 (EN)` | **Pin `8`** transceiver enable | *Optional (Dual K-Line)* |
| **`GND`** | Header **`GND`** | Common Ground | Bridge `ESP32-C6 GND` and all transceiver `GND` pins | **Pins `4` & `5` (`Chassis + Signal GND`)** | **Required** |
| **`GPIO 8`** | Onboard `WS2812` | `PIN_STATUS_RGB` | Pre-wired onboard RGB status LED — leave external pad `8` unconnected | Visual link / CAN / HVWU LED | Built-in |
| **`GPIO 15`** | Onboard Blue LED | `PIN_BLE_STATUS_LED` | Pre-wired onboard Bluetooth LE LED — leave external pad `15` unconnected | Wireless BLE 5.0 link LED | Built-in |
| **`GPIO 9`** | Onboard `BOOT` | `PIN_FACTORY_RESET_BTN` | Active-`LOW` tactile button (`3.0 s` hold = factory LED/BLE reset; tap = wake BLE) | Onboard service button | Built-in |
| **`GPIO 12 / 13`** | USB-C Receptacle | Native USB `D- / D+` | ESP32-C6 native USB-Serial/JTAG (`DTR=1, RTS=0` zero-reset discipline) | Host PC / ESP32-P4 OTG | Built-in |

---

## 2. Core Dual-CAN Stage (`9440` & `9460` Platforms — `U2` + `U3`)

For `2003–2014` `9440` and `2006–2010` `9460` platforms, **only the Core Dual-CAN stage (`U2` HS-CAN + `U3` SW-CAN + `GPIO 0` `VBAT` divider)** is required.


| Reference DIY `30×70 mm` Perfboard — Top Component Side | Reference DIY `30×70 mm` Perfboard — Underside Point-to-Point Wiring |
| :---: | :---: |
| <img src="images/gunkdong-diy-perfboard-top.jpg" alt="GunkDong DIY perfboard top component layout showing ESP32-C6 SuperMini, 1N5822 diode, 5V buck, SN65HVD230 VP230 with R2 120-ohm removed, and TH8056KDC SOIC-8 adapter" width="400" /> | <img src="images/gunkdong-diy-perfboard-underside.jpg" alt="GunkDong DIY perfboard underside wiring and through-hole 220k/15k VBAT, 6.49k LOAD, and 10k RXD pull-up resistors" width="400" /> |
| *Left: `ESP32-C6 SuperMini` • Top: `D1` `1N5822` + `5 V` buck • Center: blue `SN65HVD230` (`VP230`) **with `R2` (`120 Ω`) desoldered** (`R1` `103` kept) • Right: `TH8056KDC` on `SOIC-8` DIP adapter* | *Underside point-to-point wiring and `1/2 W` metal-film passives (`220 kΩ / 15 kΩ` `GPIO 0` `VBAT` divider, `6.49 kΩ` `TH8056` `Pin 6 ↔ Pin 7` `LOAD`, `10 kΩ` `RXD` pull-up)* |

### A. `U2`: `SN65HVD230` (`VP230`, `SOIC-8`) — `500 kbps` HS-CAN (`TWAI0`)

| `SN65HVD230` Pin | Name | Destination | Notes |
| :---: | :---: | :--- | :--- |
| **`1`** | `TXD` (`CTX`) | `ESP32-C6 GPIO 20` | `TWAI0 TX` (`3.3 V` CMOS) |
| **`2`** | `GND` | Common `GND` | Tie to `ESP32-C6 GND` and **OBD-II Pins `4 + 5`** |
| **`3`** | `VCC` (`3V3`) | `ESP32-C6 3V3` | Decouple with `100 nF` ceramic cap to `GND` |
| **`4`** | `RXD` (`CRX`) | `ESP32-C6 GPIO 19` | `TWAI0 RX` (`3.3 V` CMOS — never apply `5 V` directly to ESP32-C6 GPIOs) |
| **`5`** | `VREF` | `NC` | Leave unconnected |
| **`6`** | `CANL` | **OBD-II Pin `14`** | High-Speed CAN Low |
| **`7`** | `CANH` | **OBD-II Pin `6`** | High-Speed CAN High |
| **`8`** | `Rs` | Common `GND` (or onboard `R1` `10 kΩ` to `GND`) | High-speed mode |

> [!WARNING]
> **Mandatory Removal of Onboard `120 Ω` Termination Resistor (`R2` / `121`):**  
> Pre-made `SN65HVD230` (`VP230`) breakout modules populate `R2` (`121` = `120 Ω`) across `CANH` and `CANL`. **Desolder `R2` (`121`)** before plugging into a vehicle—the vehicle HS-CAN bus is already terminated at both ends (`60 Ω` nominal). Keep `R1` (`103` = `10 kΩ` `Rs` resistor) installed.  
> **Why NXP `TJA` (`TJA1040` / `TJA1050` / `TJA1051T/3`) Is Mentioned & Wiring Difference vs. `SN65HVD230` (`VP230`):** NXP `TJA`-family transceivers are the factory `500 kbps` P-Bus HS-CAN transceivers onboard most vehicle ECUs (`CIM`, `ECM`, `TCM`, `MIU`, `ESP`). `GunkDong`'s DIY build uses `3.3 V` single-supply **`SN65HVD230` (`VP230`)** above so no `5 V` rail is needed on `U2`. If substituting **`TJA1051T/3`** on a custom PCB, note it is **NOT** pin-equivalent to `SN65HVD230`—`TJA1051T/3` requires **`5 V` on `Pin 3 (VCC)`**, **`3.3 V` on `Pin 5 (VIO)`** (`Pin 5` is `NC` above!), and `Pin 8 (S) = GND`.

### B. `U3`: `TH8056KDC` / `NCV7356` (`SOIC-8`) — `33.333 / 83.333 kbps` SW-CAN + `12 V` HVWU (`TWAI1`)

| `TH8056KDC` Pin | Name | Destination | Required Passive Component |
| :---: | :---: | :--- | :--- |
| **`1`** | `TxD` | `ESP32-C6 GPIO 18` | `TWAI1 TX` (`3.3 V` CMOS) |
| **`2`** | `MODE0` | `ESP32-C6 GPIO 2` | Mode control `M0` |
| **`3`** | `MODE1` | `ESP32-C6 GPIO 3` | Mode control `M1` |
| **`4`** | `RXD` | `ESP32-C6 GPIO 14` | **Open-drain output — install `10 kΩ` (`4.7 kΩ–10 kΩ`) pull-up to `3.3 V`!** |
| **`5`** | `VBAT` | `+12V_PROT` (**OBD-II Pin `16`** via `D1` `1N5822` / `SS14`) | Decouple with `100 nF` (`>= 25 V`) ceramic cap to `GND` |
| **`6`** | `LOAD` | Tie via **`6.49 kΩ`** resistor to `Pin 7 (CANH)` | **Mandatory `6.49 kΩ` (`1%`, `0.25–0.5 W`) between `Pin 6` and `Pin 7`** |
| **`7`** | `CANH` | **OBD-II Pin `1`** | Single-Wire CAN bus + `6.49 kΩ` load from `Pin 6` |
| **`8`** | `GND` | Common `GND` | Tie to `ESP32-C6 GND` and **OBD-II Pins `4 + 5`** |

| `GPIO 2` (`M0`) | `GPIO 3` (`M1`) | Transceiver State | Purpose |
| :---: | :---: | :--- | :--- |
| `0` | `0` | **Sleep** | Low-current idle standby |
| `1` | `0` | **High-Speed (`83.333 kbps`)** | Fast multi-block `$36` flash transfers |
| `0` | `1` | **`12 V` High-Voltage Wake-Up (`HVWU`)** | `160 ms` `~12 V` wake pulse waking sleeping SW-CAN body/SRS modules |
| `1` | `1` | **Normal (`33.333 kbps`)** | Standard Single-Wire CAN diagnostics |

### C. `GPIO 0` `VBAT` Voltage Divider & Power-Rail Safety

- Connect **`R1 = 220 kΩ`** between `+12V_PROT` (**OBD-II Pin `16`** after reverse-polarity diode `D1`) and **`GPIO 0`** (SuperMini pad **`0`**).
- Connect **`R2 = 15 kΩ`** between **`GPIO 0`** and **`GND`** (`15.667x` ratio, `919 mV` at `14.4 V`, `< 2.6 V` even during a `40 V` load dump, `ADC_2_5db`; reports `0 mV` honestly on USB-only bench power). *(Legacy `100 kΩ / 22 kΩ` `5.55x` dividers exceed `3.6 V` during a `24 V` jump-start and MUST fit an external `3.3 V` Zener or `BAT54S` clamp on `GPIO 0`.)*
- **Handheld `5 V` Buck (`PSU1`) Isolation:** If installing an `MP1584EN` / `OKI-78SR` `12 V → 5 V` buck converter to power an ESP32-P4 handheld over USB-C OTG, place Schottky diode **`D2` (`1N5822` / `SS14`, cathode toward SuperMini `5V` pad)** AND an **SPDT isolation switch (`HANDHELD` vs `PC`)** in series so vehicle `+12 V` and a laptop USB port never back-feed one another.

> [!CAUTION]
> **NEVER Connect `+12 V` to the Round Underside `B+ / B-` Solder Pads!**  
> On the ESP32-C6 SuperMini, the underside `B+ / B-` pads feed a `4.2 V` single-cell LiPo charger IC. Applying `+12 V` there destroys the board instantly. Route the `220 kΩ / 15 kΩ` divider strictly to left-edge GPIO pad **`0` (`GPIO 0`)**.

---

## 3. Optional Isolated Dual K-Line Stage (`U4` OBD Pin 7 + `U5` OBD Pin 8)

Populate `U4` and `U5` (`2x TI TLIN1027DRQ1`, `SOIC-8`) for `1998–2010` `9600` and `1998–2003` `9400` Dual-K-Line platforms (`ISO 9141-2`, `ISO 14230-4 KWP2000`, and `5-baud KW82` with zero dominant-state timeout).

### Verified TI `TLIN1027DRQ1` (`SOIC-8` / `D` Package, Top View) Pin-by-Pin Table

```text
          TI TLIN1027DRQ1 (SOIC-8, Top View)
             ┌──────────┬───┬──────────┐
    RXD  ────┤ 1        └───┘        8 ├──── NC
     EN  ────┤ 2                     7 ├──── VSUP (+12V_PROT)
     NC  ────┤ 3                     6 ├──── LIN  (K-Line Bus -> OBD Pin 7 or Pin 8)
    TXD  ────┤ 4                     5 ├──── GND  (Common GND -> OBD Pins 4 & 5)
             └─────────────────────────┘
```

| `TLIN1027DRQ1` Pin | Signal | `U4` (**OBD-II Pin `7`**) | `U5` (**OBD-II Pin `8`**) | Required External Passives |
| :---: | :---: | :--- | :--- | :--- |
| **`1`** | `RXD` | `ESP32-C6 GPIO 17` (**SuperMini `RX` pad**) | `ESP32-C6 GPIO 7` | **Open-drain output — fit `4.7 kΩ` pull-up to `3.3 V` on EACH `RXD` line!** |
| **`2`** | `EN` | `ESP32-C6 GPIO 1` | `ESP32-C6 GPIO 6` | Active-`HIGH` enable (`LOW` at boot = `< 12 µA` Sleep & high-Z bus) |
| **`3`** | `NC` | Unconnected (`NC`) | Unconnected (`NC`) | Leave floating per TI `TLIN1027-Q1` datasheet |
| **`4`** | `TXD` | `ESP32-C6 GPIO 16` (**SuperMini `TX` pad**) | `ESP32-C6 GPIO 16` (**shared `TX` pad**) | Firmware holds `GPIO 16` `HIGH` (recessive) before asserting `EN` (`GPIO 1/6` boot `LOW`, isolating `UART0` ROM reset logs from OBD Pins `7/8`) |
| **`5`** | `GND` | Common `GND` (**OBD Pins `4 + 5`**) | Common `GND` (**OBD Pins `4 + 5`**) | **Pin 5 is `GND` on `TLIN1027DRQ1`!** |
| **`6`** | `LIN` | **OBD-II Pin `7`** | **OBD-II Pin `8`** | Each bus requires its own **series diode (`1N4007`/`1N4148`) + `510 Ω` (`0.5 W`) pull-up to `+12V_PROT`** |
| **`7`** | `VSUP` | `+12V_PROT` (**OBD Pin `16`** via `D1`) | `+12V_PROT` (**OBD Pin `16`** via `D1`) | Fit `100 nF` (`>= 25 V`) ceramic decoupling capacitor to `Pin 5 (GND)` |
| **`8`** | `NC` | Unconnected (`NC`) | Unconnected (`NC`) | Leave floating |

> [!CAUTION]
> **`TLIN1027DRQ1` vs. `L9637D` `SOIC-8` Footprint Warning — NOT Drop-In Pin-Compatible!**  
> Do **NOT** solder an ST **`L9637D`** directly onto a **`TLIN1027DRQ1`** `SOIC-8` PCB footprint! Although both use `SOIC-8` packages and share `Pin 1 (RX)`, `Pin 4 (TX)`, `Pin 5 (GND)`, `Pin 6 (K/LIN)`, and `Pin 7 (VS/VSUP)`, **Pins `2`, `3`, and `8` are electrically incompatible**:
> - **`Pin 2`:** `TLIN1027DRQ1` = **`EN` (logic input from `GPIO 1` / `GPIO 6`)** vs. `L9637D` = **`LO` (L-Line comparator output — creates a direct output-to-output driver conflict with the ESP32-C6 and removes per-chip `EN` isolation so shared `GPIO 16 TXD` would drive Pin 7 and Pin 8 simultaneously!)**.
> - **`Pin 3`:** `TLIN1027DRQ1` = **`NC`** vs. `L9637D` = **`VCC` (mandatory `3.3 V` logic supply — leaving Pin 3 unconnected leaves `L9637D` unpowered)**.
> - **`Pin 8`:** `TLIN1027DRQ1` = **`NC`** vs. `L9637D` = **`LI` (L-Line comparator input)**.
>
> **Always use `TI TLIN1027DRQ1` (`SOIC-8`) for `GunkDong`'s dual-isolated `GPIO 1` / `GPIO 6` switched K-Line stage.** Also **never** bridge OBD Pin 7 and Pin 8 onto a single transceiver—Chrysler/Mopar vehicles carry switched `+12 V` / SCI on OBD Pin 8.
