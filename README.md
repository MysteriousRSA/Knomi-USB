# Knomi-USB

Wired USB-C telemetry display, touchscreen controller, and browser Config Studio for the **BigTreeTech KNOMI V2** (`ESP32-S3R8` + `CH340K` + `GC9A01` 240×240 IPS + `AW9364` + `CST816S`) running directly against **Klipper / Kalico** over its local Unix domain socket — **zero Wi-Fi** and **zero Moonraker required**.

> **Disclaimer:** This is an independent, unofficial community open-source project. It is not affiliated with, endorsed by, or supported by BigTreeTech / BIQU. All included artwork and default animations are original MIT-licensed assets.

---

## Highlights

- **Zero Wi-Fi / Zero Moonraker:** Connects directly to Klipper/Kalico's Unix domain socket (`/tmp/klippy_uds` or `~/printer_data/comms/klippy.sock`) and streams CRC-16 framed telemetry over USB-C (`CH340K` @ 115200 baud).
- **Rescues Damaged-Antenna Boards:** Works on any KNOMI V2 even if the `ANT2` MHF Wi-Fi antenna connector is broken.
- **Print-Safe USB Handling:** Opens the serial port with `DTR=False`, `RTS=False`, and `-hupcl` so restarting the host daemon or unplugging the display never resets the board or interrupts a print.
- **Embedded Config Studio Web UI (`:6969`):** Hosted directly inside the Linux bridge (zero serial port contention):
  - Live interactive 240×240 browser display simulator
  - Theme colors, brightness, rotation (`0°/90°/180°/270°`), and configurable PLA/PETG/ABS preheat presets persisted to `/config.json`
  - Animated GIF uploader (`6.875 MB` LittleFS + `8 MB` OPI PSRAM) with automatic `GIF89a` + Global Color Table + `<=240×240` optimization via Pillow (`python3-pil`)
  - Save & share themes via copyable `KNOMI1:` codes, URLs, or JSON
  - Remote Soft Reboot, Hardware RTS Reset, Factory Reset, and Restore Default GIFs
- **Chamber & Capability Auto-Detection:** Automatically discovers `heater_generic chamber` / chamber sensors, `quad_gantry_level`, `z_tilt` / `z_tilt_ng`, `bed_mesh`, and `LOAD_FILAMENT` / `UNLOAD_FILAMENT` macros from Klipper.
- **Reliable 24/7 Operation:** 10 s hardware watchdog, `>1.5 s` explicit `STALE` indicator with automatic recovery, live on-screen `UPDATING GIF %` progress, and adaptive `1.25 Hz` idle / `4 Hz` active link pacing.

---

## Quick Start (Linux Klipper Host)

### 1. Back Up & Flash Your KNOMI V2 Firmware

> **Always back up your original 16 MB stock flash first** so you can restore stock firmware anytime.

