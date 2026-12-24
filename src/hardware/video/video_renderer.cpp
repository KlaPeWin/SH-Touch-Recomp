#include "hardware/video/video_renderer.hpp"

namespace sh::video {

void VideoRenderer::init(const rom::RomSet& roms) {
    tilemap_.set_tiles(roms.tiles_8bpp);
    road_.set_rom(roms.road);
    sprites_.set_roms(roms.sprites_raw, roms.zoom);
}

void VideoRenderer::render(const hw::BoardMemory& mem, const hw::LayerMask& layers) {
    palette_.update(mem.palette_ram.data(), mem.palette_ram.size());

    // Blank screen cleanly when display enable (/KILL, i8255[0] PB4) is low
    if (!mem.display_enable) {
        fb_.fill(0xFF000000u);
        return;
    }

    pal_fb_.fill(0);
    pri_.fill(0);

    // 1. Background road layer (plycont == 0)
    if (layers.road) {
        road_.draw(mem.road_ram.data(), pal_fb_.data(), false);
    }

    // 2. Background tilemap (which = 1): category 0 -> 0x01, category 1 -> 0x02
    if (layers.tile_bg) {
        tilemap_.draw_tilemap(1, mem.tile_ram.data(), mem.text_ram.data(),
                              mem.tilemap_rowscroll, mem.tilemap_colscroll, mem.screen_flip,
                              0, 0x01u, pal_fb_.data(), pri_.data());
        tilemap_.draw_tilemap(1, mem.tile_ram.data(), mem.text_ram.data(),
                              mem.tilemap_rowscroll, mem.tilemap_colscroll, mem.screen_flip,
                              1, 0x02u, pal_fb_.data(), pri_.data());
    }

    // 3. Foreground tilemap (which = 0): category 0 -> 0x02, category 1 -> 0x04
    if (layers.tile_fg) {
        tilemap_.draw_tilemap(0, mem.tile_ram.data(), mem.text_ram.data(),
                              mem.tilemap_rowscroll, mem.tilemap_colscroll, mem.screen_flip,
                              0, 0x02u, pal_fb_.data(), pri_.data());
        tilemap_.draw_tilemap(0, mem.tile_ram.data(), mem.text_ram.data(),
                              mem.tilemap_rowscroll, mem.tilemap_colscroll, mem.screen_flip,
                              1, 0x04u, pal_fb_.data(), pri_.data());
    }

    // 4. Foreground road layer (plycont != 0)
    if (layers.road) {
        road_.draw(mem.road_ram.data(), pal_fb_.data(), true);
    }

    // 5. Text / HUD layer (pri = 0x08 so sprites stay underneath scores/text)
    if (layers.text) {
        tilemap_.draw_text(mem.text_ram.data(), mem.screen_flip, pal_fb_.data(), pri_.data());
    }

    // 6. Super-Scaler sprites via dedicated 16-bit sprite buffer + mixing pass
    if (layers.sprites) {
        sprites_.draw_and_mix(mem.sprite_ram.data(), pal_fb_.data(), pri_.data());
    }

    // 7. Resolve palette indices (including shadow/hilight bit 11) to RGBA8888
    constexpr size_t kTotalPixels = static_cast<size_t>(kWidth) * kHeight;
    for (size_t i = 0; i < kTotalPixels; ++i) {
        fb_[i] = palette_.resolve(pal_fb_[i]);
    }
}

} // namespace sh::video
