# Host Bridge & Stealth Studio (Moonraker → USB Serial)

Moonraker API bridge daemon (`knomi_usb_bridge.py`) with embedded **Stealth Studio** Web UI (`:6969`), safe allowlisted touchscreen control, and USB-C GIF pack management.

## Highlights

- **Pure Python 3 stdlib on Linux:** Zero mandatory third-party packages (`termios`/`fcntl`/`socket`/`select`). Optional `python3-pil` (Pillow) enables automatic `<=240×240 GIF89a+GCT` conversion for uploaded GIFs.
- **Moonraker:** Reads Klipper/Kalico telemetry through `/printer/objects/query` and sends allowlisted actions through `/printer/gcode/script`.
- **Safe Allowlisted Touch Control:** Touchscreen actions (`@K1A`) are enabled by default and strictly allowlisted with cold-extrusion interlocks and bounded temperatures/distances. Pass `--read-only` (or flip the toggle in **System**) for monitor-only mode.
- **Non-resetting CH340K open:** Clears `HUPCL`, `DTR`, and `RTS` so restarting the daemon never resets the ESP32-S3 or interrupts a print.
- **Exact USB targeting:** Supports `--serial-port /dev/serial/by-path/...` or sysfs `--serial-vid-pid 1a86:7522` matching so other `1a86:7523` CH340 devices are never touched.
- **Zero-Contention Web UI:** Stealth Studio (`:6969`) shares the bridge's live serial port cleanly.

## Files

- [`knomi_usb_bridge.py`](knomi_usb_bridge.py) — Linux/Windows bridge daemon with adaptive idle throttling, chamber & capability auto-detection, `_KNOMI_STATUS` support, allowlisted `@K1A` control, `.bin` updater, and embedded `:6969` Web UI
- [`knomi_moonraker.py`](knomi_moonraker.py) — Moonraker HTTP client, printer object discovery, reconnect loop and connection settings
- [`knomi_studio.py`](knomi_studio.py) — **Stealth Studio** Web UI (`Appearance`, `Display`, `GIFs`, `HBB`, `System`) with live 240×240 Display Twin, Primary/Secondary/Values/Background theme colors, Idle Dim/Sleep, preset sharing, and GIF pack installer
- [`knomi_hbb.py`](knomi_hbb.py) — BTT HBB USB input, persistent button bindings, and printer status LEDs
- [`knomi_gifs.py`](knomi_gifs.py) — USB-C GIF & config CLI + client library (supports `.gif` and LVGL `.c` arrays)
- [`generate_default_gifs.py`](generate_default_gifs.py) — Pure-stdlib generator for `default_gifs/`
- [`default_gifs/`](default_gifs/) — Lightweight default Stealth Visor GIF pack (5 slots, ~109 KB)
- [`gif_packs/`](gif_packs/) — Optional user-selectable GIF packs (includes `boykisser-dark/`)
- [`bench_sender.py`](bench_sender.py) — Synthetic telemetry generator for bench testing
- [`test_bridge.py`](test_bridge.py) — Bridge, serial protocol, action interlock, GIF and Studio unit tests
- [`test_moonraker.py`](test_moonraker.py) — HTTP integration tests for telemetry, actions, authentication and Studio settings
- [`services/knomi-usb.service`](services/knomi-usb.service) — `systemd` unit template (Armbian/Debian/Pi)
- [`services/S99knomi_usb`](services/S99knomi_usb) — BusyBox/SysV init template (rooted Creality K1 Max)

## Quick Usage

```bash
# Print telemetry from local Moonraker without opening the serial port
python3 host/knomi_usb_bridge.py --dry-run

# Run live against KNOMI V2 matched by CH340K VID:PID with Stealth Studio on :6969
python3 host/knomi_usb_bridge.py --serial-vid-pid 1a86:7522 --web-host 0.0.0.0 --web-port 6969

# Monitor-only (disable touchscreen Klipper G-code control)
python3 host/knomi_usb_bridge.py --serial-vid-pid 1a86:7522 --read-only
```

## Moonraker settings

The bridge defaults to `http://127.0.0.1:7125`. In the embedded Studio, open **System → Moonraker Connection**. Enter the Moonraker base URL, including the port for a direct connection or the path prefix for a reverse proxy. The API key is optional for trusted clients. Leaving the key field blank on an existing URL keeps its saved key. Use **Clear saved key** to remove it, or enter a new key when switching URLs.

Studio applies connection changes immediately and saves them in `moonraker.json` beside the bridge. This file contains the API key and is created with owner-only permissions on Linux. Studio's responses show only whether a key is saved. Keep Studio on a trusted network.

For headless runs, set the initial URL with `--moonraker-url` and supply the key through `KNOMI_MOONRAKER_API_KEY` if needed. Saved settings take precedence. Use `--moonraker-config` to choose a different settings file.

## BTT HBB

Install the [HBB Fe firmware](../firmware/hbb/README.md), then plug it into the bridge host. Linux automatically discovers a single Stealth Studio HBB via `/dev/serial/by-id/`. Use `--hbb-port` to specify a port when more than one board is connected or when running the bridge on Windows.

Open **HBB** in the embedded Studio to change press and hold actions. Bindings are saved in `hbb.json` beside the bridge. A button with a hold action runs its tap action on release if you let go before 0.75 seconds. The software emergency stop runs on press and requires the bridge and Moonraker connection. **System → Printer Control** governs HBB and display actions together.

When Klipper reports a shutdown or error, tap the emergency stop key to request a firmware restart or hold it for 0.75 seconds to restart the Klipper service. Hold also works if Moonraker reports that the Klipper service is disconnected. Use a fresh press after the shutdown to recover.

On the default temperature buttons, tap to cycle the target or hold to turn off that heater. For saved bindings, select **Cool down bed** or **Cool down nozzle** in the corresponding **Hold** dropdown.

| Key | Press / tap | Hold |
| --- | --- | --- |
| 1 | Home X/Y | Home all axes |
| 2 | Z tilt, homing first if needed | Disable motors |
| 3 | Extrude 50 mm | Retract 50 mm |
| 4 | Emergency stop, or firmware restart after shutdown or error | Restart the Klipper service when down |
| 5 | Pause or resume | Cancel while printing |
| 6 | Cycle bed through 50, 65, 80, 100 °C, and off | Turn off the bed heater |
| 7 | Cycle nozzle through 220, 240, 260, 280, 300 °C, and off | Turn off the nozzle heater |

## Testing

```bash
python3 -m unittest discover -s host -v
```
