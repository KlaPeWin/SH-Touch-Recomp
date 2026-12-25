#include "hardware/video/tilemap.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace sh::video {

void TilemapRenderer::set_tiles(std::span<const uint8_t> tiles_8bpp) {
    tiles_ = tiles_8bpp;
    const size_t tile_count = tiles_.size() / 64u;
    tile_nonempty_.assign(tile_count, 0);
    for (size_t t = 0; t < tile_count; ++t) {
        const uint8_t* p = &tiles_[t * 64u];
        uint8_t any = 0;
        for (int i = 0; i < 64; ++i) {
            if (p[i] != 0) {
                any = 1;
                break;
            }
        }
        tile_nonempty_[t] = any;
    }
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

    const uint16_t base_xscroll = read_be16(text_ram, 0xFF8u + static_cast<size_t>(which) * 2u) & 0x1FFu;
    const uint16_t base_yscroll = read_be16(text_ram, 0xF24u + static_cast<size_t>(which) * 2u) & 0x0FFu;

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

    draw_tilemap_both(which, tile_ram, text_ram, prev_text_ram, alpha, rowscroll, colscroll, flip,
                      target_category == 0 ? pri_mark : 0u,
                      target_category == 1 ? pri_mark : 0u,
                      pal_fb, pri_buf, logical_w, scale);
}

