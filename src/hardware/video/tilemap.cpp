#include "hardware/video/tilemap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace sh::video {

void TilemapRenderer::set_tiles(std::span<const uint8_t> tiles_8bpp) {
    tiles_ = tiles_8bpp;
}

void TilemapRenderer::draw_tilemap(int which,
                                   const uint8_t* tile_ram,
                                   const uint8_t* text_ram,
                                   bool rowscroll,
                                   bool colscroll,
                                   bool flip,
                                   uint8_t target_category,
                                   uint8_t pri_mark,
                                   uint16_t* pal_fb,
                                   uint8_t* pri_buf) const {
    draw_tilemap(which, tile_ram, text_ram, nullptr, 1.0f, rowscroll, colscroll, flip,
                 target_category, pri_mark, pal_fb, pri_buf, kWidth, 1);
}

void TilemapRenderer::draw_tilemap(int which,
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
                                   int scale) const {
    if (tiles_.empty()) return;

    const size_t tile_count = tiles_.size() / 64u;
    if (tile_count == 0) return;

    const int lw = std::max(kWidth, logical_w);
    const int sc = std::clamp(scale, 1, 3);
    const bool use_interp = (prev_text_ram != nullptr && alpha < 0.999f);
    const float a = std::clamp(alpha, 0.0f, 1.0f);

    const uint16_t base_xscroll = read_be16(text_ram, 0xFF8u + static_cast<size_t>(which) * 2u) & 0x1FFu;
    const uint16_t base_yscroll = read_be16(text_ram, 0xF24u + static_cast<size_t>(which) * 2u) & 0x0FFu;
    const uint16_t prev_base_xscroll = use_interp
        ? (read_be16(prev_text_ram, 0xFF8u + static_cast<size_t>(which) * 2u) & 0x1FFu)
        : base_xscroll;
    const uint16_t prev_base_yscroll = use_interp
        ? (read_be16(prev_text_ram, 0xF24u + static_cast<size_t>(which) * 2u) & 0x0FFu)
        : base_yscroll;

    uint16_t pages = read_be16(text_ram, (flip ? 0xE8Eu : 0xE9Eu) - static_cast<size_t>(which) * 2u);
    pages = static_cast<uint16_t>(((pages >> 4) & 0x0707u) | ((pages << 4) & 0x7070u));
    pages &= 0x3333u;
    if (flip) {
        pages = static_cast<uint16_t>(
            ((pages & 0x000Fu) << 12) |
            ((pages & 0x00F0u) << 4) |
            ((pages & 0x0F00u) >> 4) |
            ((pages & 0xF000u) >> 12));
    }

    // Exact legacy fast path (bit-identical 320x224)
    if (lw == kWidth && sc == 1 && !use_interp) {
        for (int sy = 0; sy < kHeight; ++sy) {
            const int row_base_y = sy & ~7;
            const int row_idx = (flip ? (216 - row_base_y) : row_base_y) / 8;
            const int row_effx = rowscroll
                ? static_cast<int>(read_be16(text_ram, 0xF80u + static_cast<size_t>(row_idx * 2 + which) * 2u) & 0x1FFu)
                : static_cast<int>(base_xscroll);
            const int xscroll_row = (0xC8 - (row_effx + (flip ? 17 : 0))) & 0x3FF;
            const int uy = flip ? (kHeight - 1 - sy) : sy;

            for (int sx = 0; sx < kWidth; ++sx) {
                const int effy = colscroll
                    ? static_cast<int>(read_be16(text_ram, 0xF30u + static_cast<size_t>((sx / 16) * 2 + which) * 2u) & 0x0FFu)
                    : static_cast<int>(base_yscroll);
                const int yscroll = effy & 0x1FF;

                const int ux = flip ? (kWidth - 1 - sx) : sx;
                const int wx = (ux + xscroll_row) & 0x3FF;
                const int wy = (uy + yscroll) & 0x1FF;

                const int qx = (wx >> 9) & 1;
                const int qy = (wy >> 8) & 1;
                const int quad = qy * 2 + qx;
                const uint32_t page = (pages >> (quad * 4)) & 0x03u;
                const int local_tx = (wx >> 3) & 63;
                const int local_ty = (wy >> 3) & 31;

                const size_t entry_off = (page * 64u * 32u + static_cast<size_t>(local_ty * 64 + local_tx)) * 2u;
                const uint16_t data = read_be16(tile_ram, entry_off);

                const uint8_t category = static_cast<uint8_t>((data >> 12) & 1u);
                if (category != target_category) continue;

                const uint16_t raw_code = static_cast<uint16_t>(((data >> 1) & 0x1000u) | (data & 0x0FFFu));
                const size_t code = raw_code % tile_count;
                const uint16_t color = (data >> 5) & 0x7Fu;

                const uint8_t pen = tiles_[code * 64u + static_cast<size_t>((wy & 7) * 8 + (wx & 7))];
                if (pen == 0) continue;

                const size_t dst = static_cast<size_t>(sy * kWidth + sx);
                pal_fb[dst] = static_cast<uint16_t>((color * 8u + pen) & 0x7FFu);
                pri_buf[dst] = pri_mark;
            }
        }
        return;
    }

    auto interp_scroll = [use_interp, a](int prev_v, int curr_v, int mod_mask, int half_mod) -> float {
        if (!use_interp) return static_cast<float>(curr_v);
        const int diff = ((curr_v - prev_v + half_mod) & mod_mask) - half_mod;
        if (std::abs(diff) > 24) return static_cast<float>(curr_v);
        return static_cast<float>(prev_v) + a * static_cast<float>(diff);
    };

    const int out_w = lw * sc;
    const int out_h = kHeight * sc;
    const int pad_x = (lw - kWidth) / 2;
    const float inv_scale = 1.0f / static_cast<float>(sc);

    // Precompute per-arcade-row interpolated X scroll
    float row_xscroll[28];
    for (int r = 0; r < 28; ++r) {
        const int row_base_y = r * 8;
        const int row_idx = (flip ? (216 - row_base_y) : row_base_y) / 8;
        const int curr_effx = rowscroll
            ? static_cast<int>(read_be16(text_ram, 0xF80u + static_cast<size_t>(row_idx * 2 + which) * 2u) & 0x1FFu)
            : static_cast<int>(base_xscroll);
        const int prev_effx = use_interp
            ? (rowscroll
                ? static_cast<int>(read_be16(prev_text_ram, 0xF80u + static_cast<size_t>(row_idx * 2 + which) * 2u) & 0x1FFu)
                : static_cast<int>(prev_base_xscroll))
            : curr_effx;
        const float effx_f = interp_scroll(prev_effx, curr_effx, 0x1FF, 256);
        row_xscroll[r] = static_cast<float>(0xC8) - (effx_f + (flip ? 17.0f : 0.0f));
    }

    // Precompute per-arcade-column-block (16px wide, clamped 0..19 for widescreen wings) Y scroll
    float col_yscroll[20];
    for (int c = 0; c < 20; ++c) {
        const int curr_effy = colscroll
            ? static_cast<int>(read_be16(text_ram, 0xF30u + static_cast<size_t>(c * 2 + which) * 2u) & 0x0FFu)
            : static_cast<int>(base_yscroll);
        const int prev_effy = use_interp
            ? (colscroll
                ? static_cast<int>(read_be16(prev_text_ram, 0xF30u + static_cast<size_t>(c * 2 + which) * 2u) & 0x0FFu)
                : static_cast<int>(prev_base_yscroll))
            : curr_effy;
        col_yscroll[c] = interp_scroll(prev_effy, curr_effy, 0xFF, 128);
    }

    for (int oy = 0; oy < out_h; ++oy) {
        const float sy_f = (static_cast<float>(oy) + 0.5f) * inv_scale;
        const int sy_row = std::clamp(static_cast<int>(std::floor(sy_f)) / 8, 0, 27);
        const float xscroll_row = row_xscroll[sy_row];
        const float uy_f = flip ? (static_cast<float>(kHeight) - sy_f) : sy_f;
        const size_t row_off = static_cast<size_t>(oy) * static_cast<size_t>(out_w);

        for (int ox = 0; ox < out_w; ++ox) {
            const float ax_f = static_cast<float>(ox) * inv_scale + (0.5f * inv_scale) - static_cast<float>(pad_x);
            const int col_idx = std::clamp(static_cast<int>(std::floor(ax_f)) / 16, 0, 19);
            const float yscroll = col_yscroll[col_idx];
            const float ux_f = flip ? (static_cast<float>(kWidth) - ax_f) : ax_f;

            const int wx = static_cast<int>(std::floor(ux_f + xscroll_row)) & 0x3FF;
            const int wy = static_cast<int>(std::floor(uy_f + yscroll)) & 0x1FF;

            const int qx = (wx >> 9) & 1;
            const int qy = (wy >> 8) & 1;
            const int quad = qy * 2 + qx;
            const uint32_t page = (pages >> (quad * 4)) & 0x03u;
            const int local_tx = (wx >> 3) & 63;
            const int local_ty = (wy >> 3) & 31;

            const size_t entry_off = (page * 64u * 32u + static_cast<size_t>(local_ty * 64 + local_tx)) * 2u;
            const uint16_t data = read_be16(tile_ram, entry_off);

            const uint8_t category = static_cast<uint8_t>((data >> 12) & 1u);
            if (category != target_category) continue;

            const uint16_t raw_code = static_cast<uint16_t>(((data >> 1) & 0x1000u) | (data & 0x0FFFu));
            const size_t code = raw_code % tile_count;
            const uint16_t color = (data >> 5) & 0x7Fu;

            const uint8_t pen = tiles_[code * 64u + static_cast<size_t>((wy & 7) * 8 + (wx & 7))];
            if (pen == 0) continue;

            const size_t dst = row_off + static_cast<size_t>(ox);
            pal_fb[dst] = static_cast<uint16_t>((color * 8u + pen) & 0x7FFu);
            pri_buf[dst] = pri_mark;
        }
    }
}

