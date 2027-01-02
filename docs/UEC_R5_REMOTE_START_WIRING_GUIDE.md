# [EXPERIMENTAL] The Overly Uncomplicated-Complicated Saab 9-3NG Remote Starter Guide (SINGLE WIRE RELAY-TO-RELAY UEC MOD)

> **[EXPERIMENTAL] · Default OFF · 2003–2006 9440 Automatic Only · Zero Cabin / Untouched Stock ISM**
> *Independent Aftermarket Compatibility & Non-Affiliation Notice: Gunk Dongle Suite, Gunk68K, GunkDiag, and GunkDong are independent aftermarket diagnostic/calibration tools by Sanderson Tech LLC and are not affiliated with, endorsed by, or sponsored by Saab Automobile AB, Saab AB, NEVS, General Motors, or any vehicle manufacturer; historical brand and chassis designations (`Saab 9-3NG`, `9440`) are used strictly for factual nominative compatibility identification.*

---

## 1. Safety Warnings & Non-Affiliation Notice

- **Ventilated Outdoor Use Only:** Never test or use Remote Start inside a closed garage, workshop, or unventilated space. Exhaust carbon monoxide is odorless and lethal.
- **Automatic Transmission (`PARK`) Only:** Firmware enforces live automatic transmission `PARK` status before cranking and throughout idle. Manual-transmission vehicles are hard-blocked in firmware.
- **Default `OFF` Out of the Box:** Installing Custom Upgrades on `Steering Lock & Keys (CIM)` and `Front Fusebox & Lights (UEC)` leaves `[EXPERIMENTAL] UEC R5 Parked Remote Start` **strictly `OFF`** (`R5_REMOTE_START_ENABLED = 0`). Do not enable it in `Change Module Settings` until the underhood fuse, relay, and blocking diode below are installed and verified with the **2.0-Second Engine-Off Relay Test**.
- **Independent Clean-Room Notice:** Gunk Dongle Suite, Gunk68K, GunkDiag, and GunkDong are independent aftermarket diagnostic/calibration tools by Sanderson Tech LLC and are not affiliated with, endorsed by, or sponsored by any vehicle manufacturer.

---

## 2. Underhood Hardware Bill of Materials (3 Parts — Underhood UEC Only)

All hardware installs directly at the underhood **Front Fusebox (`UEC`, component `342`)** next to the battery. **No wires enter the cabin and the factory Ignition Switch Module (`ISM`) remains 100% untouched.**

| Qty | Part | Specification | Purpose at Front Fusebox (`UEC` `342`) |
| :---: | :--- | :--- | :--- |
| **1** | **Mini Blade Fuse (`Fuse 24`)** | `10 A` or `15 A` Automotive Mini Fuse | Populates UEC **`Fuse 24`** (`+30` battery feed to Relay `R5` Pin 30) |
| **1** | **4-Pin ISO Micro-Relay (`R5`)** | Standard 12V Automotive Micro-Relay | Plugs directly into unused factory UEC socket **`R5` (`675`, Extra Lights)** |
| **1** | **Schottky Blocking Diode** | **`15 A, >= 45 V Schottky, e.g. 15SQ045 / MBR1545`** (inline heat-shrunk) | Feeds `R5` switched `+12V` into **`R11` Coil Pin 86** (`~150 mA` load) while blocking reverse back-feed when the physical key turns `ON` |

---

## 3. Exact Underhood UEC Pinout & Diode Orientation

```text
  UNDERHOOD FRONT FUSEBOX (UEC 342) — ZERO CABIN WIRING
  =====================================================

  [ UEC Fuse 24 (10–15A) ] ---> [ UEC Socket R5 (675) Micro-Relay ]
                                         |
                                         |  Contact F, Pin 35 (BU/VT Blue/Violet wire / 711 plug)
                                         v
                          +------------------------------+
                          |  15 A, >= 45 V SCHOTTKY      |   ANODE (+)  --->|---  CATHODE [SILVER STRIPE]
                          |  e.g. 15SQ045 / MBR1545      |   (from R5)            (toward R11 Pin 86!)
                          +------------------------------+
                                         |
                                         v
                         [ UEC Relay R11 (+15 Ignition Relay) ]
                           Coil Pin 86 (VT/YE Violet/Yellow wire on Contact B)
```

