#pragma once

#include "m68k/m68k_state.hpp"

#include <algorithm>
#include <cstdint>

namespace sh::m68k::widescreen {

// Verified Space Harrier (Rev A) Main-68k horizontal 3D culling sites:
//   CMPI.W #$0100, D0  (positive edge, paired with BLT/BGT branches)
//   CMPI.W #$FF00, D0  (negative edge, pc + 8)
inline constexpr bool is_ws_cull_pos_100(uint32_t pc) {
    switch (pc & 0x00FFFFFFu) {
        case 0x360Au:
        case 0x3A70u:
        case 0x3CC8u:
        case 0x4052u:
        case 0x4340u:
        case 0x447Cu:
        case 0x950Cu:
        case 0x99F4u:
        case 0xA660u:
        case 0xACC4u:
        case 0xB0F8u:
            return true;
        default:
            return false;
    }
}

inline constexpr bool is_ws_cull_neg_100(uint32_t pc) {
    switch (pc & 0x00FFFFFFu) {
        case 0x3612u:
        case 0x3A78u:
        case 0x3CD0u:
        case 0x405Au:
        case 0x4348u:
        case 0x4484u:
        case 0x9514u:
        case 0x99FCu:
        case 0xA668u:
        case 0xACCCu:
        case 0xB100u:
            return true;
        default:
            return false;
    }
}

// Two wide-object horizontal culling sites: CMPI.W #$0180 / #$FE80, D0
inline constexpr bool is_ws_cull_pos_180(uint32_t pc) {
    const uint32_t p = pc & 0x00FFFFFFu;
    return p == 0x9D68u || p == 0xA32Au;
}

inline constexpr bool is_ws_cull_neg_180(uint32_t pc) {
    const uint32_t p = pc & 0x00FFFFFFu;
    return p == 0x9D70u || p == 0xA332u;
}

inline constexpr bool is_ws_cull_site(uint32_t pc) {
    return is_ws_cull_pos_100(pc) || is_ws_cull_neg_100(pc) ||
           is_ws_cull_pos_180(pc) || is_ws_cull_neg_180(pc);
}

inline uint16_t adjust_cull_bound(uint32_t pc, uint16_t orig_imm, int16_t margin_px) {
    const int32_t m = std::clamp<int32_t>(margin_px, 0, 256);
    if (m == 0) return orig_imm;
    if (orig_imm == 0x0100u && is_ws_cull_pos_100(pc)) {
        return static_cast<uint16_t>(0x0100 + m);
    }
    if (orig_imm == 0xFF00u && is_ws_cull_neg_100(pc)) {
        return static_cast<uint16_t>(0xFF00 - m);
    }
    if (orig_imm == 0x0180u && is_ws_cull_pos_180(pc)) {
        return static_cast<uint16_t>(0x0180 + m);
    }
    if (orig_imm == 0xFE80u && is_ws_cull_neg_180(pc)) {
        return static_cast<uint16_t>(0xFE80 - m);
    }
    return orig_imm;
}

// Signed 12-bit widened X cull replacing Sega's 0x14AB6..0x14AD2 hardware sprite X clip.
// Original checks: left >= 0x200 (unsigned) || (left + width) <= 0xC0 (unsigned).
inline bool handle_hw_sprite_x_cull(M68kState& s, M68kBus& bus) {
    const int32_t m = std::clamp<int32_t>(s.widescreen_margin_px, 0, 256);
    if (m == 0) return false;
    const int32_t left  = static_cast<int16_t>(s.d[7] & 0xFFFFu);
    const int32_t width = static_cast<int16_t>(s.d[4] & 0xFFFFu);
    const int32_t right = left + width;
    const int32_t max_left  = 0x0200 + m;
    const int32_t min_right = 0x00C0 - m;
    if (left >= max_left || right <= min_right || left < -1024 || left > 1900) {
        s.cycles += 24;
        s.pc = 0x14B1Eu; // skips BSR return addr; UNLK A6 at 0x14B2C restores A7 cleanly
        return true;
    }
    bus.write16((s.a[6] + 0xFFFFFFEEu) & 0x00FFFFFFu, static_cast<uint16_t>(left & 0xFFFF));
    s.d[0] = (s.d[0] & 0xFFFF0000u) | (static_cast<uint32_t>(left) & 0xFFFFu);
    s.cycles += 40;
    s.pc = bus.read32(s.a[7] & 0x00FFFFFFu) & 0x00FFFFFFu;
    s.a[7] += 4;
    return true;
}

// Keep negative 12-bit signed X values from clobbering the 4-bit sprite bank (bits 15..12)
// right before OR.W 4(A4), D0 at Main 0x14E2E.
inline void mask_special_sprite_x(M68kState& s) {
    s.d[0] = (s.d[0] & 0xFFFF0000u) | (s.d[0] & 0x0FFFu);
}

} // namespace sh::m68k::widescreen
