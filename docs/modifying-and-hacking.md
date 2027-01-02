# Modifying & Hacking Guide

This guide explains how **Knomi-USB** is organized and how to safely customize the firmware UI, touch tuning, icons, GIF packs, Klipper bridge actions, and Stealth Studio Web UI.

---

## Project Map

```text
Knomi-USB/
├── firmware/                  # ESP32-S3R8 PlatformIO project (Arduino + LVGL 8.3.11)
│   ├── boards/                # Custom knomi_v2_esp32s3r8 board definition
│   ├── include/
│   │   ├── lv_conf.h          # LVGL features, PSRAM allocator, indev polling period
│   │   ├── lv_psram_alloc.h   # PSRAM-backed heap wrapper for LVGL & GIF decode
│   │   ├── pinout_knomi_v2.h  # Verified KNOMI V2 GPIOs & I2C0 clock (400 kHz)
│   │   └── tft_setup.h        # TFT_eSPI GC9A01 SPI configuration (80 MHz)
│   ├── spiffs_16MB.csv        # Partition table (app0 @ 0x10000, 6.875 MB LittleFS @ 0x910000)
│   └── src/
│       ├── main.cpp           # Loop cadence, serial dispatch, idle sleep/dim, WDT
│       ├── display_hal.*      # GC9A01 flush (60-line SRAM strip) & AW9364 1-wire dimmer
│       ├── touch_hal.*        # CST816S 100 Hz I2C touch & in-flight swipe detection
│       ├── protocol.*         # CRC-16/CCITT-FALSE framed @K1/@K1C/@K1G/@K1A parser
│       ├── device_config.*    # /config.json persistence & @K1C command handler
│       ├── gif_manager.*      # LittleFS GIF upload/storage + in-RAM slot cache
│       ├── ui.*               # Home (Standby Visor / GIF / Printing / Heating) & Pro page
│       ├── ui_menu.*          # Temp Dial, Extrude, Move & Level, Settings & Overlays
│       └── ui_assets.{h,c}    # Generated 4× supersampled alpha masks (icons, visor, sectors)
├── host/                      # Pure Python 3 stdlib Linux daemon & CLI tools
│   ├── knomi_usb_bridge.py    # USB bridge, @K1A safety allowlist, embedded server
│   ├── knomi_moonraker.py     # Moonraker HTTP client and connection settings
│   ├── knomi_studio.py        # Embedded/standalone Stealth Studio Web UI + preset store
│   ├── knomi_gifs.py          # USB-C CLI & client library for GIF/config management
│   ├── generate_default_gifs.py # Procedural generator for default Stealth Visor GIF pack
│   ├── default_gifs/          # Default lightweight GIF pack (5 slots, ~109 KB)
│   ├── gif_packs/             # Optional user-selectable GIF packs (e.g. boykisser-dark/)
│   ├── services/              # systemd (Armbian/Debian/Pi) & SysV (K1 Max) init scripts
│   ├── bench_sender.py        # Synthetic telemetry tester for bench verification
│   └── test_bridge.py         # Unit test suite (unittest)
├── scripts/
│   └── install.sh             # One-command Linux systemd installer & updater
├── tools/
│   ├── gen_ui_assets.py       # Generates firmware/src/ui_assets.{h,c} (requires Pillow)
│   └── stylize_boykisser_dark.py # Dark-mode GIF pack stylizer reference script
└── docs/                      # Protocol, GIF/Studio, roadmap, and hardware notes
```

---

## Modifying the Firmware UI

### Editing Screens & Layouts

- **Home & Pro Telemetry (`firmware/src/ui.cpp`):**
  - Page 0 (`Home`): Standby Stealth Visor eyes (or installed GIF), active Heating gauge, 360° Printing gauge (or `printing.gif`).
  - Page 5 (`Pro`): Split NOZ/BED/SPEED/EXTRUDE/CHM/FAN telemetry dial.
  - Notice that `ui.cpp` uses **dirty-key tracking** so static elements do not force redundant 30 FPS full-screen redraws. When adding dynamic labels or gauges, include their quantized values in the page dirty key.
