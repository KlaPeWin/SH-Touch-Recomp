#include "hardware/video/road.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace sh::video {

namespace {

inline uint16_t rd16_be(const uint8_t* p, size_t off) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[off]) << 8) | p[off + 1]);
}

inline int16_t sample_road_pixel(const uint8_t* src,
                                 uint16_t control,
                                 uint16_t color0,
                                 uint16_t color1,
                                 int ctr9m,
                                 int ctr9n9p,
                                 int ff9j2,
                                 int ss8j) {
    constexpr uint16_t kColorBase1 = 0x038u;
    constexpr uint16_t kColorBase2 = 0x7C0u;

    int md = 3;
    // ROAD_SHARRIER maps control bit 9 to /CE on the road ROM (1 = solid color)
    if ((control & 0x200u) == 0 && (ctr9n9p & 0xC0) == 0xC0 && ctr9n9p >= 0xC0 && ctr9n9p <= 0xFF) {
        const int px = ((ctr9n9p & 0x3F) << 3) | ((ss8j & 1) ? ctr9m : (ctr9m ^ 7));
        md = src[px];
    }

    const int select = (ss8j >> 3) & 1;
    if (ff9j2 && md == 3) {
        return static_cast<int16_t>(((color0 >> (select ? 0 : 8)) & 0x3Fu) | kColorBase2);
    }
    if ((color1 & 0x80u) != 0 && md == 3) md = 0;
    return static_cast<int16_t>(
        ((color1 >> ((md << 1) | select)) & 1u) |
        (select << 3) |
        (md << 1) |
        kColorBase1);
}

inline int wrap_wing_px(int px_signed, int ext_start, float ext_period, float inv_period) {
    const float diff = static_cast<float>(px_signed - ext_start);
    const int k = static_cast<int>(diff * inv_period);
    float rem = diff - static_cast<float>(k) * ext_period;
    if (rem < 0.0f) rem += ext_period;
    else if (rem >= ext_period) rem -= ext_period;
    return std::clamp(ext_start + static_cast<int>(rem), 0, 511);
}

} // namespace

void RoadRenderer::set_rom(std::span<const uint8_t> road_rom) {
    decoded_.assign(256u * 512u, 0);
    row_ext_start_.fill(0);
    row_ext_period_.fill(0.0f);
    row_edge_x0_.fill(0);
    row_edge_x511_.fill(0);
    if (road_rom.empty()) return;

    const size_t len = road_rom.size();
    std::vector<int> tr;
    tr.reserve(128);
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

        // Measure interior periodic stripe parameters (ignoring edge blips near x=0..15 / 496..511)
        tr.clear();
        for (int x = 16; x <= 495; ++x) {
            if (dst[x] != dst[x - 1]) {
                tr.push_back(x);
            }
        }
        if (tr.size() >= 3) {
            const size_t k = (tr.size() - 1) & ~size_t(1);
            row_ext_start_[static_cast<size_t>(y)] = tr[0];
            row_ext_period_[static_cast<size_t>(y)] =
                static_cast<float>(tr[k] - tr[0]) / static_cast<float>(k / 2);
        } else if (tr.empty()) {
            row_ext_start_[static_cast<size_t>(y)] = 0;
            row_ext_period_[static_cast<size_t>(y)] = 1.0f;
        } else {
            row_ext_start_[static_cast<size_t>(y)] = 0;
            row_ext_period_[static_cast<size_t>(y)] = 0.0f;
        }

        // Heal isolated 1-px ROM edge notches at x=0 (109/256 rows) and x=511 (29/256 rows)
        // for widescreen display only (native 320x224 legacy path stays 100% bit-exact).
        row_edge_x0_[static_cast<size_t>(y)] = dst[0];
        row_edge_x511_[static_cast<size_t>(y)] = dst[511];
        const float ep = row_ext_period_[static_cast<size_t>(y)];
        if (ep > 0.0f) {
            const float inv_p = 1.0f / ep;
            const int es = row_ext_start_[static_cast<size_t>(y)];
            if (dst[0] != dst[1] && dst[wrap_wing_px(-1, es, ep, inv_p)] == dst[1]) {
                row_edge_x0_[static_cast<size_t>(y)] = dst[1];
            }
            if (dst[511] != dst[510] && dst[wrap_wing_px(512, es, ep, inv_p)] == dst[510]) {
                row_edge_x511_[static_cast<size_t>(y)] = dst[510];
            }
        }
    }
}

void RoadRenderer::draw(const uint8_t* road_ram,
                        uint16_t* pal_fb,
                        bool foreground_pass) const {
    draw(road_ram, nullptr, 1.0f, pal_fb, kWidth, 1, foreground_pass);
}

