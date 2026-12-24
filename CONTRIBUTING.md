# Contributing to Knomi-USB

Thanks for helping improve **Knomi-USB**! Whether you are reporting a bug, designing a new GIF pack, refining the Stealth Ring UI, or improving Klipper compatibility, this guide covers how to set up and verify your changes.

> **Versioning note:** Please keep firmware versions in `0.x.y` until `1.0.0` is explicitly approved by the maintainer.

---

## Local Development Setup

### Host Bridge & Config Studio (Python 3.10+)

```bash
python3 -m venv .venv
# Linux / macOS
source .venv/bin/activate
# Windows PowerShell
# .\.venv\Scripts\Activate.ps1

pip install pillow   # Optional: required only for automatic GIF resizing/conversion & asset tools
```

The Linux host bridge (`host/knomi_usb_bridge.py`) and Config Studio (`host/knomi_studio.py`) use **pure Python stdlib** at runtime so they run cleanly on minimal Debian/Armbian and Buildroot hosts. Please avoid adding mandatory third-party runtime dependencies.

### Firmware (PlatformIO)

```bash
pip install platformio
pio run -d firmware
```

---

## Verification Checklist Before Opening a PR

Run the checks relevant to the files you touched:

```bash
# 1. Host unit tests (required for host/ or GIF pack changes)
python3 -m unittest discover -s host -v

# 2. Firmware build (required for firmware/ changes)
pio run -d firmware

# 3. Config Studio JS syntax check (if you edited HTML_PAGE in host/knomi_studio.py)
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

# 4. Installer shell syntax check (if you edited scripts/install.sh)
bash -n scripts/install.sh
```

---

## Hardware & Safety Guidelines

These invariants keep Knomi-USB print-safe and reliable during 24/7 printer operation:

- **Non-resetting serial open:** Always open the `CH340K` serial port with `DTR=False`, `RTS=False`, and `-hupcl`. Restarting the host service must never reset the ESP32-S3 or interrupt a print.
- **Explicit USB targeting:** Match `--serial-vid-pid 1a86:7522` (or explicit `--serial-port`) so other `CH340` devices (`1a86:7523`, e.g., MCUs or toolhead adapters) are never touched.
- **Allowlisted Klipper actions:** Any new `@K1A` touchscreen command must be strictly allowlisted, respect `--read-only` / `control_enabled`, and enforce safety interlocks (e.g., `can_extrude` and bounded temperatures/distances).
- **Avoid double SPI DMA init:** In `firmware/src/display_hal.cpp`, do **not** call `TFT_eSPI::initDMA()` after `g_tft.begin()` — on ESP32-S3 with `TFT_eSPI 2.5.0`, it re-initializes `SPI2_HOST` and aborts in `setup()`. Keep synchronous 80 MHz `pushColors`.
- **Keep scripts LF-only:** Shell scripts (`scripts/install.sh`, `host/services/S99knomi_usb`) must use Unix `LF` line endings.
- **No personal dumps or credentials:** Never commit full 16 MB flash backups, `klippy.log`, `presets.json`, or machine-specific secrets.

---

## Contributing Custom GIF Packs

Community GIF packs live under `host/gif_packs/<pack-id>/` and appear automatically in Config Studio's **GIF Packs** selector (keeping `host/default_gifs/` untouched as the lightweight default pack).

1. Create `host/gif_packs/<your-pack-id>/` using lowercase kebab-case.
2. Add LVGL-compatible animated GIFs (`<= 240×240`, `GIF89a` with a **Global Color Table**). Keep artwork inside `R <= 105 px` so outer bezels and Stealth Ring accents never clip it.
3. Add a `pack.json`:
   ```json
   {
     "name": "My Awesome Pack",
     "description": "Short description shown in Config Studio."
   }
   ```
4. Verify your GIFs pass compatibility checks with `normalize_gif_for_lvgl` and `inspect_gif_header` (see `host/test_bridge.py` for an example).
5. Ensure you have permission to redistribute the artwork under compatible terms. Do not include trademarked official logos without attribution or permission.

See [`docs/config-and-gifs.md`](docs/config-and-gifs.md) and [`docs/modifying-and-hacking.md`](docs/modifying-and-hacking.md) for full details.

---

## Pull Request Process

1. Fork the repository and create a feature/fix branch from `main`.
2. Keep PRs focused and concise with clear commit messages.
3. Update documentation if you add new config keys, protocol fields, CLI flags, or UI features.
4. Fill out the PR template checklist and include a screenshot or short video if you changed the on-screen UI or Config Studio.
