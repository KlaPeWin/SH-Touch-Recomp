#include "hardware/audio/z80_core.hpp"

#include <utility>

namespace sh::audio {

namespace {
constexpr uint8_t kC  = 0x01;
constexpr uint8_t kN  = 0x02;
constexpr uint8_t kPV = 0x04;
constexpr uint8_t kH  = 0x10;
constexpr uint8_t kZ  = 0x40;
constexpr uint8_t kS  = 0x80;

inline bool parity(uint8_t v) {
    v ^= v >> 4;
    v ^= v >> 2;
    v ^= v >> 1;
    return (v & 1) == 0;
}

inline uint8_t szp(uint8_t v) {
    uint8_t f = 0;
    if (v & 0x80) f |= kS;
    if (v == 0) f |= kZ;
    if (parity(v)) f |= kPV;
    return f;
}
} // namespace

void Z80Core::reset() {
    pc = 0;
    sp = 0xFFFF;
    a = f = b = c = d = e = h = l = 0;
    a2 = f2 = b2 = c2 = d2 = e2 = h2 = l2 = 0;
    ix = iy = 0;
    i_reg = r_reg = 0;
    im = 0;
    iff1 = iff2 = false;
    halted = false;
    nmi_pending = false;
    irq_line = false;
    cycles = 0;
}

void Z80Core::assert_nmi() { nmi_pending = true; }
void Z80Core::set_irq(bool asserted) { irq_line = asserted; }

void Z80Core::push16(Z80Bus& bus, uint16_t v) {
    sp -= 2;
    bus.write(sp, uint8_t(v));
    bus.write(uint16_t(sp + 1), uint8_t(v >> 8));
}

uint16_t Z80Core::pop16(Z80Bus& bus) {
    uint8_t lo = bus.read(sp);
    uint8_t hi = bus.read(uint16_t(sp + 1));
    sp += 2;
    return uint16_t((hi << 8) | lo);
}

bool Z80Core::cond(uint8_t cc) const {
    switch (cc & 7) {
        case 0: return (f & kZ) == 0;
        case 1: return (f & kZ) != 0;
        case 2: return (f & kC) == 0;
        case 3: return (f & kC) != 0;
        case 4: return (f & kPV) == 0;
        case 5: return (f & kPV) != 0;
        case 6: return (f & kS) == 0;
        case 7: return (f & kS) != 0;
    }
    return false;
}

uint8_t Z80Core::read_r8(Z80Bus& bus, uint8_t idx) {
    switch (idx & 7) {
        case 0: return b; case 1: return c; case 2: return d; case 3: return e;
        case 4: return h; case 5: return l; case 6: return bus.read(hl()); case 7: return a;
    }
    return 0;
}

void Z80Core::write_r8(Z80Bus& bus, uint8_t idx, uint8_t val) {
    switch (idx & 7) {
        case 0: b = val; break; case 1: c = val; break; case 2: d = val; break; case 3: e = val; break;
        case 4: h = val; break; case 5: l = val; break; case 6: bus.write(hl(), val); break; case 7: a = val; break;
    }
}

uint16_t Z80Core::read_rp(uint8_t idx) const {
    switch (idx & 3) {
        case 0: return bc(); case 1: return de(); case 2: return hl(); case 3: return sp;
    }
    return 0;
}

void Z80Core::write_rp(uint8_t idx, uint16_t val) {
    switch (idx & 3) {
        case 0: set_bc(val); break; case 1: set_de(val); break; case 2: set_hl(val); break; case 3: sp = val; break;
    }
}

uint8_t Z80Core::inc8(uint8_t v) {
    uint8_t r = uint8_t(v + 1);
    uint8_t nf = uint8_t(f & kC);
    if (r & 0x80) nf |= kS;
    if (r == 0) nf |= kZ;
    if ((v & 0x0F) == 0x0F) nf |= kH;
    if (v == 0x7F) nf |= kPV;
    f = nf;
    return r;
}

uint8_t Z80Core::dec8(uint8_t v) {
    uint8_t r = uint8_t(v - 1);
    uint8_t nf = uint8_t((f & kC) | kN);
    if (r & 0x80) nf |= kS;
    if (r == 0) nf |= kZ;
    if ((v & 0x0F) == 0x00) nf |= kH;
    if (v == 0x80) nf |= kPV;
    f = nf;
    return r;
}

void Z80Core::add8(uint8_t v, bool carry) {
    uint16_t cy = (carry && (f & kC)) ? 1 : 0;
    uint16_t sum = uint16_t(a) + v + cy;
    uint8_t r = uint8_t(sum);
    uint8_t nf = 0;
    if (r & 0x80) nf |= kS;
    if (r == 0) nf |= kZ;
    if (((a ^ v ^ r) & 0x10) != 0) nf |= kH;
    if (((~(a ^ v)) & (a ^ r) & 0x80) != 0) nf |= kPV;
    if (sum > 0xFF) nf |= kC;
    a = r;
    f = nf;
}

void Z80Core::sub8(uint8_t v, bool carry, bool store) {
    uint16_t cy = (carry && (f & kC)) ? 1 : 0;
    int diff = int(a) - int(v) - int(cy);
    uint8_t r = uint8_t(diff);
    uint8_t nf = kN;
    if (r & 0x80) nf |= kS;
    if (r == 0) nf |= kZ;
    if (((a ^ v ^ r) & 0x10) != 0) nf |= kH;
    if (((a ^ v) & (a ^ r) & 0x80) != 0) nf |= kPV;
    if (diff < 0) nf |= kC;
    if (store) a = r;
    f = nf;
}

void Z80Core::and8(uint8_t v) { a &= v; f = uint8_t(szp(a) | kH); }
void Z80Core::xor8(uint8_t v) { a ^= v; f = szp(a); }
void Z80Core::or8(uint8_t v)  { a |= v; f = szp(a); }

void Z80Core::daa() {
    uint8_t t = a;
    uint8_t cf = (f & kC);
    uint8_t hf = (f & kH);
    uint8_t corr = 0;
    if (hf || (t & 0x0F) > 9) corr |= 0x06;
    if (cf || t > 0x99) { corr |= 0x60; cf = kC; }
    if (f & kN) {
        if (hf && (t & 0x0F) < 6) hf = kH; else hf = 0;
        t = uint8_t(t - corr);
    } else {
        hf = ((t & 0x0F) > 9) ? kH : 0;
        t = uint8_t(t + corr);
    }
    a = t;
    f = uint8_t((f & kN) | szp(a) | hf | cf);
}

uint8_t Z80Core::shift_op(uint8_t op, uint8_t v) {
    uint8_t r = v;
    bool cy = false;
    switch (op & 7) {
        case 0: cy = (v & 0x80) != 0; r = uint8_t((v << 1) | (cy ? 1 : 0)); break; // RLC
        case 1: cy = (v & 0x01) != 0; r = uint8_t((v >> 1) | (cy ? 0x80 : 0)); break; // RRC
        case 2: cy = (v & 0x80) != 0; r = uint8_t((v << 1) | ((f & kC) ? 1 : 0)); break; // RL
        case 3: cy = (v & 0x01) != 0; r = uint8_t((v >> 1) | ((f & kC) ? 0x80 : 0)); break; // RR
        case 4: cy = (v & 0x80) != 0; r = uint8_t(v << 1); break; // SLA
        case 5: cy = (v & 0x01) != 0; r = uint8_t((v >> 1) | (v & 0x80)); break; // SRA
        case 6: cy = (v & 0x80) != 0; r = uint8_t((v << 1) | 1); break; // SLL
        case 7: cy = (v & 0x01) != 0; r = uint8_t(v >> 1); break; // SRL
    }
    f = uint8_t(szp(r) | (cy ? kC : 0));
    return r;
}

void Z80Core::exec_cb(Z80Bus& bus, bool indexed, uint16_t addr) {
    uint8_t op = bus.read(pc++);
    uint8_t grp = op >> 6;
    uint8_t y = (op >> 3) & 7;
    uint8_t z = op & 7;
    uint8_t v = indexed ? bus.read(addr) : read_r8(bus, z);

    if (grp == 0) {
        uint8_t r = shift_op(y, v);
        if (indexed) { bus.write(addr, r); if (z != 6) write_r8(bus, z, r); }
        else write_r8(bus, z, r);
    } else if (grp == 1) {
        // BIT
        uint8_t m = uint8_t(1u << y);
        uint8_t nf = uint8_t((f & kC) | kH);
        if ((v & m) == 0) nf |= (kZ | kPV);
        if (y == 7 && (v & 0x80)) nf |= kS;
        f = nf;
    } else if (grp == 2) {
        uint8_t r = uint8_t(v & ~(1u << y));
        if (indexed) { bus.write(addr, r); if (z != 6) write_r8(bus, z, r); }
        else write_r8(bus, z, r);
    } else {
        uint8_t r = uint8_t(v | (1u << y));
        if (indexed) { bus.write(addr, r); if (z != 6) write_r8(bus, z, r); }
        else write_r8(bus, z, r);
    }
    cycles += indexed ? 20 : ((z == 6) ? 12 : 8);
}

void Z80Core::exec_ed(Z80Bus& bus) {
    uint8_t op = bus.read(pc++);
    r_reg = uint8_t((r_reg & 0x80) | ((r_reg + 1) & 0x7F));
    switch (op) {
        case 0x40: case 0x48: case 0x50: case 0x58: case 0x60: case 0x68: case 0x78: {
            uint8_t v = bus.in(bc());
            f = uint8_t((f & kC) | szp(v));
            write_r8(bus, (op >> 3) & 7, v);
            cycles += 12;
            break;
        }
        case 0x41: case 0x49: case 0x51: case 0x59: case 0x61: case 0x69: case 0x79:
            bus.out(bc(), read_r8(bus, (op >> 3) & 7));
            cycles += 12;
            break;
        case 0x42: case 0x52: case 0x62: case 0x72: { // SBC HL, rp
            uint16_t lhs = hl();
            uint16_t rhs = read_rp((op >> 4) & 3);
            uint32_t cy = (f & kC) ? 1 : 0;
            int diff = int(lhs) - int(rhs) - int(cy);
            uint16_t r = uint16_t(diff);
            uint8_t nf = kN;
            if (r & 0x8000) nf |= kS;
            if (r == 0) nf |= kZ;
            if (((lhs ^ rhs ^ r) & 0x1000) != 0) nf |= kH;
            if (((lhs ^ rhs) & (lhs ^ r) & 0x8000) != 0) nf |= kPV;
            if (diff < 0) nf |= kC;
            set_hl(r); f = nf; cycles += 15; break;
        }
        case 0x4A: case 0x5A: case 0x6A: case 0x7A: { // ADC HL, rp
            uint16_t lhs = hl();
            uint16_t rhs = read_rp((op >> 4) & 3);
            uint32_t cy = (f & kC) ? 1 : 0;
            uint32_t sum = uint32_t(lhs) + rhs + cy;
            uint16_t r = uint16_t(sum);
            uint8_t nf = 0;
            if (r & 0x8000) nf |= kS;
            if (r == 0) nf |= kZ;
            if (((lhs ^ rhs ^ r) & 0x1000) != 0) nf |= kH;
            if (((~(lhs ^ rhs)) & (lhs ^ r) & 0x8000) != 0) nf |= kPV;
            if (sum > 0xFFFF) nf |= kC;
            set_hl(r); f = nf; cycles += 15; break;
        }
        case 0x43: case 0x53: case 0x63: case 0x73: {
            uint16_t addr = uint16_t(bus.read(pc) | (bus.read(uint16_t(pc + 1)) << 8)); pc += 2;
            uint16_t v = read_rp((op >> 4) & 3);
            bus.write(addr, uint8_t(v)); bus.write(uint16_t(addr + 1), uint8_t(v >> 8));
            cycles += 20; break;
        }
        case 0x4B: case 0x5B: case 0x6B: case 0x7B: {
            uint16_t addr = uint16_t(bus.read(pc) | (bus.read(uint16_t(pc + 1)) << 8)); pc += 2;
            uint16_t v = uint16_t(bus.read(addr) | (bus.read(uint16_t(addr + 1)) << 8));
            write_rp((op >> 4) & 3, v);
            cycles += 20; break;
        }
        case 0x44: case 0x4C: case 0x54: case 0x5C: case 0x64: case 0x6C: case 0x74: case 0x7C: {
            uint8_t old = a; a = 0; sub8(old, false, true); cycles += 8; break; // NEG
        }
        case 0x45: case 0x55: case 0x65: case 0x75: // RETN
        case 0x4D: case 0x5D: case 0x6D: case 0x7D: // RETI
            iff1 = iff2; pc = pop16(bus); cycles += 14; break;
        case 0x46: case 0x66: im = 0; cycles += 8; break;
        case 0x56: case 0x76: im = 1; cycles += 8; break;
        case 0x5E: case 0x7E: im = 2; cycles += 8; break;
        case 0x47: i_reg = a; cycles += 9; break;
        case 0x4F: r_reg = a; cycles += 9; break;
        case 0x57: a = i_reg; f = uint8_t((f & kC) | (a & 0x80 ? kS : 0) | (a == 0 ? kZ : 0) | (iff2 ? kPV : 0)); cycles += 9; break;
        case 0x5F: a = r_reg; f = uint8_t((f & kC) | (a & 0x80 ? kS : 0) | (a == 0 ? kZ : 0) | (iff2 ? kPV : 0)); cycles += 9; break;
        case 0x67: { // RRD
            uint8_t m = bus.read(hl());
            bus.write(hl(), uint8_t(((a & 0x0F) << 4) | (m >> 4)));
            a = uint8_t((a & 0xF0) | (m & 0x0F));
            f = uint8_t((f & kC) | szp(a));
            cycles += 18; break;
        }
        case 0x6F: { // RLD
            uint8_t m = bus.read(hl());
            bus.write(hl(), uint8_t(((m & 0x0F) << 4) | (a & 0x0F)));
            a = uint8_t((a & 0xF0) | (m >> 4));
            f = uint8_t((f & kC) | szp(a));
            cycles += 18; break;
        }
        case 0xA0: case 0xB0: { // LDI / LDIR
            uint8_t v = bus.read(hl()); bus.write(de(), v);
            set_hl(uint16_t(hl() + 1)); set_de(uint16_t(de() + 1)); set_bc(uint16_t(bc() - 1));
            f = uint8_t((f & (kS | kZ | kC)) | (bc() != 0 ? kPV : 0));
            if (op == 0xB0 && bc() != 0) { pc -= 2; cycles += 21; } else cycles += 16;
            break;
        }
        case 0xA8: case 0xB8: { // LDD / LDDR
            uint8_t v = bus.read(hl()); bus.write(de(), v);
            set_hl(uint16_t(hl() - 1)); set_de(uint16_t(de() - 1)); set_bc(uint16_t(bc() - 1));
            f = uint8_t((f & (kS | kZ | kC)) | (bc() != 0 ? kPV : 0));
            if (op == 0xB8 && bc() != 0) { pc -= 2; cycles += 21; } else cycles += 16;
            break;
        }
        case 0xA1: case 0xB1: { // CPI / CPIR
            uint8_t old_c = f & kC;
            uint8_t v = bus.read(hl());
            sub8(v, false, false);
            set_hl(uint16_t(hl() + 1)); set_bc(uint16_t(bc() - 1));
            f = uint8_t((f & ~kC & ~kPV) | old_c | (bc() != 0 ? kPV : 0));
            if (op == 0xB1 && bc() != 0 && !(f & kZ)) { pc -= 2; cycles += 21; } else cycles += 16;
            break;
        }
        case 0xA9: case 0xB9: { // CPD / CPDR
            uint8_t old_c = f & kC;
            uint8_t v = bus.read(hl());
            sub8(v, false, false);
            set_hl(uint16_t(hl() - 1)); set_bc(uint16_t(bc() - 1));
            f = uint8_t((f & ~kC & ~kPV) | old_c | (bc() != 0 ? kPV : 0));
            if (op == 0xB9 && bc() != 0 && !(f & kZ)) { pc -= 2; cycles += 21; } else cycles += 16;
            break;
        }
        default: cycles += 8; break;
    }
}

int Z80Core::exec_main(Z80Bus& bus, uint8_t op, int index_mode) {
    uint16_t& idx_reg = (index_mode == 1) ? ix : iy;
    auto get_idx_addr = [&]() -> uint16_t {
        int8_t disp = static_cast<int8_t>(bus.read(pc++));
        return uint16_t(idx_reg + disp);
    };
    auto rd_r = [&](uint8_t r) -> uint8_t {
        if (index_mode != 0) {
            if (r == 4) return uint8_t(idx_reg >> 8);
            if (r == 5) return uint8_t(idx_reg & 0xFF);
            if (r == 6) return bus.read(get_idx_addr());
        }
        return read_r8(bus, r);
    };
    auto wr_r = [&](uint8_t r, uint8_t v) {
        if (index_mode != 0) {
            if (r == 4) { idx_reg = uint16_t((v << 8) | (idx_reg & 0xFF)); return; }
            if (r == 5) { idx_reg = uint16_t((idx_reg & 0xFF00) | v); return; }
            if (r == 6) { bus.write(get_idx_addr(), v); return; }
        }
        write_r8(bus, r, v);
    };
    auto rd_rp_ix = [&](uint8_t rp) -> uint16_t {
        if (index_mode != 0 && rp == 2) return idx_reg;
        return read_rp(rp);
    };
    auto wr_rp_ix = [&](uint8_t rp, uint16_t v) {
        if (index_mode != 0 && rp == 2) { idx_reg = v; return; }
        write_rp(rp, v);
    };

    const int64_t before = cycles;

    if (op == 0xDD) { uint8_t nop = bus.read(pc++); r_reg = uint8_t((r_reg & 0x80) | ((r_reg + 1) & 0x7F)); cycles += 4; return exec_main(bus, nop, 1); }
    if (op == 0xFD) { uint8_t nop = bus.read(pc++); r_reg = uint8_t((r_reg & 0x80) | ((r_reg + 1) & 0x7F)); cycles += 4; return exec_main(bus, nop, 2); }
    if (op == 0xED) { exec_ed(bus); return int(cycles - before); }
    if (op == 0xCB) {
        if (index_mode != 0) { uint16_t addr = get_idx_addr(); exec_cb(bus, true, addr); }
        else exec_cb(bus, false, 0);
        return int(cycles - before);
    }

    if ((op & 0xC0) == 0x40) {
        if (op == 0x76) { halted = true; cycles += 4; return int(cycles - before); }
        uint8_t dst = (op >> 3) & 7;
        uint8_t src = op & 7;
        if (index_mode != 0 && (dst == 6 || src == 6)) {
            uint16_t addr = get_idx_addr();
            uint8_t v = (src == 6) ? bus.read(addr) : read_r8(bus, src);
            if (dst == 6) bus.write(addr, v); else write_r8(bus, dst, v);
            cycles += 15;
        } else {
            wr_r(dst, rd_r(src));
            cycles += (dst == 6 || src == 6) ? 7 : 4;
        }
        return int(cycles - before);
    }
    if ((op & 0xC0) == 0x80) {
        uint8_t alu_op = (op >> 3) & 7;
        uint8_t v = rd_r(op & 7);
        switch (alu_op) {
            case 0: add8(v, false); break; case 1: add8(v, true); break;
            case 2: sub8(v, false); break; case 3: sub8(v, true); break;
            case 4: and8(v); break; case 5: xor8(v); break; case 6: or8(v); break;
            case 7: sub8(v, false, false); break;
        }
        cycles += ((op & 7) == 6) ? (index_mode ? 15 : 7) : 4;
        return int(cycles - before);
    }

    switch (op) {
        case 0x00: cycles += 4; break; // NOP
        case 0x01: case 0x11: case 0x21: case 0x31: {
            uint16_t v = uint16_t(bus.read(pc) | (bus.read(uint16_t(pc + 1)) << 8)); pc += 2;
            wr_rp_ix((op >> 4) & 3, v); cycles += 10; break;
        }
        case 0x02: bus.write(bc(), a); cycles += 7; break;
        case 0x12: bus.write(de(), a); cycles += 7; break;
        case 0x0A: a = bus.read(bc()); cycles += 7; break;
        case 0x1A: a = bus.read(de()); cycles += 7; break;
        case 0x22: {
            uint16_t addr = uint16_t(bus.read(pc) | (bus.read(uint16_t(pc + 1)) << 8)); pc += 2;
            uint16_t v = rd_rp_ix(2);
            bus.write(addr, uint8_t(v)); bus.write(uint16_t(addr + 1), uint8_t(v >> 8));
            cycles += 16; break;
        }
        case 0x2A: {
            uint16_t addr = uint16_t(bus.read(pc) | (bus.read(uint16_t(pc + 1)) << 8)); pc += 2;
            wr_rp_ix(2, uint16_t(bus.read(addr) | (bus.read(uint16_t(addr + 1)) << 8)));
            cycles += 16; break;
        }
        case 0x32: { uint16_t addr = uint16_t(bus.read(pc) | (bus.read(uint16_t(pc + 1)) << 8)); pc += 2; bus.write(addr, a); cycles += 13; break; }
        case 0x3A: { uint16_t addr = uint16_t(bus.read(pc) | (bus.read(uint16_t(pc + 1)) << 8)); pc += 2; a = bus.read(addr); cycles += 13; break; }
        case 0x03: case 0x13: case 0x23: case 0x33: wr_rp_ix((op >> 4) & 3, uint16_t(rd_rp_ix((op >> 4) & 3) + 1)); cycles += 6; break;
        case 0x0B: case 0x1B: case 0x2B: case 0x3B: wr_rp_ix((op >> 4) & 3, uint16_t(rd_rp_ix((op >> 4) & 3) - 1)); cycles += 6; break;
        case 0x04: case 0x0C: case 0x14: case 0x1C: case 0x24: case 0x2C: case 0x34: case 0x3C: {
            uint8_t r = (op >> 3) & 7;
            if (index_mode != 0 && r == 6) {
                uint16_t addr = get_idx_addr(); bus.write(addr, inc8(bus.read(addr))); cycles += 19;
            } else {
                wr_r(r, inc8(rd_r(r))); cycles += (r == 6) ? 11 : 4;
            }
            break;
        }
        case 0x05: case 0x0D: case 0x15: case 0x1D: case 0x25: case 0x2D: case 0x35: case 0x3D: {
            uint8_t r = (op >> 3) & 7;
            if (index_mode != 0 && r == 6) {
                uint16_t addr = get_idx_addr(); bus.write(addr, dec8(bus.read(addr))); cycles += 19;
            } else {
                wr_r(r, dec8(rd_r(r))); cycles += (r == 6) ? 11 : 4;
            }
            break;
        }
        case 0x06: case 0x0E: case 0x16: case 0x1E: case 0x26: case 0x2E: case 0x36: case 0x3E: {
            uint8_t r = (op >> 3) & 7;
            if (index_mode != 0 && r == 6) {
                uint16_t addr = get_idx_addr(); uint8_t imm = bus.read(pc++); bus.write(addr, imm); cycles += 15;
            } else {
                uint8_t imm = bus.read(pc++); wr_r(r, imm); cycles += (r == 6) ? 10 : 7;
            }
            break;
        }
        case 0x07: { bool cy = (a & 0x80) != 0; a = uint8_t((a << 1) | (cy ? 1 : 0)); f = uint8_t((f & (kS | kZ | kPV)) | (cy ? kC : 0)); cycles += 4; break; }
        case 0x0F: { bool cy = (a & 0x01) != 0; a = uint8_t((a >> 1) | (cy ? 0x80 : 0)); f = uint8_t((f & (kS | kZ | kPV)) | (cy ? kC : 0)); cycles += 4; break; }
        case 0x17: { bool cy = (a & 0x80) != 0; a = uint8_t((a << 1) | ((f & kC) ? 1 : 0)); f = uint8_t((f & (kS | kZ | kPV)) | (cy ? kC : 0)); cycles += 4; break; }
        case 0x1F: { bool cy = (a & 0x01) != 0; a = uint8_t((a >> 1) | ((f & kC) ? 0x80 : 0)); f = uint8_t((f & (kS | kZ | kPV)) | (cy ? kC : 0)); cycles += 4; break; }
        case 0x27: daa(); cycles += 4; break;
        case 0x2F: a = uint8_t(~a); f = uint8_t(f | kH | kN); cycles += 4; break;
        case 0x37: f = uint8_t((f & (kS | kZ | kPV)) | kC); cycles += 4; break;
        case 0x3F: f = uint8_t((f & (kS | kZ | kPV)) | ((f & kC) ? kH : kC)); cycles += 4; break;
        case 0x08: std::swap(a, a2); std::swap(f, f2); cycles += 4; break;
        case 0xD9: std::swap(b, b2); std::swap(c, c2); std::swap(d, d2); std::swap(e, e2); std::swap(h, h2); std::swap(l, l2); cycles += 4; break;
        case 0xEB: std::swap(d, h); std::swap(e, l); cycles += 4; break;
        case 0xE3: {
            uint16_t lo = bus.read(sp), hi = bus.read(uint16_t(sp + 1));
            uint16_t v = rd_rp_ix(2);
            bus.write(sp, uint8_t(v)); bus.write(uint16_t(sp + 1), uint8_t(v >> 8));
            wr_rp_ix(2, uint16_t((hi << 8) | lo)); cycles += 19; break;
        }
        case 0x09: case 0x19: case 0x29: case 0x39: {
            uint16_t lhs = rd_rp_ix(2);
            uint16_t rhs = rd_rp_ix((op >> 4) & 3);
            uint32_t sum = uint32_t(lhs) + rhs;
            wr_rp_ix(2, uint16_t(sum));
            f = uint8_t((f & (kS | kZ | kPV)) | ((((lhs ^ rhs ^ uint16_t(sum)) & 0x1000) != 0) ? kH : 0) | (sum > 0xFFFF ? kC : 0));
            cycles += 11; break;
        }
        case 0x10: { int8_t disp = static_cast<int8_t>(bus.read(pc++)); if (--b != 0) { pc = uint16_t(pc + disp); cycles += 13; } else cycles += 8; break; }
        case 0x18: { int8_t disp = static_cast<int8_t>(bus.read(pc++)); pc = uint16_t(pc + disp); cycles += 12; break; }
        case 0x20: case 0x28: case 0x30: case 0x38: {
            int8_t disp = static_cast<int8_t>(bus.read(pc++));
            uint8_t cc = uint8_t(((op >> 3) & 3));
            if (cond(cc)) { pc = uint16_t(pc + disp); cycles += 12; } else cycles += 7;
            break;
        }
        case 0xC3: pc = uint16_t(bus.read(pc) | (bus.read(uint16_t(pc + 1)) << 8)); cycles += 10; break;
        case 0xC2: case 0xCA: case 0xD2: case 0xDA: case 0xE2: case 0xEA: case 0xF2: case 0xFA: {
            uint16_t tgt = uint16_t(bus.read(pc) | (bus.read(uint16_t(pc + 1)) << 8)); pc += 2;
            if (cond((op >> 3) & 7)) pc = tgt;
            cycles += 10;
            break;
        }
        case 0xE9: pc = rd_rp_ix(2); cycles += 4; break;
        case 0xCD: {
            uint16_t tgt = uint16_t(bus.read(pc) | (bus.read(uint16_t(pc + 1)) << 8)); pc += 2;
            push16(bus, pc); pc = tgt; cycles += 17; break;
        }
        case 0xC4: case 0xCC: case 0xD4: case 0xDC: case 0xE4: case 0xEC: case 0xF4: case 0xFC: {
            uint16_t tgt = uint16_t(bus.read(pc) | (bus.read(uint16_t(pc + 1)) << 8)); pc += 2;
            if (cond((op >> 3) & 7)) { push16(bus, pc); pc = tgt; cycles += 17; } else cycles += 10;
            break;
        }
        case 0xC9: pc = pop16(bus); cycles += 10; break;
        case 0xC0: case 0xC8: case 0xD0: case 0xD8: case 0xE0: case 0xE8: case 0xF0: case 0xF8:
            if (cond((op >> 3) & 7)) { pc = pop16(bus); cycles += 11; } else cycles += 5;
            break;
        case 0xC7: case 0xCF: case 0xD7: case 0xDF: case 0xE7: case 0xEF: case 0xF7: case 0xFF:
            push16(bus, pc); pc = uint16_t(op & 0x38); cycles += 11; break;
        case 0xC5: push16(bus, bc()); cycles += 11; break;
        case 0xD5: push16(bus, de()); cycles += 11; break;
        case 0xE5: push16(bus, rd_rp_ix(2)); cycles += 11; break;
        case 0xF5: push16(bus, af()); cycles += 11; break;
        case 0xC1: set_bc(pop16(bus)); cycles += 10; break;
        case 0xD1: set_de(pop16(bus)); cycles += 10; break;
        case 0xE1: wr_rp_ix(2, pop16(bus)); cycles += 10; break;
        case 0xF1: { uint16_t v = pop16(bus); a = uint8_t(v >> 8); f = uint8_t(v); cycles += 10; break; }
        case 0xF9: sp = rd_rp_ix(2); cycles += 6; break;
        case 0xC6: add8(bus.read(pc++), false); cycles += 7; break;
        case 0xCE: add8(bus.read(pc++), true); cycles += 7; break;
        case 0xD6: sub8(bus.read(pc++), false); cycles += 7; break;
        case 0xDE: sub8(bus.read(pc++), true); cycles += 7; break;
        case 0xE6: and8(bus.read(pc++)); cycles += 7; break;
        case 0xEE: xor8(bus.read(pc++)); cycles += 7; break;
        case 0xF6: or8(bus.read(pc++)); cycles += 7; break;
        case 0xFE: sub8(bus.read(pc++), false, false); cycles += 7; break;
        case 0xDB: { uint8_t p = bus.read(pc++); a = bus.in(uint16_t((a << 8) | p)); cycles += 11; break; }
        case 0xD3: { uint8_t p = bus.read(pc++); bus.out(uint16_t((a << 8) | p), a); cycles += 11; break; }
        case 0xF3: iff1 = iff2 = false; cycles += 4; break;
        case 0xFB: iff1 = iff2 = true; cycles += 4; break;
        default: cycles += 4; break;
    }
    return int(cycles - before);
}

int Z80Core::step(Z80Bus& bus) {
    if (nmi_pending) {
        nmi_pending = false;
        halted = false;
        iff2 = iff1;
        iff1 = false;
        push16(bus, pc);
        pc = 0x0066;
        cycles += 11;
        return 11;
    }
    if (irq_line && iff1) {
        halted = false;
        iff1 = iff2 = false;
        push16(bus, pc);
        if (im == 2) {
            uint16_t vec = uint16_t((i_reg << 8) | 0xFF);
            pc = uint16_t(bus.read(vec) | (bus.read(uint16_t(vec + 1)) << 8));
        } else {
            pc = 0x0038;
        }
        cycles += 13;
        return 13;
    }
    if (halted) {
        cycles += 4;
        return 4;
    }
    uint8_t op = bus.read(pc++);
    r_reg = uint8_t((r_reg & 0x80) | ((r_reg + 1) & 0x7F));
    return exec_main(bus, op, 0);
}

void Z80Core::run_cycles(Z80Bus& bus, int32_t budget) {
    const int64_t end = cycles + budget;
    while (cycles < end) {
        step(bus);
    }
}

} // namespace sh::audio
