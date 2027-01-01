#pragma once

#include "display_rotation.h"

struct Acceleration {
    float x, y, z;  // In units of g
};

enum class GravityResult { Waiting, TooFlat, Ready };

// Require consecutive samples near 1 g and within 0.04 g of the first
// sample in the window. A bump while seating the display restarts the window.
class GravityWindow {
public:
    GravityResult add(Acceleration sample, uint16_t &degrees) {
        const float magnitude = norm_squared(sample);
        if (magnitude < 0.8f * 0.8f || magnitude > 1.2f * 1.2f) {
            count_ = 0;
            return GravityResult::Waiting;
        }

        const Acceleration difference{sample.x - first_.x, sample.y - first_.y, sample.z - first_.z};
        if (count_ == 0 || norm_squared(difference) > 0.04f * 0.04f) {
            first_ = sample;
            sum_ = {};
            count_ = 0;
        }
        sum_.x += sample.x;
        sum_.y += sample.y;
        if (++count_ < SAMPLE_COUNT) return GravityResult::Waiting;

        const float right = sum_.x / count_;
        const float up = sum_.y / count_;
        if (right * right + up * up < 0.25f * 0.25f) return GravityResult::TooFlat;
        degrees = normalize_rotation(lroundf(atan2f(right, up) * 57.29577951308232f));
        return GravityResult::Ready;
    }

private:
    static constexpr uint8_t SAMPLE_COUNT = 45;
    Acceleration first_{};
    Acceleration sum_{};
    uint8_t count_ = 0;

    static float norm_squared(Acceleration sample) {
        return sample.x * sample.x + sample.y * sample.y + sample.z * sample.z;
    }
};
