#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace sh::video {

// Exact port of MAME segaic16_road_device (ROAD_SHARRIER) from segaic16_road.cpp.
// Supports native 320x224 bit-exact mode as well as widescreen extension (logical_w > 320),
// Hi-Res vertical/horizontal perspective interpolation (scale > 1), and temporal frame
// interpolation between prev_road_ram and road_ram.
class RoadRenderer {
public:
    static constexpr int kWidth = 320;
    static constexpr int kHeight = 224;

    void set_rom(std::span<const uint8_t> road_rom);

    // Draws ROAD_BACKGROUND (foreground_pass=false, plycont==0) or
    // ROAD_FOREGROUND (foreground_pass=true, plycont!=0) into 16-bit pal_fb.
    void draw(const uint8_t* road_ram,
              uint16_t* pal_fb,
              bool foreground_pass) const;

    void draw(const uint8_t* road_ram,
              const uint8_t* prev_road_ram,
              float alpha,
              uint16_t* pal_fb,
              int logical_w,
              int scale,
              bool foreground_pass) const;

private:
    std::vector<uint8_t> decoded_; // 256 x 512 2bpp pixels (0..3)
    // Measured periodic stripe parameters per row for seamless widescreen edge extension
    std::array<int, 256> row_ext_start_{};
    std::array<float, 256> row_ext_period_{};
    // Smoothed edge pixels for widescreen (fixes 1-px Sega ROM notch at x=0/511)
    std::array<uint8_t, 256> row_edge_x0_{};
    std::array<uint8_t, 256> row_edge_x511_{};
};

} // namespace sh::video
