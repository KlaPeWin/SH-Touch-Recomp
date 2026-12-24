#include "hardware/video/tilemap.hpp"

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
    if (tiles_.empty()) return;

    const size_t tile_count = tiles_.size() / 64u;
    if (tile_count == 0) return;

    // Exact TILEMAP_HANGON / tilemap_16a_draw_layer registers from segaic16.cpp:
    //   which=0: FG (page 0xE9E/0xE8E, xscroll 0xFF8, yscroll 0xF24)
    //   which=1: BG (page 0xE9C/0xE8C, xscroll 0xFFA, yscroll 0xF26)
    const uint16_t base_xscroll = read_be16(text_ram, 0xFF8u + static_cast<size_t>(which) * 2u) & 0x1FFu;
    const uint16_t base_yscroll = read_be16(text_ram, 0xF24u + static_cast<size_t>(which) * 2u) & 0x0FFu;
    uint16_t pages = read_be16(text_ram, (flip ? 0xE8Eu : 0xE9Eu) - static_cast<size_t>(which) * 2u);

    // Swap X quadrants and mask to 4 pages (TILEMAP_HANGON)
    pages = static_cast<uint16_t>(((pages >> 4) & 0x0707u) | ((pages << 4) & 0x7070u));
    pages &= 0x3333u;

    if (flip) {
        // Reverse nibble order per draw_virtual_tilemap()
        pages = static_cast<uint16_t>(
            ((pages & 0x000Fu) << 12) |
            ((pages & 0x00F0u) << 4) |
            ((pages & 0x0F00u) >> 4) |
            ((pages & 0xF000u) >> 12));
    }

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

            // tilemap_16a_tile_info: 13-bit code (bank bit 13 -> bit 12), 7-bit color (>> 5)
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
}

void TilemapRenderer::draw_text(const uint8_t* text_ram,
                                bool flip,
                                uint16_t* pal_fb,
                                uint8_t* pri_buf) const {
    if (tiles_.empty()) return;

    const size_t tile_count = tiles_.size() / 64u;
    if (tile_count == 0) return;

    // set_scrolldx(-192) -> visible 40 columns are cols 24..63 in the 64x28 text map
    for (int ty = 0; ty < 28; ++ty) {
        for (int sx_tile = 0; sx_tile < 40; ++sx_tile) {
            const int col = sx_tile + 24;
            const int src_ty = flip ? (27 - ty) : ty;
            const int src_col = flip ? (63 - sx_tile) : col;
            const size_t entry_off = static_cast<size_t>(src_ty * 64 + src_col) * 2u;
            const uint16_t data = read_be16(text_ram, entry_off);

            // tilemap_16a_text_info: code = bits 7..0, color = bits 10..8 (>> 8)
            const size_t code = static_cast<size_t>(data & 0x00FFu) % tile_count;
            const uint16_t color = (data >> 8) & 0x07u;
            const uint16_t base = static_cast<uint16_t>(color * 8u);

            for (int py = 0; py < 8; ++py) {
                const int sy = ty * 8 + py;
                const int tpy = flip ? (7 - py) : py;
                for (int px = 0; px < 8; ++px) {
                    const int tpx = flip ? (7 - px) : px;
                    const uint8_t pen = tiles_[code * 64u + static_cast<size_t>(tpy * 8 + tpx)];
                    if (pen == 0) continue;
                    const int sx = sx_tile * 8 + px;
                    const size_t dst = static_cast<size_t>(sy * kWidth + sx);
                    pal_fb[dst] = static_cast<uint16_t>((base + pen) & 0x7FFu);
                    pri_buf[dst] = 0x08u;
                }
            }
        }
    }
}

} // namespace sh::video
