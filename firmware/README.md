# Firmware (KNOMI V2 Wired Telemetry — `v0.9.8`)

Custom **ESP32-S3R8** wired-USB telemetry and touch-control firmware (PlatformIO, `espressif32@6.4.0`, Arduino framework, `lvgl@8.3.11`, `TFT_eSPI@2.5.0`, `ArduinoJson@^6.21.5`, `-O2`). The display receives printer telemetry from the USB host bridge.

## Key Hardware Notes

- **MCU / Flash / PSRAM:** `ESP32-S3R8` (8 MB octal PSRAM, `qio_opi`) + external `GD25Q128E` (16 MB SPI flash, `DIO` image headers)
- **USB-UART Bridge:** `CH340K` (`VID 0x1A86`, `PID 0x7522` / `0x7523`) on `UART0` (`115200` baud)
- **Display:** `GC9A01` 240×240 round SPI @ 80 MHz (`MOSI=14`, `SCLK=18`, `CS=20`, `DC=19`, `RST=21`, `MISO=13` unused, `invertDisplay(1)`) using a 60-line internal SRAM strip buffer (`28.8 KB`) with synchronous zero-swap `pushColors`
- **Backlight:** `AW9364` single-wire 16-step pulse dimmer on `GPIO12` (critical-section protected; supports live, stale, and configurable idle **Dim** vs. **Sleep** brightness)
- **Touch:** `CST816S` capacitive touch on `400 kHz` `I2C0` (`SCL=1`, `SDA=2`, `IRQ=17`, `RST=16`, `100 Hz` report rate, `12 ms` LVGL poll, `20 px` instant in-flight swipes)
- **UI (AB-1 Stealth Ring, 6 pages):** `Home` (Stealth Visor eyes / GIF / Printing / Heating), `Temps` (270° circular dial), `Extrude`, `Move & Level` (curved radial sectors), `Settings` (long-press `SLP`/`DIM` to toggle Sleep vs. Dim), and `Pro Telemetry`, plus Print Control / Confirm / Info overlays
- **Performance:** In-RAM GIF slot cache (`g_slot_cache`), dirty-key UI tracking, `delay(1)` loop cadence, and `10 s` hardware watchdog
- **Wire protocol:** Framed `@K1/@K1C/@K1G/@K1A` CRC-16 packets + 1 Hz `@K1R` heartbeat; enters dimmed **`STALE`** mode after `> 1.5 s` without a CRC-valid frame. See [`../docs/protocol.md`](../docs/protocol.md).

## Build & Flash

```bash
# Build firmware
pio run -d firmware

# Flash full image via PlatformIO (replace port as needed)
pio run -d firmware -t upload --upload-port /dev/ttyUSB1

# App-only update via esptool (preserves /gifs/ and /config.json)
esptool --chip esp32s3 --port /dev/ttyUSB1 --baud 460800 \
  write-flash --flash-mode dio --flash-size 16MB \
  0x10000 firmware/.pio/build/knomiv2_usb/firmware.bin

# Run synthetic bench test (4 Hz telemetry + 3 s STALE gap check)
python3 host/bench_sender.py --port /dev/ttyUSB1
```

Always keep a verified full 16 MB stock backup (`backups/knomi2_stock_full_16MB.bin`) before flashing. See [`../docs/modifying-and-hacking.md`](../docs/modifying-and-hacking.md) for UI/asset customization and troubleshooting, and [`../docs/feasibility-and-plan.md`](../docs/feasibility-and-plan.md) for stock recovery details.
