#ifndef UI_H
#define UI_H

#include <stdint.h>
#include "device_config.h"
#include "protocol.h"
#include "ui_menu.h"

constexpr uint8_t UI_PAGE_COUNT = 6;  // 0=Home, 1=Temps, 2=Extrude, 3=Move, 4=Settings, 5=Pro

void ui_init(DeviceConfig *cfg);
void ui_apply_config(const DeviceConfig &cfg);
void ui_set_action_callback(UiActionCallback cb);
void ui_set_config_callback(UiConfigChangedCallback cb);
void ui_set_page(uint8_t page);
void ui_next_page(int8_t delta);
uint8_t ui_get_page();

bool ui_has_overlay();
void ui_open_print_overlay(const TelemetryState &state, const DeviceConfig &cfg);
bool ui_close_overlay();

void ui_stop_gif();
void ui_show_toast(const char *msg, bool ok, uint32_t now_ms);
void ui_update(const TelemetryState &state, const DeviceConfig &cfg, uint32_t now_ms, bool is_stale);

#endif  // UI_H
