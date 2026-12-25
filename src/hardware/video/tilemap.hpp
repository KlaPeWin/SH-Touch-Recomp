#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace sh::video {

// Exact port of MAME segaic16_video_device TILEMAP_HANGON (4 pages, 3bpp 8x8 tiles).
// Outputs 16-bit palette indices into pal_fb and priority masks into pri_buf.
// Supports widescreen horizontal extension (logical_w > 320), Hi-Res scaling (scale > 1),
// and smooth scroll interpolation between prev_text_ram and text_ram.
class TilemapRenderer {
public:
    static constexpr int kWidth = 320;
    static constexpr int kHeight = 224;

    void set_tiles(std::span<const uint8_t> tiles_8bpp);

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

    void draw_tilemap(int which,
                      const uint8_t* tile_ram,
                      const uint8_t* text_ram,
                      const uint8_t* prev_text_ram,
                      float alpha,
                      bool rowscroll,
                      bool colscroll,
                      bool flip,
                      uint8_t target_category,
                      uint8_t pri_mark,
                      uint16_t* pal_fb,
                      uint8_t* pri_buf,
                      int logical_w,
                      int scale) const;

    // Draws BOTH tile categories (0 and 1) in a single pass with per-tile caching and
    // blank-tile skipping — mathematically identical to two passes and ~2-4x faster.
    void draw_tilemap_both(int which,
                           const uint8_t* tile_ram,
                           const uint8_t* text_ram,
                           const uint8_t* prev_text_ram,
                           float alpha,
                           bool rowscroll,
                           bool colscroll,
                           bool flip,
                           uint8_t pri_cat0,
                           uint8_t pri_cat1,
                           uint16_t* pal_fb,
                           uint8_t* pri_buf,
                           int logical_w,
                           int scale) const;

    void draw_text(const uint8_t* text_ram,
                   bool flip,
                   uint16_t* pal_fb,
                   uint8_t* pri_buf) const;

    void draw_text(const uint8_t* text_ram,
                   bool flip,
                   uint16_t* pal_fb,
                   uint8_t* pri_buf,
                   int logical_w,
                   int scale) const;

private:
    static uint16_t read_be16(const uint8_t* p, size_t off) {
        return static_cast<uint16_t>((static_cast<uint16_t>(p[off]) << 8) | p[off + 1]);
    }

    std::span<const uint8_t> tiles_;
    std::vector<uint8_t> tile_nonempty_; // 1 if any of 64 pixels in tile is non-zero
};

} // namespace sh::video
