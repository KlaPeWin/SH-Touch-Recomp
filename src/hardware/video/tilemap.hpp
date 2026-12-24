#pragma once

#include <cstdint>
#include <span>

namespace sh::video {

// Exact port of MAME segaic16_video_device TILEMAP_HANGON (4 pages, 3bpp 8x8 tiles).
// Outputs 16-bit palette indices into pal_fb and priority masks into pri_buf.
class TilemapRenderer {
public:
    static constexpr int kWidth = 320;
    static constexpr int kHeight = 224;

    void set_tiles(std::span<const uint8_t> tiles_8bpp);

    // which = 0 -> Foreground (0xE9E/0xFF8/0xF24), which = 1 -> Background (0xE9C/0xFFA/0xF26)
    void draw_tilemap(int which,
                      const uint8_t* tile_ram,
                      const uint8_t* text_ram,
                      bool rowscroll,
                      bool colscroll,
                      bool flip,
                      uint8_t target_category,
                      uint8_t pri_mark,
                      uint16_t* pal_fb,
                      uint8_t* pri_buf) const;

    void draw_text(const uint8_t* text_ram,
                   bool flip,
                   uint16_t* pal_fb,
                   uint8_t* pri_buf) const;

private:
    static uint16_t read_be16(const uint8_t* p, size_t off) {
        return static_cast<uint16_t>((static_cast<uint16_t>(p[off]) << 8) | p[off + 1]);
    }

    std::span<const uint8_t> tiles_;
};

} // namespace sh::video
