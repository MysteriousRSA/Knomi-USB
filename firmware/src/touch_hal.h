#ifndef TOUCH_HAL_H
#define TOUCH_HAL_H

#include <stdint.h>

enum class TouchAction : uint8_t {
    None = 0,
    Tap,
    SwipeLeft,
    SwipeRight,
};

bool touch_hal_init();
void touch_hal_set_rotation(uint8_t rot);  // 0..3 matching GC9A01 rotation
TouchAction touch_hal_poll(uint32_t now_ms);

#endif  // TOUCH_HAL_H
