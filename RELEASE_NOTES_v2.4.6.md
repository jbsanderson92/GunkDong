> [!CAUTION]
> **PRE-CAR VERIFICATION BUILD (`v2.4.6-pretest`) — LIVE IN-VEHICLE RE-TESTING STILL REQUIRED**  
> - **Pre-Car Re-Testing Notice:** `v2.4.6-pretest` passed offline disassembly, permanent-bootloader address whitelisting (`verifyNoBootloaderOverlap`), 3-stage stock-first + runtime `B1000` CRC proofs, and **22/22 `--selftest` checks (`EXIT_CODE=0`)**, and **still requires live in-vehicle re-testing** before daily-driver reliance.  
> - **"AS IS" No-Warranty & Automotive Safety Disclaimer:** Software, firmware patches, schematics, and documentation are provided strictly **"AS IS" without warranty of any kind**. Modifying ECU/CIM/TCM/ACC/UEC/REC/BCM firmware or coding, actuating windows/relays, altering exterior lighting/brake strobes, or servicing SRS/Airbag systems carries inherent risk of vehicle immobilization, component damage, or personal injury; users assume all responsibility for off-road/local-law compliance, pinch/visibility safety, regulated `12.5–14.2 V` battery maintainer support, wired USB-C flashing, and saving full EEPROM/flash backups first.  
> - **Dual K-Line Hardware Warning:** Never plug a single-transceiver bridged `Pin 7 + Pin 8` K-Line adapter into Dodge / Plymouth / Chrysler / Mopar vehicles (which carry switched power/SCI on Pin 8); use `GunkDong`'s two isolated K-Line transceivers (`U4` Pin 7 + `U5` Pin 8) for safe universal use.

# Release Notes — `v2.4.6-pretest` (Pre-Car Verification Build)

## 1-Click Direct Downloads (`0` OEM Bytes)
- **ESP32-C6 Dongle Firmware Archive:** [`GunkDong_ESP32C6_Firmware_v2.4.6.zip`](https://github.com/jbsanderson92/GunkDong/releases/download/v2.4.6-pretest/GunkDong_ESP32C6_Firmware_v2.4.6.zip)
- **Windows 10/11 Setup (`Studio` + 32-Bit `J2534` + Tech2Win `D-PDU`):** [`GunkDongleSetup_v2.4.6.exe`](https://github.com/jbsanderson92/GunkDongleStudio/releases/download/v2.4.6-pretest/GunkDongleSetup_v2.4.6.exe)
- **Windows 10/11 Portable Suite:** [`GunkDongleStudio_Portable_v2.4.6.zip`](https://github.com/jbsanderson92/GunkDongleStudio/releases/download/v2.4.6-pretest/GunkDongleStudio_Portable_v2.4.6.zip)
- **ESP32-P4 3.5" DIY Handheld (`app0` + `app1`):** [`GunkDiag_ESP32P4_DIY_v2.4.6.zip`](https://github.com/jbsanderson92/GunkDiag/releases/download/v2.4.6-pretest/GunkDiag_ESP32P4_DIY_v2.4.6.zip)
- **Freedoom `BSD-3-Clause` MicroSD WAD Pack (`app1`):** [`GunkDiag_Freedoom_SD_Pack.zip`](https://github.com/jbsanderson92/GunkDiag/releases/download/v2.4.6-pretest/GunkDiag_Freedoom_SD_Pack.zip)

## Key Highlights Across `GunkDong`, `GunkDongleStudio` & `GunkDiag` (`v2.4.6-pretest`)
1. **5-Layer Mid-Flash Cable-Pull & Power-Loss Recovery:** (1) OBD-powered `GunkDong` autonomous `$3E` (`TesterPresent`) session-hold on USB disconnect/PC crash while dropping partial COBS/CRC32 frames; (2) `.wal` Write-Ahead Resume Journal on PC & Handheld SD; (3) Permanent Primary Bootloader Whitelist (`verifyNoBootloaderOverlap` protecting `0x0FC000..0x0FFFFF` `CIM`, `0x0000..0x28FF` `REC`/`UEC`, `0x000000..0x00FFFF` `TCM`, `PPAGE 0x3F` `ACC`, with `02_MOD749` strictly in volatile SRAM); (4) Wired USB-C Flash Lock (BLE blocked for flashing); (5) 3-Stage Stock-First + Runtime `B1000` CRCs + `$A2 == 0xE2 0x00` + `1,500 ms` post-flash `U2105..U2145` sweep.
2. **Complete `2003–2006` Saab 9-3 Zero-DTC Gunk Module Suite & `<1s` `$3B F7` `Extra Factory Gunk`:**
   - **`03_CIM` (`12842079AA`):** Default-ON Unplugged-SCL 1st-insert unlock (`0%` idle solenoid duty & 33 SCL DTCs masked); pickable `MAUTO` wheel shifters on `0x381` with `M`-gate `0x290` mute; held-level `0x380` Fog/Cruise `Sport` & `Winter` mode; `3x–5x` comfort blinkers; `5-ISK` (`32-bit IDE + 48-bit ISK`) multi-car key pairing via `ISK_VAULT` (stock `93LC66A` & `Key #1` untouched); toggleable `No-ICM` delete.
   - **`16_ACC` (`12758248CA`):** 2-stage coolant-driven `ACC Start` in `°F/°C` overriding stock ambient curves at `>900 RPM` + `VBAT>=12V` (cold-start climate/fan/airflow/SRS-aware seats → `70–200°F` / `20–95°C` `$23A3` coolant trigger → warmup climate + `10–100%` anti-pinch `CPID 0x01` window roll-down with dual `02 AE 00` release + physical faceplate touch-to-cancel).
   - **`05_REC` (`12772126AE`) & `04_UEC` (`12783250BE`):** `3x` CHMSL/`ESS` brake strobe, `<28 mph` cornering fogs, 3-mode Smart LED (`Halogen Stock` • `Smart LED` • `Full LED`), RMS & DRL/night bulb-savers.
   - **`02_TCM` (`55560820AA` / `55560822AA`):** `64 KB` CAL-only (`0x070000..0x07FFFF`) editor, `OEM+` presets, rigid 360° 3D surface, and `$AE` adaptation reset.
3. **`1998–2011` Diagnostics, MY-Filtered `BCM & Doors` & `SDM` (`0x250`) Airbag `Ohms`:** 18-ECU Dual-CAN + isolated `U4` Pin 7 / `U5` Saab Pin 8 `5-baud KW82`/`KWP2000` coverage, MY-filtered `BCM & Doors` (`0x242` + `0x243/0x248/0x24A/0x24B`), live `SDM` (`0x250`) squib `Ohms` + `B0051`-gated non-crash SRS clear, 5 synced cockpit themes, and dual-partition `GunkDiag` (`app0` DIY + `app1` `Freedoom`/`OpenLara`/`CubeBoy`/`Gunk City 3D`).

---

*Independent aftermarket diagnostic and research project compatible with 1998–2011 Saab vehicles. Not affiliated with, sponsored by, or endorsed by Saab AB, Scania CV AB, Hedin Parts & Logistics, or General Motors.*
| [Support 3AM Workbench Projects via PayPal](https://www.paypal.com/donate/?business=KK8LANY5RT7ZC&no_recurring=0&item_name=to+support+more+3AM+projects&currency_code=USD)
