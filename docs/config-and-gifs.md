# Animated GIFs, Packs & Stealth Studio Guide

Knomi-USB (`v0.9.8`) includes a USB-C animated GIF engine, adaptive light/dark UI contrast, configurable **Idle Dim vs. Sleep**, browser `.bin` firmware updates, and persistent settings. The USB host bridge connects to Moonraker for printer telemetry and controls.

## Storage & Memory Architecture

- **Flash Storage:** Uses the 6.875 MB `spiffs` partition (`0x910000`, size `0x6E0000`) from [`firmware/spiffs_16MB.csv`](../firmware/spiffs_16MB.csv) formatted as **LittleFS**:
  - `/config.json` — theme colors, brightness, idle timeout/dim level, rotation, default page, GIF toggles, and PLA/PETG/ABS preheat presets
  - `/gifs/<slot>.gif` — installed `GIF87a` / `GIF89a` animations
- **In-RAM Slot Cache:** Firmware caches installed slot paths in RAM (`g_slot_cache`) so rendering never hits LittleFS repeatedly at 30 FPS.
- **Decoding:** The active GIF and LVGL decode canvas run in the board's **8 MB OPI PSRAM**, keeping internal SRAM usage low (~17.4%).
- **Graceful Fallback:** Any state slot without an installed `.gif` automatically renders the built-in AB-1 Stealth Ring vector UI.

---

## Using Stealth Studio (Port `6969`)

The Web UI is embedded directly inside `host/knomi_usb_bridge.py` (`--web-host 0.0.0.0 --web-port 6969`), sharing the live serial connection with **zero port contention**.

Open `http://<your-printer>.local:6969` in any browser on your LAN:

- **Left Sticky Stage — Live Display Twin:**
  - Interactive 240×240 simulator covering all 6 pages (`Home`, `Temps`, `Ext`, `Move`, `Set`, `Pro`) and states including **Idle (Dim / Sleep)** and **Stale**.
  - **Test on Screen (8s)** temporarily pushes the selected simulation state to the physical KNOMI V2, then returns to live Klipper telemetry.
  - **Apply & Save to Display** and **Reset** remain docked below the simulator across every tab.
- **Appearance Tab:**
  - **Theme Colors:** **Primary** (rings & nozzle), **Secondary** (bed & retract), **Values** (numeric highlights), and **Background** (screen backdrop) with live `#HEX` readouts and adaptive light/dark contrast.
  - **Presets & Sharing:** Built-in presets (`Stealth Ring`, `Classic Crimson`, `Light Ceramic`, etc.) plus save/export/import via `KNOMI1:` share codes, share URLs (`/?preset=...`), or `.json`.
- **Display Tab:**
  - **Backlight & Idle Power:** Live & Stale backlight sliders (`1–16`), **Idle Timeout** (`Off`, `1m`, `5m`, `10m`, `15m`, `30m`, `60m`), **Idle Mode** (`Sleep (Off)` vs. `Dim`), and **Dim Brightness** (`1–15 / 16`).
    - *Tip:* On the physical KNOMI **Settings** page, **long-press** the `SLP`/`DIM` pill to toggle between Sleep and Dim directly on the touchscreen! In **Dim** mode, swiping both wakes and navigates in one motion.
  - **Orientation & GIF Playback:** Screen Rotation from 0° to 359° clockwise in 1° steps, Default Boot Page, GIF overlay toggles, and **Completed Animation Time** (`3 minutes` by default, with options from `30 seconds` to `60 minutes` or `Until cleared`). Existing saved durations carry over when updating firmware.
  - **Touch Preheat Presets:** Configurable PLA, PETG, and ABS Nozzle/Bed targets (°C).
- **GIFs Tab:**
  - LittleFS & PSRAM usage meter, **Restore Defaults** button, **GIF Packs** selector (`Preview` + `Install Pack`), and per-slot `Upload` / `Del` grid.
- **System Tab:**
  - **Moonraker Connection** settings for the URL, port and optional API key, live printer status, auto-detected capability pills (`Z-TILT`, `QGL`, `MESH`, `CHAMBER`, `FILAMENT`, `EXTRUDE OK`), **Touch Printer Control** safety toggle, browser **Firmware Update (`.bin`)**, maintenance actions (`Reboot`, `Hard Reset (RTS)`, `Factory Reset`), and the copyable `_KNOMI_STATUS` macro snippet.

---

## Calibrate Screen Rotation

- **On the KNOMI:** Open **Settings** and hold **ROT**. Seat the screen in its mount during the four-second prompt, then leave it still. Check the preview, use **−1°** or **+1°** to fine-tune, and tap **Save**. A quick tap on **ROT** still advances to the next 45° preset.
- **Manual calibration:** Tap **Manual** during the mount prompt, or adjust the angle after the automatic reading. The accelerometer needs gravity to project onto the face of the display, so near-horizontal mounts use manual adjustment.
- **In Studio:** Open **Display → Screen Rotation**, enter the clockwise angle, and click **Apply & Save to Display**. Use **Refresh** to read back a calibration saved on the KNOMI.

## Supported GIF State Slots

Filenames are normalized automatically, so both standard `.gif` files and LVGL `.c` GIF hex arrays work directly:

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

---

## How to Add Your Own GIFs

### Option A: Upload Single GIFs in Stealth Studio

