#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace sh::video {

// Exact port of MAME sega_sharrier_sprite_device + segahang.cpp mixing pass.
// Renders into a dedicated 16-bit sprite buffer first (0xFFFF = transparent) so
// sprite-over-sprite overlap and shadow pixels match real hardware.
// Supports 12-bit signed X widescreen mode, Hi-Res scaling (scale > 1), and
// z-sort-robust 1-to-1 temporal frame interpolation.
class SpriteRenderer {
public:
    static constexpr int kWidth = 320;
    static constexpr int kHeight = 224;

    void set_roms(const std::array<std::vector<uint8_t>, 32>& sprites_raw,
                  std::span<const uint8_t> zoom_rom);

    void draw_and_mix(const uint8_t* sprite_ram,
                      uint16_t* pal_fb,
                      const uint8_t* pri_buf) const;

    void draw_and_mix(const uint8_t* sprite_ram,
                      const uint8_t* prev_sprite_ram,
                      float alpha,
                      uint16_t* pal_fb,
                      const uint8_t* pri_buf,
                      int logical_w,
                      int scale,
                      bool widescreen) const;

private:
    std::vector<uint8_t> rom_; // 1 MB interleaved 4-byte-lane (8 pixels x 4bpp per 32-bit word)
    std::span<const uint8_t> zoom_;
    mutable std::vector<uint16_t> spr_buf_;
    mutable int prev_min_oy_ = 0;
    mutable int prev_max_oy_ = 0;
};

} // namespace sh::video
