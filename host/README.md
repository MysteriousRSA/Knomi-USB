# Host Bridge & Stealth Studio (`klippy_uds` → USB Serial)

Klipper/Kalico Unix-socket bridge daemon (`knomi_usb_bridge.py`) with embedded **Stealth Studio** Web UI (`:6969`), safe allowlisted touchscreen control, and USB-C GIF pack management.

## Highlights

- **Pure Python 3 stdlib on Linux:** Zero mandatory third-party packages (`termios`/`fcntl`/`socket`/`select`). Optional `python3-pil` (Pillow) enables automatic `<=240×240 GIF89a+GCT` conversion for uploaded GIFs.
- **Zero Moonraker / Wi-Fi dependency:** Connects directly to Klipper/Kalico's local Unix socket (`objects/list` + `objects/subscribe`).
- **Safe Allowlisted Touch Control:** Touchscreen actions (`@K1A`) are enabled by default and strictly allowlisted with cold-extrusion interlocks and bounded temperatures/distances. Pass `--read-only` (or flip the toggle in **System**) for monitor-only mode.
- **Non-resetting CH340K open:** Clears `HUPCL`, `DTR`, and `RTS` so restarting the daemon never resets the ESP32-S3 or interrupts a print.
- **Exact USB targeting:** Supports `--serial-port /dev/serial/by-path/...` or sysfs `--serial-vid-pid 1a86:7522` matching so other `1a86:7523` CH340 devices are never touched.
- **Zero-Contention Web UI:** Stealth Studio (`:6969`) shares the bridge's live serial port cleanly.

## Files

- [`knomi_usb_bridge.py`](knomi_usb_bridge.py) — Linux/Windows bridge daemon with adaptive idle throttling, chamber & capability auto-detection, `_KNOMI_STATUS` support, allowlisted `@K1A` control, `.bin` updater, and embedded `:6969` Web UI
- [`knomi_studio.py`](knomi_studio.py) — **Stealth Studio** Web UI (`Appearance`, `Display`, `GIFs`, `System`) with live 240×240 Display Twin, Primary/Secondary/Values/Background theme colors, Idle Dim/Sleep, preset sharing, and GIF pack installer
- [`knomi_gifs.py`](knomi_gifs.py) — USB-C GIF & config CLI + client library (supports `.gif` and LVGL `.c` arrays)
- [`generate_default_gifs.py`](generate_default_gifs.py) — Pure-stdlib generator for `default_gifs/`
- [`default_gifs/`](default_gifs/) — Lightweight default Stealth Visor GIF pack (5 slots, ~109 KB)
- [`gif_packs/`](gif_packs/) — Optional user-selectable GIF packs (includes `boykisser-dark/`)
- [`bench_sender.py`](bench_sender.py) — Synthetic telemetry generator for bench testing
- [`test_bridge.py`](test_bridge.py) — Unit tests (`20` tests covering CRC, UDS merge, clamping, `_KNOMI_STATUS`, interlocks, GIF validation, packs, presets, idle dim, and Studio UI)
- [`services/knomi-usb.service`](services/knomi-usb.service) — `systemd` unit template (Armbian/Debian/Pi)
- [`services/S99knomi_usb`](services/S99knomi_usb) — BusyBox/SysV init template (rooted Creality K1 Max)

## Quick Usage

```bash
# Dry-run directly against a live Klipper Unix socket (no serial touched)
python3 host/knomi_usb_bridge.py --dry-run

# Run live against KNOMI V2 matched by CH340K VID:PID with Stealth Studio on :6969
python3 host/knomi_usb_bridge.py --serial-vid-pid 1a86:7522 --web-host 0.0.0.0 --web-port 6969

# Monitor-only (disable touchscreen Klipper G-code control)
python3 host/knomi_usb_bridge.py --serial-vid-pid 1a86:7522 --read-only
```

## Testing

```bash
python3 -m unittest discover -s host -v
```
