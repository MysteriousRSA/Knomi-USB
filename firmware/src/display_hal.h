#ifndef DISPLAY_HAL_H
#define DISPLAY_HAL_H

#include <stdint.h>

void display_hal_init();
void display_set_backlight(int8_t level);  // 0 = off, 1..16 = AW9364 single-wire step

#endif  // DISPLAY_HAL_H
