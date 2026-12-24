#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace sh::video {

// Exact port of MAME segaic16_road_device (ROAD_SHARRIER) from segaic16_road.cpp.
// Decodes 2bpp planar road ROM (epr-7181.ic2) and writes 16-bit palette indices.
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

private:
    std::vector<uint8_t> decoded_; // 256 x 512 2bpp pixels (0..3)
};

} // namespace sh::video
