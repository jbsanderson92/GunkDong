# Gunk Dongle Studio™ & 32-Bit SAE J2534 Driver (`v2.0.1`)

> **v2.0.1 SAFETY NOTE:** Do NOT use for ECU flashing until live in-car J2534 stress testing is completed.

To keep the Windows C++ desktop source tree and the ESP32-C6 hardware/firmware repository cleanly modularized without code divergence, the full Win32 C++17 source code for **`GunkDongleStudio.exe`** and the 32-bit **`GunkDongleJ2534.dll`** (`04.04`) Pass-Thru driver lives in its own dedicated public repository:

- **Source Repository & Windows Releases:** **[`https://github.com/jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)**
- **Prebuilt All-in-One Bundle (Included in This Repo):** **[`../dist/GunkDongle_v2.0.1_Release.zip`](../dist/GunkDongle_v2.0.1_Release.zip)**

## Included in `GunkDongleStudio` v2.0.1 (*"Roffe Bandaid"*)
- **`GunkDongleStudio.exe`** — Zero-dependency standalone x64 Win32 C++17 companion utility (`PerMonitorV2` DPI aware, system `Bahnschrift` ICM2 dark theme, smart COM port auto-yield + `Local\GunkDongleYieldComPort` J2534 cooperative preemption):
  1. **Page 1 (`1. DONGLE LEDS & TOOLS`):** 9-parameter custom RGB/PWM LED configurator, standalone BLE ELM327 radio controls (diagnostics-only safety notice), and the 200-frame bidirectional USB-C Cable Tester.
  2. **Page 2 (`2. VEHICLE FEATURES`):** `2003–2006` Saab 9-3 (`33.3 kbps` I-Bus) **Comfort Blinkers** and **ACC Start** configuration *(currently `[IN DEBUGGING / EXPERIMENTAL]`)*.
  3. **Page 3 (`3. DRIVERS & FIRMWARE`):** 1-click 32-bit SAE J2534-1/-2 (`04.04`) `WOW6432Node` driver installer, **Live 32-Bit WOW64 J2534 Self-Test (`TEST J2534 DRIVER`)**, zero-dependency USB-C `.bin` firmware updater, and hardware status notes.
- **`GunkDongleJ2534.dll`** — 32-bit `__stdcall` SAE J2534-1 / GM J2534-2 (`04.04`) Pass-Thru driver for `Tech2Win`, `GlobalTIS` / `TIS2000` SPS, `TrionicCANFlasher`, and `T8Suite`.
