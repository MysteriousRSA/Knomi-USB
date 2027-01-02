# Knomi-USB

![Version](https://img.shields.io/badge/version-v0.9.8-c02f30)
![Hardware](https://img.shields.io/badge/hardware-BTT%20KNOMI%20V2-1f2937)
![Klipper](https://img.shields.io/badge/klipper%20%2F%20kalico-moonraker-2563eb)
![License](https://img.shields.io/badge/license-MIT-22c55e)

Wired USB-C telemetry display, touchscreen controller, and browser **Stealth Studio** Web UI for the **BigTreeTech KNOMI V2** (`ESP32-S3R8` + `CH340K` + `GC9A01` 240×240 IPS + `AW9364` + `CST816S`) for **Klipper / Kalico** printers running **Moonraker**. The display connects to the host bridge over USB-C.

> **Disclaimer:** Knomi-USB is an independent, unofficial community open-source project. It is not affiliated with, endorsed by, or supported by BigTreeTech / BIQU. All included default artwork and animations are original MIT-licensed assets.

---

## Highlights

- **Moonraker API:** The host bridge reads printer telemetry and sends allowlisted touchscreen commands through Moonraker. It streams CRC-16 framed telemetry to the display over USB-C (`CH340K` @ 115200 baud).
- **Rescues Damaged-Antenna Boards:** Works reliably even if the `ANT2` MHF Wi-Fi antenna connector is broken.
- **AB-1 Stealth Ring Touch UI (6 Pages):** Responsive `400 kHz` I2C / `100 Hz` `CST816S` touch (`20 px` instant in-flight swipes) with bezel-safe `R <= 90 px` touch targets:
  - **Home:** Animated Stealth Visor eyes (or custom GIF), Heating gauge, and 360° Printing gauge
  - **Temps:** 270° circular dial (`NOZ | BED | CHM`) + configurable PLA/PETG/ABS presets
  - **Extrude:** Dual-arc retract/extrude with cold-extrusion interlock + Load/Unload macros
  - **Move & Level:** Curved radial sectors (`Z-TILT`/`QGL`, `MESH`, `OFF`, center `HOME`)
  - **Settings:** Brightness, Rotation, GIF toggle, **Idle Sleep / Dim** (long-press to toggle mode), Device Info & Reboot
  - **Pro Telemetry:** Compact split readout with temps, speed, extrusion rate, chamber & fan `%`
- **Idle Dimming or Sleep:** Choose either full backlight-off **Sleep** or low-brightness **Dim** (`1–15 / 16`) after an idle timeout. Never dims or sleeps while printing/heating.
- **Stealth Studio Web UI (`:6969`):** Hosted inside the Linux bridge (zero serial port contention):
  - Sticky interactive 240×240 **Live Display Twin** matching the on-screen UI
  - **Appearance:** Theme colors (**Primary**, **Secondary**, **Values**, **Background**) with adaptive light/dark contrast + save/share presets (`KNOMI1:` codes, URLs, `.json`)
  - **Display:** Backlight, Stale level, Idle Timeout + **Dim vs. Sleep**, Rotation, GIF toggles, and PLA/PETG/ABS presets
  - **GIFs:** `6.875 MB` LittleFS + `8 MB` OPI PSRAM manager with auto-optimizing `.gif` / `.c` uploads, **Restore Defaults**, and selectable **GIF Packs** (lightweight **Stealth Visor** default + optional **Boykisser Dark** pack)
  - **System:** Moonraker URL, port, API key and connection status, Touch Printer Control toggle, browser **`.bin` Firmware Updater**, Reboot / Hard Reset (RTS) / Factory Reset, and `_KNOMI_STATUS` macro helper
- **Print-Safe & Reliable 24/7:** Non-resetting serial open (`DTR=False`, `RTS=False`, `-hupcl`), `10 s` hardware watchdog, in-RAM GIF slot cache, `>3 s` explicit `STALE` indicator with instant recovery, and adaptive `0.5 Hz` idle / `2 Hz` active link pacing (configurable with `--hz` and `--lite`).

---

## Quick Start

### 1. Back Up & Flash Firmware (First Time)

> **Always back up your original 16 MB stock flash first** so you can restore stock firmware anytime.

Plug your KNOMI V2 into your PC or Linux host via USB-C and run:

```bash
# 1. Strongly recommended: back up full 16 MB stock flash
esptool --chip esp32s3 --port /dev/ttyUSB0 --baud 460800 \
  read-flash 0x0 0x1000000 knomi2_stock_full_16MB.bin

# 2. Build & flash Knomi-USB firmware (DIO, 16 MB)
pio run -d firmware
pio run -d firmware -t upload
```

> **Updating an existing Knomi-USB display:** Upload `firmware/.pio/build/knomiv2_usb/firmware.bin` right inside Stealth Studio (**System → Firmware Update (.bin)**) — or flash only `0x10000` with `esptool` to keep your installed `/gifs/` and `/config.json`:
> ```bash
> esptool --chip esp32s3 --port /dev/ttyUSB1 --baud 460800 \
>   write-flash --flash-mode dio --flash-size 16MB \
>   0x10000 firmware/.pio/build/knomiv2_usb/firmware.bin
> ```

### 2. Install Host Bridge & Stealth Studio (One Command)

On your Klipper/Kalico Linux host (Raspberry Pi OS, Armbian, MainsailOS, FluiddPi, Debian/Ubuntu) with the KNOMI V2 plugged in via USB-C:

```bash
# From a cloned repo (recommended)
git clone https://github.com/MysteriousRSA/Knomi-USB.git
cd Knomi-USB
bash scripts/install.sh

# Or directly via curl
curl -fsSL https://raw.githubusercontent.com/MysteriousRSA/Knomi-USB/main/scripts/install.sh | bash
```

Re-run `bash scripts/install.sh` from the updated checkout to migrate an existing installation. The Moonraker migration is a host update and works with existing Knomi-USB firmware.

#### Installer Options

| Flag | Default | Description |
|---|---|---|
| `--dir <path>` | `~/knomi-usb` | Host installation directory |
| `--port <num>` | `6969` | Port for embedded Stealth Studio Web UI |
| `--host <addr>` | `0.0.0.0` | Web UI bind address |
| `--vid-pid <id>` | `1a86:7522` | KNOMI V2 USB `CH340K` VID:PID (avoids touching other `1a86:7523` devices) |
| `--moonraker-url <url>` | `http://127.0.0.1:7125` | Initial Moonraker URL with port |
| `--hz <num>` | `2` | Active telemetry update rate (Hz) |
| `--lite` | *(off)* | Skip `motion_report` & `toolhead` queries for ultra-low-power hosts |
| `--headless` | *(off)* | Disable embedded Config Studio Web UI (`--web-port 0`) for minimal RAM |
| `--read-only` | *(control enabled)* | Monitor-only mode (disables touchscreen Klipper G-code control) |
| `--skip-apt` | — | Skip optional `python3-pil` install |
| `--uninstall` | — | Stop, disable, and remove `knomi-usb.service` (add `--purge` to delete `--dir`) |

### 3. Open Stealth Studio

```text
http://<your-printer-hostname>.local:6969
```

Under **System → Moonraker Connection**, enter the base URL including the port (for example, `http://127.0.0.1:7125` for Moonraker on the same host). Enter the API key if Moonraker requires it, then select **Save Connection**. Studio reconnects automatically and shows the printer status.

---

## Documentation & Guides

| Guide | What's Inside |
|---|---|
| [`docs/config-and-gifs.md`](docs/config-and-gifs.md) | Stealth Studio walkthrough, Idle Dim vs. Sleep, adding custom GIFs, creating GIF packs, `_KNOMI_STATUS` macro examples, CLI reference |
| [`docs/modifying-and-hacking.md`](docs/modifying-and-hacking.md) | Repo map, modifying firmware UI/icons/touch, adding `@K1A` Klipper actions, editing Studio Web UI, flashing & troubleshooting |
| [`docs/protocol.md`](docs/protocol.md) | CRC-16/CCITT-FALSE framed `@K1`, `@K1C`, `@K1G`, `@K1A`, and `@K1R` serial wire protocol spec |
| [`docs/parity-roadmap.md`](docs/parity-roadmap.md) | Five-phase roadmap toward full stock KNOMI V2 feature parity |
| [`docs/feasibility-and-plan.md`](docs/feasibility-and-plan.md) | Hardware pinout audit, stock flash recovery offsets/hashes, and architecture notes |
| [`firmware/README.md`](firmware/README.md) | Firmware hardware summary, build & flash commands |
| [`host/README.md`](host/README.md) | Host bridge daemon, service templates, and unit tests |
| [`CONTRIBUTING.md`](CONTRIBUTING.md) | Dev setup, verification checklist, hardware safety rules, and submitting GIF packs or PRs |

---

## Roadmap

See [`docs/parity-roadmap.md`](docs/parity-roadmap.md) for the full breakdown (`v1.0.0` held until maintainer approval):

- **Phase 1 (`v0.5.0` — Done):** Rotation-aware touch driver, `@K1A` bidirectional actions, allowlisted Klipper bridge, chamber auto-detection, configurable presets, installer script.
- **Phase 2 (`v0.6.0` — Done):** On-screen Touch Control Hub (Temps, Home/QGL/Z-Tilt/Mesh, Extrude/Retract with cold-extrusion interlock).
- **Phase 3 (`v0.7.0` — Done):** Active Print controls (Pause/Resume/confirmed Cancel), rich print telemetry (filename, ETA, layers, fan `%`), `_KNOMI_STATUS` helper.
- **Phase 4 (`v0.8.0` — Done):** On-device Settings & Info overlays, Idle Sleep & **Idle Dim** (`v0.9.8`), wake-on-touch/swipe.
- **Phase 5 (`v0.9.x` — Current):** AB-1 Stealth Ring UI with 8 eye expressions, optional GIF packs, 400 kHz / 100 Hz touch tuning, RAM GIF cache, dirty-key rendering, browser `.bin` updater, and reworked Stealth Studio Web UI.

---

## Credits & Acknowledgments

- **[BigTreeTech / BIQU (`bigtreetech/KNOMI`)](https://github.com/bigtreetech/KNOMI)** — Hardware design of the KNOMI V2 (`ESP32-S3R8` + `GC9A01` + `AW9364` + `CST816S`), public pinout/schematic documentation, and inspiration for the circular toolhead display experience. *(Knomi-USB is independent and not affiliated with or endorsed by BigTreeTech.)*
- **[Klipper](https://github.com/Klipper3d/klipper)** & **[Kalico](https://github.com/KalicoCrew/kalico)** — 3D printer firmware supported through the [Moonraker API](https://moonraker.readthedocs.io/en/stable/external_api/printer/).
- **[CrealityOfficial / `K1_Series_Klipper`](https://github.com/CrealityOfficial/K1_Series_Klipper)** — Reference for Buildroot / K1 Max Klipper socket compatibility.
- **[LVGL (v8.3.11)](https://github.com/lvgl/lvgl)** — Embedded graphics library and built-in `gifdec` animated GIF decoder.
- **[TFT_eSPI](https://github.com/Bodmer/TFT_eSPI)** by Bodmer — High-speed SPI display driver for the `GC9A01` 240×240 round IPS panel.
- **[ArduinoJson](https://github.com/bblanchon/ArduinoJson)** by Benoît Blanchon — Lightweight JSON parser for framed serial commands and `/config.json`.
- **[PlatformIO](https://platformio.org/)** & **[Espressif `arduino-esp32` / `esptool`](https://github.com/espressif/esptool)** — Build, toolchain, and flashing ecosystem for ESP32-S3.
- **[Pillow (PIL Fork)](https://python-pillow.org/)** — Optional image processing for automatic GIF optimization and asset generation.

## License

Released under the [MIT License](LICENSE).
