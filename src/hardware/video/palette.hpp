#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace sh::video {

// Converts Sega Hang-On / Space Harrier 15-bit palette RAM (2048 big-endian words)
// using the exact resistor ladder weights from segaic16.cpp into RGBA8888
// (0xAABBGGRR in little-endian memory for GL_RGBA / SDL_PIXELFORMAT_ABGR8888).
class Palette {
public:
    Palette();

    void update(const uint8_t* palette_ram, size_t size_bytes);

    // Resolve palette index where bit 11 (0x800) selects the per-entry shadow/hilight variant
    uint32_t resolve(uint16_t pal_idx) const {
        const uint32_t i = pal_idx & 0x7FFu;
        return (pal_idx & 0x800u) ? rgba_effect_[i] : rgba_normal_[i];
    }

    uint32_t color(uint16_t index, bool effect = false) const {
        const uint32_t i = index & 0x7FFu;
        return effect ? rgba_effect_[i] : rgba_normal_[i];
    }

private:
    std::array<uint8_t, 32> lut_normal_{};
    std::array<uint8_t, 32> lut_shadow_{};
    std::array<uint8_t, 32> lut_hilight_{};

    std::array<uint32_t, 2048> rgba_normal_{};
    std::array<uint32_t, 2048> rgba_effect_{};
};

} // namespace sh::video
