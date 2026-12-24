# Firmware (KNOMI V2 Wired Telemetry)

Planned custom **ESP32-S3R8** firmware (PlatformIO, `espressif32@6.4.0`, Arduino framework, `lvgl v8.3.7`, `TFT_eSPI v2.5.0`) adapted from `bigtreetech/KNOMI` (`firmware` branch @ `0c0cda214377b94b90efed274ba51b04d25c6e89`).

## Key Hardware Notes

- **MCU / Flash / PSRAM:** `ESP32-S3R8` (8 MB octal PSRAM, `qio_opi`) + external `GD25Q128E` (16 MB SPI flash, `DIO` image headers)
- **USB-UART Bridge:** `CH340K` on `UART0` (`U0TXD`/`U0RXD`), shared with ROM bootloader at 115200 baud
- **Display:** `GC9A01` 240×240 round SPI (`MOSI=14`, `SCLK=18`, `CS=20`, `DC=19`, `RST=21`, `MISO=13` unused)
- **Backlight:** `AW9364` single-wire 16-step pulse dimmer on `GPIO12` (not standard PWM)
- **Touch / IMU:** `CST816S` (`IRQ=17`, `RST=16`) and `LIS2DW12` (`0x19`) on `I2C0` (`SCL=1`, `SDA=2`)

Always back up the full 16 MB flash (`0x0` size `0x1000000`) before flashing. See [`../docs/feasibility-and-plan.md`](../docs/feasibility-and-plan.md) for verified offsets, checksums, and the required LVGL v8.3.7 patch.
