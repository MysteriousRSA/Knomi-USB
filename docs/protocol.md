# Knomi-USB Serial Wire Protocol (v1)

## Transport

- **Interface:** USB-C via onboard WCH `CH340K` (`VID 0x1A86`, `PID 0x7522` / `0x7523`) wired to ESP32-S3 `UART0`.
- **Line settings:** `115200` baud, `8N1`, no hardware/software flow control.
- **Non-resetting host open rule:** The host MUST open the port with `DTR=False`, `RTS=False`, and hangup-on-close disabled (`-hupcl`) so opening, closing, or restarting the host service never triggers the `U16` (`EMH4T2R`) auto-download reset circuit.
- **UART0 noise immunity:** Because the ESP32-S3 ROM bootloader prints a startup banner on `UART0` at `115200` baud during hard reset, all protocol frames use an explicit start prefix, CRC-16 checksum, and newline terminator. Non-matching lines are ignored by both sides.

---

## Frame Structure

```text
@K1,<compact-json>*<CRC16_HEX>\n
```

- **Prefix:** `@K1,` for Host → Display telemetry frames (`@K1R,` for Display → Host status replies).
- **Payload:** Single-line compact UTF-8 JSON object (no embedded `\r` or `\n`).
- **Delimiter:** `*` (the last `*` before `\n` separates the framed payload from the checksum).
- **Checksum:** 4 uppercase hexadecimal digits of **CRC-16/CCITT-FALSE** (`poly = 0x1021`, `init = 0xFFFF`, `refin = false`, `refout = false`, `xorout = 0x0000`) computed over all ASCII/UTF-8 bytes from `@` through the byte immediately preceding `*` (e.g. `@K1,{"seq":1,...}`).
- **Terminator:** `\n` (`\r\n` is accepted).
- **Max frame length:** `1536` bytes including prefix, CRC, and newline (`KNOMI_MAX_FRAME_LEN`).

---

## Host → Display Telemetry Frame (`@K1,`)

