#include "hardware/memory_map.hpp"

#include <cstring>

namespace sh::hw {

namespace {
void apply_ppi0_portc(BoardMemory& mem, uint8_t val) {
    mem.tilemap_colscroll = (val & 0x04u) == 0;
    mem.tilemap_rowscroll = (val & 0x02u) == 0;
    mem.audio_mute = (val & 0x01u) == 0;
}
} // namespace

void BoardMemory::reset() {
    main_ram.fill(0);
    tile_ram.fill(0);
    text_ram.fill(0);
    palette_ram.fill(0);
    shared_ram.fill(0);
    sprite_ram.fill(0xFF);
    road_ram.fill(0);
    ppi0 = {0, 0, 0x87u, 0};
    ppi1 = {0x40u, 0, 0, 0};
    mcu.reset();
    sub_reset_asserted = false;
    z80_reset_asserted = false;
    video_enable = false;
    display_enable = false;
    screen_flip = false;
    tilemap_rowscroll = false;
    tilemap_colscroll = false;
    audio_mute = false;
    sound_obf_low = false;
    last_sound_cmd = 0x80;
    sound_cmd_count = 0;
}

uint8_t MainBus::read_in0() const {
    // Active LOW (Main 68k runs NOT.W on 0x140010 / NOT.B on 0x140011)
    // Verified from segahang.cpp INPUT_PORTS_START(sharrier) and Main 0x04A90 / 0x07A9C:
    //   bit 0: Coin 1
    //   bit 1: Coin 2
    //   bit 2: Test
    //   bit 3: Service
    //   bit 4: Start
    //   bit 5: Fire (Button 1)
    //   bit 6: Fire (Button 2)
    //   bit 7: Fire (Button 3)
    uint8_t v = 0xFFu;
    if (mem_.input.coin1)   v &= static_cast<uint8_t>(~(1u << 0));
    if (mem_.input.coin2)   v &= static_cast<uint8_t>(~(1u << 1));
    if (mem_.input.test)    v &= static_cast<uint8_t>(~(1u << 2));
    if (mem_.input.service) v &= static_cast<uint8_t>(~(1u << 3));
    if (mem_.input.start)   v &= static_cast<uint8_t>(~(1u << 4));
    if (mem_.input.fire)    v &= static_cast<uint8_t>(~(1u << 5));
    return v;
}

uint8_t MainBus::read_in1() const {
    // UNKNOWN (unused) port on sharrier
    return 0xFFu;
}

uint8_t MainBus::read8(uint32_t addr) {
    addr &= 0x00FFFFFFu;

    // ROM (0x000000..0x03FFFF)
    if (addr < rom::RomSet::kMain68kSize) {
        return mem_.roms ? mem_.roms->main_68k[addr] : 0;
    }

    // Work RAM (0x040000..0x04FFFF, 16 KB mirrored)
    if (addr >= 0x040000u && addr < 0x050000u) {
        return mem_.main_ram[addr & (BoardMemory::kMainRamSize - 1u)];
    }

    // Tilemap RAM (0x100000..0x107FFF) & Text RAM (0x108000..0x108FFF)
    if (addr >= 0x100000u && addr < 0x108000u) {
        return mem_.tile_ram[addr & (BoardMemory::kTileRamSize - 1u)];
    }
    if (addr >= 0x108000u && addr < 0x110000u) {
        return mem_.text_ram[addr & (BoardMemory::kTextRamSize - 1u)];
    }

    // Palette RAM (0x110000..0x11FFFF, 4 KB mirrored)
    if (addr >= 0x110000u && addr < 0x120000u) {
        return mem_.palette_ram[addr & (BoardMemory::kPaletteSize - 1u)];
    }

    // Shared Sub RAM: Main 0x120000..0x127FFF <-> Sub 0x78000..0x7FFFF (0xC78000..0xC7FFFF)
    if (addr >= 0x120000u && addr < 0x130000u) {
        const uint32_t sub_off = 0x8000u + (addr & 0x7FFFu);
        return mem_.shared_ram[sub_off & 0xFFFFu];
    }

    // Sprite RAM (0x130000..0x13FFFF, 4 KB mirrored)
    if (addr >= 0x130000u && addr < 0x140000u) {
        return mem_.sprite_ram[addr & (BoardMemory::kSpriteRamSize - 1u)];
    }

    // I/O (0x140000..0x14FFFF)
    if (addr >= 0x140000u && addr < 0x150000u) {
        const uint32_t reg = addr & 0x3Fu;
        switch (reg) {
            case 0x01: case 0x03: case 0x05: case 0x07:
                return mem_.ppi0[(reg - 1u) >> 1];
            case 0x11: return read_in0();
            case 0x13: return read_in1();
            case 0x15: return mem_.input.dip_a;
            case 0x17: return mem_.input.dip_b;
            case 0x21: case 0x23: case 0x27:
                return mem_.ppi1[(reg - 0x21u) >> 1];
            case 0x25:
                // ADC0804 /INTR ready (bit 6)
                return 0x40u;
            case 0x31:
                return mem_.mcu.read_adc(mem_.input.stick_x, mem_.input.stick_y);
            default:
                return 0xFFu;
        }
    }

    // Road RAM mapped on Main 68k too (0xC68000..0xC68FFF; Main 0x02F26/0x02FE6 clear it)
    if (addr >= 0xC68000u && addr < 0xC69000u) {
        return mem_.road_ram[addr & (BoardMemory::kRoadRamSize - 1u)];
    }

    return 0xFFu;
}

uint16_t MainBus::read16(uint32_t addr) {
    addr &= 0x00FFFFFFu;
    if (addr + 1 < rom::RomSet::kMain68kSize && mem_.roms) {
        return static_cast<uint16_t>((static_cast<uint16_t>(mem_.roms->main_68k[addr]) << 8) |
                                     mem_.roms->main_68k[addr + 1]);
    }
    return static_cast<uint16_t>((static_cast<uint16_t>(read8(addr)) << 8) | read8(addr + 1));
}

uint32_t MainBus::read32(uint32_t addr) {
    return (static_cast<uint32_t>(read16(addr)) << 16) | read16(addr + 2);
}

void MainBus::write8(uint32_t addr, uint8_t val) {
    addr &= 0x00FFFFFFu;

    if (addr >= 0x040000u && addr < 0x050000u) {
        mem_.main_ram[addr & (BoardMemory::kMainRamSize - 1u)] = val;
        return;
    }
    if (addr >= 0x100000u && addr < 0x108000u) {
        mem_.tile_ram[addr & (BoardMemory::kTileRamSize - 1u)] = val;
        return;
    }
    if (addr >= 0x108000u && addr < 0x110000u) {
        mem_.text_ram[addr & (BoardMemory::kTextRamSize - 1u)] = val;
        return;
    }
    if (addr >= 0x110000u && addr < 0x120000u) {
        mem_.palette_ram[addr & (BoardMemory::kPaletteSize - 1u)] = val;
        return;
    }
    if (addr >= 0x120000u && addr < 0x130000u) {
        const uint32_t sub_off = 0x8000u + (addr & 0x7FFFu);
        mem_.shared_ram[sub_off & 0xFFFFu] = val;
        return;
    }
    if (addr >= 0x130000u && addr < 0x140000u) {
        mem_.sprite_ram[addr & (BoardMemory::kSpriteRamSize - 1u)] = val;
        return;
    }
    if (addr >= 0x140000u && addr < 0x150000u) {
        const uint32_t reg = addr & 0x3Fu;
        switch (reg) {
            case 0x01:
                // i8255[0] Port A -> Sound Command Latch (/OBF LOW triggers Z80 NMI)
                mem_.ppi0[0] = val;
                mem_.ppi0[2] &= static_cast<uint8_t>(~0x80u);
                mem_.sound_obf_low = true;
                mem_.last_sound_cmd = val;
                ++mem_.sound_cmd_count;
                if (mem_.on_sound_cmd) mem_.on_sound_cmd(val);
                break;
            case 0x03: {
                // i8255[0] Port B = video_lamps_w:
                //   bit 7: screen flip
                //   bit 5: Z80 /RESET (0 = reset asserted, 1 = running)
                //   bit 4: /KILL display enable (1 = screen on, 0 = black)
                const uint8_t prev = mem_.ppi0[1];
                mem_.ppi0[1] = val;
                mem_.screen_flip = (val & 0x80u) != 0;
                mem_.display_enable = (val & 0x10u) != 0;
                mem_.video_enable = mem_.display_enable;
                const bool z80_rst = (val & 0x20u) == 0;
                if (z80_rst != ((prev & 0x20u) == 0)) {
                    mem_.z80_reset_asserted = z80_rst;
                    if (mem_.on_z80_reset) mem_.on_z80_reset(z80_rst);
                }
                break;
            }
            case 0x05:
                // i8255[0] Port C = tilemap_sound_w (preserve bit 7 /OBF handshake)
                mem_.ppi0[2] = static_cast<uint8_t>((mem_.ppi0[2] & 0x80u) | (val & 0x7Fu));
                apply_ppi0_portc(mem_, mem_.ppi0[2]);
                break;
            case 0x07:
                if ((val & 0x80u) == 0) {
                    // i8255 BSR (Bit Set/Reset) on Port C
                    const uint8_t bit = static_cast<uint8_t>((val >> 1) & 7u);
                    if (val & 1u) mem_.ppi0[2] |= static_cast<uint8_t>(1u << bit);
                    else          mem_.ppi0[2] &= static_cast<uint8_t>(~(1u << bit));
                    if (bit == 7) mem_.sound_obf_low = (val & 1u) == 0;
                    apply_ppi0_portc(mem_, mem_.ppi0[2]);
                } else {
                    mem_.ppi0[3] = val;
                }
                break;
            case 0x21: {
                // i8255[1] Port A = sub_control_adc_w:
                //   bit 6: Sub 68k IRQ4 (0 = assert, 1 = clear; trigger on falling edge only
                //          so BCLR/BSET inside one Main VBlank slice never drops the IRQ)
                //   bit 5: Sub 68k RESET (1 = assert, 0 = clear)
                //   bits 3..2: ADC select
                const uint8_t prev = mem_.ppi1[0];
                mem_.ppi1[0] = val;
                if ((prev & 0x40u) != 0 && (val & 0x40u) == 0) {
                    if (mem_.on_sub_irq4) mem_.on_sub_irq4();
                }
                const bool sub_rst = (val & 0x20u) != 0;
                if (sub_rst != mem_.sub_reset_asserted) {
                    mem_.sub_reset_asserted = sub_rst;
                    if (mem_.on_sub_reset) mem_.on_sub_reset(sub_rst);
                }
                mem_.mcu.set_mux((val >> 2) & 3u);
                break;
            }
            case 0x23:
                mem_.ppi1[1] = val;
                break;
            case 0x25:
                mem_.ppi1[2] = val;
                break;
            case 0x27:
                mem_.ppi1[3] = val;
                break;
            case 0x31:
                // Start ADC0804 conversion
                mem_.mcu.start_conversion(mem_.input.stick_x, mem_.input.stick_y);
                break;
            default:
                break;
        }
        return;
    }

    // Road RAM on Main 68k (0xC68000..0xC68FFF)
    if (addr >= 0xC68000u && addr < 0xC69000u) {
        mem_.road_ram[addr & (BoardMemory::kRoadRamSize - 1u)] = val;
        return;
    }
}

void MainBus::write16(uint32_t addr, uint16_t val) {
    addr &= 0x00FFFFFFu;
    write8(addr, static_cast<uint8_t>(val >> 8));
    write8(addr + 1, static_cast<uint8_t>(val));
}

void MainBus::write32(uint32_t addr, uint32_t val) {
    write16(addr, static_cast<uint16_t>(val >> 16));
    write16(addr + 2, static_cast<uint16_t>(val));
}

uint8_t MainBus::irq_ack(uint8_t level) {
    (void)level;
    return 0; // autovector
}

// ===== Sub 68000 Bus (global_mask 0x7FFFF per segahang.cpp) =====
uint8_t SubBus::read8(uint32_t addr) {
    addr &= 0x07FFFFu;
    if (addr < rom::RomSet::kSub68kSize) {
        return mem_.roms ? mem_.roms->sub_68k[addr] : 0;
    }
    if (addr >= 0x68000u && addr < 0x69000u) {
        return mem_.road_ram[addr & (BoardMemory::kRoadRamSize - 1u)];
    }
    if (addr >= 0x70000u && addr < 0x80000u) {
        return mem_.shared_ram[addr & 0xFFFFu];
    }
    return 0xFFu;
}

uint16_t SubBus::read16(uint32_t addr) {
    addr &= 0x07FFFFu;
    if (addr + 1 < rom::RomSet::kSub68kSize && mem_.roms) {
        return static_cast<uint16_t>((static_cast<uint16_t>(mem_.roms->sub_68k[addr]) << 8) |
                                     mem_.roms->sub_68k[addr + 1]);
    }
    return static_cast<uint16_t>((static_cast<uint16_t>(read8(addr)) << 8) | read8(addr + 1));
}

uint32_t SubBus::read32(uint32_t addr) {
    return (static_cast<uint32_t>(read16(addr)) << 16) | read16(addr + 2);
}

void SubBus::write8(uint32_t addr, uint8_t val) {
    addr &= 0x07FFFFu;
    if (addr >= 0x68000u && addr < 0x69000u) {
        mem_.road_ram[addr & (BoardMemory::kRoadRamSize - 1u)] = val;
        return;
    }
    if (addr >= 0x70000u && addr < 0x80000u) {
        mem_.shared_ram[addr & 0xFFFFu] = val;
        return;
    }
}

void SubBus::write16(uint32_t addr, uint16_t val) {
    addr &= 0x07FFFFu;
    write8(addr, static_cast<uint8_t>(val >> 8));
    write8(addr + 1, static_cast<uint8_t>(val));
}

void SubBus::write32(uint32_t addr, uint32_t val) {
    write16(addr, static_cast<uint16_t>(val >> 16));
    write16(addr + 2, static_cast<uint16_t>(val));
}

} // namespace sh::hw
