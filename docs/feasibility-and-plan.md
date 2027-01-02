# Feasibility Investigation & Implementation Plan

> Historical design notes for the original Unix socket bridge. The host now uses Moonraker for printer communication.

## Feasibility Verdict

**Feasible — recommended path confirmed.** A broken `ANT2` MHF Wi-Fi antenna connector only disables RF; the **ESP32-S3R8**, **CH340K USB-to-UART bridge**, **GC9A01 display**, **CST816S touch**, **LIS2DW12 IMU**, and **5 V power stages** are independent of Wi-Fi.

With **custom wired-serial firmware** on the KNOMI V2 and a **standalone host daemon** reading Klipper's local Unix socket (`-a /tmp/klippy_uds`), the display works with **Wi-Fi unavailable** and **Moonraker stopped**, with zero risk to Klipper's motion loop during unplug/replug or display reboots.

---

## Architecture Comparison

| Approach | What It Requires | Unplug / Display Reboot During Print | K1 Max Fit & Maintenance | Verdict |
|---|---|---|---|---|
| **1. Standalone host service** (Unix socket → USB serial) | Small daemon on Linux host reading `-a /tmp/klippy_uds` (`0x03`-framed JSON), writing framed telemetry to `CH340K` serial port (`dtr=False, rts=False`, `-hupcl`). No `printer.cfg` edits, no Klipper edits, no Moonraker dependency. | **Safe.** In Creality's `webhooks.py`, an unresponsive client is dropped after 5 s (`ServerSocket.stats()`) and closed cleanly. USB disconnect only affects the daemon's serial fd; the print continues uninterrupted. | Runs alongside `S55klipper_service` via `/etc/init.d/` (BusyBox/Buildroot). Survives Moonraker being stopped. Reconnects cleanly across USB replug and Klipper restarts. | **Recommended** |
| **2. In-process Klipper extra** (`klippy/extras/...`) | Python module loaded from `printer.cfg` running inside Klipper's single-threaded reactor/event loop; opens serial port directly (must be non-blocking or threaded) and must be re-applied across firmware upgrades. | **Higher risk.** Any unhandled exception or blocking serial write inside Klipper's reactor can cause timer delays, `Timer too close`, or MCU shutdown. Creality's `webhooks.py` triggers `invoke_shutdown` on internal `WebRequest` exceptions. | Fragile on K1 Max firmware updates; requires modifying `printer.cfg` and `klippy/extras/`. | Not recommended for v1 |
| **3. Native Klipper MCU integration** | Upstream Klipper has **no official ESP32/ESP32-S3 MCU target** (FreeRTOS scheduling overhead conflicts with deterministic step timing). Would require an experimental third-party port, secondary `[mcu]` entry in `printer.cfg`, and custom MCU display commands. | **Unsafe.** Standard Klipper shuts down the **entire printer** (`Lost communication with MCU`) whenever any configured `[mcu]` disconnects or reboots. | Disqualified by unplug-safety requirement. | **Rejected** |

### Creality K1 Max Klipper Fork Audit

Inspected `CrealityOfficial/K1_Series_Klipper` (`main` @ `e09f36e6ada60e5467b0bef731a96263b5d8095b`, 2025-12-13):

- **Unix socket API:** `klippy/klippy.py` accepts `-a / --api-server`. `klippy/webhooks.py` uses standard `0x03` (ETX)-delimited JSON with `objects/list`, `objects/query`, `objects/subscribe` (`SUBSCRIPTION_REFRESH_TIME = 0.25` s), `info`, `list_endpoints`, plus Creality's `shakehands`.
- **Disconnect safety:** `ServerSocket.stats()` in `webhooks.py` drops unresponsive clients after 5 ticks without aborting the print. **Keep requests strictly read-only** (`info`, `objects/list`, `objects/subscribe`, `objects/query`), because an internal handler exception in `_process_request` calls `invoke_shutdown`.
- **K1 Max config (`config/K1_MAX_CR4CU220812S12/printer.cfg`):** Includes `[virtual_sdcard]`, `[display_status]`, `[extruder]`, `[heater_bed]`, `[adxl345]`, and `[printer]` with `max_accel: 20000` and **`max_accel_to_decel: 20000`** (pre-March 2024 Klipper — no `minimum_cruise_ratio`).
- **Host OS:** Buildroot/BusyBox on an **Ingenic X2000 (MIPS)** SoC with SysV-style init (`/etc/init.d/S55klipper_service`, typically passing `-a /tmp/klippy_uds`). Verify live socket path, Python 3 version, and `ch341` USB-serial driver via read-only SSH before implementation.

