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

// Closed-form evaluation matching Sega's triangle-wave horizontal road counter for any arcade X.
// Guarantees exact bit-for-bit equality with the hardware loop on columns 0..319 when hpos is
// integer, and evaluates seamlessly at fractional X for Hi-Res and far-left/right widescreen wings.
inline uint16_t eval_road_at(const uint8_t* src,
                             int ext_start,
                             float ext_period,
                             uint16_t control,
                             float hpos_f,
                             uint16_t color0,
                             uint16_t color1,
                             float x_f) {
    constexpr uint16_t kColorBase1 = 0x038u;
    constexpr uint16_t kColorBase2 = 0x7C0u;

    const float pos11_init = std::fmod(hpos_f, 2048.0f);
    const float p11 = (pos11_init < 0.0f) ? (pos11_init + 2048.0f) : pos11_init;
    const int ctr9n9p_init = (static_cast<int>(std::floor(p11)) >> 3) & 0xFF;
    const int ctr9m_init = static_cast<int>(std::floor(p11)) & 7;
    const int ff9j1_init = (static_cast<int>(std::floor(hpos_f)) >> 11) & 1;

    const float dx = x_f - (-24.0f);
    int ctr9m = 0;
    int ctr9n9p = 0;
    int ff9j2 = 1;
    int ss8j_bit0 = 0;
    int select = 0;

    if ((control & 0x100u) == 0) {
        // Monotonic counter (ff9j1 always 1)
        const float spos = p11 + dx;
        const int ispos = static_cast<int>(std::floor(spos));
        ctr9m = ispos & 7;
        ctr9n9p = ispos >> 3;
        ss8j_bit0 = 1;
        select = 1;
        ff9j2 = 1;
    } else {
        // Symmetric triangle wave peaking at ctr9n9p == 0xFF
        float x_flip_m0;
        if (ff9j1_init != 0) {
            // Rising toward 0x7F8 from p11
            if (ctr9n9p_init == 0xFF) {
                x_flip_m0 = -24.0f - static_cast<float>(ctr9m_init);
            } else {
                const float rem = 2040.0f - p11; // 0x7F8 - p11
                x_flip_m0 = -24.0f + rem;
            }
        } else {
            // Falling from 0xFF peak
            const float since_peak = static_cast<float>(((0xFF - ctr9n9p_init) << 3) + ctr9m_init) + (p11 - std::floor(p11));
            x_flip_m0 = -24.0f - since_peak;
        }

        const float d_peak_f = x_f - x_flip_m0;
        const int d_peak = static_cast<int>(std::floor(d_peak_f));

        if (d_peak < 0) {
            const int spos = 2040 + d_peak; // 0x7F8 + d_peak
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
            const int spos = 2047 - (d_peak - 8); // 0x7FF - (d_peak - 8)
            ctr9m = d_peak & 7;
            ctr9n9p = spos >> 3;
            ss8j_bit0 = 0;
            select = 0;
            ff9j2 = (d_peak == 8) ? 0 : 1;
        }
    }

    int md = 3;
    if ((control & 0x200u) == 0) {
        if (ctr9n9p >= 0xC0 && ctr9n9p <= 0xFF) {
            const int px = ((ctr9n9p & 0x3F) << 3) | (ss8j_bit0 ? ctr9m : (ctr9m ^ 7));
            md = src[px];
        } else if (ext_period > 0.0f) {
            // Seamless periodic extension of checkerboard ground stripes into both widescreen wings
            const int px_signed = (ctr9n9p - 0xC0) * 8 + (ss8j_bit0 ? ctr9m : (ctr9m ^ 7));
            float rel = std::fmod(static_cast<float>(px_signed - ext_start), ext_period);
            if (rel < 0.0f) rel += ext_period;
            const int px = std::clamp(ext_start + static_cast<int>(rel), 0, 511);
            md = src[px];
        }
    }

    if (ff9j2 && md == 3) {
        return static_cast<uint16_t>(((color0 >> (select ? 0 : 8)) & 0x3Fu) | kColorBase2);
    }
    if ((color1 & 0x80u) != 0 && md == 3) md = 0;
    return static_cast<uint16_t>(
        ((color1 >> ((md << 1) | select)) & 1u) |
        (select << 3) |
        (md << 1) |
        kColorBase1);
}

} // namespace

void RoadRenderer::set_rom(std::span<const uint8_t> road_rom) {
    decoded_.assign(256u * 512u, 0);
    row_ext_start_.fill(0);
    row_ext_period_.fill(0.0f);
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

        // Measure interior periodic stripe parameters (ignoring edge blips near x=0..15 / 496..511)
        std::vector<int> tr;
        tr.reserve(128);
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

    // Widescreen / Hi-Res / Frame-Interpolated path
    const int out_w = lw * sc;
    const int pad_x = (lw - kWidth) / 2;
    const float inv_scale = 1.0f / static_cast<float>(sc);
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

        int hpos_cur = static_cast<int>(rd16_be(road_ram, 0x200u + static_cast<size_t>(lp.idx) * 2u));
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

        const bool can_vinterp = (sc > 1) && (y + 1 < kHeight) && lines[y + 1].active &&
                                 lines[y + 1].plycont == l0.plycont &&
                                 (l0.control & 0x200u) == 0 &&
                                 (lines[y + 1].control & 0x200u) == 0 &&
                                 (l0.control & 0x100u) == (lines[y + 1].control & 0x100u) &&
                                 std::abs(lines[y + 1].idx - l0.idx) <= 4 &&
                                 std::abs(lines[y + 1].hpos - l0.hpos) <= 32.0f &&
                                 ((static_cast<int>(std::floor(l0.hpos)) >> 11) & 1) ==
                                     ((static_cast<int>(std::floor(lines[y + 1].hpos)) >> 11) & 1);

        for (int sub = 0; sub < sc; ++sub) {
            const float ty = static_cast<float>(sub) * inv_scale;
            int idx_eff = l0.idx;
            float hpos_eff = l0.hpos;
            if (can_vinterp) {
                idx_eff = std::clamp(
                    static_cast<int>(std::lround(l0.idx + ty * (lines[y + 1].idx - l0.idx))), 0, 255);
                hpos_eff = l0.hpos + ty * (lines[y + 1].hpos - l0.hpos);
            }

            const uint8_t* src = &decoded_[static_cast<size_t>(idx_eff) * 512u];
            const int ext_start = row_ext_start_[static_cast<size_t>(idx_eff)];
            const float ext_period = row_ext_period_[static_cast<size_t>(idx_eff)];
            uint16_t* dest = &pal_fb[static_cast<size_t>(y * sc + sub) * static_cast<size_t>(out_w)];

            if (sc == 1) {
                // Integer x evaluation for exact 1x widescreen columns matching 4:3 hardware loop
                for (int ox = 0; ox < out_w; ++ox) {
                    const int ax = ox - pad_x;
                    dest[ox] = eval_road_at(src, ext_start, ext_period, l0.control, hpos_eff,
                                            l0.color0, l0.color1, static_cast<float>(ax));
                }
            } else {
                const float x_offset = (0.5f * inv_scale) - static_cast<float>(pad_x);
                for (int ox = 0; ox < out_w; ++ox) {
                    const float ax = static_cast<float>(ox) * inv_scale + x_offset;
                    dest[ox] = eval_road_at(src, ext_start, ext_period, l0.control, hpos_eff,
                                            l0.color0, l0.color1, ax);
                }
            }
        }
    }
}

} // namespace sh::video
