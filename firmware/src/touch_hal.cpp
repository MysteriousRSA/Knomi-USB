#include "touch_hal.h"

#include <Arduino.h>
#include <Wire.h>
#include <stdlib.h>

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

constexpr uint32_t DEBOUNCE_MS = 320;

volatile bool g_irq_flag = false;
bool g_initialized = false;
uint8_t g_rotation = 0;

bool g_touch_down = false;
int16_t g_start_x = 0;
int16_t g_start_y = 0;
int16_t g_last_x = 0;
int16_t g_last_y = 0;
uint32_t g_last_action_ms = 0;
uint32_t g_last_touch_ms = 0;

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

TouchAction map_delta_to_action(int16_t dx, int16_t dy) {
    // Project physical touch delta onto the rotated screen's horizontal axis
    int16_t sx = dx;
    switch (g_rotation & 3U) {
        case 0: sx =  dx; break;  // 0 deg
        case 1: sx =  dy; break;  // 90 deg CW
        case 2: sx = -dx; break;  // 180 deg
        case 3: sx = -dy; break;  // 270 deg CW
    }
    if (sx <= -32) return TouchAction::SwipeLeft;
    if (sx >=  32) return TouchAction::SwipeRight;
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

    write_reg(REG_REPORT_RATE, 2);        // 20 ms
    write_reg(REG_REPORT_MODE, 0x60);     // touch + change interrupt
    write_reg(REG_MOTION_MASK, 0x00);
    write_reg(REG_AUTO_RST_SEC, 0);
    write_reg(REG_LONG_RST_SEC, 0);
    write_reg(REG_DISABLE_AUTO_SLEEP, 1);

    g_initialized = true;
    return true;
}

void touch_hal_set_rotation(uint8_t rot) {
    g_rotation = rot & 3U;
}

TouchAction touch_hal_poll(uint32_t now_ms) {
    if (!g_initialized) {
        return TouchAction::None;
    }

    if (g_touch_down && (now_ms - g_last_touch_ms) > 150) {
        g_touch_down = false;
        if ((now_ms - g_last_action_ms) >= DEBOUNCE_MS) {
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

    if ((now_ms - g_last_action_ms) >= DEBOUNCE_MS) {
        const TouchAction hw = map_hw_gesture(gesture);
        if (hw != TouchAction::None) {
            g_touch_down = false;
            g_last_action_ms = now_ms;
            return hw;
        }
    }

    if (finger > 0) {
        if (!g_touch_down) {
            g_touch_down = true;
            g_start_x = x;
            g_start_y = y;
        }
        g_last_x = x;
        g_last_y = y;
        g_last_touch_ms = now_ms;
    } else if (g_touch_down) {
        g_touch_down = false;
        if ((now_ms - g_last_action_ms) >= DEBOUNCE_MS) {
            g_last_action_ms = now_ms;
            return map_delta_to_action(g_last_x - g_start_x, g_last_y - g_start_y);
        }
    }

    return TouchAction::None;
}
