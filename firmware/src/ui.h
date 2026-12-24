#ifndef UI_H
#define UI_H

#include <stdint.h>
#include "protocol.h"

constexpr uint8_t UI_PAGE_COUNT = 3;

void ui_init();
void ui_set_page(uint8_t page);
void ui_next_page(int8_t delta);
uint8_t ui_get_page();
void ui_update(const TelemetryState &state, uint32_t now_ms, bool is_stale);

#endif  // UI_H