void RoadRenderer::draw(const uint8_t* road_ram,
                        const uint8_t* prev_road_ram,
                        float alpha,
                        uint16_t* pal_fb,
                        int logical_w,
                        int scale,
                        bool foreground_pass) const {
    if (decoded_.empty()) return;

    const int lw = std::max(kWidth, logical_w);
    const int sc = std::clamp(scale, 1, 3);
    const bool use_interp = (prev_road_ram != nullptr && alpha < 0.999f);

    // Exact legacy fast path (bit-identical to original 320x224 hardware loop)
    if (lw == kWidth && sc == 1 && !use_interp) {
        for (int y = 0; y < kHeight; ++y) {
            const uint16_t control = rd16_be(road_ram, static_cast<size_t>(y) * 2u);
            const uint16_t idx = control & 0xFFu;
            const uint16_t plycont = (control >> 10) & 3u;

            if ((plycont == 0 && foreground_pass) || (plycont != 0 && !foreground_pass)) {
                continue;
            }

            const int hpos = static_cast<int>(rd16_be(road_ram, 0x200u + static_cast<size_t>(idx) * 2u));
            const uint16_t color0 = rd16_be(road_ram, 0x400u + static_cast<size_t>(idx) * 2u);
            const uint16_t color1 = rd16_be(road_ram, 0x600u + static_cast<size_t>(idx) * 2u);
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

                const uint16_t color = static_cast<uint16_t>(
                    sample_road_pixel(src, control, color0, color1, ctr9m, ctr9n9p, ff9j2, ss8j));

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
        return;
    }

    // Optimized Widescreen / Hi-Res / Frame-Interpolated path (zero per-pixel fmod/floor)
    constexpr uint16_t kColorBase1 = 0x038u;
    constexpr uint16_t kColorBase2 = 0x7C0u;

    const int out_w = lw * sc;
    const int pad_x = (lw - kWidth) / 2;
    const double inv_scale = 1.0 / static_cast<double>(sc);
    const double x0_offset = (sc == 1) ? -static_cast<double>(pad_x)
                                       : (0.5 * inv_scale - static_cast<double>(pad_x));
    const int64_t step_fp = (1LL << 32) / sc;
    const float a = std::clamp(alpha, 0.0f, 1.0f);

    struct LineParams {
        bool active = false;
        uint16_t control = 0;
        uint16_t plycont = 0;
        int idx = 0;
        float hpos = 0.0f;
        uint16_t color0 = 0;
        uint16_t color1 = 0;
    };

    LineParams lines[kHeight];
    for (int y = 0; y < kHeight; ++y) {
        LineParams lp;
        lp.control = rd16_be(road_ram, static_cast<size_t>(y) * 2u);
        lp.plycont = (lp.control >> 10) & 3u;
        lp.idx = static_cast<int>(lp.control & 0xFFu);
        lp.active = !((lp.plycont == 0 && foreground_pass) || (lp.plycont != 0 && !foreground_pass));
        if (!lp.active) continue;

        const int hpos_cur = static_cast<int>(rd16_be(road_ram, 0x200u + static_cast<size_t>(lp.idx) * 2u));
        lp.hpos = static_cast<float>(hpos_cur);
        lp.color0 = rd16_be(road_ram, 0x400u + static_cast<size_t>(lp.idx) * 2u);
        lp.color1 = rd16_be(road_ram, 0x600u + static_cast<size_t>(lp.idx) * 2u);

        if (use_interp) {
            const uint16_t pctrl = rd16_be(prev_road_ram, static_cast<size_t>(y) * 2u);
            const uint16_t pply = (pctrl >> 10) & 3u;
            const int pidx = static_cast<int>(pctrl & 0xFFu);
            if (pply == lp.plycont && (pctrl & 0x300u) == (lp.control & 0x300u)) {
                const int hpos_prev = static_cast<int>(rd16_be(prev_road_ram, 0x200u + static_cast<size_t>(pidx) * 2u));
                const uint16_t pcol1 = rd16_be(prev_road_ram, 0x600u + static_cast<size_t>(pidx) * 2u);
                const int dh = hpos_cur - hpos_prev;
                if (std::abs(dh) <= 64 && ((hpos_cur >> 11) & 1) == ((hpos_prev >> 11) & 1)) {
                    lp.hpos = static_cast<float>(hpos_prev) + a * static_cast<float>(dh);
                }
                const int di = lp.idx - pidx;
                if (std::abs(di) <= 6 && pcol1 == lp.color1 && (lp.control & 0x200u) == 0) {
                    lp.idx = std::clamp(static_cast<int>(std::lround(pidx + a * di)), 0, 255);
                }
            }
        }
        lines[y] = lp;
    }

    for (int y = 0; y < kHeight; ++y) {
        const LineParams& l0 = lines[y];
        if (!l0.active) continue;

        const bool rom_disabled = (l0.control & 0x200u) != 0;
        const bool monotonic = (l0.control & 0x100u) == 0;

        // Precompute color LUTs once per arcade line
        uint16_t lut_s1[4];
        uint16_t lut_s0[4];
        for (int md = 0; md < 3; ++md) {
            lut_s1[md] = static_cast<uint16_t>(((l0.color1 >> ((md << 1) | 1)) & 1u) | (1 << 3) | (md << 1) | kColorBase1);
            lut_s0[md] = static_cast<uint16_t>(((l0.color1 >> (md << 1)) & 1u) | (md << 1) | kColorBase1);
        }
        lut_s1[3] = static_cast<uint16_t>((l0.color0 & 0x3Fu) | kColorBase2);
        lut_s0[3] = static_cast<uint16_t>(((l0.color0 >> 8) & 0x3Fu) | kColorBase2);
        const int md3_edge = (l0.color1 & 0x80u) != 0 ? 0 : 3;
        const uint16_t edge_s1 = static_cast<uint16_t>(((l0.color1 >> ((md3_edge << 1) | 1)) & 1u) | (1 << 3) | (md3_edge << 1) | kColorBase1);
        const uint16_t edge_s0 = static_cast<uint16_t>(((l0.color1 >> (md3_edge << 1)) & 1u) | (md3_edge << 1) | kColorBase1);

        // Fast path for solid sky/background lines (~140 of 224 lines)
        if (rom_disabled && monotonic) {
            const uint16_t fill_c = lut_s1[3];
            for (int sub = 0; sub < sc; ++sub) {
                uint16_t* dest = &pal_fb[static_cast<size_t>(y * sc + sub) * static_cast<size_t>(out_w)];
                std::fill_n(dest, out_w, fill_c);
            }
            continue;
        }

        const bool can_vinterp = (sc > 1) && (y + 1 < kHeight) && lines[y + 1].active &&
                                 lines[y + 1].plycont == l0.plycont &&
                                 !rom_disabled &&
                                 (lines[y + 1].control & 0x200u) == 0 &&
                                 (l0.control & 0x100u) == (lines[y + 1].control & 0x100u) &&
                                 std::abs(lines[y + 1].idx - l0.idx) <= 4 &&
                                 std::abs(lines[y + 1].hpos - l0.hpos) <= 32.0f &&
                                 ((static_cast<int>(std::floor(l0.hpos)) >> 11) & 1) ==
                                     ((static_cast<int>(std::floor(lines[y + 1].hpos)) >> 11) & 1);

        for (int sub = 0; sub < sc; ++sub) {
            const float ty = static_cast<float>(sub) / static_cast<float>(sc);
            int idx_eff = l0.idx;
            double hpos_eff = static_cast<double>(l0.hpos);
            if (can_vinterp) {
                idx_eff = std::clamp(
                    static_cast<int>(std::lround(l0.idx + ty * (lines[y + 1].idx - l0.idx))), 0, 255);
                hpos_eff = static_cast<double>(l0.hpos) +
                           static_cast<double>(ty) * static_cast<double>(lines[y + 1].hpos - l0.hpos);
            }

            double p11 = std::fmod(hpos_eff, 2048.0);
            if (p11 < 0.0) p11 += 2048.0;
            uint16_t* dest = &pal_fb[static_cast<size_t>(y * sc + sub) * static_cast<size_t>(out_w)];

            if (monotonic) {
                // Monotonic ground road (100% of Space Harrier's ground scanlines!)
                const uint8_t* src = &decoded_[static_cast<size_t>(idx_eff) * 512u];
                const int ext_start = row_ext_start_[static_cast<size_t>(idx_eff)];
                const float ext_period = row_ext_period_[static_cast<size_t>(idx_eff)];
                const float inv_period = (ext_period > 0.0f) ? (1.0f / ext_period) : 0.0f;
                const bool fix_edges = (lw > kWidth && ext_period > 0.0f);
                const uint8_t edge0 = row_edge_x0_[static_cast<size_t>(idx_eff)];
                const uint8_t edge511 = row_edge_x511_[static_cast<size_t>(idx_eff)];

                const double spos0 = p11 + (x0_offset + 24.0);
                int64_t spos_fp = static_cast<int64_t>(std::floor(spos0 * 4294967296.0));

                for (int ox = 0; ox < out_w; ++ox) {
                    const int px_signed = static_cast<int>(spos_fp >> 32) - 0x600;
                    int md = 3;
                    if (static_cast<unsigned>(px_signed) < 512u) {
                        if (fix_edges && px_signed == 0) md = edge0;
                        else if (fix_edges && px_signed == 511) md = edge511;
                        else md = src[px_signed];
                    } else if (ext_period > 0.0f) {
                        md = src[wrap_wing_px(px_signed, ext_start, ext_period, inv_period)];
                    }
                    dest[ox] = lut_s1[md];
                    spos_fp += step_fp;
                }
            } else {
                // Triangle-wave scanline (hoist x_flip_m0 once per line)
                const int p11_int = static_cast<int>(std::floor(p11));
                const int ctr9n9p_init = (p11_int >> 3) & 0xFF;
                const int ctr9m_init = p11_int & 7;
                const int ff9j1_init = (static_cast<int>(std::floor(hpos_eff)) >> 11) & 1;

                double x_flip_m0;
                if (ff9j1_init != 0) {
                    x_flip_m0 = (ctr9n9p_init == 0xFF)
                        ? (-24.0 - static_cast<double>(ctr9m_init))
                        : (-24.0 + (2040.0 - p11));
                } else {
                    const double since_peak = static_cast<double>(((0xFF - ctr9n9p_init) << 3) + ctr9m_init) + (p11 - std::floor(p11));
                    x_flip_m0 = -24.0 - since_peak;
                }

                if (rom_disabled) {
                    const double d0 = x0_offset - x_flip_m0;
                    int64_t dp_fp = static_cast<int64_t>(std::floor(d0 * 4294967296.0));
                    for (int ox = 0; ox < out_w; ++ox) {
                        const int d_peak = static_cast<int>(dp_fp >> 32);
                        if (d_peak < 1) dest[ox] = lut_s1[3];
                        else if (d_peak < 4) dest[ox] = edge_s1;
                        else if (d_peak < 9) dest[ox] = edge_s0;
                        else dest[ox] = lut_s0[3];
                        dp_fp += step_fp;
                    }
                } else {
                    const uint8_t* src = &decoded_[static_cast<size_t>(idx_eff) * 512u];
                    const int ext_start = row_ext_start_[static_cast<size_t>(idx_eff)];
                    const float ext_period = row_ext_period_[static_cast<size_t>(idx_eff)];
                    const float inv_period = (ext_period > 0.0f) ? (1.0f / ext_period) : 0.0f;
                    const bool fix_edges = (lw > kWidth && ext_period > 0.0f);
                    const uint8_t edge0 = row_edge_x0_[static_cast<size_t>(idx_eff)];
                    const uint8_t edge511 = row_edge_x511_[static_cast<size_t>(idx_eff)];

                    const double d0 = x0_offset - x_flip_m0;
                    int64_t dp_fp = static_cast<int64_t>(std::floor(d0 * 4294967296.0));
                    for (int ox = 0; ox < out_w; ++ox) {
                        const int d_peak = static_cast<int>(dp_fp >> 32);
                        int ctr9m, ctr9n9p, ss8j_bit0, select, ff9j2;
                        if (d_peak < 0) {
                            const int spos = 2040 + d_peak;
                            ctr9m = spos & 7;
                            ctr9n9p = spos >> 3;
                            ss8j_bit0 = 1;
                            select = 1;
                            ff9j2 = 1;
                        } else if (d_peak < 8) {
                            ctr9m = d_peak;
                            ctr9n9p = 0xFF;
                            ss8j_bit0 = (d_peak == 0) ? 1 : 0;
                            select = (d_peak < 4) ? 1 : 0;
                            ff9j2 = (d_peak == 0) ? 1 : 0;
                        } else {
                            const int spos = 2047 - (d_peak - 8);
                            ctr9m = d_peak & 7;
                            ctr9n9p = spos >> 3;
                            ss8j_bit0 = 0;
                            select = 0;
                            ff9j2 = (d_peak == 8) ? 0 : 1;
                        }
                        const int px_signed = (ctr9n9p - 0xC0) * 8 + (ss8j_bit0 ? ctr9m : (ctr9m ^ 7));
                        int md = 3;
                        if (static_cast<unsigned>(px_signed) < 512u) {
                            if (fix_edges && px_signed == 0) md = edge0;
                            else if (fix_edges && px_signed == 511) md = edge511;
                            else md = src[px_signed];
                        } else if (ext_period > 0.0f) {
                            md = src[wrap_wing_px(px_signed, ext_start, ext_period, inv_period)];
                        }
                        if (ff9j2) {
                            dest[ox] = select ? lut_s1[md] : lut_s0[md];
                        } else {
                            if (md == 3) dest[ox] = select ? edge_s1 : edge_s0;
                            else dest[ox] = select ? lut_s1[md] : lut_s0[md];
                        }
                        dp_fp += step_fp;
                    }
                }
            }
        }
    }
}

} // namespace sh::video
