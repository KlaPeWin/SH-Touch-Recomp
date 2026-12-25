#include "hardware/video/video_renderer.hpp"

#include <algorithm>

namespace sh::video {

VideoRenderer::VideoRenderer() {
    set_config(VideoConfig{});
}

void VideoRenderer::init(const rom::RomSet& roms) {
    tilemap_.set_tiles(roms.tiles_8bpp);
    road_.set_rom(roms.road);
    sprites_.set_roms(roms.sprites_raw, roms.zoom);
}

void VideoRenderer::set_config(const VideoConfig& cfg) {
    VideoConfig c = cfg;
    c.scale = std::clamp(c.scale, 1, 3);
    if (c.widescreen) {
        int lw = std::clamp(c.logical_width, kWidth, 560);
        lw = (lw / 2) * 2;
        c.logical_width = lw;
    } else {
        c.logical_width = kWidth;
    }
    cfg_ = c;
    out_w_ = cfg_.logical_width * cfg_.scale;
    out_h_ = kHeight * cfg_.scale;
    const size_t total = static_cast<size_t>(out_w_) * static_cast<size_t>(out_h_);
    if (pal_fb_.size() != total) {
        pal_fb_.assign(total, 0);
        fb_.assign(total, 0xFF000000u);
        pri_.assign(total, 0);
    }
}

void VideoRenderer::render(const hw::BoardMemory& mem, const hw::LayerMask& layers) {
    render_impl(nullptr, mem, layers, 1.0f);
}

void VideoRenderer::render_interpolated(const VideoSnapshot& prev,
                                        const hw::BoardMemory& curr,
                                        const hw::LayerMask& layers,
                                        float alpha) {
    if (!prev.valid || alpha >= 0.999f ||
        prev.display_enable != curr.display_enable ||
        prev.screen_flip != curr.screen_flip) {
        render_impl(nullptr, curr, layers, 1.0f);
        return;
    }
    render_impl(&prev, curr, layers, std::clamp(alpha, 0.0f, 1.0f));
}

void VideoRenderer::render_impl(const VideoSnapshot* prev,
                                const hw::BoardMemory& mem,
                                const hw::LayerMask& layers,
                                float alpha) {
    palette_.update(mem.palette_ram.data(), mem.palette_ram.size());

    // Blank screen cleanly when display enable (/KILL, i8255[0] PB4) is low
    if (!mem.display_enable) {
        std::fill(fb_.begin(), fb_.end(), 0xFF000000u);
        return;
    }

    std::fill(pal_fb_.begin(), pal_fb_.end(), 0);
    std::fill(pri_.begin(), pri_.end(), 0);

    const uint8_t* prev_road = prev ? prev->road_ram.data() : nullptr;
    const uint8_t* prev_text = (prev && prev->tilemap_rowscroll == mem.tilemap_rowscroll &&
                                prev->tilemap_colscroll == mem.tilemap_colscroll)
        ? prev->text_ram.data()
        : nullptr;
    const uint8_t* prev_spr = prev ? prev->sprite_ram.data() : nullptr;

    // 1. Background road layer (plycont == 0)
    if (layers.road) {
        road_.draw(mem.road_ram.data(), prev_road, alpha, pal_fb_.data(),
                   cfg_.logical_width, cfg_.scale, false);
    }

    // 2. Background tilemap (which = 1): category 0 -> 0x01, category 1 -> 0x02
    if (layers.tile_bg) {
        tilemap_.draw_tilemap(1, mem.tile_ram.data(), mem.text_ram.data(), prev_text, alpha,
                              mem.tilemap_rowscroll, mem.tilemap_colscroll, mem.screen_flip,
                              0, 0x01u, pal_fb_.data(), pri_.data(),
                              cfg_.logical_width, cfg_.scale);
        tilemap_.draw_tilemap(1, mem.tile_ram.data(), mem.text_ram.data(), prev_text, alpha,
                              mem.tilemap_rowscroll, mem.tilemap_colscroll, mem.screen_flip,
                              1, 0x02u, pal_fb_.data(), pri_.data(),
                              cfg_.logical_width, cfg_.scale);
    }

    // 3. Foreground tilemap (which = 0): category 0 -> 0x02, category 1 -> 0x04
    if (layers.tile_fg) {
        tilemap_.draw_tilemap(0, mem.tile_ram.data(), mem.text_ram.data(), prev_text, alpha,
                              mem.tilemap_rowscroll, mem.tilemap_colscroll, mem.screen_flip,
                              0, 0x02u, pal_fb_.data(), pri_.data(),
                              cfg_.logical_width, cfg_.scale);
        tilemap_.draw_tilemap(0, mem.tile_ram.data(), mem.text_ram.data(), prev_text, alpha,
                              mem.tilemap_rowscroll, mem.tilemap_colscroll, mem.screen_flip,
                              1, 0x04u, pal_fb_.data(), pri_.data(),
                              cfg_.logical_width, cfg_.scale);
    }

    // 4. Foreground road layer (plycont != 0)
    if (layers.road) {
        road_.draw(mem.road_ram.data(), prev_road, alpha, pal_fb_.data(),
                   cfg_.logical_width, cfg_.scale, true);
    }

    // 5. Text / HUD layer (centered in 4:3 Safe Area, pri = 0x08)
    if (layers.text) {
        tilemap_.draw_text(mem.text_ram.data(), mem.screen_flip, pal_fb_.data(), pri_.data(),
                           cfg_.logical_width, cfg_.scale);
    }

    // 6. Super-Scaler sprites via dedicated 16-bit sprite buffer + mixing pass
    if (layers.sprites) {
        sprites_.draw_and_mix(mem.sprite_ram.data(), prev_spr, alpha,
                              pal_fb_.data(), pri_.data(),
                              cfg_.logical_width, cfg_.scale, cfg_.widescreen);
    }

    // 7. Resolve palette indices (including shadow/hilight bit 11) to RGBA8888
    const size_t total = pal_fb_.size();
    for (size_t i = 0; i < total; ++i) {
        fb_[i] = palette_.resolve(pal_fb_[i]);
    }
}

} // namespace sh::video
