#include "hardware/video/sprites.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace sh::video {

namespace {

inline uint16_t rd16_be(const uint8_t* p, size_t off) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[off]) << 8) | p[off + 1]);
}

struct ParsedSprite {
    int top = 0;
    int bottom = 0;
    int xpos = 0;
    size_t bank = 0;
    uint16_t addr = 0;
    uint16_t colpri = 0;
    int pitch = 0;
    int hzoom = 0;
    int vzoom = 0;
};

int parse_sprite_list(const uint8_t* sprite_ram, size_t num_banks, bool widescreen, ParsedSprite out[256]) {
    int count = 0;
    for (int idx = 0; idx < 256; ++idx) {
        const size_t base = static_cast<size_t>(idx) * 16u;
        const uint16_t d0 = rd16_be(sprite_ram, base + 0);
        const int bottom = static_cast<int>(d0 >> 8);
        if (bottom > 0xF0) break;

        const int top = static_cast<int>(d0 & 0xFFu);
        if (top >= bottom) continue;

        const uint16_t d1 = rd16_be(sprite_ram, base + 2);
        const uint16_t d2 = rd16_be(sprite_ram, base + 4);
        const uint16_t addr = rd16_be(sprite_ram, base + 6);
        const uint16_t d4 = rd16_be(sprite_ram, base + 8);

        int xpos;
        if (widescreen) {
            int rx = static_cast<int>(d1 & 0x0FFFu);
            if (rx & 0x0800) rx -= 0x1000;
            xpos = rx - 189;
        } else {
            xpos = static_cast<int>(d1 & 0x01FFu) - 189;
        }

        ParsedSprite& sp = out[count++];
        sp.top = top;
        sp.bottom = bottom;
        sp.xpos = xpos;
        sp.bank = static_cast<size_t>((d1 >> 12) & 0x07u) % num_banks;
        sp.addr = addr;
        sp.colpri = static_cast<uint16_t>(((d2 >> 8) & 0xFFu) << 4);
        sp.pitch = (static_cast<int>(d2 & 0x7Fu) ^ 0x40) - 0x40;
        sp.hzoom = static_cast<int>(((d4 >> 8) & 0x3Fu) << 1);
        sp.vzoom = static_cast<int>(d4 & 0x3Fu);
    }
    return count;
}

} // namespace

void SpriteRenderer::set_roms(const std::array<std::vector<uint8_t>, 32>& sprites_raw,
                              std::span<const uint8_t> zoom_rom) {
    // Verified from sharrier ROM_LOAD32_BYTE layout (8 banks x 128 KB):
    rom_.assign(0x100000u, 0xFF);
    for (size_t b = 0; b < 8; ++b) {
        const size_t rom_idx = 7 - b;
        const size_t bank_dst = b * 0x20000u;
        for (size_t off = 0; off < 0x8000u; ++off) {
            const size_t dst = bank_dst + off * 4u;
            rom_[dst + 0] = sprites_raw[rom_idx][off];
            rom_[dst + 1] = sprites_raw[8 + rom_idx][off];
            rom_[dst + 2] = sprites_raw[16 + rom_idx][off];
            rom_[dst + 3] = sprites_raw[24 + rom_idx][off];
        }
    }
    zoom_ = zoom_rom;
}

void SpriteRenderer::draw_and_mix(const uint8_t* sprite_ram,
                                  uint16_t* pal_fb,
                                  const uint8_t* pri_buf) const {
    draw_and_mix(sprite_ram, nullptr, 1.0f, pal_fb, pri_buf, kWidth, 1, false);
}

