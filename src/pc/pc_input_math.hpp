#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace sh::pc {

// Pure input math helpers shared by sh_pc and unit tests (no SDL dependency)
inline float apply_deadzone_and_expo(float raw, float deadzone, float expo) {
    const float v = std::clamp(raw, -1.0f, 1.0f);
    const float dz = std::clamp(deadzone, 0.0f, 0.45f);
    const float ex = std::clamp(expo, 0.0f, 0.90f);
    const float av = std::fabs(v);
    if (av <= dz) return 0.0f;
    const float mag = (av - dz) / std::max(0.0001f, 1.0f - dz);
    const float curved = (1.0f - ex) * mag + ex * mag * mag * mag;
    return (v < 0.0f) ? -curved : curved;
}

inline void pilot_to_adc(float pilot_x, float pilot_y, uint8_t& out_x, uint8_t& out_y) {
    // Verified Space Harrier polarity:
    //   X: 0xE0 = LEFT, 0x80 = CENTER, 0x20 = RIGHT
    //   Y: 0xA0 = TOP,  0x80 = CENTER, 0x60 = BOTTOM
    const float px = std::clamp(pilot_x, -1.0f, 1.0f);
    const float py = std::clamp(pilot_y, -1.0f, 1.0f);
    out_x = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(128.0f - px * 96.0f)), 0x20, 0xE0));
    out_y = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(128.0f - py * 32.0f)), 0x60, 0xA0));
}

inline void step_relative_pilot(float& pilot_x, float& pilot_y,
                                float in_x, float in_y,
                                float sensitivity, float dt) {
    constexpr float kBaseSpeedPerSec = 2.0f; // Full sweep across screen in ~0.5 s at 1.0x
    const float sens = std::clamp(sensitivity, 0.30f, 3.00f);
    pilot_x = std::clamp(pilot_x + in_x * kBaseSpeedPerSec * sens * dt, -1.0f, 1.0f);
    pilot_y = std::clamp(pilot_y + in_y * kBaseSpeedPerSec * sens * dt, -1.0f, 1.0f);
}

} // namespace sh::pc
