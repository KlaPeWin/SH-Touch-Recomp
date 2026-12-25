#pragma once

#include "hardware/input_state.hpp"
#include "hardware/memory_map.hpp"
#include "hardware/video/palette.hpp"
#include "hardware/video/road.hpp"
#include "hardware/video/sprites.hpp"
#include "hardware/video/tilemap.hpp"
#include "rom/rom_set.hpp"

#include <array>
#include <cstdint>
#include <vector>

namespace sh::video {

struct VideoConfig {
    int logical_width = 320; // Even, clamped to [320, 560] (4:3 .. 21:9)
    int scale = 1;           // 1 (224p), 2 (448p Hi-Res), 3 (672p Hi-Res)
    bool widescreen = false; // Enables wide road/tilemap & 12-bit signed sprite X
};

struct VideoSnapshot {
    std::array<uint8_t, hw::BoardMemory::kRoadRamSize> road_ram{};
    std::array<uint8_t, hw::BoardMemory::kSpriteRamSize> sprite_ram{};
    std::array<uint8_t, hw::BoardMemory::kTextRamSize> text_ram{};
    bool display_enable = false;
    bool screen_flip = false;
    bool tilemap_rowscroll = false;
    bool tilemap_colscroll = false;
    bool valid = false;
};

class VideoRenderer {
public:
    static constexpr int kWidth = 320;
    static constexpr int kHeight = 224;

    VideoRenderer();

    void init(const rom::RomSet& roms);
    void set_config(const VideoConfig& cfg);
    const VideoConfig& config() const { return cfg_; }

    void render(const hw::BoardMemory& mem, const hw::LayerMask& layers);
    void render_interpolated(const VideoSnapshot& prev,
                             const hw::BoardMemory& curr,
                             const hw::LayerMask& layers,
                             float alpha);

    int width() const { return out_w_; }
    int height() const { return out_h_; }
    int logical_width() const { return cfg_.logical_width; }
    int scale() const { return cfg_.scale; }

    const uint32_t* framebuffer() const { return fb_.data(); }
    size_t framebuffer_bytes() const { return fb_.size() * sizeof(uint32_t); }

private:
    void render_impl(const VideoSnapshot* prev,
                     const hw::BoardMemory& mem,
                     const hw::LayerMask& layers,
                     float alpha);

    Palette palette_;
    TilemapRenderer tilemap_;
    RoadRenderer road_;
    SpriteRenderer sprites_;

    VideoConfig cfg_{};
    int out_w_ = kWidth;
    int out_h_ = kHeight;

    std::vector<uint16_t> pal_fb_;
    std::vector<uint32_t> fb_;
    std::vector<uint8_t> pri_;
};

} // namespace sh::video