void TilemapRenderer::draw_tilemap_both(int which,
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

    // Legacy 1x fast path (two passes are replaced with one combined pass!)
    if (lw == kWidth && sc == 1 && !use_interp) {
        const uint8_t pri_lut[2] = { pri_cat0, pri_cat1 };
        for (int sy = 0; sy < kHeight; ++sy) {
            const int row_base_y = sy & ~7;
            const int row_idx = (flip ? (216 - row_base_y) : row_base_y) / 8;
            const int row_effx = rowscroll
                ? static_cast<int>(read_be16(text_ram, 0xF80u + static_cast<size_t>(row_idx * 2 + which) * 2u) & 0x1FFu)
                : static_cast<int>(base_xscroll);
            const int xscroll_row = (0xC8 - (row_effx + (flip ? 17 : 0))) & 0x3FF;
            const int uy = flip ? (kHeight - 1 - sy) : sy;
            const size_t row_off = static_cast<size_t>(sy * kWidth);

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
                const uint32_t page = (pages >> ((qy * 2 + qx) * 4)) & 0x03u;
                const size_t entry_off = (page * 64u * 32u + static_cast<size_t>(((wy >> 3) & 31) * 64 + ((wx >> 3) & 63))) * 2u;
                const uint16_t data = read_be16(tile_ram, entry_off);

                const uint8_t pri = pri_lut[(data >> 12) & 1u];
                if (pri == 0) continue;

                const uint16_t raw_code = static_cast<uint16_t>(((data >> 1) & 0x1000u) | (data & 0x0FFFu));
                const size_t code = raw_code % tile_count;
                if (!tile_nonempty_[code]) continue;

                const uint8_t pen = tiles_[code * 64u + static_cast<size_t>((wy & 7) * 8 + (wx & 7))];
                if (pen == 0) continue;

                const uint16_t color = (data >> 5) & 0x7Fu;
                const size_t dst = row_off + static_cast<size_t>(sx);
                pal_fb[dst] = static_cast<uint16_t>((color * 8u + pen) & 0x7FFu);
                pri_buf[dst] = pri;
            }
        }
        return;
    }

    // Optimized Hi-Res / Widescreen / Interpolated combined pass (fixed-point, tile cache, skip empty)
    auto interp_scroll = [use_interp, a](int prev_v, int curr_v, int mod_mask, int half_mod) -> double {
        if (!use_interp) return static_cast<double>(curr_v);
        const int diff = ((curr_v - prev_v + half_mod) & mod_mask) - half_mod;
        if (std::abs(diff) > 24) return static_cast<double>(curr_v);
        return static_cast<double>(prev_v) + static_cast<double>(a) * static_cast<double>(diff);
    };

    const int out_w = lw * sc;
    const int out_h = kHeight * sc;
    const int pad_x = (lw - kWidth) / 2;
    const double inv_scale = 1.0 / static_cast<double>(sc);
    const int64_t step_fp_mag = (1LL << 32) / sc;
    const int64_t wx_step_fp = flip ? -step_fp_mag : step_fp_mag;
    const uint8_t pri_lut[2] = { pri_cat0, pri_cat1 };

    double row_xscroll[28];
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
        const double effx_f = interp_scroll(prev_effx, curr_effx, 0x1FF, 256);
        row_xscroll[r] = 200.0 - (effx_f + (flip ? 17.0 : 0.0));
    }

    int col_yscroll_int[20];
    if (colscroll) {
        for (int c = 0; c < 20; ++c) {
            const int curr_effy = static_cast<int>(read_be16(text_ram, 0xF30u + static_cast<size_t>(c * 2 + which) * 2u) & 0x0FFu);
            const int prev_effy = use_interp
                ? static_cast<int>(read_be16(prev_text_ram, 0xF30u + static_cast<size_t>(c * 2 + which) * 2u) & 0x0FFu)
                : curr_effy;
            col_yscroll_int[c] = static_cast<int>(std::floor(interp_scroll(prev_effy, curr_effy, 0xFF, 128)));
        }
    }
    const double base_yscroll_d = interp_scroll(prev_base_yscroll, base_yscroll, 0xFF, 128);

    const double ax0 = 0.5 * inv_scale - static_cast<double>(pad_x);
    const double ux0 = flip ? (static_cast<double>(kWidth) - ax0) : ax0;

    for (int oy = 0; oy < out_h; ++oy) {
        const double sy_f = (static_cast<double>(oy) + 0.5) * inv_scale;
        const int sy_row = std::clamp(static_cast<int>(sy_f) >> 3, 0, 27);
        const double uy_f = flip ? (static_cast<double>(kHeight) - sy_f) : sy_f;
        const size_t row_off = static_cast<size_t>(oy) * static_cast<size_t>(out_w);

        const int64_t wx_start_fp = static_cast<int64_t>(std::floor((ux0 + row_xscroll[sy_row]) * 4294967296.0));

        if (!colscroll) {
            // Fast path (99% of frames): wy constant for entire scanline, cache 8px tile!
            const int wy = static_cast<int>(std::floor(uy_f + base_yscroll_d)) & 0x1FF;
            const int qy_base = ((wy >> 8) & 1) * 2;
            const int local_ty_off = ((wy >> 3) & 31) * 64;
            const int tile_py_off = (wy & 7) * 8;

            int64_t wx_fp = wx_start_fp;
            int cached_tx = -1;
            const uint8_t* cached_row = nullptr;
            uint16_t cached_cbase = 0;
            uint8_t cached_pri = 0;
            bool cached_empty = true;

            for (int ox = 0; ox < out_w; ) {
                const int wx = static_cast<int>(wx_fp >> 32) & 0x3FF;
                const int tx = wx >> 3;
                if (tx != cached_tx) {
                    cached_tx = tx;
                    const int qx = (wx >> 9) & 1;
                    const uint32_t page = (pages >> ((qy_base + qx) * 4)) & 0x03u;
                    const size_t entry_off = (page * 64u * 32u + static_cast<size_t>(local_ty_off + (tx & 63))) * 2u;
                    const uint16_t data = read_be16(tile_ram, entry_off);
                    cached_pri = pri_lut[(data >> 12) & 1u];
                    if (cached_pri == 0) {
                        cached_empty = true;
                    } else {
                        const uint16_t raw_code = static_cast<uint16_t>(((data >> 1) & 0x1000u) | (data & 0x0FFFu));
                        const size_t code = raw_code % tile_count;
                        if (!tile_nonempty_[code]) {
                            cached_empty = true;
                        } else {
                            cached_empty = false;
                            cached_row = &tiles_[code * 64u + static_cast<size_t>(tile_py_off)];
                            cached_cbase = static_cast<uint16_t>(((data >> 5) & 0x7Fu) * 8u);
                        }
                    }
                }

                if (cached_empty) {
                    // Fast-forward through remaining pixels of this empty 8px tile
                    wx_fp += wx_step_fp;
                    ++ox;
                    while (ox < out_w && ((static_cast<int>(wx_fp >> 32) & 0x3FF) >> 3) == cached_tx) {
                        wx_fp += wx_step_fp;
                        ++ox;
                    }
                    continue;
                }

                const uint8_t pen = cached_row[wx & 7];
                if (pen != 0) {
                    const size_t dst = row_off + static_cast<size_t>(ox);
                    pal_fb[dst] = static_cast<uint16_t>((cached_cbase + pen) & 0x7FFu);
                    pri_buf[dst] = cached_pri;
                }
                wx_fp += wx_step_fp;
                ++ox;
            }
        } else {
            // Colscroll fallback (still fixed-point, zero per-pixel floor)
            int64_t wx_fp = wx_start_fp;
            int64_t ax_fp = static_cast<int64_t>(std::floor(ax0 * 4294967296.0));
            const int uy_int = static_cast<int>(std::floor(uy_f));
            for (int ox = 0; ox < out_w; ++ox) {
                const int col_idx = std::clamp(static_cast<int>(ax_fp >> 32) >> 4, 0, 19);
                const int wx = static_cast<int>(wx_fp >> 32) & 0x3FF;
                const int wy = (uy_int + col_yscroll_int[col_idx]) & 0x1FF;

                const int qx = (wx >> 9) & 1;
                const int qy = (wy >> 8) & 1;
                const uint32_t page = (pages >> ((qy * 2 + qx) * 4)) & 0x03u;
                const size_t entry_off = (page * 64u * 32u + static_cast<size_t>(((wy >> 3) & 31) * 64 + ((wx >> 3) & 63))) * 2u;
                const uint16_t data = read_be16(tile_ram, entry_off);
                const uint8_t pri = pri_lut[(data >> 12) & 1u];
                if (pri != 0) {
                    const uint16_t raw_code = static_cast<uint16_t>(((data >> 1) & 0x1000u) | (data & 0x0FFFu));
                    const size_t code = raw_code % tile_count;
                    if (tile_nonempty_[code]) {
                        const uint8_t pen = tiles_[code * 64u + static_cast<size_t>((wy & 7) * 8 + (wx & 7))];
                        if (pen != 0) {
                            const uint16_t color = (data >> 5) & 0x7Fu;
                            const size_t dst = row_off + static_cast<size_t>(ox);
                            pal_fb[dst] = static_cast<uint16_t>((color * 8u + pen) & 0x7FFu);
                            pri_buf[dst] = pri;
                        }
                    }
                }
                wx_fp += wx_step_fp;
                ax_fp += step_fp_mag;
            }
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
            if (!tile_nonempty_[code]) continue;

            const uint16_t color = (data >> 8) & 0x07u;
            const uint16_t base = static_cast<uint16_t>(color * 8u);

            for (int py = 0; py < 8; ++py) {
                const int sy = ty * 8 + py;
                const int tpy = flip ? (7 - py) : py;
                const uint8_t* trow = &tiles_[code * 64u + static_cast<size_t>(tpy * 8)];
                for (int px = 0; px < 8; ++px) {
                    const int tpx = flip ? (7 - px) : px;
                    const uint8_t pen = trow[tpx];
                    if (pen == 0) continue;
                    const uint16_t pval = static_cast<uint16_t>((base + pen) & 0x7FFu);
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
