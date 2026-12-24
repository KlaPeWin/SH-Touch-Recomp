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

namespace sh::video {

class VideoRenderer {
public:
    static constexpr int kWidth = 320;
    static constexpr int kHeight = 224;

    void init(const rom::RomSet& roms);
    void render(const hw::BoardMemory& mem, const hw::LayerMask& layers);

    const uint32_t* framebuffer() const { return fb_.data(); }
    static constexpr size_t framebuffer_bytes() { return kWidth * kHeight * sizeof(uint32_t); }

private:
    Palette palette_;
    TilemapRenderer tilemap_;
    RoadRenderer road_;
    SpriteRenderer sprites_;

    std::array<uint16_t, kWidth * kHeight> pal_fb_{};
    std::array<uint32_t, kWidth * kHeight> fb_{};
    std::array<uint8_t, kWidth * kHeight> pri_{};
};

} // namespace sh::video
