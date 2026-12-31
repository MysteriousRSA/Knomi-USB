#ifndef TOUCH_HAL_H
#define TOUCH_HAL_H

#include <stdint.h>

enum class TouchAction : uint8_t {
    None = 0,
    Tap,
    SwipeLeft,
    SwipeRight,
    SwipeUp,
    SwipeDown,
};

bool touch_hal_init();
void touch_hal_register_lvgl();            // Register CST816S as native LVGL pointer indev
void touch_hal_set_rotation(uint8_t rot);  // Rotation ID applied by the display.
bool touch_hal_is_touched();               // True while finger is down or IRQ pending
void touch_hal_suppress_until(uint32_t until_ms);  // Swallow wake tap/input until timestamp
TouchAction touch_hal_poll(uint32_t now_ms);

#endif  // TOUCH_HAL_H
