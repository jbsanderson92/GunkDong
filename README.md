# GunkDong™ — Gunk Dongle

[![Firmware License: PolyForm Noncommercial 1.0.0](https://img.shields.io/badge/Firmware-PolyForm%20Noncommercial%201.0.0-8B0000?style=for-the-badge)](LICENSE.md)
[![Hardware License: CC BY-NC-SA 4.0](https://img.shields.io/badge/Hardware-CC%20BY--NC--SA%204.0-2E5A88?style=for-the-badge)](LICENSE.md)
[![Donate via PayPal](https://img.shields.io/badge/Donate-PayPal-00457C?style=for-the-badge&logo=paypal&logoColor=white)](https://www.paypal.com/donate/?business=KK8LANY5RT7ZC&no_recurring=0&item_name=to+support+more+3AM+projects&currency_code=USD)

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC. All Commercial Rights Reserved.**  
**Status:** *Public DIY Community Hardware & Pinout Specification — Official Pre-Assembled Hardware Exclusively by Sanderson Tech LLC.*

---

## 1. Overview

**GunkDong™ (`Gunk Dongle™`)** is a dual-CAN **`ESP32-C6` USB-C** vehicle diagnostic interface engineered for 2003–2012 Saab 9-3 NG (`9440`) handhelds (**[`GunkDiag™`](https://github.com/jbsanderson92/GunkDiag)**) and Windows diagnostic/logging tools:

- **Channel 1 — High-Speed P-Bus (`500 kbps` ISO 11898-2, `TWAI0`):** Differential CAN on OBD-II `Pins 6 & 14` via `VP230` (`SN65HVD230`, onboard `120 Ω` removed) covering `ECM` (`Trionic 8`), `TCM`, `ESP`/`TCS`, `CIM`, `AHL`, `EHPS`, and `RDCM`.
- **Channel 2 — Single-Wire I-Bus (`33.333 / 83.333 kbps` GMW3089 SW-CAN, `TWAI1`):** Single-Wire CAN on OBD-II `Pin 1` via `TH8056KDC` (`SOIC-8`) with hardware **`MODE0`/`MODE1`** control for **`12 V` High-Voltage Wake-Up (`HVWU`, `0x100`)** and `83.333 kbps` high-speed flash transfers.
- **Zero Analog Voltage Divider Needed:** Live vehicle battery voltage for flash pre-flight guards is read digitally over CAN (`I-Bus 0x060` / `Trionic 8` OBD Mode `$01` PID `$42`) — **no `GPIO0` battery voltage ADC divider is required.**
- **Switchable `5 V` Handheld Power Feed:** Integrated `12 V`-to-`5 V` buck regulator routed through a **`HANDHELD` / `PC`** isolation switch powers a connected `GunkDiag™` touchscreen handheld directly from the OBD-II port while preventing `5 V` USB back-feed when plugged into a PC.

---

## 2. Complete Hardware Wiring Diagram

*(Click the schematic below to open and zoom into the full-resolution vector wiring diagram.)*

<p align="center">
  <a href="images/gunkdong_wiring_diagram.svg">
    <img src="images/gunkdong_wiring_diagram.svg" width="100%" alt="GunkDong Complete ESP32-C6 Dual-CAN + TH8056 12V HVWU Wiring Schematic">
  </a>
</p>

### Architecture Block Flow

```mermaid
flowchart LR
    subgraph OBD["J1962 16-Pin OBD-II Plug (Car)"]
        P16["Pin 16: +12V Battery"]
        P45["Pins 4 + 5: Chassis & Signal GND"]
        P614["Pin 6: CANH / Pin 14: CANL (P-Bus)"]
        P1["Pin 1: SW-CAN (I-Bus)"]
        P78["Pins 7 & 8: K-Line (Optional Future)"]
    end

    subgraph PWR["Power & VBUS Isolation"]
        D1["Reverse Diode D1 (SS14 / 1N5819)"]
        BUCK["12V-to-5V Buck (>= 1.5 A)"]
        SW["SPDT Switch: HANDHELD / PC"]
    end

    subgraph XCVR[" Automotive Bus Transceivers"]
        VP["VP230 (SN65HVD230, 120 Ohm Removed)"]
        TH["TH8056KDC SOIC-8 (+ 6.49k Load & 10k RXD Pull-Up)"]
        KL["L9637D (Reserved / Optional Future)"]
    end

    subgraph MCU["ESP32-C6 Dev Board (USB-C)"]
        C6["ESP32-C6: TWAI0 + TWAI1 + HVWU + WS2812 (GPIO8)"]
    end

    P16 --> D1
    D1 -->|"+12V VBAT"| TH
    D1 --> BUCK --> SW -->|"5V (HANDHELD Mode Only)"| C6
    P45 --- VP & TH & BUCK & C6
    P614 <-->|"500 kbps HS-CAN"| VP <-->|"GPIO20 TX / GPIO19 RX"| C6
    P1 <-->|"33.3k / 83.3k + 12V HVWU"| TH <-->|"GPIO18 TX / GPIO14 RX / GPIO2 M0 / GPIO3 M1"| C6
    P78 <-.-> KL <-.->|"GPIO16 TX / GPIO17 RX"| C6
```

---

## 3. Master Signal & Pinout Table

| Subsystem / Function | `ESP32-C6` Pin(s) | Transceiver / Circuit | OBD-II (`J1962`) Connection |
| :--- | :--- | :--- | :--- |
| **P-Bus `500k` HS-CAN (`TWAI0`)** | `GPIO20` (`TX`), `GPIO19` (`RX`) | `VP230` (`SN65HVD230`, **`120 Ω` removed**) | `Pin 6` (`CANH`), `Pin 14` (`CANL`) |
| **I-Bus `33.3k/83.3k` SW-CAN (`TWAI1`)** | `GPIO18` (`TX`), `GPIO14` (`RX`) | `TH8056KDC` `Pin 1` (`TxD`), `Pin 4` (`RXD` + **`10 kΩ` to `3V3`**) | `Pin 1` (`TH8056 Pin 6 CANH` + **`6.49 kΩ` to `Pin 5 LOAD`**) |
| **SW-CAN Mode & `12V` HVWU** | `GPIO2` (`M0`), `GPIO3` (`M1`) | `TH8056KDC` `Pin 2` (`MODE0`), `Pin 3` (`MODE1`) | `TH8056 Pin 7` (`VBAT`) via diode to `Pin 16` (`+12V`) |
| **Reserved K-Line UART (Future)** | `GPIO16` (`TX`), `GPIO17` (`RX`) | Reserved for `L9637D` ISO 9141 / KWP | `Pins 7 & 8` *(optional future populate)* |
| **Handheld `5V` VBUS Feed** | `5V` *(top-right VBUS pin)* | `12V`-to-`5V` Buck through **`HANDHELD` / `PC`** switch | `Pin 16` (`+12V`) & `Pins 4 + 5` (`GND`) |
| **Status RGB LED** | `GPIO8` | Onboard `WS2812` (`Blue`=Idle, `Green`=Link, `Amber`=HVWU) | Internal onboard status indicator |

> [!NOTE]
> **No Battery Voltage ADC (`GPIO0` Unused):** No `100 kΩ / 22 kΩ` `+12 V` divider is wired to `GPIO0`. Pre-flight battery voltage checks read live vehicle voltage directly over CAN (`I-Bus 0x060` / `ECM` Mode `$01` PID `$42`).

---

## 4. Component-by-Component Pin Wiring Reference

### A. `TH8056KDC` (`SOIC-8`) Single-Wire CAN Transceiver (All 8 Pins)

| `TH8056` Pin | Name | Wire To | Required External Passive / Detail |
| :---: | :--- | :--- | :--- |
| **`1`** | `TxD` | `ESP32-C6 GPIO18` | Direct `3.3 V` logic input (`TWAI1 TX`) |
| **`2`** | `MODE0` | `ESP32-C6 GPIO2` | Mode bit `M0` (`1,0` = `12 V` HVWU; `1,1` = `33.3 kbps` Normal) |
| **`3`** | `MODE1` | `ESP32-C6 GPIO3` | Mode bit `M1` (`0,1` = `83.3 kbps` High-Speed; `0,0` = Sleep) |
| **`4`** | `RXD` | `ESP32-C6 GPIO14` | **Add `10 kΩ` pull-up resistor from `Pin 4` to `ESP32-C6 3V3`** (`RXD` is open-drain) |
| **`5`** | `LOAD` | `6.49 kΩ` resistor | **Connect `6.49 kΩ` (`1%`) resistor between `Pin 5 (LOAD)` and `Pin 6 (CANH)`** |
| **`6`** | `CANH` | **OBD-II `Pin 1`** | Single-Wire CAN I-Bus line (+ other leg of the `6.49 kΩ` resistor to `Pin 5`) |
| **`7`** | `VBAT` | **OBD-II `Pin 16` (`+12V`)** | Feed through series reverse-blocking diode (`SS14` / `1N5819` / `1N4007`) + `0.1 µF` (`>= 25 V`) cap to `GND` |
| **`8`** | `GND` | Common `GND` | Tie to `ESP32-C6 GND` and **OBD-II `Pins 4 + 5`** |

#### `TH8056KDC` Mode Truth Table (`GPIO2` / `GPIO3`)
| `GPIO2` (`MODE0`) | `GPIO3` (`MODE1`) | Operating State | Vehicle Bus Role |
| :---: | :---: | :--- | :--- |
| `0` | `0` | **Sleep Mode** | Low-power standby / bus off |
| `1` | `0` | **`12 V` High-Voltage Wake-Up (`HVWU`)** | Drives `~12 V` SW-CAN wake pulse (`0x100`) to wake sleeping I-Bus ECUs |
| `0` | `1` | **High-Speed Mode (`83.333 kbps`)** | Disables slew-rate wave shaping for fast SPS `$36` flash transfers |
| `1` | `1` | **Normal Mode (`33.333 kbps`)** | Standard GMW3089 Single-Wire CAN I-Bus diagnostics & telemetry |

---

### B. `VP230` (`SN65HVD230`) `500 kbps` P-Bus HS-CAN Transceiver

| `VP230` Pad / Pin | Wire To | Notes |
| :--- | :--- | :--- |
| **`3V3` (`VCC`, Pin 3)** | `ESP32-C6 3V3` | Powered strictly from regulated `3.3 V` rail (`+ 0.1 µF` decoupling cap if bare IC) |
| **`GND` (Pin 2)** | Common `GND` | Tie to `ESP32-C6 GND` and **OBD-II `Pins 4 + 5`** (`Rs` Pin 8 tied to `GND` for high-speed) |
| **`CTX` / `TXD` (Pin 1)** | `ESP32-C6 GPIO20` | `TWAI0 TX` |
| **`CRX` / `RXD` (Pin 4)** | `ESP32-C6 GPIO19` | `TWAI0 RX` |
| **`CANH` (Pin 7)** | **OBD-II `Pin 6`** | Saab 9-3 `500 kbps` P-Bus High |
| **`CANL` (Pin 6)** | **OBD-II `Pin 14`** | Saab 9-3 `500 kbps` P-Bus Low |

> [!WARNING]
> **Remove the Onboard `120 Ω` Resistor on `VP230` Breakouts:** Most off-the-shelf `VP230` / `SN65HVD230` breakout boards ship with a `120 Ω` SMD resistor (`121`) soldered across `CANH` and `CANL`. **Desolder it** — the vehicle's P-Bus already has dual `120 Ω` factory terminators (`60 Ω` nominal).

---

### C. `12V`-to-`5V` Buck & `HANDHELD` / `PC` Power Switch

> [!CAUTION]
> **Never Feed `5 V` Buck Power Into a Laptop/PC USB Port:**
> Wire the `12 V`-to-`5 V` buck regulator's `+5 V` output through an **SPDT slide/toggle switch (`HANDHELD` / `PC`)** before the `ESP32-C6` **`5V` (`VBUS`)** pin:
> - **`HANDHELD` Position:** Connects Buck `+5 V` → `ESP32-C6 5V` so the car powers both `GunkDong` and a connected **`GunkDiag`** handheld over a USB-C cable.
> - **`PC` Position:** Leaves Buck `+5 V` **disconnected (`OPEN`)** so `GunkDong` draws `5 V` cleanly from your computer's USB-C port without back-feeding.
> *(Note: `TH8056 Pin 7 VBAT` stays connected ahead of the buck converter via Diode `D1` in both switch positions so `12 V` HVWU always works on PC and Handheld alike!)*

---

## 5. DIY Bill of Materials (BOM)

| Qty | Component | Spec / Package | Purpose |
| :---: | :--- | :--- | :--- |
| `1` | **`ESP32-C6` Dev Board** | Native USB-C + onboard `GPIO8` `WS2812` + dual TWAI (`TWAI0` & `TWAI1`) | Dual-CAN controller & USB-C bridge |
| `1` | **`VP230` (`SN65HVD230`)** | `3.3 V` HS-CAN breakout or `SOIC-8` (`120 Ω` removed) | `500 kbps` P-Bus transceiver |
| `1` | **`TH8056KDC`** | Melexis `SOIC-8` (+ `SOIC-8` breakout adapter if hand-wiring) | `33.3k / 83.3k` SW-CAN I-Bus + `12 V` HVWU |
| `1` | **`6.49 kΩ` Resistor** | `1%`, `0.25 W`–`0.5 W` | `TH8056` `Pin 6 (CANH)` ↔ `Pin 5 (LOAD)` termination |
| `1` | **`10 kΩ` Resistor** | `0.25 W` | `TH8056` `Pin 4 (RXD)` open-drain pull-up to `3V3` |
| `1` | **Schottky / Rectifier Diode `D1`** | `SS14` / `1N5819` (`>= 40 V`) or `1N4007` | Reverse-polarity protection from OBD `Pin 16` (`+12 V`) |
| `1–2` | **`0.1 µF` (`100 nF`) Ceramic Caps** | `>= 25 V` X7R (on `TH8056 Pin 7 VBAT` & `3V3` rail) | Transceiver supply decoupling |
| `1` | **`12 V` → `5 V` Buck Module** | `>= 1.5 A` automotive DC-DC step-down | `5 V` VBUS supply for `GunkDiag` handheld mode |
| `1` | **SPDT Slide / Toggle Switch** | Panel-mount SPDT (`HANDHELD` / `PC`) | Isolates `5 V` buck when plugged into a PC |
| `1` | **`J1962` 16-Pin OBD-II Male Plug** | Enclosure / pigtail shell (bridge `Pins 4 + 5` GND) | Vehicle DLC connection |

---

## 6. License & Strict Non-Commercial Restriction

- **Firmware & Host Drivers:** [`PolyForm Noncommercial License 1.0.0`](LICENSE.md) (`SPDX: PolyForm-Noncommercial-1.0.0`). Free for personal, hobbyist, educational, and non-commercial DIY home builds.
- **Schematics, Wiring Diagrams, Pinouts & Enclosures:** [`CC BY-NC-SA 4.0`](LICENSE.md).
- **Commercial Hardware Exclusivity:** Official pre-assembled `GunkDong™` hardware is manufactured and sold exclusively by **Sanderson Tech LLC**. Commercial cloning, kit bundling, or third-party resale is strictly prohibited.
