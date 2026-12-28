# Gunk Dongle Studio™ & 32-Bit SAE J2534 + Native Tech2Win D-PDU Drivers (`v2.1.0`)

> **v2.1.0 SAFETY NOTE:** Do NOT use for ECU flashing until live in-car Tech2Win / J2534 stress testing is completed.

To keep the Windows C++ desktop/driver source tree and the ESP32-C6 hardware/firmware repository cleanly modularized without code divergence, the full Win32 C++17 & C11 source code for **`GunkDongleStudio.exe`**, **`GunkDongleJ2534.dll`** (`04.04`), and **`GunkDongleDPDU.dll`** (`ISO 22900-2 v2.2.0`) lives in its own dedicated public repository:

- **Source Repository & Windows Releases:** **[`https://github.com/jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)**
- **Prebuilt All-in-One Bundle (Included in This Repo):** **[`../dist/GunkDongle_v2.1.0_Release.zip`](../dist/GunkDongle_v2.1.0_Release.zip)**

## Included in `GunkDongleStudio` v2.1.0
- **`GunkDongleStudio.exe` / `GunkDongleSetup_v2.1.0.exe`** — Zero-dependency standalone x64 Win32 C++17 companion application & commercial Windows installer (`PerMonitorV2` High-DPI, single-instance wake-up, minimize-to-tray, `WM_DEVICECHANGE` USB hotplug, and `< 25 ms` `Local\GunkDongleYieldComPort` J2534 cooperative preemption):
  1. **Page 1 (`1. DONGLE LEDS & TOOLS`):** 9-parameter custom RGB/PWM LED configurator, standalone BLE ELM327 radio controls (diagnostics-only safety notice), and the 200-frame bidirectional USB-C Cable Tester.
  2. **Page 2 (`2. VEHICLE FEATURES`):** `2003–2006` Saab 9-3 (`33.3 kbps` I-Bus) **Comfort Blinkers** and **ACC Start** configuration *(currently `[IN DEBUGGING / EXPERIMENTAL]`)*.
  3. **Page 3 (`3. DRIVERS, TECH2WIN & FIRMWARE`):** Commercial Windows App & 32-bit J2534 + Tech2Win D-PDU installer (`C:\Program Files (x86)\Sanderson Tech\Gunk Dongle Studio\` + `C:\ProgramData\GunkDongle\`), Saab Pin 7 / Pin 8 `FastInitPins` configurator (`gunkdongle.ini`), **`GPIO0` VBAT Divider Preset** NVS calibrator (`220k/15k` default), live 32-bit WOW64 J2534 + D-PDU tester, and zero-dependency USB-C `.bin` firmware updater.
- **`GunkDongleJ2534.dll`** — 32-bit `__stdcall` SAE J2534-1 / GM J2534-2 (`04.04`) Pass-Thru driver.
- **`GunkDongleDPDU.dll`** — Original Sanderson Tech LLC 32-bit `__stdcall` ISO 22900-2 (`v2.2.0`) MVCI D-PDU API driver for GM Tech2Win.