1. Open **GIFs** tab at `http://<your-printer>.local:6969`.
2. Click **Upload** next to any slot (for example `standby`).
3. Pick a `.gif` file (or an LVGL `.c` array).
4. If `python3-pil` (Pillow) is installed on the host, Knomi-USB automatically converts and optimizes oversized or Local-Color-Table GIFs to **`<=240×240`, `GIF89a` + Global Color Table** before transferring with CRC-16 verification.

### Design Tips for Crisp Circular GIFs

- **Canvas size:** `240×240 px` square.
- **Safe circular zone:** Keep important artwork inside radius `R <= 105 px` centered at `(120, 120)` so outer rings and case bezels never clip it.
- **LVGL compatibility:** Use `GIF89a` with a **Global Color Table** (standard optimization in Pillow, ezgif, or ffmpeg). Avoid pure transparent interlacing artifacts by flattening frames onto your chosen background color (e.g. `#000000` for dark themes).
- **File size:** Aim for `< 150 KB` per GIF for snappy USB-C uploads and smooth PSRAM playback (max accepted after optimization: `2048 KB`; total LittleFS capacity: `~6.8 MB`).

---

## Built-In & Optional GIF Packs

Knomi-USB ships with two packs under `host/`:

| Pack | Directory | Slots | Size | Notes |
|---|---|---|---|---|
| **Stealth Visor (Default)** | `host/default_gifs/` | 5 | `108.8 KB` | Original lightweight MIT Stealth Visor expressions matching the AB-1 UI |
| **Boykisser Dark** *(optional)* | `host/gif_packs/boykisser-dark/` | 10 | `615.5 KB` | Stylized dark-mode neon-ink pack (ringless heating/printing for live progress arc) |

### Creating a Custom GIF Pack

Any subdirectory under `host/gif_packs/<pack-id>/` containing `.gif` files is discovered automatically by Stealth Studio!

1. Create `host/gif_packs/my-pack/` (lowercase kebab-case).
2. Place your `240×240` `GIF89a+GCT` files named after canonical slots (`standby.gif`, `homing.gif`, `probing.gif`, `qgling.gif`, `printing.gif`, `printed.gif`, `paused.gif`, `error.gif`, etc.).
3. Add `host/gif_packs/my-pack/pack.json`:
   ```json
   {
     "name": "My Custom Pack",
     "description": "High-contrast dark animations for Stealth Ring."
   }
   ```
4. Deploy to your Linux host (either re-run `bash scripts/install.sh` or copy `my-pack/` into `~/knomi-usb/gif_packs/`).
5. Refresh Stealth Studio → **GIFs** → **GIF Packs**, click **Preview** to inspect it in the simulator, then **Install Pack**.

*(If you run `bash scripts/install.sh` from a repo clone, every pack in `host/gif_packs/` is copied automatically.)*

---

## Configuring `_KNOMI_STATUS` Klipper Macros

Add this optional macro block to your `printer.cfg` so Klipper notifies Knomi-USB when homing, probing, or gantry leveling starts and finishes:

```ini
[gcode_macro _KNOMI_STATUS]
variable_homing: False
variable_probing: False
variable_qgling: False
variable_heating_nozzle: False
variable_heating_bed: False
gcode:

[gcode_macro BED_MESH_CALIBRATE]
rename_existing: _BED_MESH_CALIBRATE
gcode:
  SET_GCODE_VARIABLE MACRO=_KNOMI_STATUS VARIABLE=probing VALUE=True
  _BED_MESH_CALIBRATE {rawparams}
  SET_GCODE_VARIABLE MACRO=_KNOMI_STATUS VARIABLE=probing VALUE=False

# For Z-Tilt printers (use QUAD_GANTRY_LEVEL on QGL printers):
[gcode_macro Z_TILT_ADJUST]
rename_existing: _Z_TILT_ADJUST
gcode:
  SET_GCODE_VARIABLE MACRO=_KNOMI_STATUS VARIABLE=qgling VALUE=True
  _Z_TILT_ADJUST {rawparams}
  SET_GCODE_VARIABLE MACRO=_KNOMI_STATUS VARIABLE=qgling VALUE=False
```

---

## CLI Reference (`host/knomi_gifs.py`)

For headless scripting or bench testing from Windows/Linux:

```bash
# List serial ports or inspect installed GIFs, LittleFS usage & PSRAM
python3 host/knomi_gifs.py ports
python3 host/knomi_gifs.py list --port /dev/ttyUSB1

# Upload a single .gif (or LVGL .c array) live over USB-C
python3 host/knomi_gifs.py push standby path/to/standby.gif --port /dev/ttyUSB1

# Sync an entire folder of .gif / .c files
python3 host/knomi_gifs.py sync path/to/gif_pack --port /dev/ttyUSB1

# Delete a slot (reverts immediately to vector UI)
python3 host/knomi_gifs.py delete standby --port /dev/ttyUSB1

# Read, update, or reset persistent /config.json settings
python3 host/knomi_gifs.py config-get --port /dev/ttyUSB1
python3 host/knomi_gifs.py config-set --port /dev/ttyUSB1 --accent "#06B6D4" --brightness 14 --rotation 0 --gif-temps true
python3 host/knomi_gifs.py config-reset --port /dev/ttyUSB1
```

*(Note: stop `knomi-usb.service` while using `knomi_gifs.py` directly on the same serial port, or just use Stealth Studio on port `6969` with zero downtime.)*
