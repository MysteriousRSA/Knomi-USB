#include <Arduino.h>
#include <ArduinoJson.h>
#include <esp_log.h>
#include <esp_task_wdt.h>
#include <lvgl.h>

#include "device_config.h"
#include "display_hal.h"
#include "gif_manager.h"
#include "protocol.h"
#include "touch_hal.h"
#include "ui.h"
#include "ui_menu.h"

namespace {

constexpr uint32_t SERIAL_BAUD       = 115200;
constexpr uint32_t UI_REFRESH_MS     = 33;    // ~30 Hz for smooth KNOMI animations
constexpr uint32_t HEARTBEAT_MS      = 1000;  // 1 Hz framed @K1R status reply
constexpr uint32_t WDT_TIMEOUT_SEC   = 10;    // Auto-recover if a corrupt GIF stalls decode
constexpr uint32_t FAST_BURST_MS     = 300;   // Skip idle sleep while USB-C upload chunks arrive

TelemetryState g_state;
DeviceConfig   g_cfg;
uint32_t g_last_ui_ms        = 0;
uint32_t g_last_heartbeat_ms = 0;
uint32_t g_fast_until_ms     = 0;
uint32_t g_last_activity_ms  = 0;
uint32_t g_cfg_rev           = 1;
int8_t   g_override_bl       = -1;
bool     g_was_stale         = true;
bool     g_is_sleeping       = false;
uint16_t g_requested_rotation = 0;
uint32_t g_action_seq        = 0;

char g_cmd_json[KNOMI_MAX_FRAME_LEN];
char g_cmd_reply[1152];

void apply_rotation() {
    const uint16_t degrees = ui_menu_rotation_angle(g_cfg.rotation_deg);
    if (degrees != g_requested_rotation) {
        touch_hal_set_rotation(display_set_rotation(degrees));
        g_requested_rotation = degrees;
    }
}

void apply_hardware_config(bool is_stale) {
    const int8_t live_bl = (g_override_bl >= 1 && g_override_bl <= 16)
        ? g_override_bl
        : static_cast<int8_t>(g_cfg.brightness);
    const int8_t active_bl = is_stale ? static_cast<int8_t>(g_cfg.stale_brightness) : live_bl;
    if (g_is_sleeping) {
        int8_t idle_bl = static_cast<int8_t>(g_cfg.sleep_brightness);
        if (idle_bl > active_bl) idle_bl = active_bl;
        display_set_backlight(idle_bl);
        return;
    }
    display_set_backlight(active_bl);
}

void on_ui_action(const char *act, const char *extra_json) {
    const uint32_t now = millis();
    g_last_activity_ms = now;
    if (!g_state.has_data || g_was_stale) {
        ui_show_toast("NO USB LINK", false, now);
        return;
    }
    g_action_seq++;
    char frame[280];
    const size_t n = protocol_format_action(g_action_seq, act, extra_json, frame, sizeof(frame));
    if (n > 0) {
        Serial.write(reinterpret_cast<const uint8_t *>(frame), n);
    }
}

void on_ui_config_changed(bool reboot_requested) {
    g_last_activity_ms = millis();
    g_is_sleeping = false;
    g_override_bl = -1;
    const bool saved = device_config_save(g_cfg);
    g_cfg_rev++;
    if (reboot_requested) {
        ui_show_toast("REBOOTING...", true, millis());
        lv_timer_handler();
        Serial.flush();
        delay(120);
        ESP.restart();
        return;
    }
    ui_apply_config(g_cfg);
    apply_hardware_config(g_was_stale);
    if (!saved) ui_show_toast("SETTINGS NOT SAVED", false, millis());
}

}  // namespace

