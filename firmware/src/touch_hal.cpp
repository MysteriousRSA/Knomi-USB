#include "touch_hal.h"

#include <Arduino.h>
#include <Wire.h>
#include <lvgl.h>
#include <stdlib.h>

#include "display_rotation.h"
#include "pinout_knomi_v2.h"

namespace {

constexpr uint8_t CST816S_ADDR             = 0x15;
constexpr uint8_t REG_GESTURE_ID           = 0x01;
constexpr uint8_t REG_MOTION_MASK          = 0xEC;
constexpr uint8_t REG_REPORT_RATE          = 0xEE;
constexpr uint8_t REG_REPORT_MODE          = 0xFA;
constexpr uint8_t REG_AUTO_RST_SEC         = 0xFB;
constexpr uint8_t REG_LONG_RST_SEC         = 0xFC;
constexpr uint8_t REG_DISABLE_AUTO_SLEEP   = 0xFE;

constexpr uint8_t GESTURE_UP    = 0x01;
constexpr uint8_t GESTURE_DOWN  = 0x02;
constexpr uint8_t GESTURE_LEFT  = 0x03;
constexpr uint8_t GESTURE_RIGHT = 0x04;
constexpr uint8_t GESTURE_CLICK = 0x05;

constexpr uint32_t DEBOUNCE_MS = 220;
constexpr int16_t  SWIPE_MIN_PX = 20;

volatile bool g_irq_flag = false;
bool g_initialized = false;
uint8_t g_rotation = 0;

bool g_touch_down = false;
bool g_swipe_fired = false;
int16_t g_start_x = 0;
int16_t g_start_y = 0;
int16_t g_last_x = 0;
int16_t g_last_y = 0;
int16_t g_lv_x = 120;
int16_t g_lv_y = 120;
bool g_lv_pressed = false;
bool g_lv_pending_press = false;
uint32_t g_last_action_ms = 0;
uint32_t g_last_touch_ms = 0;
uint32_t g_suppress_until = 0;
lv_indev_drv_t g_indev_drv;
bool g_lvgl_registered = false;

void IRAM_ATTR on_touch_irq() {
    g_irq_flag = true;
}

bool write_reg(uint8_t reg, uint8_t val) {
    Wire.beginTransmission(CST816S_ADDR);
    Wire.write(reg);
    Wire.write(val);
    return Wire.endTransmission(true) == 0;
}

bool read_regs(uint8_t reg, uint8_t *buf, size_t len) {
    Wire.beginTransmission(CST816S_ADDR);
    Wire.write(reg);
    if (Wire.endTransmission(true) != 0) {
        return false;
    }
    const size_t got = Wire.requestFrom(static_cast<uint8_t>(CST816S_ADDR), static_cast<uint8_t>(len));
    if (got != len) {
        return false;
    }
    for (size_t i = 0; i < len; ++i) {
        buf[i] = Wire.read();
    }
    return true;
}

void map_point_rotated(int16_t x, int16_t y, int16_t &sx, int16_t &sy) {
    if (x < 0) x = 0;
    if (x > 239) x = 239;
    if (y < 0) y = 0;
    if (y > 239) y = 239;
    switch (quarter_turns(g_rotation)) {
        case 0: sx = x;       sy = y;       break;
        case 1: sx = y;       sy = 239 - x; break;
        case 2: sx = 239 - x; sy = 239 - y; break;
        case 3: sx = 239 - y; sy = x;       break;
    }
    if (needs_diagonal_rotation(g_rotation)) {
        inverse_diagonal_point(sx, sy, 240, sx, sy);
        sx = constrain(sx, 0, 239);
        sy = constrain(sy, 0, 239);
    }
}

TouchAction map_delta_to_action(int16_t dx, int16_t dy) {
    int16_t sdx = dx;
    int16_t sdy = dy;
    switch (quarter_turns(g_rotation)) {
        case 0: sdx =  dx; sdy =  dy; break;
        case 1: sdx =  dy; sdy = -dx; break;
        case 2: sdx = -dx; sdy = -dy; break;
        case 3: sdx = -dy; sdy =  dx; break;
    }
    if (needs_diagonal_rotation(g_rotation)) {
        const int16_t rx = (sdx + sdy) * COS_45 / ROTATION_SCALE;
        sdy = (sdy - sdx) * COS_45 / ROTATION_SCALE;
        sdx = rx;
    }
    const int16_t ax = abs(sdx);
    const int16_t ay = abs(sdy);
    if (ax >= SWIPE_MIN_PX && ax >= ay) {
        return (sdx < 0) ? TouchAction::SwipeLeft : TouchAction::SwipeRight;
    }
    if (ay >= SWIPE_MIN_PX && ay > ax) {
        return (sdy < 0) ? TouchAction::SwipeUp : TouchAction::SwipeDown;
    }
    return TouchAction::Tap;
}

TouchAction map_hw_gesture(uint8_t gesture) {
    if (gesture == GESTURE_CLICK) return TouchAction::Tap;
    int16_t dx = 0;
    int16_t dy = 0;
    if (gesture == GESTURE_LEFT)       dx = -64;
    else if (gesture == GESTURE_RIGHT) dx =  64;
    else if (gesture == GESTURE_UP)    dy = -64;
    else if (gesture == GESTURE_DOWN)  dy =  64;
    else return TouchAction::None;

    const TouchAction act = map_delta_to_action(dx, dy);
    return (act == TouchAction::Tap) ? TouchAction::None : act;
}

void lvgl_touch_read_cb(lv_indev_drv_t *drv, lv_indev_data_t *data) {
    (void)drv;
    data->point.x = g_lv_x;
    data->point.y = g_lv_y;
    if (g_lv_pending_press) {
        g_lv_pending_press = false;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = g_lv_pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    }
}

}  // namespace