- **Interactive Pages & Overlays (`firmware/src/ui_menu.cpp`):**
  - Page 1: Full-face 270° circular Temperature Dial (`NOZ | BED | CHM`) + PLA/PETG/ABS presets.
  - Page 2: Dual-arc Extrude / Retract + Filament Load / Unload.
  - Page 3: Curved radial Move & Level hub (`Z-TILT`/`QGL`, `MESH`, `OFF`, center `HOME`).
  - Page 4: Settings (`BL`, `ROT`, `GIF`, `SLP/DIM`, `INFO`, `REBOOT`).
  - Overlays: Print Control (`PAUSE`/`RESUME`, `TEMP`, `CANCEL`, `CLOSE`), Confirm Cancel, Confirm Reboot, Temp Modal, Device Info.
- **Case Bezel Clearance:** Many KNOMI V2 mounts slightly overlap the outer rim of the 240×240 panel. Keep interactive touch targets inside `R <= 90 px` (center `120, 120`).

### Regenerating Icons, Stealth Visor & Sector Masks

All crisp anti-aliased icons, the 8 Stealth Visor eye expression masks, and the curved Move/Level radial sector borders are generated as 4× supersampled `LV_IMG_CF_ALPHA_8BIT` arrays from [`tools/gen_ui_assets.py`](../tools/gen_ui_assets.py):

```bash
# Requires Pillow (pip install pillow)
python3 tools/gen_ui_assets.py
pio run -d firmware
```

### Tuning Touch & Swipe Responsiveness

Key constants live in three files:

- [`firmware/include/pinout_knomi_v2.h`](../firmware/include/pinout_knomi_v2.h) — `I2C0_SPEED` (`400000` Hz Fast-Mode I2C).
- [`firmware/include/lv_conf.h`](../firmware/include/lv_conf.h) — `LV_INDEV_DEF_READ_PERIOD` (`12` ms).
- [`firmware/src/touch_hal.cpp`](../firmware/src/touch_hal.cpp) — `SWIPE_MIN_PX` (`20` px), `DEBOUNCE_MS` (`160` ms), release timeout (`70` ms), and `REG_REPORT_RATE` (`1` = 100 Hz).

### ESP32-S3 Hardware Guardrails

- **Do NOT call `g_tft.initDMA()`** in [`firmware/src/display_hal.cpp`](../firmware/src/display_hal.cpp): with `TFT_eSPI 2.5.0` on ESP32-S3, `g_tft.begin()` already initializes `SPI2_HOST`; calling `initDMA()` calls `spi_bus_initialize()` a second time and aborts in `setup()`. The current 60-line internal SRAM strip buffer (`28.8 KB`) with 80 MHz synchronous `pushColors` and `LV_COLOR_16_SWAP == 1` is both fast and crash-free.
- **`AW9364` Backlight:** `GPIO12` is a single-wire 16-step pulse dimmer, **not** PWM. Always change brightness via `display_set_backlight(0..16)`.
- **GIF Slot Lookups:** [`firmware/src/gif_manager.cpp`](../firmware/src/gif_manager.cpp) caches installed slots in RAM (`g_slot_cache`). Call `gif_manager_refresh_cache()` after any direct LittleFS change outside `gif_manager_handle_command()` so the UI loop never polls flash storage.
- **Keep `main.cpp` Loop Fast:** Idle cadence uses `delay(1)`; active USB-C upload bursts use `yield()` for ~3× faster GIF transfers.

---

## Modifying the Host Bridge & Config Studio

### Subscribing to New Klipper Objects

In [`host/knomi_usb_bridge.py`](../host/knomi_usb_bridge.py):
1. Add the object name (when present in `objects/list`) to the subscription builder.
2. Read the cached fields in `build_telemetry_payload()`.
3. Keep the serialized `@K1,{...}*XXXX\n` frame comfortably under `KNOMI_MAX_FRAME_LEN` (`1536` bytes).
4. Mirror the field parsing in `firmware/src/protocol.cpp` and `TelemetryState` in `firmware/src/protocol.h`.
5. Add unit test coverage in [`host/test_bridge.py`](../host/test_bridge.py).

### Adding a Safe Touchscreen Action (`@K1A`)

1. Add the action handler inside `resolve_printer_action()` in [`host/knomi_usb_bridge.py`](../host/knomi_usb_bridge.py).
2. Always respect `control_enabled` (`--read-only` disables all actions) and clamp every numeric parameter safely before returning a G-code string.
3. Emit the action from firmware via `on_ui_action("my_action", "\"param\":1")`.
4. Add interlock tests to `test_printer_action_allowlist_and_safety_interlocks` in [`host/test_bridge.py`](../host/test_bridge.py).

### Customizing Stealth Studio Web UI & Presets