void SpriteRenderer::draw_and_mix(const uint8_t* sprite_ram,
                                  const uint8_t* prev_sprite_ram,
                                  float alpha,
                                  uint16_t* pal_fb,
                                  const uint8_t* pri_buf,
                                  int logical_w,
                                  int scale,
                                  bool widescreen) const {
    if (rom_.empty() || zoom_.size() < 0x800u) return;

    const int lw = std::max(kWidth, logical_w);
    const int sc = std::clamp(scale, 1, 3);
    const int out_w = lw * sc;
    const int out_h = kHeight * sc;
    const size_t total_pixels = static_cast<size_t>(out_w) * static_cast<size_t>(out_h);
    if (spr_buf_.size() != total_pixels) {
        spr_buf_.assign(total_pixels, 0xFFFFu);
        prev_min_oy_ = 0;
        prev_max_oy_ = 0;
    } else if (prev_max_oy_ > prev_min_oy_) {
        const size_t c0 = static_cast<size_t>(std::clamp(prev_min_oy_, 0, out_h)) * static_cast<size_t>(out_w);
        const size_t c1 = static_cast<size_t>(std::clamp(prev_max_oy_, 0, out_h)) * static_cast<size_t>(out_w);
        std::fill(spr_buf_.begin() + static_cast<std::ptrdiff_t>(c0),
                  spr_buf_.begin() + static_cast<std::ptrdiff_t>(c1),
                  0xFFFFu);
    }
    int min_oy = out_h;
    int max_oy = 0;

    const size_t num_banks = rom_.size() / 0x20000u;
    if (num_banks == 0) return;
    const size_t zoom_mask = zoom_.size() - 1u;

    auto rd_spr32 = [this](size_t byte_off) -> uint32_t {
        return (static_cast<uint32_t>(rom_[byte_off + 0]) << 24) |
               (static_cast<uint32_t>(rom_[byte_off + 1]) << 16) |
               (static_cast<uint32_t>(rom_[byte_off + 2]) << 8) |
               static_cast<uint32_t>(rom_[byte_off + 3]);
    };

    const bool use_interp = (prev_sprite_ram != nullptr && alpha < 0.999f);

    // Exact legacy fast path (bit-identical 320x224)
    if (lw == kWidth && sc == 1 && !widescreen && !use_interp) {
        for (int idx = 0; idx < 256; ++idx) {
            const size_t base = static_cast<size_t>(idx) * 16u;
            const uint16_t d0 = rd16_be(sprite_ram, base + 0);
            const int bottom = static_cast<int>(d0 >> 8);
            if (bottom > 0xF0) break;

            const uint16_t d1 = rd16_be(sprite_ram, base + 2);
            const uint16_t d2 = rd16_be(sprite_ram, base + 4);
            uint16_t addr = rd16_be(sprite_ram, base + 6);
            const uint16_t d4 = rd16_be(sprite_ram, base + 8);

            const int top = static_cast<int>(d0 & 0xFFu);
            if (top >= bottom) continue;

            const size_t bank = static_cast<size_t>((d1 >> 12) & 0x07u) % num_banks;
            const int xpos = static_cast<int>(d1 & 0x01FFu) - 189;
            const uint16_t colpri = static_cast<uint16_t>(((d2 >> 8) & 0xFFu) << 4);
            const int pitch = (static_cast<int>(d2 & 0x7Fu) ^ 0x40) - 0x40;
            const int hzoom = static_cast<int>(((d4 >> 8) & 0x3Fu) << 1);
            const int vzoom = static_cast<int>(d4 & 0x3Fu);

            const size_t bank_base = bank * 0x20000u;
            int zaddr = (vzoom & 0x38) << 5;
            const uint8_t zmask = static_cast<uint8_t>(1u << (vzoom & 7));

            for (int y = top; y < bottom; ++y) {
                addr = static_cast<uint16_t>(addr + pitch);
                if (zoom_[static_cast<size_t>(zaddr++) & zoom_mask] & zmask) {
                    addr = static_cast<uint16_t>(addr + pitch);
                }

                const int sy = y + 1;
                if (sy < 0 || sy >= kHeight) continue;
                if (sy < min_oy) min_oy = sy;
                if (sy + 1 > max_oy) max_oy = sy + 1;

                uint16_t* dest = &spr_buf_[static_cast<size_t>(sy) * kWidth];
                int xacc = 0;
                int x = xpos;

                if ((addr & 0x8000u) == 0) {
                    uint16_t cur = static_cast<uint16_t>(addr - 1u);
                    for (int guard = 0; guard < 256 && x < kWidth; ++guard) {
                        cur = static_cast<uint16_t>(cur + 1u);
                        const uint32_t pixels = rd_spr32(bank_base + static_cast<size_t>(cur & 0x7FFFu) * 4u);
                        uint8_t pen = 0;
                        for (int shift = 28; shift >= 0; shift -= 4) {
                            pen = static_cast<uint8_t>((pixels >> shift) & 0x0Fu);
                            xacc = (xacc & 0xFF) + hzoom;
                            if (xacc < 0x100) {
                                if (x >= 0 && x < kWidth && pen != 0 && pen != 15) {
                                    dest[x] = static_cast<uint16_t>(colpri | pen);
                                }
                                ++x;
                            }
                        }
                        if (pen == 15) break;
                    }
                } else {
                    uint16_t cur = static_cast<uint16_t>(addr + 1u);
                    for (int guard = 0; guard < 256 && x < kWidth; ++guard) {
                        cur = static_cast<uint16_t>(cur - 1u);
                        const uint32_t pixels = rd_spr32(bank_base + static_cast<size_t>(cur & 0x7FFFu) * 4u);
                        uint8_t pen = 0;
                        for (int shift = 0; shift <= 28; shift += 4) {
                            pen = static_cast<uint8_t>((pixels >> shift) & 0x0Fu);
                            xacc = (xacc & 0xFF) + hzoom;
                            if (xacc < 0x100) {
                                if (x >= 0 && x < kWidth && pen != 0 && pen != 15) {
                                    dest[x] = static_cast<uint16_t>(colpri | pen);
                                }
                                ++x;
                            }
                        }
                        if (pen == 15) break;
                    }
                }
            }
        }
    } else {
        // Hi-Res / Widescreen / Z-sort-robust interpolated rasterizer
        ParsedSprite curr_list[256];
        const int curr_count = parse_sprite_list(sprite_ram, num_banks, widescreen, curr_list);

        ParsedSprite prev_list[256];
        bool prev_used[256]{};
        int prev_count = 0;
        if (use_interp) {
            prev_count = parse_sprite_list(prev_sprite_ram, num_banks, widescreen, prev_list);
        }

        const float a = std::clamp(alpha, 0.0f, 1.0f);
        const float pad_x = static_cast<float>((lw - kWidth) / 2);
        uint8_t row_pens[2048];

        for (int ci = 0; ci < curr_count; ++ci) {
            const ParsedSprite& sp = curr_list[ci];
            float xpos_f = static_cast<float>(sp.xpos);
            float top_f = static_cast<float>(sp.top);
            float bottom_f = static_cast<float>(sp.bottom);
            float hzoom_f = static_cast<float>(sp.hzoom);

            if (use_interp) {
                const int curr_h = sp.bottom - sp.top;
                const uint16_t curr_pal = sp.colpri & 0x3FFu;
                int best_idx = -1;
                int best_score = 1000000;
                for (int pi = 0; pi < prev_count; ++pi) {
                    if (prev_used[pi]) continue;
                    const ParsedSprite& p = prev_list[pi];
                    if (p.bank != sp.bank || (p.colpri & 0x3FFu) != curr_pal || p.pitch != sp.pitch) {
                        continue;
                    }
                    const int dx = std::abs(sp.xpos - p.xpos);
                    const int dy = std::abs(sp.top - p.top);
                    const int dh = std::abs(curr_h - (p.bottom - p.top));
                    const int dhz = std::abs(sp.hzoom - p.hzoom);
                    const int dvz = std::abs(sp.vzoom - p.vzoom);
                    if (dx <= 28 && dy <= 24 && dh <= 24 && dhz <= 14 && dvz <= 10) {
                        const int score = dx + dy + dhz + dvz;
                        if (score < best_score) {
                            best_score = score;
                            best_idx = pi;
                        }
                    }
                }
                if (best_idx >= 0) {
                    prev_used[best_idx] = true;
                    const ParsedSprite& p = prev_list[best_idx];
                    xpos_f = static_cast<float>(p.xpos) + a * static_cast<float>(sp.xpos - p.xpos);
                    top_f = static_cast<float>(p.top) + a * static_cast<float>(sp.top - p.top);
                    bottom_f = static_cast<float>(p.bottom) + a * static_cast<float>(sp.bottom - p.bottom);
                    hzoom_f = static_cast<float>(p.hzoom) + a * static_cast<float>(sp.hzoom - p.hzoom);
                }
            }

            const size_t bank_base = sp.bank * 0x20000u;
            const int orig_h = sp.bottom - sp.top;
            if (orig_h <= 0) continue;

            // Exact Sega vertical stepping table for current sprite frame
            int row_steps[256];
            int total_steps = 0;
            int zaddr = (sp.vzoom & 0x38) << 5;
            const uint8_t zmask = static_cast<uint8_t>(1u << (sp.vzoom & 7));
            int step_acc = 0;
            const int safe_h = std::min(orig_h, 256);
            for (int y = 0; y < safe_h; ++y) {
                step_acc += 1;
                if (zoom_[static_cast<size_t>(zaddr++) & zoom_mask] & zmask) {
                    step_acc += 1;
                }
                row_steps[y] = step_acc;
            }
            total_steps = step_acc;
            if (total_steps <= 0) continue;

            const float sy_start = (top_f + 1.0f) * static_cast<float>(sc);
            const float sy_end = (bottom_f + 1.0f) * static_cast<float>(sc);
            const float sy_span = std::max(1.0f, sy_end - sy_start);
            const int oy0 = std::max(0, static_cast<int>(std::floor(sy_start)));
            const int oy1 = std::min(out_h, static_cast<int>(std::ceil(sy_end)));
            if (oy0 >= oy1) continue;
            if (oy0 < min_oy) min_oy = oy0;
            if (oy1 > max_oy) max_oy = oy1;

            // Horizontal fixed-point mapping from output pixel to source 4bpp texel
            const float denom = std::max(16.0f, 256.0f - hzoom_f);
            const double step_src_x = 256.0 / (static_cast<double>(sc) * static_cast<double>(denom));
            const int64_t step_fp = std::max<int64_t>(1, static_cast<int64_t>(step_src_x * 65536.0));
            const int ox_start = static_cast<int>(std::floor((xpos_f + pad_x) * static_cast<float>(sc) + 0.5f));
            if (ox_start >= out_w) continue;

            uint16_t last_row_addr = 0xFFFFu;
            bool has_row = false;
            int row_len = 0;

            for (int oy = oy0; oy < oy1; ++oy) {
                uint16_t row_addr;
                if (sc == 1 && !use_interp) {
                    const int ry = std::clamp(oy - oy0, 0, safe_h - 1);
                    row_addr = static_cast<uint16_t>(sp.addr + row_steps[ry] * sp.pitch);
                } else {
                    const float t = (static_cast<float>(oy) + 0.5f - sy_start) / sy_span;
                    const int s_idx = std::clamp(static_cast<int>(std::floor(t * total_steps)), 0, total_steps - 1);
                    row_addr = static_cast<uint16_t>(sp.addr + (s_idx + 1) * sp.pitch);
                }

                if (!has_row || row_addr != last_row_addr) {
                    has_row = true;
                    last_row_addr = row_addr;
                    row_len = 0;
                    if ((row_addr & 0x8000u) == 0) {
                        uint16_t cur = static_cast<uint16_t>(row_addr - 1u);
                        for (int guard = 0; guard < 256 && row_len < 2040; ++guard) {
                            cur = static_cast<uint16_t>(cur + 1u);
                            const uint32_t pixels = rd_spr32(bank_base + static_cast<size_t>(cur & 0x7FFFu) * 4u);
                            uint8_t pen = 0;
                            for (int shift = 28; shift >= 0; shift -= 4) {
                                pen = static_cast<uint8_t>((pixels >> shift) & 0x0Fu);
                                // pen==15 is transparent and only stops the row when the 8th nibble is 15
                                row_pens[row_len++] = (pen == 15) ? 0u : pen;
                            }
                            if (pen == 15) break;
                        }
                    } else {
                        uint16_t cur = static_cast<uint16_t>(row_addr + 1u);
                        for (int guard = 0; guard < 256 && row_len < 2040; ++guard) {
                            cur = static_cast<uint16_t>(cur - 1u);
                            const uint32_t pixels = rd_spr32(bank_base + static_cast<size_t>(cur & 0x7FFFu) * 4u);
                            uint8_t pen = 0;
                            for (int shift = 0; shift <= 28; shift += 4) {
                                pen = static_cast<uint8_t>((pixels >> shift) & 0x0Fu);
                                row_pens[row_len++] = (pen == 15) ? 0u : pen;
                            }
                            if (pen == 15) break;
                        }
                    }
                }

                if (row_len <= 0) continue;

                uint16_t* dest = &spr_buf_[static_cast<size_t>(oy) * static_cast<size_t>(out_w)];
                int ox = ox_start;
                int64_t src_fp = 0;
                if (ox < 0) {
                    src_fp += static_cast<int64_t>(-ox) * step_fp;
                    ox = 0;
                }
                const int64_t max_fp = static_cast<int64_t>(row_len) << 16;
                while (ox < out_w && src_fp < max_fp) {
                    const uint8_t pen = row_pens[static_cast<size_t>(src_fp >> 16)];
                    if (pen != 0) {
                        dest[ox] = static_cast<uint16_t>(sp.colpri | pen);
                    }
                    src_fp += step_fp;
                    ++ox;
                }
            }
        }
    }

    // Pass 2: Composite sprite buffer against priority buffer strictly across touched rows
    prev_min_oy_ = min_oy;
    prev_max_oy_ = max_oy;
    if (max_oy > min_oy) {
        const size_t i0 = static_cast<size_t>(min_oy) * static_cast<size_t>(out_w);
        const size_t i1 = static_cast<size_t>(max_oy) * static_cast<size_t>(out_w);
        for (size_t i = i0; i < i1; ++i) {
            const uint16_t pix = spr_buf_[i];
            if (pix == 0xFFFFu) continue;
            const uint8_t priority = static_cast<uint8_t>(((pix >> 9) & 2u) | 1u); // 1 or 3
            if ((1u << priority) > pri_buf[i]) {
                if ((pix & 0x80Fu) == 0x00Au) {
                    pal_fb[i] = static_cast<uint16_t>((pal_fb[i] & 0x7FFu) | 0x800u);
                } else {
                    pal_fb[i] = static_cast<uint16_t>(0x400u | (pix & 0x3FFu));
                }
            }
        }
    }
}

} // namespace sh::video
