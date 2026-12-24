# Firmware (KNOMI V2 Wired Telemetry)

Custom **ESP32-S3R8** wired-USB telemetry firmware (PlatformIO, `espressif32@6.4.0`, Arduino framework, `lvgl@8.3.11`, `TFT_eSPI@2.5.0`, `ArduinoJson@^6.21.5`) — zero Wi-Fi, zero Moonraker, zero OTA webserver.

## Key Hardware Notes

- **MCU / Flash / PSRAM:** `ESP32-S3R8` (8 MB octal PSRAM, `qio_opi`) + external `GD25Q128E` (16 MB SPI flash, `DIO` image headers)
- **USB-UART Bridge:** `CH340K` (`VID 0x1A86`, `PID 0x7522` / `0x7523`) on `UART0` (`115200` baud)
- **Display:** `GC9A01` 240×240 round SPI (`MOSI=14`, `SCLK=18`, `CS=20`, `DC=19`, `RST=21`, `MISO=13` unused, `invertDisplay(1)`)
- **Backlight:** `AW9364` single-wire 16-step pulse dimmer on `GPIO12` (critical-section protected; not standard PWM)
- **Touch:** `CST816S` capacitive touch on `I2C0` (`SCL=1`, `SDA=2`, `IRQ=17`, `RST=16`) — tap or swipe left/right to switch between **KNOMI Auto** (animated eyes / heating gauge / 360° crimson printing screen), **KNOMI Temp Cards**, and **Pro Telemetry**
- **Wire protocol:** Framed `@K1,<json>*<CRC16>\n` input + 1 Hz `@K1R,<json>*<CRC16>\n` status heartbeat; enters dimmed **`STALE`** mode after `> 1.5 s` without a CRC-valid frame. See [`../docs/protocol.md`](../docs/protocol.md).

## Build & Flash (Windows PowerShell)

From `D:\Codex\Knomi-USB`:

```powershell
# Build firmware
.\.venv\Scripts\pio.exe run -d firmware

# Flash to KNOMI V2 (replace COM7 with your CH340K port)
.\.venv\Scripts\pio.exe run -d firmware -t upload --upload-port COM7

# Run Windows bench test (streams 4 Hz telemetry + 3 s STALE gap check)
.\.venv\Scripts\python.exe host\bench_sender.py --port COM7
```

Always keep a verified full 16 MB stock backup (`backups/knomi2_stock_full_16MB.bin`) before flashing. See [`../docs/feasibility-and-plan.md`](../docs/feasibility-and-plan.md) for 1-command stock restore instructions.