---

## 1. Verified Hardware Path (KNOMI V2)

Verified against `KNOMI2/Hardware/BIGTREETECH Knomi V2.0-SCH.pdf`, `KNOMI2/Hardware/BIGTREETECH knomi v2.0-TOP.pdf`, and `src/pinout_knomi_v2.h` in `bigtreetech/KNOMI`:

- **Schematic revision:** Title `Knomi v2.0`, Document `ESP32`, **Rev `V2.2`** (2023-10-23). Visually verify PCB silkscreen on your unit.
- **MCU & memory:**
  - `U1`: **`ESP32-S3R8`** (QFN-56, **8 MB octal PSRAM**, no internal flash)
  - `U7`: **`GD25Q128E`** (SOP-8, **16 MB external SPI flash**, `VDD_SPI`)
  - `Y1`: `TSX-2016 Q22FA1280033240M` (40 MHz crystal)
  - `ANT2`: MHF coaxial RF connector (damaged Wi-Fi antenna port; isolated from USB/display logic)
- **USB-to-UART bridge (NOT native USB):**
  - `U4`: 16-pin USB-C receptacle with **5.1 kΩ CC1/CC2 pull-downs** (`R47`, `R48`) and `ED1` (`AZ5825-01F`) ESD diode on `VBUS`.
  - `U5`: **WCH `CH340K`** (ESOP-10, internal 12 MHz clock, powered from `VDD33`, built-in I/O reverse-current protection). Expected USB ID: VID `0x1A86`, PID `0x7523` (or `0x7522` on some CH340 variants).
  - Native ESP32-S3 USB pins (`GPIO19`/`GPIO20`) are assigned to the LCD (`WRX/RS` and `LCD-CS`), so native USB is unavailable.
  - `CH340K` `TXD` (pin 8) → `U0RXD` (`U1` pin 50); `CH340K` `RXD` (pin 9) → `U0TXD` (`U1` pin 49).
- **Boot / reset behavior:**
  - `K1` (`SW-4 BOOT0`) pulls `GPIO0` low (`R16` NC; relies on internal pull-up). **No physical RESET button** is fitted.
  - `CHIP_PU` uses an RC delay (`R10` 10 kΩ, `C22` 1 µF) plus **`U16` (`EMH4T2R` dual-NPN)** driven by `CH340K` `DTR#` and `RTS#` for auto-download.
  - **Host serial rule:** Open with `dtr=False`, `rts=False`, and disable hangup-on-close (`stty -hupcl` / `termios`) so opening/closing the port or restarting the daemon does not reset the ESP32-S3 into download mode.

### Display, Touch & Sensor Pinout

| Signal | ESP32-S3 GPIO | Schematic Net / Part | Notes |
|---|---|---|---|
| `GC9A01_MOSI` | `GPIO14` | `LCD-SDA` → `U3` pin 20 | SPI write @ 80 MHz in `tft_setup.h` |
| `GC9A01_SCLK` | `GPIO18` | `LCD-CLK` → `U3` pin 18 | SPI clock |
| `GC9A01_CS` | `GPIO20` | `LCD-CS` → `U3` pin 17 | Active low |
| `GC9A01_DC` | `GPIO19` | `WRX/RS` → `U3` pin 21 | Data/command |
| `GC9A01_RST` | `GPIO21` | `Screen-rst` → `U3` pin 16 | Hardware reset |
| `GC9A01_MISO` | `GPIO13` | `LCD-SDO` → `U3` pin 19 | Wired on PCB, commented out in firmware (write-only SPI) |
| `LCD_BL` | `GPIO12` | `Backlight` → **`U13` `AW9364` `EN`** | **Single-wire 16-step pulse dimmer, NOT standard PWM.** (`lvgl_hal.cpp` misspells it `aw9346`.) `U14` (`XC6206P302MR`) supplies 3.0 V (`VDD30`) to `LEDA2`. |
| `I2C0_SCL` / `SDA` | `GPIO1` / `GPIO2` | `SCL0` / `SDA0` (`R23`/`R24` 4.7 kΩ) | Shared by `CST816S`, `U9` `LIS2DW12` (`0x19`), and `U6` (`MX1_25_4P_WS`) |
| `CST816S_IRQ` / `RST` | `GPIO17` / `GPIO16` | `TP_INT` / `TP_RST` | Touch controller on `U3` (`LH128R-IC15-TP`) FPC |

### Power Arrangement (`USB-C` + `P2`)