void setup() {
    esp_log_level_set("*", ESP_LOG_NONE);

    Serial.setRxBufferSize(4096);
    Serial.begin(SERIAL_BAUD);

    protocol_init(g_state);
    gif_manager_init();
    device_config_load(g_cfg);

    display_hal_init();
    const uint16_t rotation = display_set_rotation(g_cfg.rotation_deg);
    g_requested_rotation = g_cfg.rotation_deg;
    display_set_backlight(static_cast<int8_t>(g_cfg.stale_brightness));

    touch_hal_init();
    touch_hal_set_rotation(rotation);
    ui_init(&g_cfg);
    ui_set_action_callback(on_ui_action);
    ui_set_config_callback(on_ui_config_changed);
    touch_hal_register_lvgl();
    g_last_activity_ms = millis();

    // Hardware task watchdog for unattended 24/7 printer operation
    esp_task_wdt_init(WDT_TIMEOUT_SEC, true);
    esp_task_wdt_add(nullptr);

    ui_update(g_state, g_cfg, millis(), true);
    lv_timer_handler();
}

void loop() {
    esp_task_wdt_reset();

    const uint32_t now = millis();
    bool got_frame = false;
    bool force_ui = false;

    while (Serial.available() > 0) {
        const int ch = Serial.read();
        if (ch < 0) break;

        const FrameKind kind = protocol_feed_byte(
            static_cast<uint8_t>(ch),
            now,
            g_state,
            g_cmd_json,
            sizeof(g_cmd_json)
        );

        if (kind == FrameKind::Telemetry) {
            got_frame = true;
            g_override_bl = g_state.req_backlight;
        } else if (kind == FrameKind::GifCommand) {
            g_fast_until_ms = now + FAST_BURST_MS;
            g_last_activity_ms = now;
            g_is_sleeping = false;
            // Keep link fresh while host is actively sending GIF chunks so STALE never triggers mid-upload
            if (g_state.has_data) {
                g_state.last_rx_ms = now;
            }
            if (strstr(g_cmd_json, "\"put\"") || strstr(g_cmd_json, "\"del\"") || strstr(g_cmd_json, "\"end\"")) {
                ui_stop_gif();
                force_ui = true;
            }
            gif_manager_handle_command(g_cmd_json, g_cmd_reply, sizeof(g_cmd_reply));
            if (g_cmd_reply[0] != '\0') {
                Serial.write(reinterpret_cast<const uint8_t *>(g_cmd_reply), strlen(g_cmd_reply));
            }
        } else if (kind == FrameKind::ConfigCommand) {
            g_fast_until_ms = now + FAST_BURST_MS;
            g_last_activity_ms = now;
            g_is_sleeping = false;
            bool changed = false;
            bool reboot_requested = false;
            const uint8_t prev_default_page = g_cfg.default_page;
            if (strstr(g_cmd_json, "\"factory_reset\"")) {
                ui_stop_gif();
            }
            device_config_handle_command(g_cmd_json, g_cfg, changed, reboot_requested, g_cmd_reply, sizeof(g_cmd_reply));
            if (changed && !reboot_requested) {
                g_override_bl = -1;
                g_cfg_rev++;
                if (g_cfg.default_page != prev_default_page) {
                    ui_set_page(g_cfg.default_page);
                }
                ui_apply_config(g_cfg);
                force_ui = true;
            }
            if (g_cmd_reply[0] != '\0') {
                Serial.write(reinterpret_cast<const uint8_t *>(g_cmd_reply), strlen(g_cmd_reply));
                Serial.flush();
            }
            if (reboot_requested) {
                delay(80);
                ESP.restart();
            }
        } else if (kind == FrameKind::ActionReply) {
            StaticJsonDocument<256> doc;
            if (!deserializeJson(doc, g_cmd_json) && doc.is<JsonObject>()) {
                const bool ok = (doc["ok"] | 0) != 0;
                const char *msg = doc["msg"] | (ok ? "DONE" : (doc["err"] | "ERROR"));
                ui_show_toast(msg, ok, now);
                force_ui = true;
            }
        }
    }

    const bool uploading = gif_manager_is_uploading();
    const bool printer_busy = uploading ||
        (strcmp(g_state.print_state, "printing") == 0) ||
        (strcmp(g_state.print_state, "paused") == 0) ||
        (g_state.activity[0] != '\0') ||
        (g_state.nozzle_target > 0.5f) ||
        (g_state.bed_target > 0.5f) ||
        (g_state.chamber_target > 0.5f);

    if (printer_busy) {
        g_last_activity_ms = now;
        if (g_is_sleeping) {
            g_is_sleeping = false;
            force_ui = true;
        }
    }

    apply_rotation();
    const TouchAction act = touch_hal_poll(now);
    bool dispatch_act = (act != TouchAction::None);
    if (g_is_sleeping) {
        dispatch_act = false;
        if (touch_hal_is_touched() || act != TouchAction::None) {
            g_is_sleeping = false;
            g_last_activity_ms = now;
            force_ui = true;
            if (g_cfg.sleep_brightness == 0) {
                touch_hal_suppress_until(now + 350);
            } else if (act == TouchAction::SwipeLeft || act == TouchAction::SwipeRight ||
                       act == TouchAction::SwipeUp || act == TouchAction::SwipeDown) {
                // Dimmed screen is still visible — wake and honor swipe in one motion
                dispatch_act = true;
            }
        }
    }
    if (dispatch_act) {
        g_last_activity_ms = now;
        const bool is_printing_or_paused =
            (strcmp(g_state.print_state, "printing") == 0) || (strcmp(g_state.print_state, "paused") == 0);
        if (ui_has_overlay()) {
            if (act == TouchAction::SwipeDown) {
                ui_close_overlay();
                force_ui = true;
            }
        } else {
            if (act == TouchAction::SwipeLeft) {
                ui_next_page(1);
                force_ui = true;
            } else if (act == TouchAction::SwipeRight) {
                ui_next_page(-1);
                force_ui = true;
            } else if (act == TouchAction::SwipeUp) {
                if (is_printing_or_paused) {
                    ui_open_print_overlay(g_state, g_cfg);
                } else if (ui_get_page() == 0) {
                    ui_set_page(1);
                }
                force_ui = true;
            } else if (act == TouchAction::Tap && ui_get_page() == 0 && is_printing_or_paused) {
                ui_open_print_overlay(g_state, g_cfg);
                force_ui = true;
            }
        }
    } else if (touch_hal_is_touched()) {
        g_last_activity_ms = now;
    }

    if (!g_is_sleeping && g_cfg.sleep_min > 0 && !printer_busy &&
        (now - g_last_activity_ms) >= (static_cast<uint32_t>(g_cfg.sleep_min) * 60000UL)) {
        g_is_sleeping = true;
        force_ui = true;
    }

    const bool is_stale = (!uploading) && ((!g_state.has_data) || ((now - g_state.last_rx_ms) > KNOMI_STALE_TIMEOUT_MS));

    if (is_stale != g_was_stale || got_frame || force_ui) {
        apply_hardware_config(is_stale);
        g_was_stale = is_stale;
    }

    if (got_frame || force_ui || (now - g_last_ui_ms) >= UI_REFRESH_MS) {
        g_last_ui_ms = now;
        ui_update(g_state, g_cfg, now, is_stale);
    }

    if ((now - g_last_heartbeat_ms) >= HEARTBEAT_MS) {
        g_last_heartbeat_ms = now;
        char hb[224];
        const size_t n = protocol_format_heartbeat(g_state, is_stale, g_cfg_rev, hb, sizeof(hb));
        if (n > 0) {
            Serial.write(reinterpret_cast<const uint8_t *>(hb), n);
        }
    }

    lv_timer_handler();

    // Yield immediately during active USB-C upload bursts for ~3x faster GIF transfers
    if (Serial.available() > 0 || static_cast<int32_t>(g_fast_until_ms - now) > 0) {
        yield();
    } else {
        delay(1);
    }
}