bool touch_hal_init() {
    Wire.begin(I2C0_SDA_PIN, I2C0_SCL_PIN, I2C0_SPEED);

    pinMode(CST816S_IRQ_PIN, INPUT);
    pinMode(CST816S_RST_PIN, OUTPUT);
    digitalWrite(CST816S_RST_PIN, LOW);
    delay(10);
    digitalWrite(CST816S_RST_PIN, HIGH);
    delay(50);

    attachInterrupt(digitalPinToInterrupt(CST816S_IRQ_PIN), on_touch_irq, FALLING);

    write_reg(REG_REPORT_RATE, 1);        // 10 ms (100 Hz)
    write_reg(REG_REPORT_MODE, 0x60);     // touch + change interrupt
    write_reg(REG_MOTION_MASK, 0x00);
    write_reg(REG_AUTO_RST_SEC, 0);
    write_reg(REG_LONG_RST_SEC, 0);
    write_reg(REG_DISABLE_AUTO_SLEEP, 1);

    g_initialized = true;
    return true;
}

void touch_hal_register_lvgl() {
    if (g_lvgl_registered) return;
    lv_indev_drv_init(&g_indev_drv);
    g_indev_drv.type = LV_INDEV_TYPE_POINTER;
    g_indev_drv.read_cb = lvgl_touch_read_cb;
    lv_indev_drv_register(&g_indev_drv);
    g_lvgl_registered = true;
}

void touch_hal_set_rotation(uint8_t rot) {
    g_rotation = rot;
}

bool touch_hal_is_touched() {
    return g_touch_down || g_irq_flag;
}

void touch_hal_suppress_until(uint32_t until_ms) {
    g_suppress_until = until_ms;
    g_touch_down = false;
    g_swipe_fired = false;
    g_lv_pressed = false;
    g_lv_pending_press = false;
}