- `P2` (`MX1_25_2P_WS`): labeled **`INPUT: 2.5V–5.5V`**. **Strictly 5 V DC** — applying 12 V or 24 V will damage `D1` (`SMF6.5A` TVS), the 2 A fuse, and/or `U2` (`PW2052` buck).
- **Dual Schottky diode OR-ing in Rev V2.2 schematic:**
  - `P2` pin 1 → `2A FUSE` → `VIN` (protected by `D1` `SMF6.5A`) → **`V1` (`DSS24` Schottky)** → `Buck_IN`
  - USB-C `VBUS` (protected by `ED1` `AZ5825-01F`) → **`V2` (`DSS24` Schottky)** → `Buck_IN`
  - `U2` (`PW2052`, `L3` 2.2 µH, `R8` 453 kΩ / `R12` 100 kΩ) generates `VDD33` (~3.32 V).
- **Combining both:** The Schottky diodes block direct source-to-source backfeed on Rev V2.2 (aside from small reverse leakage current). `GND` is shared between `P2` and USB-C, so watch for ground loops if powered from separate PSUs. Use **USB-C only** for bench tests; verify `V1`/`V2` orientation and absence of reverse feed on your PCB before combining both.

### USB Enumeration Commands

> **Verified on target KNOMI V2 (Windows bench):**
> - **USB bridge:** `USB-SERIAL CH340K` — **VID `0x1A86`, PID `0x7522`** (confirm `1a86:7522` driver binding on the K1 Max `ch341` kernel module during host verification).
> - **Silicon (`esptool flash-id`):** `ESP32-S3 (QFN56) rev v0.2`, 240 MHz, 40 MHz crystal, **Embedded PSRAM 8MB (`AP_3v3`)**.
> - **Flash:** GigaDevice `c8:4018` (`GD25Q128E`), **16 MB**, quad eFuse, 3.3 V.
> - **Auto-download:** Confirmed working via `CH340K` DTR/RTS without pressing `BOOT0`; hard reset via RTS returns cleanly to stock UI.
> - **Full 16 MB stock backup:** Verified locally (`backups/knomi2_stock_full_16MB.bin`, gitignored). Extracted bootloader (`0x0`), partition table (`0x8000`), and `app0` (`0x10000`) match the upstream `DIO` 16 MB 80 MHz SHA-256 checksums below byte-for-byte.

Windows (PowerShell):
```powershell
[System.IO.Ports.SerialPort]::GetPortNames()
pnputil /enum-devices /connected /class Ports
Get-PnpDevice -PresentOnly | Where-Object { $_.InstanceId -match 'VID_1A86' -or $_.Class -eq 'Ports' } |
    Select-Object Status, Class, FriendlyName, InstanceId
```

Linux Klipper host / K1 Max (SSH):
```sh
lsusb                                # look for 1a86:7523 (or 1a86:7522)
dmesg | tail -n 30                   # verify ch341-uart attach & ttyUSBn
ls -l /dev/ttyUSB* /dev/serial/by-id/
```

### Stock Recovery Image, Verified Offsets & Backup/Restore

From `bigtreetech/KNOMI` `master` @ `2afe62e1dd25622209307b3249e4d8d0f6cedf3f` (`KNOMI2/Firmware/`):

| File | Size (bytes) | SHA-256 | Header Check |
|---|---:|---|---|
| `knomi2_bootloader.bin` | 15,088 | `D0B02B860147ACE6A607985A3123A977B9451FA5D54A24CA6DB59BE4A2E4C345` | `chip_id=9` (ESP32-S3), DIO, 16 MB, 80 MHz |
| `knomi2_partitions.bin` | 3,072 | `FC126312EA49C45D57F183E5CDC7934DC312034FF505DE07DFD99ABE2CCD3CAB` | Matches `spiffs_16MB.csv` byte-for-byte |
| `knomi2_firmware.bin` | 2,921,248 | `D5ABAAE39F650D7D333DB224C6D447B402EB890F4F9743AB7556840EC5B9FC70` | `chip_id=9` (ESP32-S3), DIO, 16 MB, 80 MHz |

Partition layout (`spiffs_16MB.csv`):
- `nvs`: `0x9000` (size `0x5000`)
- `otadata`: `0xE000` (size `0x2000`)
- `app0` (`ota_0`): `0x10000` (size `0x480000`, 4.5 MB)
- `app1` (`ota_1`): `0x490000` (size `0x480000`, 4.5 MB)
- `spiffs`: `0x910000` (size `0x6E0000`, 6.875 MB)
- `coredump`: `0xFF0000` (size `0x10000`, 64 KB)

