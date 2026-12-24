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

bool ui_menu_is_open();
void ui_menu_open_hub(const TelemetryState &state, const DeviceConfig &cfg);
void ui_menu_close();
bool ui_menu_handle_back();  // Submenu -> parent -> Hub -> Close. Returns true if menu state changed.

void ui_menu_update(const TelemetryState &state, const DeviceConfig &cfg, bool is_stale);

#endif  // UI_MENU_H
