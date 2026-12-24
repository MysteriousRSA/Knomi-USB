#ifndef DISPLAY_HAL_H
#define DISPLAY_HAL_H

#include <stdint.h>

void display_hal_init();
void display_set_backlight(int8_t level);  // 0 = off, 1..16 = AW9364 single-wire step
void display_set_rotation(uint8_t rot);    // 0..3 (0, 90, 180, 270 deg)

#endif  // DISPLAY_HAL_H
