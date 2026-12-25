#include "hardware/video/palette.hpp"

#include <algorithm>
#include <cmath>

namespace sh::video {

Palette::Palette() {
    // Exact Sega System 16 resistor ladder weights from segaic16.cpp:
    //   Bit 0 = 3900 ohm, Bit 1 = 2000 ohm, Bit 2 = 1000 ohm,
    //   Bit 3 = 500 ohm,  Bit 4 = 250 ohm,  Shadow/Hilight = 470 ohm.
    static constexpr double kResNormal[5] = { 3900.0, 2000.0, 1000.0, 500.0, 250.0 };
    static constexpr double kResEffect = 470.0;

    double g_norm[5]{};
    double sum_norm = 0.0;
    for (int i = 0; i < 5; ++i) {
        g_norm[i] = 1.0 / kResNormal[i];
        sum_norm += g_norm[i];
    }
    const double g_eff = 1.0 / kResEffect;
    const double sum_eff = sum_norm + g_eff;

    for (int v = 0; v < 32; ++v) {
        double acc = 0.0;
        for (int b = 0; b < 5; ++b) {
            if (v & (1 << b)) acc += g_norm[b];
        }
        const auto clamp8 = [](double x) -> uint8_t {
            return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(x)), 0, 255));
        };
        lut_normal_[v]  = clamp8(255.0 * acc / sum_norm);
        lut_shadow_[v]  = clamp8(255.0 * acc / sum_eff);
        lut_hilight_[v] = clamp8(255.0 * (acc + g_eff) / sum_eff);
    }
}

void Palette::update(const uint8_t* palette_ram, size_t size_bytes) {
    const size_t count = (size_bytes / 2 < 2048) ? (size_bytes / 2) : 2048;
    for (size_t i = 0; i < count; ++i) {
        const uint16_t v = static_cast<uint16_t>((static_cast<uint16_t>(palette_ram[i * 2]) << 8) |
                                                 palette_ram[i * 2 + 1]);
        // Sega System 16 / Hang-On color format: S B0 G0 R0 | B4 B3 B2 B1 | G4 G3 G2 G1 | R4 R3 R2 R1
        const uint32_t r5 = ((v >> 12) & 0x01u) | ((v << 1) & 0x1Eu);
        const uint32_t g5 = ((v >> 13) & 0x01u) | ((v >> 3) & 0x1Eu);
        const uint32_t b5 = ((v >> 14) & 0x01u) | ((v >> 7) & 0x1Eu);

        const uint32_t rn = lut_normal_[r5];
        const uint32_t gn = lut_normal_[g5];
        const uint32_t bn = lut_normal_[b5];
        rgba_lut_[i] = 0xFF000000u | (bn << 16) | (gn << 8) | rn;

        const bool hilight = (v & 0x8000u) != 0;
        const uint32_t re = hilight ? lut_hilight_[r5] : lut_shadow_[r5];
        const uint32_t ge = hilight ? lut_hilight_[g5] : lut_shadow_[g5];
        const uint32_t be = hilight ? lut_hilight_[b5] : lut_shadow_[b5];
        rgba_lut_[i + 2048u] = 0xFF000000u | (be << 16) | (ge << 8) | re;
    }
}

} // namespace sh::video
