# Gunk Dongle™ & Gunk Dongle Studio™ — Release Notes (`v2.0.1` — *"Bandaid Update"*)

**Release Date:** December 2026  
**Patch Codename:** **"Bandaid Update"**  
**Author:** John Benjamin Sanderson / Sanderson Tech LLC  
**License:** [`PolyForm Noncommercial License 1.0.0`](https://polyformproject.org/licenses/noncommercial/1.0.0/) (Firmware & Software) / `CC BY-NC-SA 4.0` (Hardware Pinout & Schematics)

> [!CAUTION]
> **Do Not Flash ECUs Yet — Diagnostics / Bench Release (`v2.0.1 SAFETY NOTE`)**  
> **`v2.0.1 SAFETY NOTE: Do NOT use for ECU flashing until live in-car J2534 stress testing is completed.`**  
> Treat `v2.0.1` strictly as a **diagnostics, telemetry, and bench/in-car validation release** while full J2534 error-path and multi-frame stress testing are being road-tested.

- **Hardware & ESP32-C6 Firmware Repo:** [`https://github.com/jbsanderson92/GunkDong`](https://github.com/jbsanderson92/GunkDong)
  - Direct `.bin` Firmware Downloads: `firmware/bin/GunkDongle_v2.0.1_Update.bin` (`0x10000` app update, preserves saved NVS settings) & `firmware/bin/GunkDongle_v2.0.1_FullFlash_0x0.bin` (`0x00000` 4 MB blank-board factory flash)
- **Windows Companion App & 32-Bit J2534 Driver Repo:** [`https://github.com/jbsanderson92/GunkDongleStudio`](https://github.com/jbsanderson92/GunkDongleStudio)

---

## What's Fixed in `v2.0.1` (*"Bandaid Update"*)

### 1. Truthful CAN & ISO 15765 (`ISO-TP`) TX Error Propagation (ESP32-C6 Firmware)
- **Real Hardware CAN ACK & Controller Status Verification (`gunkdong_twai.*`):**
  - Raw CAN TX (`gunkdong_twai_tx_ex`) now waits for actual TWAI hardware transmission completion (`TI` ACK interrupt) while monitoring `twai_node_get_info` for `TWAI_ERROR_BUS_OFF` and `TWAI_ERROR_PASSIVE` (unacknowledged retries with 0 bus ACKs).
  - Whenever a frame is unacknowledged on the bus, times out, or hits Bus-Off, the stalled TWAI TX buffer is aborted and recovered cleanly in `< 1 ms` and a real error code (`ERR_TIMEOUT` `0x09` or `ERR_FAILED` `0x07` / `GD_STATUS_ERR_CAN_TX` / `GD_STATUS_ERR_BUS_OFF`) is returned to the host—never faking `OK` on an open bench bus.
- **Strict ISO 15765-2 (`ISO-TP`) Single-Frame & Multi-Frame Verification (`gunkdong_isotp.*`, `gunkdong_j2534.cpp`):**
  - Single-Frame (`<= 7` B) succeeds **only** if `TWAI` confirms a real CAN bus ACK within timeout.
  - Multi-Frame (`> 7` B) verifies First Frame (`0x10 ...`) CAN ACK, enforces strict `N_Bs = 1000 ms` waiting for ECU `0x30` Clear-To-Send Flow Control (respecting `0x31` `FC.WAIT` up to max wait count and aborting immediately on `0x32` `FC.OVFLW`), and aborts immediately if **any** Consecutive Frame (`0x2N`) loses CAN ACK—returning `ERR_TIMEOUT` (`0x09`) or `ERR_FAILED` (`0x07`) with `*pNumMsgs = 0`.
- **100% Binary Wire Compatibility Preserved:** `gunkdong_cobs_proto.h` struct sizes, field offsets, and opcode values are completely unchanged (`0` binary diff with the ESP32-P4 handheld).

### 2. Eliminated Hardcoded `12.6 V` (`12600 mV`) Fallback Lies
- Removed the hardcoded `12600 mV` (`12.6 V`) desk fallback from J2534 `READ_VBATT` and tightened the live CAN battery telemetry freshness window to **`1500 ms`**.
- When `PIN_VBAT_ADC` (`GPIO0`) reads below `VBAT_ADC_MIN_VALID_MV` (USB desk power or unpopulated `100k/22k` divider) and no live CAN battery frame has arrived within `1500 ms`, `READ_VBATT`, `gunkdong_peek_vbat_mv()`, `HELLO_INFO`, `HEARTBEAT_STATUS`, and ELM327 `ATRV` now report **`0 mV` (`0.0 V`)** honestly.

### 3. BLE Security Hardening (Zero Impact on P4 Handheld or Car Scanner)
- **Authenticated Binary COBS over BLE (`ROLE_COBS` on `6E400001-...`):**
  - Enforces real `s_bound_host_id` verification persisted in `"gd_ble"` NVS.
  - Physical USB-C (`GD_COBS_SINK_USB`) is always trusted and updates/saves `s_bound_host_id` on `HELLO_INFO`.
  - Wireless BLE COBS authorizes **only** when `host_bind_id == s_bound_host_id` (`!= 0`), **or** during a **60-second BLE Pairing Window** (`< 60 s` after power-up or for `60 s` after a short `< 400 ms` tap of `BOOT` `GPIO9`) when unbound (`s_bound_host_id == 0`).
  - Unauthorized BLE COBS peers are restricted strictly to `HELLO` / auth handshakes; all raw CAN TX, ISO-TP TX, 12V SW-CAN HVWU, NVS writes, autonomous writes, and BLKX commands are dropped and rejected (`GD_DETAIL_BIND_REQUIRED`).
- **Sandboxed Generic BLE ELM327 (`ROLE_ELM` on `0xFFF0` / `0xFFE0`):**
  - Wireless phone ELM327 sessions now block 12V SW-CAN HVWU and block SW-CAN / I-Bus (`33.3 kbps`) frame injection.
  - Whitelists standard OBD-II diagnostic CAN IDs only (`0x7DF` and `0x7E0..0x7E7`, or 29-bit `0x18DB33F1` / `0x18DAxxF1`) and blocks UDS programming/security/routine/write SIDs (`0x27`, `0x2E`, `0x31`, `0x34`, `0x35`, `0x36`, `0x37`, `0x3D`, and `0x3E80` tester-lock) with `"ACCESS DENIED (USB ONLY)\r>"`—keeping live OBD-II PIDs and DTC read/clear working in *Car Scanner* and *Torque* while blocking wireless CAN spoofing or ECU writes.
- **5-Minute Parked Car BLE Auto-Sleep:**
  - After `5 minutes` (`300,000 ms`) of dead-silent CAN bus with no active BLE client, BLE advertising pauses automatically to eliminate parked wireless exposure and battery drain, resuming immediately upon any CAN bus wake activity or a short `BOOT` (`GPIO9`) button tap.

### 4. `GunkDongleJ2534.dll` & `GunkDongleStudio.exe` (`v2.0.1`) Fixes
- **Strict COBS & J2534 RPC Sequence Verification:** Flushes stale RX bytes before every request, attaches monotonically incrementing `seq`, and verifies `rx_seq == expected_seq` (and expected reply opcode), silently discarding late/stale packets until the matching sequence arrives or deadline expires.
- **Real `PassThruWriteMsgs` Error & `pNumMsgs` Reporting:** Sets `*pNumMsgs` strictly to the count of messages confirmed ACKed/completed by the ESP32-C6 and populates descriptive `PassThruGetLastError()` strings on CAN no-ACK or ISO-TP `0x30` Flow Control timeout.
- **Removed `COM1..COM64` Blind Serial Probing:** Both `GunkDongleJ2534.dll` and `GunkDongleStudio.exe` now enumerate present serial ports strictly via Windows SetupAPI (`SetupDiGetClassDevs` + `SPDRP_HARDWAREID`) and USB Registry matching **`VID_303A` only**, returning `ERR_DEVICE_NOT_CONNECTED` (`0x08`) immediately without touching non-Espressif COM ports.
- **Disabled Unfinished K-Line (`ISO9141` / `ISO14230`) in J2534:** Sets `ISO9141 = 0` and `ISO14230 = 0` in `WOW6432Node\PassThruSupport.04.04\Gunk Dongle` and returns `ERR_INVALID_PROTOCOL_ID` (`0x03`) in `PassThruConnect` (`"K-Line (ISO9141/ISO14230) is disabled in v2.0.1 firmware"`).
- **Honest Bench vs. Live Vehicle Page 3 J2534 Self-Test:** `GunkDongleJ2534Probe32.exe` now transmits a live `0x7DF` (`02 01 00`) 500 kbps CAN probe and reads real `READ_VBATT`:
  - **On Desk (`0.00 V`, no CAN peer):** Reports `DRIVER & USB RPC: PASS  |  VEHICLE BUS: NOT CONNECTED (0.00 V, CAN TX correctly reported NO-ACK / ERR_TIMEOUT)`.
  - **On Powered 500 kbps Vehicle Bus (`VBAT >= 11.0 V` & `0x7DF` ACKed):** Reports `FULL PASS — DRIVER, VBAT (XX.XX V) & LIVE 500 KBPS CAN ACK VERIFIED`.

### 5. Clarified DIY Hardware Build Rules
1. **Mandatory Schottky Diode OR-ing (`1N5819` / `SS14`) on `5V` Buck Output** (cathode toward ESP32-C6 SuperMini `5V` pad, in addition to or replacing the top-right buck cutoff switch) so simultaneous Car `+12 V` + Laptop USB-C (`Tech2Win` / `J2534`) cannot backfeed either way even if a switch isn't flipped.
2. **Mandatory Removal of `R2` (`120 Ω` SMD resistor labeled `121`)** at the bottom of blue `SN65HVD230` (`VP230`) breakout boards *(note: the early prototype open-case photo showed `R2` prior to removal, whereas `R1` `103` `10 kΩ` slope control stays populated)*.
3. **Populate `100k / 22k` `VBAT` Divider (`OBD Pin 16 -> GPIO0`)** if using J2534 `READ_VBATT` voltage interlocks (`0.00 V` is reported honestly if unpopulated).
