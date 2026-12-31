#pragma once

#include <stdint.h>

// The stored IDs 0–3 are the original quarter turns. IDs 4–7 add 45° to each.
constexpr uint8_t DISPLAY_ROTATION_COUNT = 8;

constexpr uint8_t quarter_turns(uint8_t rotation) {
    return rotation & 3U;
}

constexpr bool needs_diagonal_rotation(uint8_t rotation) {
    return rotation >= 4;
}

constexpr unsigned rotation_degrees(uint8_t rotation) {
    return quarter_turns(rotation) * 90U + (needs_diagonal_rotation(rotation) ? 45U : 0U);
}

constexpr uint8_t next_display_rotation(uint8_t rotation) {
    return needs_diagonal_rotation(rotation) ? (rotation + 1U) % 4U : rotation + 4U;
}

// Q16 inverse 45° rotation, shared by the display sampler and touch mapping.
constexpr int32_t ROTATION_SCALE = 65536;
constexpr int32_t COS_45 = 46341;

inline void inverse_diagonal_point(int16_t x, int16_t y, int16_t size,
                                   int16_t &sx, int16_t &sy) {
    // Rotate about the center between pixels. Adding half a pixel rounds to nearest.
    const int32_t center = size * (ROTATION_SCALE / 2);
    sx = (center + (x + y - (size - 1)) * COS_45) >> 16;
    sy = (center + (y - x) * COS_45) >> 16;
}
