# Host Bridge Service (`klippy_uds` → USB Serial)

Standalone read-only Klipper UDS → KNOMI V2 USB serial telemetry daemon (`knomi_usb_bridge.py`).

## Highlights

- **Pure Python 3 stdlib on Linux:** Zero third-party packages required (`termios`/`fcntl`/`socket`/`select`) — runs cleanly on Debian/Armbian (e.g. `kevin.local`) and Buildroot/BusyBox (Creality K1 Max).
- **Strictly read-only Klipper UDS:** Only calls `info`, `objects/list`, and `objects/subscribe` (`0x03`-framed JSON). Never executes G-code or edits `printer.cfg`.
- **Zero Moonraker / Wi-Fi dependency:** Keeps streaming even with Moonraker stopped and Wi-Fi disconnected.
- **Non-resetting CH340K open:** Clears `HUPCL`, `DTR`, and `RTS` so opening, closing, or restarting the service never resets the ESP32-S3.
- **Safe USB targeting:** Supports explicit `--serial-port /dev/serial/by-path/...` or exact Linux sysfs `--serial-vid-pid 1a86:7522` matching so another `1a86:7523` CH340 device on the same host is never touched.
- **Independent reconnect loops:** Unplugging/replugging the KNOMI or restarting Klipper recovers automatically with backoff and zero impact on active prints.

## Files

- [`knomi_usb_bridge.py`](knomi_usb_bridge.py) — Standalone Linux/Windows bridge daemon with adaptive idle throttling, `gcode_macro _KNOMI_STATUS` support, and embedded port `6969` Web UI
- [`knomi_studio.py`](knomi_studio.py) — Browser-based **Knomi-USB Config Studio** UI with interactive 240×240 live display preview, themes, rotation, brightness, and GIF pack manager
- [`knomi_gifs.py`](knomi_gifs.py) — USB-C GIF & config CLI + client library (supports standard `.gif` and LVGL `.c` GIF arrays)
- [`bench_sender.py`](bench_sender.py) — Synthetic telemetry generator for Windows/Linux firmware bench tests
- [`test_bridge.py`](test_bridge.py) — Unit tests (CRC vector, incremental UDS merge, clamping, `_KNOMI_STATUS`, idle throttling, GIF `.c` extraction, command framing)
- [`services/knomi-usb.service`](services/knomi-usb.service) — `systemd` unit template (Armbian/Debian/Pi)
- [`services/S99knomi_usb`](services/S99knomi_usb) — BusyBox/SysV init template (rooted Creality K1 Max)

## Quick Usage

```sh
# Dry-run directly against a live Klipper Unix socket (read-only, no serial touched)
python3 knomi_usb_bridge.py --socket /home/riccorbypro/printer_data/comms/klippy.sock --dry-run

# Run live against KNOMI V2 matched by CH340K VID:PID (1a86:7522)
python3 knomi_usb_bridge.py --socket /home/riccorbypro/printer_data/comms/klippy.sock --serial-vid-pid 1a86:7522 --hz 4
```

## Testing

```powershell
# Run unit tests locally
.\.venv\Scripts\python.exe -m unittest discover -s host -v
```
