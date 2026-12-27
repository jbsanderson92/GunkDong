# Gunk Dongle™ & Gunk Dongle Studio™ — Release Notes (`v2.0.0`)

**Release Date:** December 2026  
**Author:** John Benjamin Sanderson / Sanderson Tech LLC  
**License:** [`PolyForm Noncommercial License 1.0.0`](https://polyformproject.org/licenses/noncommercial/1.0.0/) (Firmware & Software) / `CC BY-NC-SA 4.0` (Hardware Pinout & Schematics)

- **Hardware & ESP32-C6 Firmware Repo:** [`https://github.com/jbsanderson92/GunkDong`](https://github.com/jbsanderson92/GunkDong)
  - Direct `.bin` Firmware Downloads: `firmware/bin/GunkDongle_v2.0.0_Update.bin` (`0x10000` app update, keeps saved settings) & `firmware/bin/GunkDongle_v2.0.0_FullFlash_0x0.bin` (`0x00000` 4 MB blank-board factory flash)
- **Windows Companion App & 32-Bit J2534 Driver Repo:** [`https://github.com/jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)

> **Note on the GunkDiag™ Handheld:** `Gunk Dongle v2.0.0` includes native USB-C OTG and BLE 5.0 wire compatibility for the upcoming **GunkDiag™ Handheld**, which is currently unreleased and in private development. This public v2.0.0 release covers **Gunk Dongle** (ESP32-C6 hardware/firmware) and **Gunk Dongle Studio** (Windows companion app + 32-bit SAE J2534 driver).

---

## Highlights in `v2.0.0`

### 1. ESP32-C6 Production Firmware (`v2.0.0`)
- **Strict USB-First Priority Over Bluetooth:** Connecting over USB-C from a Windows PC or the upcoming GunkDiag Handheld immediately stops BLE advertising and disconnects any active wireless client so wired USB-C has 100% exclusive bus and CPU priority. Unplugging USB-C (or closing the USB host session) automatically returns the dongle to `PROTO_IDLE_DETECT` and re-arms open single-client **`Gunk Dongle-##`** BLE advertising after `150 ms`.
- **Instant Zero-Reset COM Port Protocol Handoff:** Releasing the COM port from `GunkDongleStudio.exe` or closing a J2534 `PassThruClose()` session immediately returns the ESP32-C6 to `PROTO_IDLE_DETECT` in `< 1 ms` without pressing `RST` or unplugging USB-C—allowing instant back-to-back handoff across Native COBS, SAE J2534, ELM327, Lawicel SLCAN, and SavvyCAN GVRET on the same COM port.
- **3-Second `BOOT` Button (`GPIO9`) Hardware Factory Reset:** Holding the internal ESP32-C6 SuperMini `BOOT` tactile button (`GPIO9`) for `3.0 seconds` (after the `500 ms` boot-arming guard) blinks an unmuted Amber countdown on `GPIO8` & `GPIO15`, wipes autonomous vehicle features (`Comfort Blinkers` & `ACC Start`) to `OFF`, restores factory LEDs and open Bluetooth (`ON`), pulses bright Green, and waits for button release (`GPIO9 == HIGH` for `60 ms`) before rebooting cleanly.
- **Silenced Idle USB Serial:** `[C6-BLE]` diagnostics are gated off in production builds (`GD_BLE_SERIAL_DIAG = 0`) so zero unsolicited serial bytes ever interfere with PC scan tools during protocol auto-detection.

### 2. `GunkDongleStudio.exe` v2.0.0 (3-Page Zero-Dependency Windows Companion)
- **Clean 3-Page Saab ICM2 Dark UI (`PerMonitorV2` DPI Aware):** Renders oversized, garage-legible cockpit typography using Windows 10/11's preinstalled system `Bahnschrift` font (with `Consolas` / `Segoe UI` fallback; zero proprietary font binaries embedded or redistributed).
- **Dual Automatic COM Port Yielding:**
  1. **Cooperative J2534 Preemption (`Local\GunkDongleYieldComPort`):** Whenever `Tech2Win`, `TrionicCANFlasher`, or `GlobalTIS SPS` calls `PassThruOpen()`, `GunkDongleStudio.exe` releases the COM port in `< 25 ms` automatically.
  2. **Smart Unfocus Auto-Yield (`[✓] Auto-Yield COM`):** Automatically frees the COM port when Studio is unfocused or minimized so `SavvyCAN`, `FORScan`, or terminal tools can open the port immediately, and silently reconnects when Studio regains focus.
- **Page 1 (`1. DONGLE LEDS & TOOLS`):** Full 9-parameter custom RGB/PWM LED engine (`Main LED`, `BT Status LED`, 3-way `Main LED BLE Status` incl. stealth `OFF`, `10%–100%` shared brightness, `#RRGGBB` live preview, `Static/Pulsing`, `Blink w/ Comfort`, 8-slot `Protocol LEDs`), standalone Bluetooth controls with BLE ELM327 no-flashing safety notice, and the **200-Frame Bidirectional USB-C Cable Tester** (`32 B .. 1024 B`, `CRC-16` + `CRC-32`, RTT latency & throughput).
- **Page 2 (`2. VEHICLE FEATURES` — `2003–2006 Saab 9-3 ONLY` `[IN DEBUGGING]`):** Experimental `33.3 kbps` I-Bus **Comfort Blinkers** and **ACC Start** configuration for **2003–2006 Saab 9-3** models only. Automatically pauses in `0 ms` whenever USB-C or any diagnostic scan tool is active.
- **Page 3 (`3. DRIVERS & FIRMWARE`):** 1-click 32-bit `WOW6432Node` SAE J2534-1/-2 (`04.04`) driver installer, **Built-In Live 32-Bit J2534 Self-Test (`TEST J2534 DRIVER`)**, zero-dependency C++ ESP32-C6 `.bin` firmware updater (`0x10000` `.app.bin` or `0x00000` `.merged.bin`), and hardware/K-Line development status notes.

---

## Important Safety & Hardware Status Notices

- **Bluetooth = Generic BLE ELM327 Diagnostics ONLY (NO Wireless ECU Flashing):** Phone/tablet Bluetooth (`Gunk Dongle-##`) operates strictly as **Generic BLE ELM327 v1.5 OBD-II diagnostics ONLY** (live telemetry & DTC read/clear). **Do NOT attempt ECU or module flashing over Bluetooth.** Always use a verified USB-C data cable tested with the built-in Cable Tester. Anyone attempting wireless flashing or experimental writes over Bluetooth assumes 100% of the risk; the author / Sanderson Tech LLC is not responsible for bricked modules, interrupted flashes, or vehicle damage.
- **Current Saab Feature Scope (`2003–2006 Saab 9-3 ONLY` — `IN DEBUGGING`):** Autonomous Comfort Blinkers and ACC Start are currently in active debugging for **2003–2006 Saab 9-3 (`33.3 kbps` I-Bus) ONLY** and can be disabled anytime via USB-C or the 3-second `BOOT` button hardware factory reset.
- **K-Line Transceiver Status:** Dual K-Line transceivers (**OBD Pins 7 & 8**) are still in development and are **not functional 100% yet** — do not expect K-Line communication to work until a future firmware update.