### Why Relay `R11` Coil Pin 86 + Blocking Diode Works Cleanly:
1. **Factory High-Current Distribution Preserved:** Driving `R11` Coil Pin 86 (`~150 mA`) lets UEC's own factory `+15` Main Ignition Relay (`R11`) power the engine management, transmission, and steering column circuits through their stock fuses—`R5` never carries full vehicle `+15` load current directly.
2. **Zero Reverse Back-Feed Into `R5`:** When you unlock the car, insert your married key into the untouched stock `ISM`, and turn the key to `ON`, stock `ISM Pin 12` drives `VT/YE` (`R11 Pin 86`) to `+12V`. The `15 A, >= 45 V Schottky, e.g. 15SQ045 / MBR1545` diode's **cathode stripe facing `R11 Pin 86`** blocks `+12V` from back-feeding into `Contact F Pin 35`.
3. **Exclusive Firmware `R5` Ownership (Zero High-Beam Flash Back-Feed):** On stock UEC software, socket `R5` (`0xFEC6` bit 2) is tied to Scandinavian Extra High-Beam Lights. Whenever `[EXPERIMENTAL] UEC R5 Parked Remote Start` is enabled (and on every off-transition out of `TEST_2S_CLOSED` or `ACTIVE_RS_CLOSED`), `04_UEC` firmware (`kCaveUecR5Watchdog` @ `0xDC00..0xE0B1`, `1,202 B <= 0xE180`) uses atomic 78K0 `SET1`/`CLR1 0xFEC6.2` bit instructions to clamp `R5` strictly `OFF` (`0`) during normal driving and high-beam flash-to-pass!

---

## 4. Mandatory Pre-Flight Relay & Diode Check (Before Enabling Remote Crank)

1. Install **Custom Upgrades** on both **`Steering Lock & Keys (CIM)`** (`kCaveCimParkedRemoteStart` @ `0x0F2380..0x0F2B9F`, `2,080 B <= 0x0F2C00`) and **`Front Fusebox & Lights (UEC)`**.
2. With the engine **OFF**, hood **CLOSED**, transmission in **`PARK`**, and key **OUT** of the ignition:
3. Open **`Change Module Settings -> Front (UEC)`** (or **`Steering (CIM)`**) in **Gunk Dongle Suite** or on the **GunkDiag Handheld**.
4. Tap **`[ Test R5 Relay (2s Engine-Off Check) ]`**:
   - `04_UEC` energizes Relay `R5` for **exactly `2.00 seconds`** and automatically opens `R5` (`CLR1 0xFEC6.2`) in hardware firmware even if wireless communication drops.
   - Confirm Relay `R5` & `R11` click cleanly for 2 seconds, the cluster wakes briefly, and everything shuts back off cleanly after `2.0 seconds`.
   - Open the hood and tap **`[ Test R5 Relay (2s Engine-Off Check) ]`** once more: confirm the test **refuses to energize `R5`** (`Hood Open Safety Lockout`).

---

## 5. Enabling & Operating Stock-Fob Remote Start

