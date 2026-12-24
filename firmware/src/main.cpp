#include <Arduino.h>
#include <esp_log.h>
#include <lvgl.h>

#include "display_hal.h"
#include "protocol.h"
#include "touch_hal.h"
#include "ui.h"

namespace {

constexpr uint32_t SERIAL_BAUD       = 115200;
constexpr uint32_t UI_REFRESH_MS     = 33;    // ~30 Hz for smooth KNOMI eye/pulse animations
constexpr uint32_t HEARTBEAT_MS      = 1000;  // 1 Hz framed @K1R status reply
constexpr int8_t   BL_LIVE_DEFAULT   = 16;
constexpr int8_t   BL_STALE_LEVEL    = 10;

TelemetryState g_state;
uint32_t g_last_ui_ms        = 0;
uint32_t g_last_heartbeat_ms = 0;
int8_t   g_live_backlight    = BL_LIVE_DEFAULT;
bool     g_was_stale         = true;

}  // namespace

void setup() {
    // Keep UART0 free of ESP-IDF log chatter
    esp_log_level_set("*", ESP_LOG_NONE);

    Serial.setRxBufferSize(1024);
    Serial.begin(SERIAL_BAUD);

    protocol_init(g_state);
    display_hal_init();
    touch_hal_init();
    ui_init();

    // Render initial NO LINK screen immediately
    ui_update(g_state, millis(), true);
    lv_timer_handler();
}

void loop() {
    const uint32_t now = millis();
    bool got_frame = false;
    bool page_changed = false;

    while (Serial.available() > 0) {
        const int ch = Serial.read();
        if (ch < 0) break;
        if (protocol_feed_byte(static_cast<uint8_t>(ch), now, g_state)) {
            got_frame = true;
            if (g_state.req_backlight >= 1 && g_state.req_backlight <= 16) {
                g_live_backlight = g_state.req_backlight;
            }
        }
    }

    const TouchAction act = touch_hal_poll(now);
    if (act == TouchAction::SwipeLeft || act == TouchAction::Tap) {
        ui_next_page(1);
        page_changed = true;
    } else if (act == TouchAction::SwipeRight) {
        ui_next_page(-1);
        page_changed = true;
    }

    const bool is_stale = (!g_state.has_data) || ((now - g_state.last_rx_ms) > KNOMI_STALE_TIMEOUT_MS);

    if (is_stale != g_was_stale || got_frame) {
        display_set_backlight(is_stale ? BL_STALE_LEVEL : g_live_backlight);
        g_was_stale = is_stale;
    }

    if (got_frame || page_changed || (now - g_last_ui_ms) >= UI_REFRESH_MS) {
        g_last_ui_ms = now;
        ui_update(g_state, now, is_stale);
    }

    if ((now - g_last_heartbeat_ms) >= HEARTBEAT_MS) {
        g_last_heartbeat_ms = now;
        char hb[192];
        const size_t n = protocol_format_heartbeat(g_state, is_stale, hb, sizeof(hb));
        if (n > 0) {
            Serial.write(reinterpret_cast<const uint8_t *>(hb), n);
        }
    }

    lv_timer_handler();
    delay(5);
}