TouchAction touch_hal_poll(uint32_t now_ms) {
    if (!g_initialized) {
        return TouchAction::None;
    }

    if (g_suppress_until != 0 && static_cast<int32_t>(g_suppress_until - now_ms) > 0) {
        g_irq_flag = false;
        g_touch_down = false;
        g_swipe_fired = false;
        g_lv_pressed = false;
        g_lv_pending_press = false;
        return TouchAction::None;
    }
    g_suppress_until = 0;

    if (!g_irq_flag && g_touch_down && (now_ms - g_last_touch_ms) > 180) {
        const bool already_fired = g_swipe_fired;
        g_touch_down = false;
        g_swipe_fired = false;
        g_lv_pressed = false;
        if (already_fired) {
            g_last_action_ms = now_ms;
        } else if ((now_ms - g_last_action_ms) >= DEBOUNCE_MS) {
            g_last_action_ms = now_ms;
            return map_delta_to_action(g_last_x - g_start_x, g_last_y - g_start_y);
        }
    }

    if (!g_irq_flag) {
        return TouchAction::None;
    }
    g_irq_flag = false;

    uint8_t raw[6] = {0};
    if (!read_regs(REG_GESTURE_ID, raw, sizeof(raw))) {
        return TouchAction::None;
    }

    const uint8_t gesture = raw[0];
    const uint8_t finger  = raw[1];
    const int16_t x = static_cast<int16_t>(((raw[2] & 0x0F) << 8) | raw[3]);
    const int16_t y = static_cast<int16_t>(((raw[4] & 0x0F) << 8) | raw[5]);

    if (finger > 0) {
        if (!g_touch_down) {
            g_touch_down = true;
            g_swipe_fired = false;
            g_start_x = x;
            g_start_y = y;
            g_last_x = x;
            g_last_y = y;
            g_last_touch_ms = now_ms;
            map_point_rotated(x, y, g_lv_x, g_lv_y);
            g_lv_pending_press = true;
            g_lv_pressed = true;
        } else {
            g_last_x = x;
            g_last_y = y;
            g_last_touch_ms = now_ms;
            const int16_t dx = x - g_start_x;
            const int16_t dy = y - g_start_y;
            if (!g_swipe_fired) {
                if (abs(dx) > 12 || abs(dy) > 12) {
                    // Cancel LVGL button press immediately when motion begins
                    g_lv_x = -10;
                    g_lv_y = -10;
                    g_lv_pressed = false;
                    g_lv_pending_press = false;
                } else {
                    map_point_rotated(x, y, g_lv_x, g_lv_y);
                    g_lv_pressed = true;
                }
                // Fire swipe immediately in-flight once past threshold (no lift lag!)
                if ((now_ms - g_last_action_ms) >= DEBOUNCE_MS) {
                    const TouchAction swipe = map_delta_to_action(dx, dy);
                    if (swipe != TouchAction::Tap) {
                        g_swipe_fired = true;
                        g_last_action_ms = now_ms;
                        return swipe;
                    }
                }
            }
        }
    } else if (g_touch_down) {
        const bool already_fired = g_swipe_fired;
        g_touch_down = false;
        g_swipe_fired = false;
        g_lv_pressed = false;
        if (already_fired) {
            g_last_action_ms = now_ms;
            return TouchAction::None;
        }
        if ((now_ms - g_last_action_ms) >= DEBOUNCE_MS) {
            g_last_action_ms = now_ms;
            return map_delta_to_action(g_last_x - g_start_x, g_last_y - g_start_y);
        }
        return TouchAction::None;
    } else {
        g_lv_pressed = false;
        g_swipe_fired = false;
    }

    if (finger == 0 && !g_swipe_fired && (now_ms - g_last_action_ms) >= DEBOUNCE_MS) {
        const TouchAction hw = map_hw_gesture(gesture);
        if (hw != TouchAction::None) {
            g_last_action_ms = now_ms;
            return hw;
        }
    }

    return TouchAction::None;
}