- **Built-in Theme Presets:** Add entries to `BUILTIN_PRESETS` near the top of [`host/knomi_studio.py`](../host/knomi_studio.py). Users can also create, import, and share presets using `KNOMI1:` codes, share links, or `.json` files without touching code.
- **Editing HTML/CSS/JS:** `HTML_PAGE` lives inside [`host/knomi_studio.py`](../host/knomi_studio.py). After editing it, always verify JS syntax:
  ```bash
  python3 -c '
  import pathlib, re, subprocess, tempfile, os
  js = re.search(r"<script>(.*?)</script>", pathlib.Path("host/knomi_studio.py").read_text(encoding="utf-8"), re.S).group(1)
  with tempfile.NamedTemporaryFile("w", suffix=".js", delete=False, encoding="utf-8") as f:
      f.write(js); p = f.name
  try:
      subprocess.run(["node", "--check", p], check=True)
  finally:
      os.remove(p)
  '
  ```
- **Deploying Host Edits to a Live Linux Host:** `scripts/install.sh` installs host files directly into `~/knomi-usb/` (not `~/knomi-usb/host/`). Re-run `bash scripts/install.sh` or copy `host/knomi_studio.py` to `~/knomi-usb/knomi_studio.py` and run `sudo systemctl restart knomi-usb.service`.

### Regenerating the Default GIF Pack

[`host/generate_default_gifs.py`](../host/generate_default_gifs.py) uses pure Python stdlib (no Pillow needed) to generate the 5 lightweight Stealth Visor animations under `host/default_gifs/`:

```bash
python3 host/generate_default_gifs.py
```

For converting existing artwork into dark-mode, ring-framed packs, see [`tools/stylize_boykisser_dark.py`](../tools/stylize_boykisser_dark.py) as a worked reference.

---

## Build, Flash & Testing

```bash
# Run host unit tests
python3 -m unittest discover -s host -v

# Build firmware
pio run -d firmware

# App-only flash (preserves installed /gifs/ and /config.json)
esptool --chip esp32s3 --port /dev/ttyUSB1 --baud 460800 \
  write-flash --flash-mode dio --flash-size 16MB \
  0x10000 firmware/.pio/build/knomiv2_usb/firmware.bin

# Full 16 MB stock restore (if you backed up stock flash first)
esptool --chip esp32s3 --port /dev/ttyUSB1 --baud 460800 \
  write-flash --flash-mode dio --flash-size 16MB \
  0x0 backups/knomi2_stock_full_16MB.bin

# Synthetic bench telemetry sender (includes a 3 s STALE gap check)
python3 host/bench_sender.py --port /dev/ttyUSB1
```

You can also upload `firmware/.pio/build/knomiv2_usb/firmware.bin` directly from Config Studio under **System → Firmware Update (.bin)** (preserves `/gifs/` and `/config.json`).

---

## Troubleshooting

| Symptom | Likely Cause | Fix |
|---|---|---|
| Screen shows `STALE` or `NO LINK` | Bridge service stopped, wrong USB VID:PID, or Klipper socket not found | Check `sudo systemctl status knomi-usb.service` and `journalctl -u knomi-usb.service -n 50`. Confirm USB device with `lsusb` (`1a86:7522`). |
| Permission denied on `/dev/ttyUSB*` | User missing from `dialout` group | Run `sudo usermod -aG dialout $USER` and log out/in (or reboot). `scripts/install.sh` handles this automatically. |
| Uploaded GIF looks blank/white | Missing Global Color Table, oversized dimensions, or interrupted transfer | Ensure `python3-pil` (Pillow) is installed on the host so uploads auto-convert to `<=240×240 GIF89a+GCT`. Re-upload the slot. |
| `Pack install failed` or outdated Web UI | Stale copy of `knomi_studio.py` on host | Re-run `bash scripts/install.sh` (or copy updated `host/*.py` into `~/knomi-usb/` and restart `knomi-usb.service`) and hard-refresh the browser (`Ctrl+Shift+R`). |
| `esptool` fails to sync when flashing | Wrong serial port or busy bridge | Make sure you are flashing the `1a86:7522` port (not another CH340 device) and stop `knomi-usb.service` if flashing manually via CLI. |
| Touch targets feel shifted or inverted | Display rotation changed | Set the angle in Config Studio (**Display → Screen Rotation**) or hold **ROT** in the on-device **Settings** page to calibrate. Touch coordinates rotate with the display. |
