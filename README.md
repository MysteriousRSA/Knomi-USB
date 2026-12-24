# Knomi-USB

Wired USB telemetry display for the **BigTreeTech KNOMI V2** (`ESP32-S3R8` + `CH340K` + `GC9A01`), built for Klipper hosts (including rooted **Creality K1 Max**) **without Wi-Fi** and **without Moonraker**.

## Why

If a KNOMI V2's `ANT2` MHF Wi-Fi antenna connector is damaged, its USB-C port (`CH340K` UART0 bridge), 5 V power path, and 1.28" 240×240 round IPS touchscreen remain fully functional. This project replaces the Wi-Fi/Moonraker loop with a read-only USB serial link fed directly from Klipper's local Unix domain socket (`-a /tmp/klippy_uds`).

## Target Architecture

```text
Klipper (klippy.py -a /tmp/klippy_uds)
        │  0x03-framed JSON (read-only objects/subscribe)
        ▼
Standalone Linux Host Daemon (host/)
        │  USB-C serial (CH340K, 115200 baud, DTR/RTS low, -hupcl)
        │  Framed telemetry packets with CRC + sequence
        ▼
KNOMI V2 Custom Firmware (firmware/)
        └─ GC9A01 240×240 IPS + AW9364 backlight + STALE indicator (>1.5 s)
```

Key design goals:
- **Zero Moonraker / Wi-Fi dependency**
- **Read-only v1** (no G-code execution or printer control)
- **Print-safe unplug/reboot:** disconnecting or resetting the display never interrupts an active Klipper print
- **Explicit stale-data detection & automatic recovery** across USB replug and Klipper restarts

## Repository Layout

- [`docs/feasibility-and-plan.md`](docs/feasibility-and-plan.md) — Verified hardware path, architecture comparison, K1 Max fork audit, stock recovery offsets/checksums, telemetry mapping, and phased implementation plan
- [`docs/protocol.md`](docs/protocol.md) — Framed `@K1,<json>*<CRC16>\n` serial telemetry protocol and `STALE` / recovery semantics
- [`firmware/`](firmware/README.md) — Custom ESP32-S3R8 wired telemetry firmware (PlatformIO / Arduino / LVGL 8.3.11 / `GC9A01` / `AW9364`)
- [`host/`](host/README.md) — Standalone pure-stdlib Linux host daemon (`klippy_uds` → USB serial), bench sender, unit tests, and `systemd` / SysV service scripts

## Status

- **Phase 0 & 1 — Complete:** Target KNOMI V2 verified on `CH340K` (`VID 0x1A86`, `PID 0x7522`, `ESP32-S3 rev v0.2`, 8 MB OPI PSRAM, 16 MB `GD25Q128E` flash); full 16 MB stock backup captured and verified byte-for-byte against upstream hashes.
- **Phase 2 — Complete (`v0.2.0`):** Custom wired-telemetry firmware built (`DIO`, 16 MB), flashed, and bench-verified on real hardware with KNOMI-style black/crimson/gold UI (animated eyes, heating gauge, 360° crimson printing screen, temp cards, pro telemetry, `CST816S` touch paging, `> 1.5 s` `STALE` + auto-recovery, and non-resetting serial open/close).
- **Phase 3 — Complete:** Standalone zero-dependency Linux host bridge (`host/knomi_usb_bridge.py`) tested live read-only against Klipper/Kalico UDS (`klippy.sock`) and end-to-end into the KNOMI V2 (`50/50` frames accepted, `bad: 0`, zero Moonraker dependency).
- **Phase 4 — In Progress:** `knomi-usb.service` deployed and running on `kevin.local` (`--serial-vid-pid 1a86:7522`), ready for direct USB plug-in and unplug/replug & Moonraker-stopped acceptance tests.

## Upstream References

- [bigtreetech/KNOMI](https://github.com/bigtreetech/KNOMI) (`master` @ `2afe62e1dd25622209307b3249e4d8d0f6cedf3f`, `firmware` @ `0c0cda214377b94b90efed274ba51b04d25c6e89`)
- [CrealityOfficial/K1_Series_Klipper](https://github.com/CrealityOfficial/K1_Series_Klipper) (`main` @ `e09f36e6ada60e5467b0bef731a96263b5d8095b`)
