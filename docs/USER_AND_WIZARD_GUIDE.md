# Gunk v3.0.0 — Mechanic User, Workspace & Step-Wizard Guide

**Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC.**

---

## 1. True Black AMOLED Interface, Single-Host Bluetooth LE & Mandatory `[ READ CAR ]` Safety Gate

- **Out-of-the-Box True Black AMOLED:** `GunkDongleSuite_9440.exe` and `Gunk68K.exe` default to **True Black AMOLED** (`#000000` viewport, `#0A0A0E` surfaces, `#14141C` cards) with Windows 10/11 dark window chrome and owner-drawn controls across all 5 selectable cockpit themes (changeable under **Settings & Handheld** alongside the optional **`Technical Hex View: OFF / ON`** developer toggle).
- **Native Windows 10/11 Bluetooth LE & Wired USB-C:** Connect `GunkDong` either over USB-C (`DTR=1, RTS=0` zero-reset) or wirelessly via built-in Windows 10/11 WinRT Bluetooth LE (auto-discovered in the top bar with a live 4-bar RSSI meter) or paired BLE 5.0 on the `GunkDiag` ESP32-P4 Handheld.

> [!IMPORTANT]
> **One Active Controller at a Time & Direct Windows Bluetooth LE:**  
> - `GunkDong` serves **one active controller at once**: the Windows Suite / `Gunk68K.exe` (USB-C or Bluetooth LE) **or** the `GunkDiag` Handheld. Both host bindings (`pcid` + `bhid`) stay saved in NVS, **one active at a time**—disconnect the Handheld or close the PC USB session before switching devices. An open USB-C port (`DTR=1` with live USB `SOF`) always takes priority, drops any active Bluetooth link, and resumes BLE advertising within `250 ms` of port close or cable unplug.  
> - **Windows 10/11:** Turn **Bluetooth ON** in Windows Quick Settings and click **Connect** inside the Suite or `Gunk68K.exe`. **Do NOT pair `GunkDong` in *Windows Settings › Bluetooth & devices***—the Suite connects directly over WinRT GATT, and an OS-level pairing can hold the link and hide the dongle from the Suite.

- **Auto-VIN `[ READ CAR ]` & Instant Status Pills:**
  - When `GunkDong` sees vehicle power (`VBAT >= 11.0 V`) with ignition `ON`, `READ CAR` runs automatically in `< 250 ms` (or click **`[ READ CAR ]`** after turning the key to `ON`).
  - All vehicle write tools, key wizards, module settings, SRS light resets, Cluster Info HUD writes, and `[ Start Engine ]` remain safely locked offline until `READ CAR` verifies a live vehicle response (`Gunk68K` card emulation remains unlocked offline for bench/couch browsing).
  - Once unlocked, **Module Upgrades & Options** displays instant mechanic-friendly status pills:
    * **`GUNKED (v3)`** (Emerald) — Custom Gunk upgrade active & synced in `03_CIM` `DID 0xF8`
    * **`STOCK — UPDATE AVAILABLE`** (Amber) — Newer factory stock calibration ready in onboard `.gpack`
    * **`FACTORY STOCK (UPGRADE READY)`** (Blue) — Latest factory software running; Gunk Custom Upgrade ready
    * **`LATEST FACTORY STOCK`** (Neutral) — Up-to-date factory calibration verified

---

| `GunkDongleSuite_9440.exe` — `Module Upgrades` & `[ READ CAR ]` Gate | `GunkDongleSuite_9440.exe` — `Module Settings` (`< 1 s` Live Coding) |
| :---: | :---: |
| <img src="images/suite-v3-amoled-module-upgrades.png" alt="GunkDongleSuite_9440 True Black AMOLED Module Upgrades tab and READ CAR safety gate" width="420" /> | <img src="images/suite-v3-amoled-module-settings.png" alt="GunkDongleSuite_9440 True Black AMOLED Module Settings tab showing wheel shifter button mapping and comfort options" width="420" /> |
| **`GunkDiag` Handheld — Wireless Upgrades, SRS Check & Wizards** | **`GunkDiag` Handheld — TCM, `Gunk68K`, Repair Guide & Key Vault** |
| <img src="images/gunkdiag-v3-apps-upgrades-and-srs.jpg" alt="GunkDiag 3.5-inch Handheld APPS menu page 1" width="420" /> | <img src="images/gunkdiag-v3-apps-tools-and-vault.jpg" alt="GunkDiag 3.5-inch Handheld APPS menu page 2" width="420" /> |

---

## 2. SD-Card-Free Multi-Year `.gpack` (`2003–2011` `9440` & `2006–2010` `9460`)

- Public GitHub releases ship with **zero copyrighted OEM bytes**.
- In `GunkDongleSuite_9440.exe` (**Settings & Handheld**) or the First-Time File Import Vault, point the Suite at your local calibration archive (UTF-8 / non-ASCII Windows user paths fully supported) to compile a deduplicated, SHA-256-verified **`gunk_my03_11.gpack`** (`GPK1` XOR-delta container) and push it directly into the ESP32-P4 Handheld's `3.31 MB` internal `spiffs` vault over USB (`--push-gpack-usb`) or Wi-Fi 6 (`--push-gpack-wifi`).
- Inside **Module Upgrades & Options** (`Steering Lock & Keys (CIM)`, `Front Fusebox & Lights (UEC)`, `Rear Fusebox & Lights (REC)`, `Climate & Heated Seats (ACC)`, `Body & Locks (BCM)`, `Driver & Passenger Doors`, `Gauge Cluster (MIU)`), tap any module to choose:
  1. **`Install Custom Upgrade`**
  2. **`Change Module Settings`** (`< 1 s` `$3B` live option coding)
  3. **`Restore / Update Factory Stock Software`** (strictly guarded by Era A `2003–2005`, Era B `2006`, and Era C `2007–2011` / `9460` hardware part-number shields)

