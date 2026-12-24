#pragma once

#include <cstdint>

namespace sh::hw {

struct InputState {
    // 8-bit analog stick values matching Space Harrier ADC range (center 0x80, active range ~0x20..0xE0)
    uint8_t stick_x = 0x80;
    uint8_t stick_y = 0x80;

    // Active-high logical buttons (MemoryMap inverts them for active-low hardware ports)
    bool fire = false;
    bool start = false;
    bool coin1 = false;
    bool coin2 = false;
    bool service = false;
    bool test = false;

    // DIP switches (active-low: hardware reads NOT(port)).
    // dip_a=0xFF: default coinage (1C/1C).
    // dip_b=0xFC: bit 0=0 (Upright Cabinet, avoids hydraulic motor test hang at 0x002692),
    //             bit 1=0 (Demo Sounds ON, checked in 0x06546).
    uint8_t dip_a = 0xFF;
    uint8_t dip_b = 0xFC;
};

struct LayerMask {
    bool road = true;
    bool tile_bg = true;
    bool tile_fg = true;
    bool sprites = true;
    bool text = true;
};

// Bitmask constants for Android JNI button packing
constexpr uint32_t kBtnFire    = 1u << 0;
constexpr uint32_t kBtnStart   = 1u << 1;
constexpr uint32_t kBtnCoin1   = 1u << 2;
constexpr uint32_t kBtnService = 1u << 3;
constexpr uint32_t kBtnTest    = 1u << 4;

} // namespace sh::hw
