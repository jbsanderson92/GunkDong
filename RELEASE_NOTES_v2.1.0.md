# Gunk Dongle Suite v2.1.0 — "Even Bigger Bandaid Update"

**Release Date:** December 2026  
**Update Codename:** **"Even Bigger Bandaid Update"**  
**Author & Copyright:** Copyright (c) 2026 John Benjamin Sanderson / Sanderson Tech LLC  
**License:** [`PolyForm Noncommercial License 1.0.0`](LICENSE.md) (`CC BY-NC-SA 4.0` for hardware schematics & pinouts)

> [!CAUTION]
> **Do Not Flash ECUs Yet — Diagnostics & Tech2Win Bench/In-Car Validation Release (`v2.1.0 SAFETY NOTE`)**  
> **`v2.1.0 SAFETY NOTE: Do NOT use for ECU flashing until live in-car Tech2Win / J2534 stress testing is completed.`**  
> Use `v2.1.0` (*"Even Bigger Bandaid Update"*) for **GM Tech2Win & SAE J2534 diagnostics, module identification, live data, DTC read/clear, and bench/in-car bus validation** while full multi-hour programming stress testing continues.

- **ESP32-C6 Hardware & Firmware (`v2.1.0`):** [`https://github.com/jbsanderson92/GunkDong`](https://github.com/jbsanderson92/GunkDong)
  - Direct `.bin` Firmware Downloads: `firmware/bin/GunkDongle_v2.1.0_Update.bin` (`0x10000` app update, preserves NVS settings) & `firmware/bin/GunkDongle_v2.1.0_FullFlash_0x0.bin` (`0x00000` 4 MB blank-board factory image)
- **Windows Companion App, Commercial Setup, 32-Bit J2534 & Native ISO 22900-2 D-PDU Driver:** [`https://github.com/jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)

---

## Patch Notes — What the "Even Bigger Bandaid Update" (`v2.1.0`) Added

### 1. Native 32-Bit GM Tech2Win MVCI D-PDU Driver (`GunkDongleDPDU.dll` — ISO 22900-2 v2.2.0)
- **100% Original Sanderson Tech LLC 32-Bit D-PDU API Driver:**
  - Authored from scratch as a standalone zero-dependency **32-bit (`i686`) static Win32 DLL** exporting all **29 undecorated `__stdcall` ISO 22900-2 v2.2.0** entry points (`HwName = "GunkDongle"`, `VendorName = "Sanderson Tech LLC"`, `PDUApiSwName = "GunkDongleDPDU"`).
  - Enumerates directly inside GM Tech2Win's *"Select Vehicle Communication Interface"* dialog as **`Gunk_Dongle`** (`0x8063 AVAIL`) and survives repeated `LoadLibrary -> PDUConstruct -> PDUGetModuleIds -> PDUDestruct -> FreeLibrary` probe cycles cleanly.
  - Resolves all **88 ISO 22900-2 `PDUGetObjectId` shortnames** (59 `CP_*` ComParams, 9 BusTypes, 11 Protocols, 6 PinTypes, and 3 IoCtls including `PDU_IOCTL_READ_VBATT`, `START_MSG_FILTER`, and `CLEAR_MSG_FILTER`) with distinct working/active ComParam buffers and `TempParamUpdate` auto-restore.
- **Concurrent 6-CLL GMLAN Engine (`HS-CAN` + `SW-CAN` + Virtual `MS-CAN`):**
  - Shares physical raw J2534 channels across diagnostic (`ISO_15765_3_on_ISO_15765_2` / `ISO_15031_5_on_ISO_15765_4`) and raw (`ISO_11898_RAW`) logical links simultaneously:
    - **`HS-CAN` (OBD Pins 6/14):** `500 kbps` P-Bus with software `PASS`/`BLOCK` CAN ID filtering.
    - **`SW-CAN` (OBD Pin 1, `SAE_J2411_SWCAN`):** `33.333 kbps` / `83.333 kbps` (`SW_CAN_PS 0x8008`) with automatic `0x100` `DLC=0` **`12 V` High-Voltage Wakeup (`CP_SwCan_HighVoltage == 1` -> `SW_CAN_HV_TX 0x0400`)**.
    - **Virtual `MS-CAN` (OBD Pins 3/11):** Gracefully absorbs `0x030B` MS-CAN link creation as a virtual link so GM Tech2Win's 3-bus Saab NG 9-3 (`2003–2014`) vehicle setup succeeds seamlessly on 2-CAN hardware.
  - Full software **ISO 15765-2 (`ISO-TP`)** SF/FF/FC/CF segmentation and multi-frame reassembly, dynamic `PDUSetUniqueRespIdTable` mailbox rebuilds (`80+` per session), lowest-index `AcceptanceId` matching, and `0x08` 4-byte TX confirmation items.

### 2. Commercial Windows Installer (`GunkDongleSetup_v2.1.0.exe`), Single-Instance Guard & Win32 Polish
- **One-Click Windows Suite Setup (`/install`, `/uninstall`, and Page 3 Installer):**
  - Installs `GunkDongleStudio.exe` into **`C:\Program Files (x86)\Sanderson Tech\Gunk Dongle Studio\`**, creates **Start Menu** and **Desktop** shortcuts, links J2534 `ConfigApplication`, and registers in Windows *Installed Apps* (`Add/Remove Programs`).
  - Extracts 32-bit `GunkDongleJ2534.dll`, 32-bit `GunkDongleDPDU.dll`, `GunkDongleJ2534Probe32.exe`, `gunk_pdu_root.xml` (`43` chars — well below Tech2Win's `129`-char `Root File` limit), and `gunkdongle.ini` into **`C:\ProgramData\GunkDongle\`**.
  - Automatically backs up any existing GM MDI `HKLM\SOFTWARE\WOW6432Node\D-PDU API\Root File` registry entry before registration and restores it cleanly on `/uninstall`.
- **Desktop UX Upgrades:**
  - **Single-Instance Wake-Up Guard (`Local\SandersonTech_GunkDongleStudio_SingleInstance`):** Launching Studio a second time restores and focuses the running window (including from minimized or system tray) and exits cleanly without touching COM ports.
  - Added **Minimize-to-Tray**, **Per-Monitor High-DPI V2** scaling manifest, dark DWM titlebar, multi-size embedded `.ico`, `VS_VERSION_INFO` (`2.1.0.0`), and live `WM_DEVICECHANGE` USB hotplug COM refresh.

### 3. Zero-Loss Async J2534 RX Demuxer (`0xE5`) & Multi-Channel GMLAN (`GunkDongleJ2534.dll` + C6 Firmware)
- Upgraded the ESP32-C6 ↔ 32-bit J2534 binary transport with an **asynchronous RX event stream (`J2534_EVT_RX_MSG = 0xE5`)** demuxed under `CRITICAL_SECTION` into per-channel 256-frame RX ring buffers (`+ 4,128 B` ISO-TP assembly buffer) for `< 0.1 ms` non-blocking `PassThruReadMsgs` and filter configuration.
- Supports concurrent raw `CAN` (`500 kbps`) + `SW_CAN_PS` (`0x8008`, `33.3 / 83.3 kbps`), `CAN_ID_BOTH`, strict `LOOPBACK = 0`, `SW_CAN_HS` / `SW_CAN_NS`, `DLC = 0` (`DataSize == 4`) `12 V` HV Wakeup frames, and clean `ERR_NOT_SUPPORTED` rejection on `MS-CAN` (`0x030B`).

### 4. Hardware-Aware Dual K-Line (`OBD Pin 7` + `Saab Pin 8` Auto-Switching & `KW82` @ `8192` Baud)
- **Dual `TLIN1027DRQ1` Transceiver Routing (`K1` Pin 7 + `K2` Saab Pin 8):**
  - Independent enable & RX routing for **OBD Pin 7 (`K1` — `GPIO17` RX / `GPIO1` EN)** and **Saab OBD Pin 8 (`K2` — `GPIO7` RX / `GPIO6` EN)** with live TX→RX echo hardware presence detection (cleanly reporting `"K-Line transceiver not populated"` on CAN-only builds).
  - Pre-configured out of the box with **`FastInitPins = 24:8 28:8 70:8`** in `C:\ProgramData\GunkDongle\gunkdongle.ini`, switching `J1962_PINS` automatically to **Pin 8 (`0x0800`)** when Tech2Win targets OG 9-3 / OG 9-5 `ABS/TC/ESP` (`0x28`), `AHL` Xenon Headlamp Leveling (`0x70`), or `0x24`, and back to **Pin 7 (`0x0700`)** for Engine, `DICE`, `TWICE`, `SID`, `ACC`, `MIU`, and `SRS`.
  - Page 3 includes instant K-Line routing presets (`Dual K-Line Auto-Switch` default, `Bridged Pins 7+8 OBD Cable`, `CAN-Only Build`, and `Custom Pin Map & FastInitPins` + `dpdu_debug.log` viewer).
- **KWP2000 Fast Init, `0x55` Auto-Baud 5-Baud Init & Tag-2 Gate:**
  - Supports configurable `TIDLE` (`1 ms`), `TINIL` (`25 ms`), and `TWUP` (`50 ms`) Fast Init plus `ISO 9141-2` / `KW81` / `KW82` 5-Baud Init with microsecond `0x55` sync-byte pulse measurement snapping accurately to **`8192` baud** (Saab OG 9-3 / OG 9-5 SRS `KW82`), `9600`, and `10400` baud (exposed via J2534 `GET_CONFIG(DATA_RATE)` and D-PDU `CP_Baudrate`).
  - Implements Tech2Win Tag-2 internal `TesterPresent` 0-byte `RESULT` completion rules so K-Line keep-alive polling never stalls the worker queue.

### 5. Official Capless `GPIO0` `220 kΩ / 15 kΩ` Hardware VBAT Standard (`15.667x`, Honest `0 mV` Bench Readout)
- **Standardized `GPIO0` (`ADC1_CH0`) Divider & NVS Calibration:**
  - Standardized `PIN_VBAT_ADC` on **`GPIO0`** (left-edge pad `0` on ESP32-C6 SuperMini) using a capless **`220 kΩ` top (`+12 V` OBD Pin 16 -> `GPIO0`) + `15 kΩ` bottom (`GPIO0` -> `GND`)** divider (`vbat_ratio_milli = 15667`, `vbat_diode_offset_mv = 0..600 mV` persisted in NVS).
  - Auto-selects `GPIO0` ADC attenuation (`>= 15000 -> ADC_2_5db`, `10000..14999 -> ADC_6db`, `< 10000 -> ADC_11db`), runs 1 dummy pre-charge read + 32 rapid samples (`100 µs` apart, sorted middle-24 average), rejects floating unpopulated or `3.3 V`-strapped prototype pads via internal pull-down impedance & rail checks, and reports honest **`0 mV`** on an unpowered USB bench with **no fake `12.6 V` fallback**.
- **Page 3 `GPIO0` VBAT Divider Preset Selector:**
  - Added 1-click NVS calibration presets in `GunkDongleStudio.exe` for `220k/15k [15.67x Official Default]`, `220k/18k [13.22x]`, `220k/10k [23.00x]`, `200k/10k [21.00x]`, `150k/10k [16.00x]`, `100k/10k [11.00x]`, `100k/22k [5.55x Legacy]`, and `Custom R1/R2` + `Diode Offset mV`.