Once the 2-second hardware check passes:
1. In **`Change Module Settings`**, check the 3 hardware confirmation items (`2003–2006 Automatic Transmission`, `UEC Fuse 24 + Relay R5`, and `15 A, >= 45 V Schottky, e.g. 15SQ045 / MBR1545 [Cathode Stripe -> R11 Pin 86]`), choose your **Fob Trigger** and **Idle Auto-Shutoff Duration**, and click **Save** (automatically synchronizing both `Steering (CIM)` and `Front Fusebox (UEC)` in `< 1 second`).
2. **Stock Key-Fob Triggers (Key Out of Ignition & Doors Locked):**
   - **`5x Fob LOCK Press` (Default When Enabled):** Press **`LOCK`** on a married key fob **5 times within `6.0 seconds`**. Doors remain locked with stock Panic preserved, SW-CAN & P-Bus wake, `PARK` is verified, and the engine performs a single guarded crank. Pressing **`5x LOCK`** again while running shuts the engine off immediately.
   - **`Long 4th-Button Hold` (`Follow-Me-Home` button — `5 s` / `8 s` / `10 s`):** Hold the fob's 4th button continuously for the selected duration (`Panic` siren is muted only while key is out and doors are locked when `4th-Button` trigger is armed; the `10 s` setting triggers at `9.5 s` to stay inside the stock `PCF7946AT` fob's `~10.5 s` continuous RF packet limit). Holding the 4th button again while running shuts the engine off.
   - **`Both Triggers Active`:** Either `5x LOCK` or `Long 4th-Button Hold` starts/stops the engine, plus `[ Remote Start / Stop ]` from the app when connected.

---

## 6. Multi-Layer Hardware & Firmware Fail-Safes

| Fail-Safe Layer | Enforced By | Exact Behavior |
| :--- | :--- | :--- |
| **`750 ms` Heartbeat Watchdog** | `04_UEC` Hardware Timer | `03_CIM` sends forward-monotonic rolling-sequence CRC-16 heartbeats every `200 ms`. If `750 ms` passes without a valid heartbeat, `04_UEC` opens `R5` in `< 50 ms`. |
| **Independent `32-Minute` Hard Ceiling** | `04_UEC` Hardware Timer | `04_UEC` independently forces Relay `R5` **OPEN** and latches ceiling lockout at `32.0 minutes` (`1,920 s` = `19,200` decisec, `2.0 min` above `03_CIM`'s `30.0-minute` max timer so `03_CIM` shuts down cleanly first)—even if heartbeats continue arriving, until an explicit `STOP` / `TAKEOVER_DONE` resets the session. |
| **Configurable `5..30 Min` `5 Hz` Timer** | `03_CIM` (`5/10/15/20/30 Min`) | Default **`15 Minutes`** (`4,500` ticks @ `5 Hz`, max `9,000` ticks = `30 Min`); shuts engine off cleanly at expiry. |
| **`2-Cycle` Pocket Guard** | `03_CIM` Cycle Counter | Allows at most **2 consecutive remote-start cycles**; rejects a 3rd remote start until a physical married key is turned to **`ON`**. |
| **Single Crank Attempt (`0` Retries)** | `03_CIM` Crank Engine | Releases starter `250 ms` after `RPM >= 650`; hard-aborts at `3.50 s` with **zero re-crank retries** if engine fails to catch (`< 9.0 V` hold floor debounced `250 ms` across crank sag). |
| **Instant `< 50 ms` Safety Aborts** | `03_CIM` + `04_UEC` | Immediate top-of-tick prioritized `STOP` shutoff on **Hood Open**, **Brake Pedal Pressed** (before key takeover), **Shifted Out of `PARK`**, **`Speed > 0`**, **Door Opened Without Prior Fob `UNLOCK`**, **Engine Stall / Missing CAN RPM**, **`Coolant > 112 °C`**, or **Low Battery**. |

---

## 7. Zero-Stall Physical Key Takeover (Driving Away)

1. Approach the running car and press **`UNLOCK`** on your married key fob (RF fob commands remain active while remote-running!).
2. Open the driver door (**do NOT press the brake pedal yet**).
3. Insert your married key into the untouched stock `ISM` between the seats and rotate it to **`ON`**:
   - `03_CIM` grants a `2.00 s` `125 kHz` transponder handshake grace window during insertion, clears keyless immobilizer overrides immediately once authenticated, and inhibits starter re-crank while stock `ISM` assumes `+15` ignition power.
   - `03_CIM` immediately cancels the idle countdown timer, resets the `2-Cycle` counter, restores normal stock diagnostics, and commands `04_UEC` to open Relay `R5` (`TAKEOVER_DONE`).
4. Press the brake pedal, shift out of `PARK`, and drive away with zero engine stall.
