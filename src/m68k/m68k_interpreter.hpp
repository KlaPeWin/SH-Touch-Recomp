#pragma once

#include "m68k/m68k_decoder.hpp"
#include "m68k/m68k_state.hpp"

#include <cstdint>

namespace sh::m68k {

// Shared exact ALU/flag helpers used by BOTH the interpreter and the recompiled C++ code
// so semantics are guaranteed identical!
namespace alu {

inline uint32_t size_mask(Size sz) {
    return sz == Size::Byte ? 0xFFu : (sz == Size::Word ? 0xFFFFu : 0xFFFFFFFFu);
}

inline uint32_t sign_bit(Size sz) {
    return sz == Size::Byte ? 0x80u : (sz == Size::Word ? 0x8000u : 0x80000000u);
}

inline int32_t sx(uint32_t v, Size sz) {
    if (sz == Size::Byte) return static_cast<int8_t>(v);
    if (sz == Size::Word) return static_cast<int16_t>(v);
    return static_cast<int32_t>(v);
}

inline void set_nz(M68kState& s, uint32_t v, Size sz) {
    v &= size_mask(sz);
    s.set_flag(kFlagN, (v & sign_bit(sz)) != 0);
    s.set_flag(kFlagZ, v == 0);
}

inline void set_logic(M68kState& s, uint32_t v, Size sz) {
    v &= size_mask(sz);
    s.set_flag(kFlagN, (v & sign_bit(sz)) != 0);
    s.set_flag(kFlagZ, v == 0);
    s.set_flag(kFlagV, false);
    s.set_flag(kFlagC, false);
}

inline uint32_t do_add(M68kState& s, uint32_t src, uint32_t dst, Size sz, bool update_x = true) {
    const uint32_t mask = size_mask(sz);
    const uint32_t sbit = sign_bit(sz);
    src &= mask;
    dst &= mask;
    const uint64_t full = static_cast<uint64_t>(dst) + src;
    const uint32_t res = static_cast<uint32_t>(full) & mask;
    const bool c = (full > mask);
    const bool v = (((dst ^ res) & (src ^ res)) & sbit) != 0;
    s.set_flag(kFlagN, (res & sbit) != 0);
    s.set_flag(kFlagZ, res == 0);
    s.set_flag(kFlagV, v);
    s.set_flag(kFlagC, c);
    if (update_x) s.set_flag(kFlagX, c);
    return res;
}

inline uint32_t do_addx(M68kState& s, uint32_t src, uint32_t dst, Size sz) {
    const uint32_t mask = size_mask(sz);
    const uint32_t sbit = sign_bit(sz);
    src &= mask;
    dst &= mask;
    const uint64_t x = s.flag_x() ? 1u : 0u;
    const uint64_t full = static_cast<uint64_t>(dst) + src + x;
    const uint32_t res = static_cast<uint32_t>(full) & mask;
    const bool c = (full > mask);
    const bool v = (((dst ^ res) & (src ^ res)) & sbit) != 0;
    s.set_flag(kFlagN, (res & sbit) != 0);
    if (res != 0) s.set_flag(kFlagZ, false);
    s.set_flag(kFlagV, v);
    s.set_flag(kFlagC, c);
    s.set_flag(kFlagX, c);
    return res;
}

inline uint32_t do_sub(M68kState& s, uint32_t src, uint32_t dst, Size sz, bool update_x = true) {
    const uint32_t mask = size_mask(sz);
    const uint32_t sbit = sign_bit(sz);
    src &= mask;
    dst &= mask;
    const uint32_t res = (dst - src) & mask;
    const bool c = (src > dst);
    const bool v = (((dst ^ src) & (dst ^ res)) & sbit) != 0;
    s.set_flag(kFlagN, (res & sbit) != 0);
    s.set_flag(kFlagZ, res == 0);
    s.set_flag(kFlagV, v);
    s.set_flag(kFlagC, c);
    if (update_x) s.set_flag(kFlagX, c);
    return res;
}

inline uint32_t do_subx(M68kState& s, uint32_t src, uint32_t dst, Size sz) {
    const uint32_t mask = size_mask(sz);
    const uint32_t sbit = sign_bit(sz);
    src &= mask;
    dst &= mask;
    const uint64_t x = s.flag_x() ? 1u : 0u;
    const uint64_t full = static_cast<uint64_t>(dst) - src - x;
    const uint32_t res = static_cast<uint32_t>(full) & mask;
    const bool c = (static_cast<uint64_t>(src) + x > dst);
    const bool v = (((dst ^ src) & (dst ^ res)) & sbit) != 0;
    s.set_flag(kFlagN, (res & sbit) != 0);
    if (res != 0) s.set_flag(kFlagZ, false);
    s.set_flag(kFlagV, v);
    s.set_flag(kFlagC, c);
    s.set_flag(kFlagX, c);
    return res;
}

inline uint32_t do_negx(M68kState& s, uint32_t dst, Size sz) {
    return do_subx(s, dst, 0, sz);
}

inline uint8_t do_abcd(M68kState& s, uint8_t src, uint8_t dst) {
    const uint32_t x = s.flag_x() ? 1u : 0u;
    uint32_t lo = (dst & 0x0Fu) + (src & 0x0Fu) + x;
    uint32_t hi = (dst & 0xF0u) + (src & 0xF0u);
    uint32_t raw = hi + lo;
    uint32_t corf = 0;
    bool c = false;
    if (lo > 9) { raw += 6; corf += 6; }
    if (raw > 0x9Fu) { raw += 0x60; corf += 0x60; c = true; }
    const uint8_t res = static_cast<uint8_t>(raw & 0xFFu);
    const uint8_t bin = static_cast<uint8_t>((dst + src + x) & 0xFFu);
    s.set_flag(kFlagV, ((~bin & res) & 0x80u) != 0);
    s.set_flag(kFlagN, (res & 0x80u) != 0);
    if (res != 0) s.set_flag(kFlagZ, false);
    s.set_flag(kFlagC, c);
    s.set_flag(kFlagX, c);
    (void)corf;
    return res;
}

inline uint8_t do_sbcd(M68kState& s, uint8_t src, uint8_t dst) {
    const int x = s.flag_x() ? 1 : 0;
    int lo = (dst & 0x0F) - (src & 0x0F) - x;
    int hi = (dst & 0xF0) - (src & 0xF0);
    int res_unadj = static_cast<int>(dst) - static_cast<int>(src) - x;
    bool c = false;
    if (lo < 0) { lo -= 6; hi -= 0; }
    int raw = hi + lo;
    if (res_unadj < 0) { raw -= 0x60; c = true; }
    // Handle exact 68k borrow when lo < 0 wrapped high nibble into negative
    const uint8_t res = static_cast<uint8_t>(raw & 0xFF);
    const uint8_t bin = static_cast<uint8_t>(res_unadj & 0xFF);
    s.set_flag(kFlagV, ((bin & ~res) & 0x80u) != 0);
    s.set_flag(kFlagN, (res & 0x80u) != 0);
    if (res != 0) s.set_flag(kFlagZ, false);
    s.set_flag(kFlagC, c);
    s.set_flag(kFlagX, c);
    return res;
}

inline uint32_t do_shift(M68kState& s, Opcode op, uint32_t val, uint32_t count, Size sz) {
    const uint32_t bits = static_cast<uint32_t>(sz) * 8u;
    const uint32_t mask = size_mask(sz);
    const uint32_t sbit = sign_bit(sz);
    val &= mask;
    count &= 63u;

    if (count == 0) {
        s.set_flag(kFlagV, false);
        if (op == Opcode::ROXL || op == Opcode::ROXR) {
            s.set_flag(kFlagC, s.flag_x());
        } else {
            s.set_flag(kFlagC, false);
        }
        s.set_flag(kFlagN, (val & sbit) != 0);
        s.set_flag(kFlagZ, val == 0);
        return val;
    }

    bool c = false;
    bool v = false;
    bool x = s.flag_x();
    uint32_t res = val;

    switch (op) {
        case Opcode::ASL: {
            for (uint32_t k = 0; k < count; ++k) {
                const bool old_msb = (res & sbit) != 0;
                c = old_msb;
                res = (res << 1) & mask;
                const bool new_msb = (res & sbit) != 0;
                if (old_msb != new_msb) v = true;
            }
            x = c;
            s.set_flag(kFlagX, x);
            break;
        }
        case Opcode::ASR: {
            const uint32_t sign = (res & sbit);
            for (uint32_t k = 0; k < count; ++k) {
                c = (res & 1u) != 0;
                res = ((res >> 1) | sign) & mask;
            }
            x = c;
            s.set_flag(kFlagX, x);
            break;
        }
        case Opcode::LSL: {
            for (uint32_t k = 0; k < count; ++k) {
                c = (res & sbit) != 0;
                res = (res << 1) & mask;
            }
            x = c;
            s.set_flag(kFlagX, x);
            break;
        }
        case Opcode::LSR: {
            for (uint32_t k = 0; k < count; ++k) {
                c = (res & 1u) != 0;
                res = (res >> 1) & mask;
            }
            x = c;
            s.set_flag(kFlagX, x);
            break;
        }
        case Opcode::ROL: {
            const uint32_t r = count % bits;
            if (r != 0) {
                res = ((val << r) | (val >> (bits - r))) & mask;
                c = (res & 1u) != 0;
            } else {
                c = (val & 1u) != 0;
            }
            break;
        }
        case Opcode::ROR: {
            const uint32_t r = count % bits;
            if (r != 0) {
                res = ((val >> r) | (val << (bits - r))) & mask;
                c = (res & sbit) != 0;
            } else {
                c = (val & sbit) != 0;
            }
            break;
        }
        case Opcode::ROXL: {
            const uint32_t mod = count % (bits + 1u);
            for (uint32_t k = 0; k < mod; ++k) {
                const bool msb = (res & sbit) != 0;
                res = ((res << 1) | (x ? 1u : 0u)) & mask;
                x = msb;
            }
            c = x;
            s.set_flag(kFlagX, x);
            break;
        }
        case Opcode::ROXR: {
            const uint32_t mod = count % (bits + 1u);
            for (uint32_t k = 0; k < mod; ++k) {
                const bool lsb = (res & 1u) != 0;
                res = ((res >> 1) | (x ? sbit : 0u)) & mask;
                x = lsb;
            }
            c = x;
            s.set_flag(kFlagX, x);
            break;
        }
        default: break;
    }

    s.set_flag(kFlagN, (res & sbit) != 0);
    s.set_flag(kFlagZ, res == 0);
    s.set_flag(kFlagV, v);
    s.set_flag(kFlagC, c);
    return res;
}

inline uint32_t do_mulu(M68kState& s, uint16_t src, uint16_t dst) {
    const uint32_t res = static_cast<uint32_t>(src) * static_cast<uint32_t>(dst);
    set_logic(s, res, Size::Long);
    return res;
}

inline uint32_t do_muls(M68kState& s, uint16_t src, uint16_t dst) {
    const int32_t res = static_cast<int32_t>(static_cast<int16_t>(src)) *
                        static_cast<int32_t>(static_cast<int16_t>(dst));
    const uint32_t u = static_cast<uint32_t>(res);
    set_logic(s, u, Size::Long);
    return u;
}

inline bool do_divu(M68kState& s, M68kBus& bus, uint16_t src, uint32_t& dst_reg, uint32_t trap_pc) {
    if (src == 0) {
        s.raise_exception(bus, 5, trap_pc);
        s.cycles += 38;
        return false;
    }
    const uint32_t q = dst_reg / src;
    if (q > 0xFFFFu) {
        s.set_flag(kFlagV, true);
        s.set_flag(kFlagC, false);
        return true;
    }
    const uint32_t rem = dst_reg % src;
    dst_reg = (rem << 16) | (q & 0xFFFFu);
    s.set_flag(kFlagN, (q & 0x8000u) != 0);
    s.set_flag(kFlagZ, (q & 0xFFFFu) == 0);
    s.set_flag(kFlagV, false);
    s.set_flag(kFlagC, false);
    return true;
}

inline bool do_divs(M68kState& s, M68kBus& bus, uint16_t src_u, uint32_t& dst_reg, uint32_t trap_pc) {
    const int32_t src = static_cast<int16_t>(src_u);
    if (src == 0) {
        s.raise_exception(bus, 5, trap_pc);
        s.cycles += 38;
        return false;
    }
    const int32_t dvd = static_cast<int32_t>(dst_reg);
    if (dvd == INT32_MIN && src == -1) {
        s.set_flag(kFlagV, true);
        s.set_flag(kFlagC, false);
        return true;
    }
    const int32_t q = dvd / src;
    if (q < -32768 || q > 32767) {
        s.set_flag(kFlagV, true);
        s.set_flag(kFlagC, false);
        return true;
    }
    const int32_t rem = dvd % src;
    const uint16_t qw = static_cast<uint16_t>(q);
    const uint16_t rw = static_cast<uint16_t>(rem);
    dst_reg = (static_cast<uint32_t>(rw) << 16) | qw;
    s.set_flag(kFlagN, (qw & 0x8000u) != 0);
    s.set_flag(kFlagZ, qw == 0);
    s.set_flag(kFlagV, false);
    s.set_flag(kFlagC, false);
    return true;
}

inline uint32_t read_sized(M68kBus& bus, uint32_t addr, Size sz) {
    addr &= 0x00FFFFFFu;
    if (sz == Size::Byte) return bus.read8(addr);
    if (sz == Size::Word) return bus.read16(addr);
    return bus.read32(addr);
}

inline void write_sized(M68kBus& bus, uint32_t addr, Size sz, uint32_t val) {
    addr &= 0x00FFFFFFu;
    if (sz == Size::Byte) bus.write8(addr, static_cast<uint8_t>(val));
    else if (sz == Size::Word) bus.write16(addr, static_cast<uint16_t>(val));
    else bus.write32(addr, val);
}

inline uint32_t read_reg_sized(const M68kState& s, uint8_t reg, Size sz, bool is_addr = false) {
    const uint32_t v = is_addr ? s.a[reg] : s.d[reg];
    return v & size_mask(sz);
}

inline void write_dn_sized(M68kState& s, uint8_t reg, Size sz, uint32_t val) {
    if (sz == Size::Byte) s.d[reg] = (s.d[reg] & 0xFFFFFF00u) | (val & 0xFFu);
    else if (sz == Size::Word) s.d[reg] = (s.d[reg] & 0xFFFF0000u) | (val & 0xFFFFu);
    else s.d[reg] = val;
}

inline uint32_t calc_ea_addr(M68kState& s, const Ea& ea, Size sz, bool apply_side_effects) {
    const uint32_t step = (sz == Size::Byte && ea.reg == 7) ? 2u : static_cast<uint32_t>(sz);
    switch (ea.mode) {
        case EaMode::Ind:     return s.a[ea.reg] & 0x00FFFFFFu;
        case EaMode::PostInc: {
            const uint32_t addr = s.a[ea.reg] & 0x00FFFFFFu;
            if (apply_side_effects) s.a[ea.reg] += step;
            return addr;
        }
        case EaMode::PreDec: {
            if (apply_side_effects) s.a[ea.reg] -= step;
            return s.a[ea.reg] & 0x00FFFFFFu;
        }
        case EaMode::Disp:    return (s.a[ea.reg] + static_cast<uint32_t>(ea.disp)) & 0x00FFFFFFu;
        case EaMode::Index: {
            const uint32_t raw_idx = ea.idx_is_addr ? s.a[ea.idx_reg] : s.d[ea.idx_reg];
            const int32_t idx = ea.idx_long ? static_cast<int32_t>(raw_idx) : static_cast<int16_t>(raw_idx);
            return (s.a[ea.reg] + static_cast<uint32_t>(idx) + static_cast<uint32_t>(ea.disp)) & 0x00FFFFFFu;
        }
        case EaMode::AbsW:
        case EaMode::AbsL:
        case EaMode::PcDisp:  return ea.imm & 0x00FFFFFFu;
        case EaMode::PcIndex: {
            const uint32_t raw_idx = ea.idx_is_addr ? s.a[ea.idx_reg] : s.d[ea.idx_reg];
            const int32_t idx = ea.idx_long ? static_cast<int32_t>(raw_idx) : static_cast<int16_t>(raw_idx);
            return (ea.ext_pc + static_cast<uint32_t>(idx) + static_cast<uint32_t>(ea.disp)) & 0x00FFFFFFu;
        }
        default: return 0;
    }
}

} // namespace alu

class M68kInterpreter {
public:
    static int step(M68kState& s, M68kBus& bus);
    static void run_cycles(M68kState& s, M68kBus& bus, int32_t budget);
    static int execute_insn(M68kState& s, M68kBus& bus, const M68kInsn& insn);
};

} // namespace sh::m68k