Verified ESP32-S3 flash offsets:
- Bootloader: **`0x0`** *(NOT `0x1000` — classic ESP32 uses `0x1000`)*
- Partition table: `0x8000`
- OTA data (`boot_app0.bin`): `0xE000` *(upstream omits `boot_app0.bin`; restore from full backup or erase `0xE000` size `0x2000` to boot `app0`)*
- App firmware (`app0`): `0x10000`

Backup & restore commands *(do not run until Phase 1)*:
```sh
# 1. Verify chip, flash ID & size (read-only)
esptool --chip esp32s3 --port COMx --baud 460800 flash_id

# 2. Full 16 MB backup (read-only) + checksum
esptool --chip esp32s3 --port COMx --baud 460800 read_flash 0x0 0x1000000 backups/knomi2_stock_full_16MB.bin

# 3a. Full restore from backup
esptool --chip esp32s3 --port COMx --baud 460800 write_flash --flash_mode dio --flash_size 16MB 0x0 backups/knomi2_stock_full_16MB.bin

# 3b. Recovery from upstream binaries only (forces boot to app0 by erasing otadata)
esptool --chip esp32s3 --port COMx --baud 460800 erase_region 0xE000 0x2000
esptool --chip esp32s3 --port COMx --baud 460800 write_flash --flash_mode dio --flash_size 16MB \
    0x0 knomi2_bootloader.bin 0x8000 knomi2_partitions.bin 0x10000 knomi2_firmware.bin
```

---

## 2. Firmware Baseline (`bigtreetech/KNOMI`)

- `master`: `2afe62e1dd25622209307b3249e4d8d0f6cedf3f` (2025-05-28)
- `firmware`: `0c0cda214377b94b90efed274ba51b04d25c6e89` (2025-03-10)
- Toolchain (`platformio.ini` + `buildroot/boards/esp32s3r8.json`): `espressif32@6.4.0`, board `esp32s3r8` (`memory_type: qio_opi`, 16 MB flash, `f_cpu: 240 MHz`, `f_flash: 80 MHz`), `framework = arduino`, `lvgl v8.3.7`, `TFT_eSPI v2.5.0`, `ArduinoJson@^6.19.4`.

Upstream gotchas:
1. **Manual LVGL patch required:** `lvgl/lvgl#4487` — add `d->prev_scr = NULL;` in `lv_disp.c` line 269 (see `lv_disp_(bugfix_backup).c` in upstream repo).
2. **Flash mode mismatch:** `esp32s3r8.json` specifies `flash_mode: qio`, whereas shipped `knomi2_bootloader.bin` and `knomi2_firmware.bin` headers are `DIO`. Use `--flash_mode dio` when flashing while keeping `qio_opi` for octal PSRAM.
3. **Stale board metadata:** `esp32s3r8.json` copies Adafruit Feather VID/PID (`0x239A`) and `use_1200bps_touch: true`; neither applies to `CH340K`.
4. **Unpinned dependency:** `AsyncElegantOTA` points to unpinned Git HEAD — drop it (along with `ESPAsyncWebServer`, `wifi_task`, and `moonraker_task`) for wired-only builds.

Code reuse:
- **Reuse:** `pinout_knomi_v2.h`, `tft_setup.h`, `lv_conf.h` (`ps_malloc`), `lvgl_hal.cpp` (GC9A01 + `AW9364` + `CST816S`), optional `lis2dw12.cpp`, and `lib/CST816S`.
- **Omit / replace:** `wifi_setup.cpp`, `webserver.cpp`, `index_html.h`, `moonraker.cpp`, heavy stock GIFs, and the `WIFI_STATUS_CONNECTED` gate in `lvgl_usr.cpp`.

UART0 bootloader/console contention:
- `CH340K` shares `UART0` with the ESP32-S3 ROM bootloader (115200 baud banner on reset) and Arduino `Serial`.
- Keep `-DCORE_DEBUG_LEVEL=0`, call `esp_log_level_set("*", ESP_LOG_NONE)`, suppress startup prints, and use **framed packets with sync prefix + CRC** (e.g., `@K1,{json}*XXXX\n` at 115200 baud).

---

## 3. Telemetry Mapping

