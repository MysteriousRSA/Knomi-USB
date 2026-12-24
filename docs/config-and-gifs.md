# Animated GIF Themes & USB-C Config Studio

Knomi-USB (`v0.9.0`) provides a custom animated GIF theme system, adaptive light/dark UI contrast, configurable preheat presets, browser `.bin` firmware updates, and persistent display configuration **entirely over USB-C** — no Wi-Fi, no Moonraker, and no firmware recompiling required.

## Storage & Memory Architecture

- **Flash Storage:** Uses the 6.875 MB `spiffs` partition (`0x910000`, size `0x6E0000`) from `spiffs_16MB.csv` formatted as **LittleFS**:
  - `/config.json` — persistent theme colors, brightness, rotation, default page, and GIF toggles
  - `/gifs/<slot>.gif` — installed standard `GIF87a` / `GIF89a` animations
- **Decoding:** The active GIF and LVGL's decode canvas run in the display's **8 MB OPI PSRAM**, keeping internal SRAM usage low (~14%) and double-buffered SPI DMA rendering smooth.
- **Graceful Fallback:** Any state without an installed `.gif` automatically renders the built-in vector UI (animated eyes, heating gauge, or 360° printing screen).

---

## Supported GIF State Slots

Filenames are normalized automatically so both standard `240×240 .gif` files and LVGL `.c` GIF hex arrays work directly:

| Slot | Accepted Aliases | Triggered When |
|---|---|---|
| `standby` | `idle.gif`, `gif_standby.*` | Printer idle / standby / ready (fallback: `voron`) |
| `voron` | `welcome.gif`, `boot.gif`, `gif_voron.*` | Waiting for USB link or standby fallback |
| `homing` | `home.gif`, `gif_homing.*` | `gcode_macro _KNOMI_STATUS` `homing == True` |
| `probing` | `probe.gif`, `bed_mesh.gif`, `gif_probing.*` | `gcode_macro _KNOMI_STATUS` `probing == True` |
| `qgling` | `qgl.gif`, `leveling.gif`, `gif_qgling.*` | `gcode_macro _KNOMI_STATUS` `qgling == True` |
| `heating_nozzle` | — | Nozzle actively heating (falls back to vector gauge) |
| `heating_bed` | — | Bed actively heating (falls back to vector gauge) |
| `printing` | `print.gif`, `gif_print.*` | Printing (when `print_gif` is enabled; otherwise shows 360° `%` gauge) |
| `printed` | `complete.gif`, `gif_printed.*`, `gif_print_ok.*` | Print complete |
| `paused` | `pause.gif` | Print paused |
| `error` | `err.gif`, `shutdown.gif` | Klipper shutdown / error |

> **`_KNOMI_STATUS` Macro Compatibility:** `host/knomi_usb_bridge.py` automatically subscribes to `gcode_macro _KNOMI_STATUS` whenever present in Klipper's `objects/list` and forwards `homing`, `probing`, `qgling`, `heating_nozzle`, and `heating_bed` over USB.

---

## Option 1: Browser-Based Config Studio (Hosted on Linux Printer Host, Port `6969`)

The Web UI is **embedded directly inside `knomi_usb_bridge.py`** (`--web-host 0.0.0.0 --web-port 6969`), so it runs as a **single service with zero serial port contention** — no stopping telemetry to change colors or install GIFs.

Open in any browser on your LAN:

```text
http://kevin.local:6969
```

Features:
- **Interactive 240×240 live display preview** — adaptive light/dark contrast simulation matching on-device rendering before clicking **Apply & Save**
- Theme color presets (including **Light Ceramic** white theme) + pickers (`accent`, `value`, `bed`, `bg`), live & stale backlight sliders (`1–16`), screen rotation (`0°/90°/180°/270°`), default boot page, **Idle Screen Sleep** (`Off / 5m / 10m / 30m`), configurable **PLA / PETG / ABS** preheat presets, and GIF toggles — persisted to `/config.json`
- **Firmware Update (`.bin`)** — validates ESP32-S3 header, pauses serial telemetry cleanly, flashes `app0` at `0x10000` via host `esptool` (preserving `/gifs/` and `/config.json`), and reconnects automatically
- **`_KNOMI_STATUS` Macro Helper** — 1-click copy snippet for automatic homing / probing / QGL animations
- **Physical screen preview** (8 s temporary override, auto-returning to live Klipper telemetry)
- Per-slot **Upload `.gif` / LVGL `.c`** with automatic `<=240×240` `GIF89a` + Global Color Table optimization, live progress bar, CRC-16 verification, and instant hot-reload

---

## Option 2: CLI (`host/knomi_gifs.py`)

```powershell
# List ports, installed GIFs, LittleFS usage & PSRAM
.\.venv\Scripts\python.exe host\knomi_gifs.py ports
.\.venv\Scripts\python.exe host\knomi_gifs.py list --port COM7

# Upload a single .gif (or LVGL .c array) live over USB-C
.\.venv\Scripts\python.exe host\knomi_gifs.py push standby path\to\standby.gif --port COM7

# Sync a folder of .gif / .c files
.\.venv\Scripts\python.exe host\knomi_gifs.py sync path\to\gif_pack --port COM7

# Delete a slot (reverts immediately to vector UI)
.\.venv\Scripts\python.exe host\knomi_gifs.py delete standby --port COM7

# Manage persistent colors, brightness, rotation, and GIF options
.\.venv\Scripts\python.exe host\knomi_gifs.py config-get --port COM7
.\.venv\Scripts\python.exe host\knomi_gifs.py config-set --port COM7 --accent "#06B6D4" --brightness 14 --rotation 0 --gif-temps true
.\.venv\Scripts\python.exe host\knomi_gifs.py config-reset --port COM7
```
