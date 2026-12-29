> [!CAUTION]
> **PRE-CAR VERIFICATION BUILD (v2.4.6) — LIVE IN-VEHICLE RE-TESTING STILL REQUIRED**  
> While offline Ghidra disassembly, hard bootloader-address whitelisting (`verifyNoBootloaderOverlap`), 3-stage Stock-First CRC verification, and automated bench `--selftest` (`14/14` suites) have passed, **live in-vehicle re-testing is still pending** before daily-driver reliance. Always connect a **`12.5–14.2 V` regulated battery maintainer**, use a **verified wired USB-C data cable** (Bluetooth flashing is hard-blocked), and save full **`93LC66A` / ECU backups** before flashing any vehicle module.

# Clean-Room Engineering, Wired USB-C Flashing Lock & Safety Architecture (`GunkDong` v2.4.6)

## 1. Zero Autonomous Bus Spoofing & Diagnostic Coexistence
- **Zero Autonomous Bus Spoofing:** Autonomous dongle CAN frame injection (`ACC Start`, `Comfort Blinkers`, `Warmup Windows`) is disabled by default so `GunkDong` operates strictly as a deterministic dual-CAN (`500 kbps` P-Bus + `33.333 / 83.333 kbps` SW-CAN I-Bus with `12 V` HVWU) and Dual K-Line (`OBD Pin 7` + `Saab Pin 8`) diagnostic interface.
- **Wired USB-C Flashing Lock:** All ECU/module flashing in `GunkDongleStudio` and `GunkDiag` requires a wired USB-C connection (`VID_303A`) protected by COBS framing + IEEE `CRC-32` chunk verification, hard bootloader-address whitelists (`verifyNoBootloaderOverlap`), and 3-stage Stock-First CRCs + hardware GMLAN `$A2 == 0xE2 0x00` verification. Bluetooth (`BLE`) is strictly limited to live gauges, diagnostics, and `<1s` `$3B F7` option toggles.

## 2. Electrical & Hardware Protection Rules
1. **Schottky Diode OR-ing (`1N5819` / `SS14`):** Place a `1N5819` or `SS14` Schottky diode in series on the `5V` buck output (cathode toward the ESP32-C6 `5V` pad) so simultaneous Car `+12 V` + USB-C VBUS never backfeed.
2. **Remove `120 Ω` Termination (`R2` / `121`) on P-Bus `VP230` Breakouts:** The vehicle's P-Bus is already terminated at `60 Ω`; remove any extra `120 Ω` terminator on DIY transceiver breakouts.
3. **Capless `GPIO0` `220 kΩ / 15 kΩ` `VBAT` Sense:** Wire `220 kΩ` (`+12V_PROT` -> `GPIO0`) and `15 kΩ` (`GPIO0` -> `GND`). **Never connect `+12 V` to the underside `B+/B-` LiPo charger pads.**

## 3. Clean-Room Guarantee
Zero OEM `.gbf`, `.utl`, `.ssa`, `tech2.bin`, `eprom.bin`, `rfile000.000`, OEM `.dll`/`.jar` files, or raw `$27` lookup tables are stored in this repository.

---

*Independent aftermarket diagnostic project compatible with 1998–2011 Saab vehicles. Not affiliated with, sponsored by, or endorsed by Saab AB, Scania CV AB, Hedin Parts & Logistics, or General Motors.*