| Metric | Klipper Object.Field | Units | Rate | K1 Fork Availability | Notes |
|---|---|---|---|---|---|
| Nozzle actual | `extruder.temperature` | °C | 4 Hz sub | Yes (`heaters.py`) | Rounded to 2 decimals |
| Nozzle target | `extruder.target` | °C | 4 Hz sub | Yes (`heaters.py`) | `0.0` when off |
| Bed actual | `heater_bed.temperature` | °C | 4 Hz sub | Yes (`heaters.py`) | Rounded to 2 decimals |
| Bed target | `heater_bed.target` | °C | 4 Hz sub | Yes (`heaters.py`) | `0.0` when off |
| Print state | `print_stats.state` + `webhooks.state` + `idle_timeout.state` | enum/str | 4 Hz sub | Yes (`print_stats.py`) | Combine printer readiness with print state |
| Progress | `display_status.progress` (fallback: `virtual_sdcard.progress`) | 0.0–1.0 | 4 Hz sub | Yes (both enabled in K1 Max `printer.cfg`) | Honors `M73 P` and falls back to `virtual_sdcard.progress` |
| Planned toolhead speed | `motion_report.live_velocity` | mm/s | 4 Hz cache | Yes (`motion_report.py`) | Interpolated requested speed at `estimated_print_time` |
| Signed extrusion / retraction speed | `motion_report.live_extruder_velocity` | mm/s | 4 Hz cache | Yes (`motion_report.py`) | `> 0` extruding, `< 0` retracting, `0` idle/travel |
| Filament used | `print_stats.filament_used` | mm | 4 Hz sub | Yes (`print_stats.py`) | Verify sign/units on live print |
| **Active accel limit (v1)** | `toolhead.max_accel` | mm/s² | 4 Hz sub | Yes (`toolhead.py`) | Optional: `max_accel_to_decel` (K1 fork) / `minimum_cruise_ratio` (upstream Klipper) |

### Three Separate Acceleration Metrics

1. **Active acceleration limit (v1):** `toolhead.max_accel` (mm/s²) via `objects/subscribe`.
2. **Instantaneous planned acceleration (later):** Not in `motion_report` `get_status()`. Subscribe to mux endpoint `motion_report/dump_trapq` (`name="toolhead"`, 0.5 s interval) and evaluate signed `accel` from `(print_time, move_t, start_v, accel, start_pos, dir)` at `estimated_print_time`. Do not differentiate 4 Hz `live_velocity`.
3. **Physical accelerometer readings:** K1 Max's `[adxl345]` (`nozzle_mcu`) exposes burst dumps (`adxl345/dump_adxl345`), not `get_status()`. KNOMI V2's onboard `LIS2DW12` (`U9`) only measures vibration/gravity at the display mount.

---

## 4. Smallest Proof of Concept & Verification

1. Read-only stdlib Python 3 probe against `/tmp/klippy_uds` (`0x03`-framed `info`, `objects/list`, `objects/subscribe`).
2. Send sample framed telemetry lines over serial at 4 Hz (`dtr=False, rts=False`).
3. Minimal KNOMI V2 firmware rendering nozzle/bed temp, speed, signed E-speed, progress arc, active accel limit, and link age.
4. **Stale-data & auto-recovery:** Show dimmed values + `STALE` / `NO LINK` after `> 1.5 s` without a valid CRC frame; host daemon retries `/tmp/klippy_uds` and `/dev/serial/by-id/...` independently with backoff and `-hupcl`.
5. **Acceptance tests:**
   - Stop Moonraker and verify live display updates continue.
   - Run a heaters-off / dry-run print, unplug KNOMI USB for 10 s, verify print continues with zero Klipper errors, replug, and confirm `STALE` clears within ~1–2 s without bootloader reset.

---

## Phased Implementation Plan

1. **Phase 0 — Hardware & Host Verification:** Check PCB revision/diodes, Windows & K1 Max USB enumeration (`CH340K`), and read-only SSH check of `/tmp/klippy_uds`, Python 3, and `ch341`.
2. **Phase 1 — Toolchain & Recovery Safety:** Set up PlatformIO / `esptool`, read and hash the full 16 MB stock backup, verify baseline build with the LVGL patch.
3. **Phase 2 — Minimal Wired Display Firmware:** Build the stripped UART0 telemetry UI with CRC framing and `> 1.5 s` `STALE` indicator; bench test with sample frames from Windows.
4. **Phase 3 — Standalone Host Bridge Service:** Implement the read-only `klippy_uds` → serial daemon with `--dry-run` mode, non-resetting serial open, and dual reconnect loops.
5. **Phase 4 — Service Packaging & Fault Testing:** Package `/etc/init.d/` service script under `/usr/data/`, validate Moonraker-stopped and dry-run unplug/replug recovery, then test on a live heated print.
6. **Phase 5 — Optional Enhancement:** Add instantaneous planned acceleration via `motion_report/dump_trapq` after checking CPU overhead on the K1 Max.
