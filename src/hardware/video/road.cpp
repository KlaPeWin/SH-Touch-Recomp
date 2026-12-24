#include "hardware/video/road.hpp"

namespace sh::video {

void RoadRenderer::set_rom(std::span<const uint8_t> road_rom) {
    decoded_.assign(256u * 512u, 0);
    if (road_rom.empty()) return;

    const size_t len = road_rom.size();
    for (int y = 0; y < 256; ++y) {
        const size_t src_off = (static_cast<size_t>(y) * 0x40u) % len;
        uint8_t* dst = &decoded_[static_cast<size_t>(y) * 512u];
        for (int x = 0; x < 512; ++x) {
            const size_t byte_idx = src_off + static_cast<size_t>(x >> 3);
            const uint8_t shift = static_cast<uint8_t>(~x & 7);
            const uint8_t b0 = (road_rom[byte_idx % len] >> shift) & 1u;
            const uint8_t b1 = (road_rom[(byte_idx + 0x4000u) % len] >> shift) & 1u;
            dst[x] = static_cast<uint8_t>(b0 | (b1 << 1));
        }
    }
}

void RoadRenderer::draw(const uint8_t* road_ram,
                        uint16_t* pal_fb,
                        bool foreground_pass) const {
    if (decoded_.empty()) return;

    auto rd16 = [road_ram](size_t off) -> uint16_t {
        return static_cast<uint16_t>((static_cast<uint16_t>(road_ram[off]) << 8) | road_ram[off + 1]);
    };

    constexpr uint16_t kColorBase1 = 0x038u;
    constexpr uint16_t kColorBase2 = 0x7C0u;

    for (int y = 0; y < kHeight; ++y) {
        const uint16_t control = rd16(static_cast<size_t>(y) * 2u);
        const uint16_t idx = control & 0xFFu;
        const uint16_t plycont = (control >> 10) & 3u;

        // ROAD_BACKGROUND draws plycont == 0; ROAD_FOREGROUND draws plycont != 0
        if ((plycont == 0 && foreground_pass) || (plycont != 0 && !foreground_pass)) {
            continue;
        }

        const int hpos = static_cast<int>(rd16(0x200u + static_cast<size_t>(idx) * 2u));
        const uint16_t color0 = rd16(0x400u + static_cast<size_t>(idx) * 2u);
        const uint16_t color1 = rd16(0x600u + static_cast<size_t>(idx) * 2u);
        const uint8_t* src = &decoded_[static_cast<size_t>(idx) * 512u];

        int ctr9m = hpos & 7;
        int ctr9n9p = (hpos >> 3) & 0xFF;
        int ff9j1 = (hpos >> 11) & 1;
        int ff9j2 = 1;
        int ss8j = 0;

        uint16_t* dest = &pal_fb[y * kWidth];

        for (int x = -24; x < kWidth; ++x) {
            const bool ctr9n9p_ena = (ctr9m == 7);
            if ((ctr9n9p & 0xFF) == 0xFF) ff9j1 = 0;
            if ((control & 0x100u) == 0) ff9j1 = 1;

            int md = 3;
            // ROAD_SHARRIER maps control bit 9 to /CE on the road ROM (1 = solid color)
            if ((control & 0x200u) == 0 && (ctr9n9p & 0xC0) == 0xC0) {
                const int px = ((ctr9n9p & 0x3F) << 3) | ((ss8j & 1) ? ctr9m : (ctr9m ^ 7));
                md = src[px];
            }

            const int select = (ss8j >> 3) & 1;
            uint16_t color;
            if (ff9j2 && md == 3) {
                color = static_cast<uint16_t>(((color0 >> (select ? 0 : 8)) & 0x3Fu) | kColorBase2);
            } else {
                if ((color1 & 0x80u) != 0 && md == 3) md = 0;
                color = static_cast<uint16_t>(
                    ((color1 >> ((md << 1) | select)) & 1u) |
                    (select << 3) |
                    (md << 1) |
                    kColorBase1);
            }

            if (x >= 0) {
                dest[x] = color;
            }

            ctr9m = (ctr9m + 1) & 7;
            if (ctr9n9p_ena) {
                ctr9n9p += ff9j1 ? 1 : -1;
            }
            ff9j2 = !(!ff9j1 && (ss8j & 0x80));
            ss8j = (ss8j << 1) | ff9j1;
        }
    }
}

} // namespace sh::video
