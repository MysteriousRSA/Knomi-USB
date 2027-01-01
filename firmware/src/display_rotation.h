#pragma once

#include <math.h>
#include <stdint.h>

constexpr uint16_t normalize_rotation(int degrees) {
    return (degrees % 360 + 360) % 360;
}

// IDs 0–3 were the original quarter turns. IDs 4–7 added 45° to each.
constexpr uint16_t legacy_rotation_degrees(unsigned id) {
    return (id % 4) * 90 + (id % 8 >= 4 ? 45 : 0);
}

inline unsigned legacy_rotation_id(uint16_t degrees) {
    const unsigned preset = ((degrees + 22) / 45) % 8;
    return preset / 2 + (preset % 2) * 4;
}

// The panel handles quarter turns. Both pixel sampling and touch use this
// inverse transform for the remaining angle, rounded to the nearest pixel.
struct DisplayRotation {
    static constexpr int32_t SCALE = 65536;
    int32_t cosine = SCALE;
    int32_t sine = 0;

    void set_remainder(uint16_t degrees) {
        constexpr float RADIANS_PER_DEGREE = 0.017453292519943295f;
        const float radians = (degrees % 90) * RADIANS_PER_DEGREE;
        cosine = lroundf(cosf(radians) * SCALE);
        sine = lroundf(sinf(radians) * SCALE);
    }

    void inverse_point(int16_t x, int16_t y, int16_t size, int16_t &sx, int16_t &sy) const {
        const int32_t edge = size - 1;
        const int32_t dx = 2 * x - edge;
        const int32_t dy = 2 * y - edge;
        const int32_t center = size * SCALE;
        sx = (center + dx * cosine + dy * sine) >> 17;
        sy = (center + dy * cosine - dx * sine) >> 17;
    }

    void inverse_delta(int16_t &dx, int16_t &dy) const {
        const int32_t x = dx * cosine + dy * sine;
        dy = (dy * cosine - dx * sine) / SCALE;
        dx = x / SCALE;
    }
};
