#pragma once

#include "hardware/input_state.hpp"
#include "hardware/mcu_8751_hle.hpp"
#include "m68k/m68k_state.hpp"
#include "rom/rom_set.hpp"

#include <array>
#include <cstdint>
#include <functional>

namespace sh::hw {

struct BoardMemory {
    static constexpr size_t kMainRamSize   = 0x04000; // 16 KB (0x040000..0x043FFF)
    static constexpr size_t kTileRamSize   = 0x08000; // 32 KB (0x100000..0x107FFF)
    static constexpr size_t kTextRamSize   = 0x01000; // 4 KB  (0x108000..0x108FFF)
    static constexpr size_t kPaletteSize   = 0x01000; // 4 KB  (0x110000..0x110FFF)
    static constexpr size_t kSharedRamSize = 0x10000; // 64 KB window (Sub 0xC70000..0xC7FFFF, Main 0x120000->C78000)
    static constexpr size_t kSpriteRamSize = 0x01000; // 4 KB  (0x130000..0x130FFF)
    static constexpr size_t kRoadRamSize   = 0x01000; // 4 KB  (Sub 0xC68000..0xC68FFF)

    const rom::RomSet* roms = nullptr;
    std::array<uint8_t, kMainRamSize>   main_ram{};
    std::array<uint8_t, kTileRamSize>   tile_ram{};
    std::array<uint8_t, kTextRamSize>   text_ram{};
    std::array<uint8_t, kPaletteSize>   palette_ram{};
    std::array<uint8_t, kSharedRamSize> shared_ram{}; // indexed by (sub_addr & 0xFFFF)
    std::array<uint8_t, kSpriteRamSize> sprite_ram{};
    std::array<uint8_t, kRoadRamSize>   road_ram{};

    // Peripherals
    std::array<uint8_t, 4> ppi0{};
    std::array<uint8_t, 4> ppi1{};
    Mcu8751Hle mcu;
    InputState input;

    bool sub_reset_asserted = false;
    bool z80_reset_asserted = false;
    bool video_enable = false;
    bool display_enable = false;
    bool screen_flip = false;
    bool tilemap_rowscroll = false;
    bool tilemap_colscroll = false;
    bool audio_mute = false;
    bool sound_obf_low = false;

    std::function<void(uint8_t)> on_sound_cmd;
    std::function<void(bool)> on_z80_reset;
    std::function<void(bool)> on_sub_reset;
    std::function<void()> on_sub_irq4;

    // Debug read/write counters
    uint8_t last_sound_cmd = 0x80;
    uint32_t sound_cmd_count = 0;

    void reset();
};

class MainBus final : public m68k::M68kBus {
public:
    explicit MainBus(BoardMemory& mem) : mem_(mem) {}

    uint8_t  read8(uint32_t addr) override;
    uint16_t read16(uint32_t addr) override;
    uint32_t read32(uint32_t addr) override;
    void write8(uint32_t addr, uint8_t val) override;
    void write16(uint32_t addr, uint16_t val) override;
    void write32(uint32_t addr, uint32_t val) override;
    uint8_t irq_ack(uint8_t level) override;

private:
    uint8_t read_in0() const;
    uint8_t read_in1() const;
    BoardMemory& mem_;
};

class SubBus final : public m68k::M68kBus {
public:
    explicit SubBus(BoardMemory& mem) : mem_(mem) {}

    uint8_t  read8(uint32_t addr) override;
    uint16_t read16(uint32_t addr) override;
    uint32_t read32(uint32_t addr) override;
    void write8(uint32_t addr, uint8_t val) override;
    void write16(uint32_t addr, uint16_t val) override;
    void write32(uint32_t addr, uint32_t val) override;

private:
    BoardMemory& mem_;
};

} // namespace sh::hw
