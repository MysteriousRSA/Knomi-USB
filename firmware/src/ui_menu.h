#ifndef UI_MENU_H
#define UI_MENU_H

#include <lvgl.h>
#include <stdbool.h>
#include <stdint.h>

#include "device_config.h"
#include "protocol.h"

using UiActionCallback = void (*)(const char *act, const char *extra_json);
using UiConfigChangedCallback = void (*)(bool reboot_requested);

void ui_menu_init(lv_obj_t *scr, DeviceConfig *cfg);
void ui_menu_set_action_callback(UiActionCallback cb);
void ui_menu_set_config_callback(UiConfigChangedCallback cb);
void ui_menu_apply_config(const DeviceConfig &cfg);

// Carousel pages: 1=Temps, 2=Extrude, 3=Move/Level, 4=Settings (0 & 5 owned by ui.cpp)
void ui_menu_show_page(uint8_t page, const TelemetryState &state, const DeviceConfig &cfg);

// Modal overlays (Print Controls, Temp Dial, Cancel/Reboot Confirm, Device Info)
bool ui_menu_has_overlay();
uint16_t ui_menu_rotation_angle(uint16_t saved);
void ui_menu_open_print_overlay(const TelemetryState &state, const DeviceConfig &cfg);
bool ui_menu_close_overlay();  // Closes active modal / returns to parent modal.
void ui_menu_force_close_overlay();

void ui_menu_update(uint8_t active_page, const TelemetryState &state, const DeviceConfig &cfg, bool is_stale);

#endif  // UI_MENU_H