Sent at `4–10 Hz` while the host service is running (recommended default: `4 Hz`, matching Klipper's `SUBSCRIPTION_REFRESH_TIME = 0.25 s`).

```json
{
  "seq": 42,
  "st": "printing",
  "ks": "ready",
  "nt": 215.2,
  "ntg": 220.0,
  "bt": 60.1,
  "btg": 60.0,
  "pr": 0.435,
  "v": 185.4,
  "ev": 12.8,
  "a": 12000,
  "fu": 4120.5
}
```

| Field | Type | Required | Units / Values | Klipper Source |
|---|---|---|---|---|
| `seq` | uint32 | Yes | Monotonic counter | Host daemon |
| `st` | string | Yes | `standby`, `printing`, `paused`, `complete`, `cancelled`, `error`, `offline` | `print_stats.state` (or `offline` when Moonraker printer telemetry is unavailable) |
| `ks` | string | No | `ready`, `startup`, `shutdown`, `error`, `disconnected` | `webhooks.state` |
| `nt` | float | Yes | °C | `extruder.temperature` |
| `ntg` | float | Yes | °C (`0` when off) | `extruder.target` |
| `bt` | float | Yes | °C | `heater_bed.temperature` |
| `btg` | float | Yes | °C (`0` when off) | `heater_bed.target` |
| `pr` | float | Yes | `0.0` to `1.0` | `display_status.progress` (fallback: `virtual_sdcard.progress`) |
| `v` | float | Yes | mm/s | `motion_report.live_velocity` |
| `ev` | float | Yes | mm/s (`>0` extruding, `<0` retracting) | `motion_report.live_extruder_velocity` |
| `a` | float | Yes | mm/s² | `toolhead.max_accel` |
| `fu` | float | No | mm | `print_stats.filament_used` |
| `act` | string | No | `homing`, `probing`, `qgling`, `heating_nozzle`, `heating_bed` | Optional `gcode_macro _KNOMI_STATUS` |
| `ct` / `ctg` | float | No | °C | Optional `heater_generic chamber` / `temperature_fan chamber_*` |
| `fn` | string | No | Shortened basename | `print_stats.filename` (active/paused/complete) |
| `et` / `rem` | uint32 | No | seconds | `print_stats.print_duration` & estimated remaining time |
| `ly` / `lt` | uint16 | No | layer index | `print_stats.info.current_layer` / `total_layer` |
| `fan` | int | No | `0`–`100` % | `fan.speed * 100` |
| `caps` | uint16 | No | Capability bitmask | `control`, `qgl`, `ztilt`, `bed_mesh`, `can_extrude`, `load`, `unload`, `chamber_heater` |
| `host` | string | No | e.g. `kevin.local:6969` | Config Studio URL (sent periodically, cached on display) |
| `bl` | int | No | `1`–`16` | Optional `AW9364` backlight override |

---

## USB-C Configuration (`@K1C,`) & GIF Management (`@K1G,`)

All management frames share the exact same CRC-16/CCITT-FALSE framing (`@PREFIX,<json>*<CRC16>\n`, max 640 bytes):

- **Device Config (`@K1C,` → `@K1CR,`):**
  - `{"op":"get"}` — returns persisted `/config.json` (`accent`, `value`, `bed`, `bg`, `brightness`, `stale_brightness`, `rotation`, `rotation_deg`, `default_page`, `use_gifs`, `print_gif`, `gif_temps`, `sleep_min`, `sleep_brightness`, `complete_sec`, `presets`)
  - `rotation_deg` sets the clockwise angle as an integer from 0° to 359°. It takes precedence when both fields are present. Replies also return the nearest legacy `rotation` ID. IDs `0`, `1`, `2`, `3` correspond to 0°, 90°, 180°, 270° and IDs `4`, `5`, `6`, `7` correspond to 45°, 135°, 225°, 315°.
  - `{"op":"set",...}` — updates, saves to LittleFS, and applies live immediately. Also accepts color aliases `primary` (`accent`) and `secondary` (`bed`). `sleep_brightness` is `0` (backlight off / sleep) or `1–15` (dimmed backlight when idle). `complete_sec` is `0` (show completed state until cleared) or `1–7200` (seconds before returning to idle/standby).
  - `{"op":"reset"}` — restores default settings without removing GIFs
  - `{"op":"reboot"}` — flushes ACK and performs a clean `ESP.restart()`
  - `{"op":"factory_reset"}` — removes `/gifs/*` and `/config.json`, restores defaults, and reboots
- **Touch Printer Actions (`@K1A,` → `@K1AR,`):**
  - Display emits `@K1A,{"id":<seq>,"act":"<action>",...}*XXXX\n` for allowlisted controls (`home`, `level`, `bed_mesh`, `motors_off`, `cooldown`, `pause`, `resume`, `cancel`, `set_temp`, `preheat`, `extrude`, `load_filament`, `unload_filament`).
  - Host validates safety interlocks (read-only flag, `can_extrude`, bounded temps/distances) and replies `@K1AR,{"id":<seq>,"ok":1|0,"msg":"...","err":"..."}*XXXX\n`.
- **GIF Pack Management (`@K1G,` → `@K1GR,`):**
  - `{"op":"list"}` — returns LittleFS `total`/`used`, `psram` size, and installed `/gifs/<slot>.gif` entries
  - `{"op":"put","n":"<slot>","s":<bytes>}` — starts atomic temp-file upload
  - `{"op":"data","i":<chunk_idx>,"d":"<base64>"}` — writes up to 240 raw bytes per CRC-checked chunk
  - `{"op":"end","n":"<slot>","crc":"<CRC16_HEX>"}` — verifies total size + full-file CRC-16, atomically commits `/gifs/<slot>.gif`, and hot-reloads UI
  - `{"op":"del","n":"<slot>"}` — deletes `/gifs/<slot>.gif` and reverts immediately to vector UI

---

## Display → Host Status Reply (`@K1R,`)

Emitted once per second by the firmware (read-only diagnostic heartbeat; safe to ignore if the host only writes):

```text
@K1R,{"fw":"0.9.10","seq":42,"ok":42,"bad":0,"stale":0,"cr":1}*XXXX\n
```

| Field | Type | Meaning |
|---|---|---|
| `fw` | string | Firmware version |
| `seq` | uint32 | Last accepted host `seq` |
| `ok` | uint32 | Total CRC-valid telemetry frames accepted since boot |
| `bad` | uint32 | Total malformed or bad-CRC frames rejected since boot |
| `stale` | uint8 | `1` if display is currently in `STALE` / `NO LINK` state, `0` if live |
| `cr` | uint32 | Config revision counter (increments on on-device Settings edits so host refreshes cache) |

---

## Stale-Data & Recovery Semantics

- **Before first valid frame:** Display shows **`NO LINK`** and placeholder values (`--`), waiting passively on `UART0`.
- **Freshness threshold:** `3000 ms` (`3.0 s`).
- **When `millis() - last_valid_rx_ms > 3000`:**
  - Display enters **`STALE`** mode immediately, dims telemetry values to signal outdated readings, and shows the elapsed link age (`STALE 2s`, `STALE 12s`, etc.).
  - Backlight dims gently (level `10/16`) while keeping values legible.
- **Recovery:** The very first CRC-valid `@K1,` frame immediately clears `STALE` / `NO LINK`, restores full brightness (`16/16` or `bl`), and resumes live rendering.
