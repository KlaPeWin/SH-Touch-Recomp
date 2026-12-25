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

    // Branchless single-LUT resolve: bit 11 (0x800) selects shadow/hilight variant
    uint32_t resolve(uint16_t pal_idx) const {
        return rgba_lut_[pal_idx & 0x0FFFu];
    }

    uint32_t color(uint16_t index, bool effect = false) const {
        return rgba_lut_[(index & 0x7FFu) | (effect ? 0x800u : 0u)];
    }

private:
    std::array<uint8_t, 32> lut_normal_{};
    std::array<uint8_t, 32> lut_shadow_{};
    std::array<uint8_t, 32> lut_hilight_{};

    // Contiguous LUT: [0..2047] normal, [2048..4095] shadow/hilight effect
    std::array<uint32_t, 4096> rgba_lut_{};
};

} // namespace sh::video
