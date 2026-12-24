# Host Bridge Service (`klippy_uds` → USB Serial)

Planned standalone Linux service for Klipper hosts (including rooted Creality K1 Max running Buildroot/BusyBox on Ingenic X2000 MIPS).

## Design Requirements

- Connects read-only to Klipper's local Unix domain socket (e.g. `/tmp/klippy_uds`) using `0x03`-delimited JSON (`info`, `objects/list`, `objects/subscribe`).
- Opens the KNOMI V2 `CH340K` serial port with `DTR=False`, `RTS=False`, and hangup-on-close disabled (`-hupcl`) so opening/closing the port or restarting the daemon never resets the ESP32-S3 via `U16` (`EMH4T2R`).
- Sends framed telemetry packets with sequence number and CRC at 4–10 Hz (`115200` baud).
- Runs independent reconnect loops for both `/tmp/klippy_uds` and `/dev/serial/by-id/...` with backoff.
- Works with Wi-Fi offline and Moonraker stopped.
- Supports a `--dry-run` mode printing parsed telemetry to stdout without touching serial hardware.