Plug your KNOMI V2 into your PC (or Linux host) via USB-C and build/flash with [PlatformIO](https://platformio.org/) (or `esptool`):

```bash
# 1. Optional (strongly recommended): back up full 16 MB stock flash
esptool --chip esp32s3 --port /dev/ttyUSB0 --baud 460800 read-flash 0x0 0x1000000 knomi2_stock_full_16MB.bin

# 2. Build firmware
pio run -d firmware

# 3. Flash Knomi-USB firmware (DIO, 16 MB)
pio run -d firmware -t upload
```

> When updating an already-flashed Knomi-USB display via `esptool`, flashing only the app partition at `0x10000` preserves your installed `/gifs/` and `/config.json`:
> ```bash
> esptool --chip esp32s3 --port /dev/ttyUSB0 --baud 460800 \
>   write-flash --flash-mode dio --flash-size 16MB \
>   0x10000 firmware/.pio/build/knomiv2_usb/firmware.bin
> ```

### 2. Install the Host Bridge & Config Studio (One Command)

SSH into your Klipper Linux host (Raspberry Pi, Armbian, MainsailOS, FluiddPi, Debian/Ubuntu) with the KNOMI V2 plugged in via USB-C:

```bash
git clone https://github.com/MysteriousRSA/Knomi-USB.git
cd Knomi-USB
bash scripts/install.sh
```

Or install directly without cloning first:

```bash
curl -fsSL https://raw.githubusercontent.com/MysteriousRSA/Knomi-USB/main/scripts/install.sh | bash
```

#### Useful Installer Flags

| Flag | Default | Description |
|---|---|---|
| `--port <num>` | `6969` | Port for the embedded Config Studio Web UI |
| `--dir <path>` | `~/knomi-usb` | Host installation directory |
| `--vid-pid <id>` | `1a86:7522` | KNOMI V2 USB `CH340K` VID:PID (avoids touching other `1a86:7523` CH340 devices) |
| `--read-only` | *(control enabled)* | Run in monitor-only mode (disables touchscreen Klipper G-code control) |
| `--uninstall` | — | Stop, disable, and remove `knomi-usb.service` |

### 3. Open Config Studio

Once the installer finishes, open your browser to:

```text
http://<your-printer-hostname>.local:6969
```

From Config Studio you can customize colors/rotation/brightness, configure PLA/PETG/ABS preheat presets, upload custom `.gif` or LVGL `.c` animations (auto-converted for LVGL), restore the built-in default GIF pack, save/share theme presets, toggle touchscreen printer control, and reboot/reset the display.

---

## Optional: `_KNOMI_STATUS` Klipper Macros

To show dedicated animations during homing, bed meshing, or gantry leveling, add a `_KNOMI_STATUS` macro block to your `printer.cfg` (the bridge subscribes to `gcode_macro _KNOMI_STATUS` automatically when present):

```ini
[gcode_macro _KNOMI_STATUS]
variable_homing: False
variable_probing: False
variable_qgling: False
variable_heating_nozzle: False
variable_heating_bed: False
gcode:
```

Set the corresponding variable to `True` before your `G28` / `BED_MESH_CALIBRATE` / `QUAD_GANTRY_LEVEL` / `Z_TILT_ADJUST` routines and back to `False` afterward.

---

## Architecture

```text
Klipper / Kalico (klippy.sock)
        │  0x03-framed JSON (objects/subscribe + allowlisted gcode/script)
        ▼
Linux Host Bridge + Embedded Config Studio (host/knomi_usb_bridge.py)
        │  USB-C serial (CH340K, 115200 baud, DTR/RTS low, -hupcl)
        │  CRC-16/CCITT-FALSE framed @K1 / @K1C / @K1G / @K1A packets
        ▼
KNOMI V2 Custom Firmware (firmware/)
        └─ ESP32-S3R8 + 8 MB OPI PSRAM + 6.875 MB LittleFS
           GC9A01 240×240 IPS + AW9364 Backlight + CST816S Capacitive Touch
```

## Repository Layout

- [`scripts/install.sh`](scripts/install.sh) — One-command Linux `systemd` installer & uninstaller
- [`firmware/`](firmware/README.md) — PlatformIO / Arduino / LVGL 8.3.11 firmware for ESP32-S3R8 (`v0.9.0`)
- [`host/`](host/README.md) — Pure-stdlib Linux Klipper UDS bridge, embedded Config Studio (`:6969`), USB-C CLI, default GIF pack, unit tests, and `systemd` / SysV service files
- [`docs/parity-roadmap.md`](docs/parity-roadmap.md) — Five-phase roadmap (`v0.5.0` → `v1.0.0`) toward full KNOMI V2 touch-control feature parity
- [`docs/protocol.md`](docs/protocol.md) — Framed `@K1` telemetry, `@K1C` config, `@K1G` GIF upload, and `@K1A` action USB-C protocol specification
- [`docs/config-and-gifs.md`](docs/config-and-gifs.md) — GIF slot guide, CLI reference, and Config Studio documentation
- [`docs/feasibility-and-plan.md`](docs/feasibility-and-plan.md) — Hardware pinout audit, stock recovery offsets/hashes, and architecture design notes

---

## Roadmap

We are actively building full stock KNOMI V2 touch-control parity across 5 phases (see [`docs/parity-roadmap.md`](docs/parity-roadmap.md)):

- **Phase 1 (`v0.5.0` — Done):** Native rotation-aware LVGL touch driver + 4-way swipes, `@K1A`/`@K1AR` bidirectional action protocol, allowlisted Klipper G-code bridge (enabled by default, toggleable in Config Studio), chamber temperature readout, configurable PLA/PETG/ABS presets, and Linux installer script.
- **Phase 2 (`v0.6.0` — Done):** On-screen Touch Control Hub (Temperature presets & steppers, Home/QGL/Z-Tilt/Bed Mesh, Extrude/Retract with cold-extrusion interlock).
- **Phase 3 (`v0.7.0` — Done in `v0.9.0`):** Active Print controls (Pause/Resume/confirmed Cancel) + Filename, ETA, Layer count, and Fan `%` telemetry + `_KNOMI_STATUS` macro helper.
- **Phase 4 (`v0.8.0` — Done in `v0.9.0`):** On-device Settings & Device Info pages + Idle Screen Sleep with wake-on-touch.
- **Phase 5 (`v0.9.0` — Current):** Browser `.bin` firmware updater in Config Studio, adaptive light/dark contrast palette, BTT-inspired circular `56×56` medallion buttons, and bezel-safe `R <= 90 px` touch geometry (`v1.0.0` held until approved).

---

## Credits & Acknowledgments

This project builds on the work of several outstanding open-source hardware and software communities:

- **[BigTreeTech / BIQU (`bigtreetech/KNOMI`)](https://github.com/bigtreetech/KNOMI)** — Hardware design of the KNOMI V2 (`ESP32-S3R8` + `GC9A01` + `AW9364` + `CST816S`), public pinout/schematic documentation, and inspiration for the circular toolhead display experience. *(Note: Knomi-USB is an independent community firmware and is not officially affiliated with or endorsed by BigTreeTech.)*
- **[Klipper](https://github.com/Klipper3d/klipper)** & **[Kalico](https://github.com/KalicoCrew/kalico)** — The 3D printer firmware and clean local Unix domain socket JSON-RPC API that make zero-Moonraker wired telemetry possible.
- **[CrealityOfficial / `K1_Series_Klipper`](https://github.com/CrealityOfficial/K1_Series_Klipper)** — Reference for Buildroot / K1 Max Klipper socket compatibility.
- **[LVGL (v8.3.11)](https://github.com/lvgl/lvgl)** — Embedded graphics library and built-in `gifdec` animated GIF decoder.
- **[TFT_eSPI](https://github.com/Bodmer/TFT_eSPI)** by Bodmer — High-speed SPI display driver for the `GC9A01` 240×240 round IPS panel.
- **[ArduinoJson](https://github.com/bblanchon/ArduinoJson)** by Benoît Blanchon — Lightweight JSON parser for framed serial commands and `/config.json`.
- **[PlatformIO](https://platformio.org/)** & **[Espressif `arduino-esp32` / `esptool`](https://github.com/espressif/esptool)** — Build, toolchain, and flashing ecosystem for ESP32-S3.
- **[Pillow (PIL Fork)](https://python-pillow.org/)** — Optional host-side image processing used for automatic GIF resizing and `GIF89a` Global Color Table optimization.

## License

MIT License — see repository files for details.
