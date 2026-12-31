#ifndef DEVICE_CONFIG_H
#define DEVICE_CONFIG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct DeviceConfig {
    uint32_t accent_hex;       // Primary KNOMI accent (default 0xC02F30)
    uint32_t value_hex;        // Primary value/gold color (default 0xFFD164)
    uint32_t bed_hex;          // Bed accent color (default 0x38BDF8)
    uint32_t bg_hex;           // Background color (default 0x000000)
    uint8_t  brightness;       // Live AW9364 brightness 1..16 (default 16)
    uint8_t  stale_brightness; // Stale AW9364 brightness 1..16 (default 10)
    uint8_t  rotation;         // Display rotation ID (see display_rotation.h)
    uint8_t  default_page;     // 0=Auto, 1=Temp Cards, 2=Pro Telemetry
    bool     use_gifs;         // Play installed LittleFS GIFs when available
    bool     print_gif;        // Use printing.gif during printing instead of 360% gauge
    bool     gif_temps;        // Show compact N/B temperature pill below standby GIFs
    uint16_t pla_noz;          // Configurable PLA nozzle preset (°C, default 210)
    uint16_t pla_bed;          // Configurable PLA bed preset (°C, default 60)
    uint16_t petg_noz;         // Configurable PETG nozzle preset (°C, default 240)
    uint16_t petg_bed;         // Configurable PETG bed preset (°C, default 80)
    uint16_t abs_noz;          // Configurable ABS nozzle preset (°C, default 255)
    uint16_t abs_bed;          // Configurable ABS bed preset (°C, default 105)
    uint8_t  sleep_min;        // Idle backlight timeout in minutes (0 = disabled)
    uint8_t  sleep_brightness; // Idle brightness: 0 = backlight off (sleep), 1..15 = dimmed
    uint16_t complete_sec;     // Seconds to show completed animation before idle (0 = until cleared)
};

void device_config_defaults(DeviceConfig &cfg);
bool device_config_load(DeviceConfig &cfg);
bool device_config_save(const DeviceConfig &cfg);

// Handles a validated `@K1C,<json>` command, updating `cfg` & persisting if changed.
// Sets `changed = true` when config was modified, `reboot_requested = true` on reboot/factory_reset,
// and writes framed `@K1CR,...*XXXX\n` to `reply_out`.
void device_config_handle_command(
    const char *json_str,
    DeviceConfig &cfg,
    bool &changed,
    bool &reboot_requested,
    char *reply_out,
    size_t reply_out_size
);

#endif  // DEVICE_CONFIG_H
