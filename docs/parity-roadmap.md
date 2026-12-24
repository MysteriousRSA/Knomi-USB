# Knomi-USB Stock Feature Parity Roadmap (`v0.5.0` -> `v1.0.0`)

This roadmap brings **Knomi-USB** to full feature parity with the stock BigTreeTech KNOMI V2 firmware while keeping **zero Wi-Fi, zero Moonraker, direct Klipper/Kalico Unix socket telemetry, USB-C reliability, and the embedded Config Studio (`:6969`)**.

## Phase 1 (`v0.5.0`) — Bidirectional Touch Protocol & Opt-In Klipper Control Bridge
- Native rotation-aware `CST816S` LVGL pointer input (`lv_indev_drv_t`) + 4-way swipe gestures (`Left`, `Right`, `Up`, `Down`).
- CRC-16 framed `@K1A` (Display -> Host action request) and `@K1AR` (Host -> Display ACK/error toast) protocol.
- Opt-in printer control (`--allow-control` + Config Studio toggle) with strict allowlisted Klipper `gcode/script` execution.
- Automatic Klipper `objects/list` capability discovery (`quad_gantry_level`, `z_tilt`/`z_tilt_ng`, `bed_mesh`, `fan`, `LOAD_FILAMENT`/`UNLOAD_FILAMENT`, `extruder.can_extrude`) broadcast to the display.

## Phase 2 (`v0.6.0`) — Touch Control Menus (Temperature, Home/Level, Extruder)
- Swipe-up Control Hub on the 240x240 display:
  - **Temperatures:** Nozzle & Bed +/-5/+/-10°C step controls, quick presets (PLA, PETG, ABS, Cooldown), confirm button.
  - **Home & Leveling:** Home All (`G28`), dynamic QGL / Z-Tilt button, Bed Mesh (`BED_MESH_CALIBRATE`), Motors Off (`M84`).
  - **Extruder / Filament:** Extrude/Retract (`10 / 25 / 50 mm`) with `can_extrude` cold-extrusion interlock + optional `LOAD_FILAMENT` / `UNLOAD_FILAMENT`.
- Non-blocking on-screen action toast banner for live host feedback.

## Phase 3 (`v0.7.0`) — Active Print Controls & Rich Print Telemetry
- Print Control Drawer during active prints: **Pause**, **Resume**, and two-step confirmed **Cancel Print**.
- Extended telemetry: shortened filename, elapsed + ETA, `current_layer / total_layer`, and part-cooling fan `%`.
- Dedicated fallback views/GIF hooks for `paused`, `heated`, `print_ok`, and `error`/`shutdown`.
- Copyable `_KNOMI_STATUS` Klipper macro snippet inside Config Studio.

## Phase 4 (`v0.8.0`) — On-Device Settings, Device Info & Idle Screen Sleep
- **On-device Settings screen:** Brightness, rotation, GIF toggle, idle sleep timeout, and reboot (persisted to `/config.json` and synced to Config Studio).
- **Device Info screen:** Firmware version, Klipper/Kalico state, Studio URL, USB CRC counters, and LittleFS storage usage.
- **Idle Screen Sleep:** Configurable backlight-off when idle and cool; wake-on-touch swallows the wake tap cleanly.

## Phase 5 (`v0.9.0` — Current) — Web UI `.bin` Firmware Updater & Polish
- Browser `.bin` firmware updater in Config Studio (`:6969`) with ESP32-S3 header validation, clean serial handoff to `esptool`, live progress, and automatic reconnect (preserving `/gifs/` and `/config.json`).
- Adaptive light/dark contrast palette, BTT-inspired circular `56×56` icon medallions, and strict bezel-safe `R <= 90 px` touch layout across every page and menu screen.
- Updated 240×240 interactive simulator in Config Studio and `v0.9.0` documentation.
- *Note: `v1.0.0` release tag held pending explicit user sign-off.*