void TilemapRenderer::draw_text(const uint8_t* text_ram,
                                bool flip,
                                uint16_t* pal_fb,
                                uint8_t* pri_buf) const {
    draw_text(text_ram, flip, pal_fb, pri_buf, kWidth, 1);
}

void TilemapRenderer::draw_text(const uint8_t* text_ram,
                                bool flip,
                                uint16_t* pal_fb,
                                uint8_t* pri_buf,
                                int logical_w,
                                int scale) const {
    if (tiles_.empty()) return;

    const size_t tile_count = tiles_.size() / 64u;
    if (tile_count == 0) return;

    const int lw = std::max(kWidth, logical_w);
    const int sc = std::clamp(scale, 1, 3);
    const int out_w = lw * sc;
    const int pad_px = ((lw - kWidth) / 2) * sc;

    // set_scrolldx(-192) -> visible 40 columns are cols 24..63 centered in the 4:3 Safe Area
    for (int ty = 0; ty < 28; ++ty) {
        for (int sx_tile = 0; sx_tile < 40; ++sx_tile) {
            const int col = sx_tile + 24;
            const int src_ty = flip ? (27 - ty) : ty;
            const int src_col = flip ? (63 - sx_tile) : col;
            const size_t entry_off = static_cast<size_t>(src_ty * 64 + src_col) * 2u;
            const uint16_t data = read_be16(text_ram, entry_off);

            const size_t code = static_cast<size_t>(data & 0x00FFu) % tile_count;
            const uint16_t color = (data >> 8) & 0x07u;
            const uint16_t base = static_cast<uint16_t>(color * 8u);
            const uint16_t pal_prefix = base;

            for (int py = 0; py < 8; ++py) {
                const int sy = ty * 8 + py;
                const int tpy = flip ? (7 - py) : py;
                for (int px = 0; px < 8; ++px) {
                    const int tpx = flip ? (7 - px) : px;
                    const uint8_t pen = tiles_[code * 64u + static_cast<size_t>(tpy * 8 + tpx)];
                    if (pen == 0) continue;
                    const uint16_t pval = static_cast<uint16_t>((pal_prefix + pen) & 0x7FFu);
                    const int ox0 = pad_px + (sx_tile * 8 + px) * sc;
                    const int oy0 = sy * sc;
                    if (sc == 1) {
                        const size_t dst = static_cast<size_t>(oy0 * out_w + ox0);
                        pal_fb[dst] = pval;
                        pri_buf[dst] = 0x08u;
                    } else {
                        for (int dy = 0; dy < sc; ++dy) {
                            const size_t roff = static_cast<size_t>((oy0 + dy) * out_w + ox0);
                            for (int dx = 0; dx < sc; ++dx) {
                                pal_fb[roff + static_cast<size_t>(dx)] = pval;
                                pri_buf[roff + static_cast<size_t>(dx)] = 0x08u;
                            }
                        }
                    }
                }
            }
        }
    }
}

} // namespace sh::video