---

## 3. `Gunk68K` — Windows 68EC020 / MC68332 Card Emulator, Self-Contained `vault_originals\` & Couch-Boot

- **Embedded Live Inside `GunkDongleSuite_9440.exe` + Standalone `Gunk68K.exe` on Windows:** Clicking the Blue Square **`GUNK / 68K`** tile opens the `320x240` VFD + keypad live inside `GunkDongleSuite_9440.exe` (sharing the Suite's active USB-C or WinRT BLE link with zero handoff delay), or run `Gunk68K.exe` standalone on Windows (public `GunkDiag` ESP32-P4 firmware omits the embedded ROM runner and directs card emulation to Windows).
- **Immutable `%LOCALAPPDATA%\GunkSuite\vault_originals\` & Card-Only Couch-Boot:**
  - On first launch, `GunkDongleSuite_9440.exe` and `Gunk68K.exe` back up your untouched `33,554,432-byte` (`32 MB`) PCMCIA card `.bin` and `262,144-byte` (`256 KB`) `MC68332` boot flash `.bin` atomically into `%LOCALAPPDATA%\GunkSuite\vault_originals\` and run off a `< 1 ms`-resettable `.cow` Copy-on-Write working clone (**0-bit mutation** to your source files).
  - **Offline Couch-Boot (`0 V` / No Dongle / Card-Only Ready):** `Gunk68K` never requires `READ CAR` or an attached dongle to boot and browse menus—a valid `32 MB` card + `256 KB` boot flash (`boot_ready`) boots straight through `POST` -> Welcome Screen offline, hot-attaches automatically whenever `GunkDong` connects over USB-C or BLE, and uses imported `.gpack` calibrations + security tables when performing live vehicle security access or module programming.

---

<p align="center">
  <img src="images/suite-v3-gunk68k-live-emulator.png" alt="Gunk68K 32 MB 68EC020 Card Emulator booted live inside GunkDongleSuite_9440.exe with Nordic Blue VFD and zero READ CAR lock" width="840" />
  <br />
  <em><code>Gunk68K Live [✓]</code> running a user-supplied <code>32 MB</code> PCMCIA card image directly inside <code>GunkDongleSuite_9440.exe</code> (Nordic Blue VFD, <code>.COW</code> overlay, active <code>GunkDong</code> link, zero <code>READ CAR</code> lock).</em>
</p>

---

## 4. Guided Step-by-Step Mechanic Wizards & `Cluster Info HUD`

- **Zero-Hex-Code Key Wizards:**
  - **`Add New Blank Key`:** Verifies live car + working Key #1 in `ON`, saves a verified `512 B` `93LC66A` backup, holds the ISM rotation gate unlocked while inhibiting starter crank, guides swapping in blank Key #2 to `ON`, and marries transponder + remote fob cleanly.
  - **`Share Existing Key Across 2–5 Cars`:** Step 1 reads Donor CIM `ISK` + key `IDE` over CAN while Donor Key is `ON`; Step 2 backs up Target Car EEPROM, holds ISM rotation unlocked with crank inhibited, verifies live coil `IDE`, pairs into secondary flash slots `#2..#5` without altering Key #1, and updates `DID 0xF8`.
- **CIM-Native Engine Start (`[ Start Engine ]` & 4th-Button Fob Hold):** When a valid married key is physically seated in ISM at **`ON`** with `RPM == 0`, `Speed == 0`, `Park/Neutral` (or clutch depressed), and `VBAT >= 10.2 V`, `03_CIM` executes a native P-Bus crank sequence (`+54` load-shed, automatic release at `RPM >= 650` for `250 ms` or `3.5 s` timeout).
- **`2007–2011` `9440` & `9460` `Cluster Info HUD`:** Steering-wheel-controlled (`CLR` / `SET` / thumbwheel) in-cluster telemetry displaying live Boost, Coolant Temp, Battery Voltage, Torque/Power, Ethanol/DPF status, and 3-blink comfort turn signals directly on the factory gauge cluster screen.
- **`Airbag & Seatbelt SRS`:** Clear `AIRBAG LIGHT: OFF / ON` banner, live Ohm loop table (`1.8–3.6 Ω [GOOD]`, `> 4.5 Ω [OPEN — CHECK UNDER-SEAT PLUG / CLOCKSPRING]`, `< 1.3 Ω [SHORTED]`, `Not Equipped`), and GMW3110 `$04` reset with post-clear verification.
- **Wireless Firmware Updates:** Update `GunkDong` (`ESP32-C6` Dual-OTA `ota_0 <-> ota_1`) over USB-C or Bluetooth LE (`~22 s`), and update `GunkDiag` (`ESP32-P4`) over USB, Wi-Fi 6 (`~5 s`), or BLE 5.0 with SHA-256 verification and automatic bootloader rollback protection.
