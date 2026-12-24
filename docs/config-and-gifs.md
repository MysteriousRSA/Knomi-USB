# GIF Themes & USB-C Config Studio

Knomi-USB (`v0.3.0+`) implements a stock-KNOMI-compatible animated GIF system and persistent theme/display configuration **entirely over USB-C** — no Wi-Fi, no Moonraker, and no firmware recompiling required.

## Storage & Memory Architecture

- **Flash Storage:** Uses the existing 6.875 MB `spiffs` partition (`0x910000`, size `0x6E0000`) from `spiffs_16MB.csv` formatted as **LittleFS**:
  - `/config.json` — persistent theme colors, brightness, rotation, default page, and GIF toggles
  - `/gifs/<slot>.gif` — installed standard `GIF87a` / `GIF89a` animations
- **Decoding:** The active GIF and LVGL's decode canvas run in the KNOMI V2's **8 MB OPI PSRAM**, keeping internal SRAM usage low (~14%) and SPI rendering smooth.
- **Graceful Fallback:** Any state without an installed `.gif` automatically renders the built-in vector KNOMI UI (animated eyes, heating gauge, or 360° crimson printing screen).

---

## Supported KNOMI GIF Slots

Filenames are normalized automatically so both standard `.gif` files and stock `bigtreetech/KNOMI` `src/gif/gif_*.c` files work directly:

| Slot | Accepted Stock Aliases | Triggered When |
|---|---|---|
| `standby` | `gif_standby.c`, `idle.gif` | Printer idle / standby / ready (fallback: `voron`) |
| `voron` | `gif_voron.c`, `welcome.gif`, `boot.gif` | Waiting for USB link or standby fallback |
| `homing` | `gif_homing.c`, `home.gif` | `gcode_macro _KNOMI_STATUS` `homing == True` |
| `probing` | `gif_probing.c`, `probe.gif`, `bed_mesh.gif` | `gcode_macro _KNOMI_STATUS` `probing == True` |
| `qgling` | `gif_qgling.c`, `qgl.gif`, `leveling.gif` | `gcode_macro _KNOMI_STATUS` `qgling == True` |
| `heating_nozzle` | — | Nozzle actively heating (falls back to KNOMI vector gauge) |
| `heating_bed` | — | Bed actively heating (falls back to KNOMI vector gauge) |
| `printing` | `gif_print.c`, `print.gif` | Printing (when `print_gif` is enabled; otherwise shows iconic 360° `%` gauge) |
| `printed` | `gif_printed.c`, `complete.gif`, `gif_print_ok.c` | Print complete |
| `paused` | `pause.gif` | Print paused |
| `error` | `err.gif`, `shutdown.gif` | Klipper shutdown / error |

> **Stock `_KNOMI_STATUS` Macro Compatibility:** `host/knomi_usb_bridge.py` automatically subscribes to `gcode_macro _KNOMI_STATUS` whenever present in Klipper's `objects/list` and forwards `homing`, `probing`, `qgling`, `heating_nozzle`, and `heating_bed` over USB.

---

## Option 1: Browser-Based Config Studio (Hosted on Linux Printer Host, Port `6969`)

The Web UI is **embedded directly inside `knomi_usb_bridge.py`** (`--web-host 0.0.0.0 --web-port 6969`), so it runs as a **single service with zero serial port contention** — no stopping telemetry to change colors or install GIFs!

Open in any browser on your LAN:

```text
http://kevin.local:6969
```

Or run standalone on Windows during bench testing:

```powershell
.\.venv\Scripts\python.exe host\knomi_studio.py --port 6969 --serial-port COM7
```

Features:
- Auto-detects `CH340K` (`1A86:7522`) USB-C port and opens non-resetting (`DTR=False, RTS=False`)
- Theme color presets + pickers (`accent`, `value`, `bed`, `bg`), live & stale backlight sliders (`1–16`), screen rotation (`0°/90°/180°/270°`), default page, and GIF toggles — persisted to `/config.json`
- One-click **Live State Previewer** (`Standby`, `Homing`, `Probing`, `QGL`, `Heat Nozzle`, `Heat Bed`, `Printing`, `Paused`, `Complete`, `Error`)
- Per-slot **Upload `.gif` / stock `gif_*.c`** with CRC-16 verification & instant hot-reload
- One-click **Install Official Stock KNOMI GIFs**

---

## Option 2: CLI (`host/knomi_gifs.py`)

```powershell
# List ports, installed GIFs, LittleFS usage & PSRAM
.\.venv\Scripts\python.exe host\knomi_gifs.py ports
.\.venv\Scripts\python.exe host\knomi_gifs.py list --port COM7

# Download & extract official stock KNOMI GIFs as standard .gif files
.\.venv\Scripts\python.exe host\knomi_gifs.py fetch-stock backups\stock_gifs

# Upload a single .gif (or stock gif_*.c) live over USB-C
.\.venv\Scripts\python.exe host\knomi_gifs.py push standby backups\stock_gifs\standby.gif --port COM7

# Sync an entire folder of .gif / gif_*.c files
.\.venv\Scripts\python.exe host\knomi_gifs.py sync backups\stock_gifs --port COM7

# Delete a slot (reverts immediately to vector UI)
.\.venv\Scripts\python.exe host\knomi_gifs.py delete standby --port COM7

# Manage persistent colors, brightness, and rotation
.\.venv\Scripts\python.exe host\knomi_gifs.py config-get --port COM7
.\.venv\Scripts\python.exe host\knomi_gifs.py config-set --port COM7 --accent "#06B6D4" --brightness 14 --rotation 0
.\.venv\Scripts\python.exe host\knomi_gifs.py config-reset --port COM7
```
