#include "hardware/video/sprites.hpp"

#include <algorithm>

namespace sh::video {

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
    if (rom_.empty() || zoom_.size() < 0x800u) return;

    spr_buf_.fill(0xFFFFu);

    auto rd16 = [sprite_ram](size_t off) -> uint16_t {
        return static_cast<uint16_t>((static_cast<uint16_t>(sprite_ram[off]) << 8) | sprite_ram[off + 1]);
    };

    const size_t num_banks = rom_.size() / 0x20000u; // 8 banks of 128 KB
    if (num_banks == 0) return;
    const size_t zoom_mask = zoom_.size() - 1u;

    auto rd_spr32 = [this](size_t byte_off) -> uint32_t {
        return (static_cast<uint32_t>(rom_[byte_off + 0]) << 24) |
               (static_cast<uint32_t>(rom_[byte_off + 1]) << 16) |
               (static_cast<uint32_t>(rom_[byte_off + 2]) << 8) |
               static_cast<uint32_t>(rom_[byte_off + 3]);
    };

    // Pass 1: Render sprites into dedicated 16-bit buffer in list order (0..255)
    for (int idx = 0; idx < 256; ++idx) {
        const size_t base = static_cast<size_t>(idx) * 16u;
        const uint16_t d0 = rd16(base + 0);
        const int bottom = static_cast<int>(d0 >> 8);
        if (bottom > 0xF0) break;

        const uint16_t d1 = rd16(base + 2);
        const uint16_t d2 = rd16(base + 4);
        uint16_t addr = rd16(base + 6);
        const uint16_t d4 = rd16(base + 8);

        const int top = static_cast<int>(d0 & 0xFFu);
        if (top >= bottom) continue;

        const size_t bank = static_cast<size_t>((d1 >> 12) & 0x07u) % num_banks;
        const int xpos = static_cast<int>(d1 & 0x01FFu) - 189;
        // colpri bits: 11=shadow disable, 10=priority, 9..4=color (0..63)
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

            // set_local_origin(189, -1) -> screen y = y + 1
            const int sy = y + 1;
            if (sy < 0 || sy >= kHeight) continue;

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

    // Pass 2: Composite sprite buffer against priority buffer into 16-bit pal_fb
    constexpr size_t kTotalPixels = static_cast<size_t>(kWidth) * kHeight;
    for (size_t i = 0; i < kTotalPixels; ++i) {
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

} // namespace sh::video
