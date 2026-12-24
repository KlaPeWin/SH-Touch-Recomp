#include "m68k/m68k_decoder.hpp"
#include "m68k/m68k_state.hpp"

#include <cstdio>

namespace sh::m68k {

namespace {

struct Reader {
    virtual ~Reader() = default;
    virtual uint16_t read16(uint32_t addr) = 0;
};

struct SpanReader final : Reader {
    std::span<const uint8_t> mem;
    explicit SpanReader(std::span<const uint8_t> m) : mem(m) {}
    uint16_t read16(uint32_t addr) override {
        addr &= 0x00FFFFFFu;
        if (static_cast<size_t>(addr) + 2 > mem.size()) return 0x4AFCu;
        return static_cast<uint16_t>((static_cast<uint16_t>(mem[addr]) << 8) | mem[addr + 1]);
    }
};

struct BusReader final : Reader {
    M68kBus& bus;
    explicit BusReader(M68kBus& b) : bus(b) {}
    uint16_t read16(uint32_t addr) override {
        return bus.read16(addr & 0x00FFFFFFu);
    }
};

inline uint16_t next_w(Reader& r, M68kInsn& insn) {
    const uint16_t w = r.read16(insn.pc + insn.length);
    insn.length = static_cast<uint8_t>(insn.length + 2);
    return w;
}

inline uint32_t next_l(Reader& r, M68kInsn& insn) {
    const uint16_t hi = next_w(r, insn);
    const uint16_t lo = next_w(r, insn);
    return (static_cast<uint32_t>(hi) << 16) | lo;
}

inline int8_t sx8(uint8_t v) { return static_cast<int8_t>(v); }
inline int16_t sx16(uint16_t v) { return static_cast<int16_t>(v); }

Ea decode_ea(Reader& r, M68kInsn& insn, uint8_t mode, uint8_t reg, Size sz) {
    Ea ea;
    ea.reg = reg;
    switch (mode) {
        case 0: ea.mode = EaMode::Dn; break;
        case 1: ea.mode = EaMode::An; break;
        case 2: ea.mode = EaMode::Ind; break;
        case 3: ea.mode = EaMode::PostInc; break;
        case 4: ea.mode = EaMode::PreDec; break;
        case 5:
            ea.mode = EaMode::Disp;
            ea.disp = sx16(next_w(r, insn));
            break;
        case 6: {
            ea.mode = EaMode::Index;
            const uint16_t ext = next_w(r, insn);
            ea.idx_is_addr = (ext & 0x8000u) != 0;
            ea.idx_reg = static_cast<uint8_t>((ext >> 12) & 7u);
            ea.idx_long = (ext & 0x0800u) != 0;
            ea.disp = sx8(static_cast<uint8_t>(ext & 0xFFu));
            break;
        }
        case 7:
            switch (reg) {
                case 0:
                    ea.mode = EaMode::AbsW;
                    ea.imm = static_cast<uint32_t>(static_cast<int32_t>(sx16(next_w(r, insn))));
                    break;
                case 1:
                    ea.mode = EaMode::AbsL;
                    ea.imm = next_l(r, insn);
                    break;
                case 2:
                    ea.mode = EaMode::PcDisp;
                    ea.ext_pc = insn.pc + insn.length;
                    ea.disp = sx16(next_w(r, insn));
                    ea.imm = (ea.ext_pc + static_cast<uint32_t>(ea.disp)) & 0x00FFFFFFu;
                    break;
                case 3: {
                    ea.mode = EaMode::PcIndex;
                    ea.ext_pc = insn.pc + insn.length;
                    const uint16_t ext = next_w(r, insn);
                    ea.idx_is_addr = (ext & 0x8000u) != 0;
                    ea.idx_reg = static_cast<uint8_t>((ext >> 12) & 7u);
                    ea.idx_long = (ext & 0x0800u) != 0;
                    ea.disp = sx8(static_cast<uint8_t>(ext & 0xFFu));
                    break;
                }
                case 4:
                    ea.mode = EaMode::Imm;
                    if (sz == Size::Long) ea.imm = next_l(r, insn);
                    else if (sz == Size::Byte) ea.imm = next_w(r, insn) & 0xFFu;
                    else ea.imm = next_w(r, insn);
                    break;
                default:
                    ea.mode = EaMode::None;
                    break;
            }
            break;
    }
    return ea;
}

Size size_from_2bit(uint8_t s) {
    switch (s & 3u) {
        case 0: return Size::Byte;
        case 1: return Size::Word;
        case 2: return Size::Long;
        default: return Size::None;
    }
}

M68kInsn decode_impl(Reader& r, uint32_t pc) {
    M68kInsn insn;
    insn.pc = pc & 0x00FFFFFFu;
    const uint16_t op = r.read16(insn.pc);
    insn.raw = op;
    insn.length = 2;

    const uint8_t top = static_cast<uint8_t>((op >> 12) & 0xFu);
    const uint8_t rx = static_cast<uint8_t>((op >> 9) & 7u);
    const uint8_t opmode = static_cast<uint8_t>((op >> 6) & 7u);
    const uint8_t em = static_cast<uint8_t>((op >> 3) & 7u);
    const uint8_t er = static_cast<uint8_t>(op & 7u);

    switch (top) {
        case 0x0: {
            if ((op & 0xFF00u) == 0x0000u || (op & 0xFF00u) == 0x0200u ||
                (op & 0xFF00u) == 0x0400u || (op & 0xFF00u) == 0x0600u ||
                (op & 0xFF00u) == 0x0A00u || (op & 0xFF00u) == 0x0C00u) {
                const uint8_t hi = static_cast<uint8_t>((op >> 8) & 0xFu);
                if (op == 0x003Cu) { insn.op = Opcode::ORI_CCR; insn.size = Size::Byte; insn.src.mode = EaMode::Imm; insn.src.imm = next_w(r, insn) & 0xFFu; return insn; }
                if (op == 0x007Cu) { insn.op = Opcode::ORI_SR;  insn.size = Size::Word; insn.src.mode = EaMode::Imm; insn.src.imm = next_w(r, insn); return insn; }
                if (op == 0x023Cu) { insn.op = Opcode::ANDI_CCR; insn.size = Size::Byte; insn.src.mode = EaMode::Imm; insn.src.imm = next_w(r, insn) & 0xFFu; return insn; }
                if (op == 0x027Cu) { insn.op = Opcode::ANDI_SR;  insn.size = Size::Word; insn.src.mode = EaMode::Imm; insn.src.imm = next_w(r, insn); return insn; }
                if (op == 0x0A3Cu) { insn.op = Opcode::EORI_CCR; insn.size = Size::Byte; insn.src.mode = EaMode::Imm; insn.src.imm = next_w(r, insn) & 0xFFu; return insn; }
                if (op == 0x0A7Cu) { insn.op = Opcode::EORI_SR;  insn.size = Size::Word; insn.src.mode = EaMode::Imm; insn.src.imm = next_w(r, insn); return insn; }

                const Size sz = size_from_2bit(opmode & 3u);
                if (sz == Size::None) { insn.op = Opcode::ILLEGAL; insn.fallthrough = false; return insn; }
                insn.size = sz;
                insn.src.mode = EaMode::Imm;
                insn.src.imm = (sz == Size::Long) ? next_l(r, insn) : (sz == Size::Byte ? (next_w(r, insn) & 0xFFu) : next_w(r, insn));
                insn.dst = decode_ea(r, insn, em, er, sz);
                switch (hi) {
                    case 0x0: insn.op = Opcode::ORI; break;
                    case 0x2: insn.op = Opcode::ANDI; break;
                    case 0x4: insn.op = Opcode::SUBI; break;
                    case 0x6: insn.op = Opcode::ADDI; break;
                    case 0xA: insn.op = Opcode::EORI; break;
                    case 0xC: insn.op = Opcode::CMPI; break;
                }
                return insn;
            }
            if ((op & 0x0100u) != 0 && em == 1) {
                // MOVEP
                insn.op = Opcode::MOVEP;
                insn.reg = rx;
                insn.imm8 = static_cast<uint8_t>((op >> 7) & 1u); // 1 = reg to mem, 0 = mem to reg
                insn.size = (op & 0x0040u) ? Size::Long : Size::Word;
                insn.dst.mode = EaMode::Disp;
                insn.dst.reg = er;
                insn.dst.disp = sx16(next_w(r, insn));
                return insn;
            }
            if ((op & 0xFF00u) == 0x0800u) {
                // Static bit op
                const uint8_t bit = static_cast<uint8_t>(next_w(r, insn) & 0xFFu);
                insn.src.mode = EaMode::Imm;
                insn.src.imm = bit;
                insn.dst = decode_ea(r, insn, em, er, Size::Byte);
                insn.size = (em == 0) ? Size::Long : Size::Byte;
                switch ((op >> 6) & 3u) {
                    case 0: insn.op = Opcode::BTST; break;
                    case 1: insn.op = Opcode::BCHG; break;
                    case 2: insn.op = Opcode::BCLR; break;
                    case 3: insn.op = Opcode::BSET; break;
                }
                return insn;
            }
            if ((op & 0x0100u) != 0) {
                // Dynamic bit op
                insn.src.mode = EaMode::Dn;
                insn.src.reg = rx;
                insn.dst = decode_ea(r, insn, em, er, Size::Byte);
                insn.size = (em == 0) ? Size::Long : Size::Byte;
                switch ((op >> 6) & 3u) {
                    case 0: insn.op = Opcode::BTST; break;
                    case 1: insn.op = Opcode::BCHG; break;
                    case 2: insn.op = Opcode::BCLR; break;
                    case 3: insn.op = Opcode::BSET; break;
                }
                return insn;
            }
            insn.op = Opcode::ILLEGAL;
            insn.fallthrough = false;
            return insn;
        }
        case 0x1:
        case 0x2:
        case 0x3: {
            const Size sz = (top == 1) ? Size::Byte : (top == 3 ? Size::Word : Size::Long);
            insn.size = sz;
            insn.src = decode_ea(r, insn, em, er, sz);
            insn.dst = decode_ea(r, insn, opmode, rx, sz);
            if (opmode == 1) insn.op = Opcode::MOVEA;
            else insn.op = Opcode::MOVE;
            return insn;
        }
        case 0x4: {
            if (op == 0x4E70u) { insn.op = Opcode::RESET; return insn; }
            if (op == 0x4E71u) { insn.op = Opcode::NOP; return insn; }
            if (op == 0x4E72u) {
                insn.op = Opcode::STOP;
                insn.src.mode = EaMode::Imm;
                insn.src.imm = next_w(r, insn);
                return insn;
            }
            if (op == 0x4E73u) { insn.op = Opcode::RTE; insn.fallthrough = false; insn.is_return = true; return insn; }
            if (op == 0x4E75u) { insn.op = Opcode::RTS; insn.fallthrough = false; insn.is_return = true; return insn; }
            if (op == 0x4E76u) { insn.op = Opcode::TRAPV; return insn; }
            if (op == 0x4E77u) { insn.op = Opcode::RTR; insn.fallthrough = false; insn.is_return = true; return insn; }
            if (op == 0x4AFCu) { insn.op = Opcode::ILLEGAL; insn.fallthrough = false; return insn; }
            if ((op & 0xFFF0u) == 0x4E40u) { insn.op = Opcode::TRAP; insn.imm8 = static_cast<uint8_t>(op & 0xFu); return insn; }
            if ((op & 0xFFF8u) == 0x4E50u) {
                insn.op = Opcode::LINK;
                insn.reg = er;
                insn.src.mode = EaMode::Imm;
                insn.src.imm = static_cast<uint32_t>(static_cast<int32_t>(sx16(next_w(r, insn))));
                return insn;
            }
            if ((op & 0xFFF8u) == 0x4E58u) { insn.op = Opcode::UNLK; insn.reg = er; return insn; }
            if ((op & 0xFFF8u) == 0x4E60u) { insn.op = Opcode::MOVE_TO_USP; insn.reg = er; return insn; }
            if ((op & 0xFFF8u) == 0x4E68u) { insn.op = Opcode::MOVE_FROM_USP; insn.reg = er; return insn; }
            if ((op & 0xFFC0u) == 0x4E80u) {
                insn.op = Opcode::JSR;
                insn.is_call = true;
                insn.dst = decode_ea(r, insn, em, er, Size::Long);
                if (insn.dst.mode == EaMode::AbsW || insn.dst.mode == EaMode::AbsL || insn.dst.mode == EaMode::PcDisp) {
                    insn.has_direct_target = true;
                    insn.target = insn.dst.imm & 0x00FFFFFFu;
                } else {
                    insn.is_indirect = true;
                }
                return insn;
            }
            if ((op & 0xFFC0u) == 0x4EC0u) {
                insn.op = Opcode::JMP;
                insn.fallthrough = false;
                insn.dst = decode_ea(r, insn, em, er, Size::Long);
                if (insn.dst.mode == EaMode::AbsW || insn.dst.mode == EaMode::AbsL || insn.dst.mode == EaMode::PcDisp) {
                    insn.has_direct_target = true;
                    insn.target = insn.dst.imm & 0x00FFFFFFu;
                } else {
                    insn.is_indirect = true;
                }
                return insn;
            }
            if ((op & 0xF1C0u) == 0x41C0u) {
                insn.op = Opcode::LEA;
                insn.reg = rx;
                insn.dst = decode_ea(r, insn, em, er, Size::Long);
                return insn;
            }
            if ((op & 0xF1C0u) == 0x4180u) {
                insn.op = Opcode::CHK;
                insn.size = Size::Word;
                insn.reg = rx;
                insn.src = decode_ea(r, insn, em, er, Size::Word);
                return insn;
            }
            if ((op & 0xFFF8u) == 0x4840u) { insn.op = Opcode::SWAP; insn.size = Size::Long; insn.reg = er; return insn; }
            if ((op & 0xFFF8u) == 0x4880u) { insn.op = Opcode::EXT; insn.size = Size::Word; insn.reg = er; return insn; }
            if ((op & 0xFFF8u) == 0x48C0u) { insn.op = Opcode::EXT; insn.size = Size::Long; insn.reg = er; return insn; }
            if ((op & 0xFFC0u) == 0x4840u) {
                insn.op = Opcode::PEA;
                insn.dst = decode_ea(r, insn, em, er, Size::Long);
                return insn;
            }
            if ((op & 0xFFC0u) == 0x4800u) {
                insn.op = Opcode::NBCD;
                insn.size = Size::Byte;
                insn.dst = decode_ea(r, insn, em, er, Size::Byte);
                return insn;
            }
            if ((op & 0xFB80u) == 0x4880u && em >= 2) {
                // MOVEM
                const bool to_reg = (op & 0x0400u) != 0;
                insn.op = to_reg ? Opcode::MOVEM_TO_REG : Opcode::MOVEM_TO_MEM;
                insn.size = (op & 0x0040u) ? Size::Long : Size::Word;
                insn.mask = next_w(r, insn);
                insn.dst = decode_ea(r, insn, em, er, insn.size);
                return insn;
            }
            if ((op & 0xFFC0u) == 0x40C0u) { insn.op = Opcode::MOVE_FROM_SR; insn.size = Size::Word; insn.dst = decode_ea(r, insn, em, er, Size::Word); return insn; }
            if ((op & 0xFFC0u) == 0x44C0u) { insn.op = Opcode::MOVE_TO_CCR;  insn.size = Size::Word; insn.src = decode_ea(r, insn, em, er, Size::Word); return insn; }
            if ((op & 0xFFC0u) == 0x46C0u) { insn.op = Opcode::MOVE_TO_SR;   insn.size = Size::Word; insn.src = decode_ea(r, insn, em, er, Size::Word); return insn; }
            if ((op & 0xFFC0u) == 0x4AC0u) { insn.op = Opcode::TAS; insn.size = Size::Byte; insn.dst = decode_ea(r, insn, em, er, Size::Byte); return insn; }
            const uint8_t hi = static_cast<uint8_t>((op >> 8) & 0xFu);
            const Size sz = size_from_2bit(opmode & 3u);
            if (sz != Size::None) {
                if (hi == 0x0) { insn.op = Opcode::NEGX; insn.size = sz; insn.dst = decode_ea(r, insn, em, er, sz); return insn; }
                if (hi == 0x2) { insn.op = Opcode::CLR;  insn.size = sz; insn.dst = decode_ea(r, insn, em, er, sz); return insn; }
                if (hi == 0x4) { insn.op = Opcode::NEG;  insn.size = sz; insn.dst = decode_ea(r, insn, em, er, sz); return insn; }
                if (hi == 0x6) { insn.op = Opcode::NOT;  insn.size = sz; insn.dst = decode_ea(r, insn, em, er, sz); return insn; }
                if (hi == 0xA) { insn.op = Opcode::TST;  insn.size = sz; insn.dst = decode_ea(r, insn, em, er, sz); return insn; }
            }
            insn.op = Opcode::ILLEGAL;
            insn.fallthrough = false;
            return insn;
        }
        case 0x5: {
            if ((op & 0x00C0u) == 0x00C0u) {
                insn.cc = static_cast<uint8_t>((op >> 8) & 0xFu);
                if (em == 1) {
                    insn.op = Opcode::DBCC;
                    insn.reg = er;
                    const uint32_t base = insn.pc + 2;
                    insn.target = (base + static_cast<uint32_t>(sx16(next_w(r, insn)))) & 0x00FFFFFFu;
                    insn.has_direct_target = true;
                    return insn;
                }
                insn.op = Opcode::SCC;
                insn.size = Size::Byte;
                insn.dst = decode_ea(r, insn, em, er, Size::Byte);
                return insn;
            }
            const bool is_sub = (op & 0x0100u) != 0;
            insn.op = is_sub ? Opcode::SUBQ : Opcode::ADDQ;
            insn.size = size_from_2bit(opmode & 3u);
            insn.imm8 = (rx == 0) ? 8 : rx;
            insn.dst = decode_ea(r, insn, em, er, insn.size);
            return insn;
        }
        case 0x6: {
            insn.cc = static_cast<uint8_t>((op >> 8) & 0xFu);
            const uint32_t base = insn.pc + 2;
            int32_t disp = sx8(static_cast<uint8_t>(op & 0xFFu));
            if (disp == 0) disp = sx16(next_w(r, insn));
            insn.target = (base + static_cast<uint32_t>(disp)) & 0x00FFFFFFu;
            insn.has_direct_target = true;
            if (insn.cc == 0) {
                insn.op = Opcode::BRA;
                insn.fallthrough = false;
            } else if (insn.cc == 1) {
                insn.op = Opcode::BSR;
                insn.is_call = true;
            } else {
                insn.op = Opcode::BCC;
            }
            return insn;
        }
        case 0x7: {
            if ((op & 0x0100u) == 0) {
                insn.op = Opcode::MOVEQ;
                insn.size = Size::Long;
                insn.reg = rx;
                insn.src.imm = static_cast<uint32_t>(static_cast<int32_t>(sx8(static_cast<uint8_t>(op & 0xFFu))));
                return insn;
            }
            insn.op = Opcode::ILLEGAL;
            insn.fallthrough = false;
            return insn;
        }
        case 0x8: {
            if (opmode == 3) { insn.op = Opcode::DIVU; insn.size = Size::Word; insn.reg = rx; insn.src = decode_ea(r, insn, em, er, Size::Word); return insn; }
            if (opmode == 7) { insn.op = Opcode::DIVS; insn.size = Size::Word; insn.reg = rx; insn.src = decode_ea(r, insn, em, er, Size::Word); return insn; }
            if ((op & 0x01F0u) == 0x0100u) {
                insn.op = Opcode::SBCD;
                insn.size = Size::Byte;
                insn.reg = rx;
                insn.imm8 = er;
                insn.is_reg_op = (em == 0);
                return insn;
            }
            const bool to_mem = (opmode & 4u) != 0;
            insn.op = Opcode::OR;
            insn.size = size_from_2bit(opmode & 3u);
            insn.reg = rx;
            insn.imm8 = to_mem ? 1 : 0;
            if (to_mem) insn.dst = decode_ea(r, insn, em, er, insn.size);
            else insn.src = decode_ea(r, insn, em, er, insn.size);
            return insn;
        }
        case 0x9:
        case 0xD: {
            const bool is_add = (top == 0xD);
            if (opmode == 3 || opmode == 7) {
                insn.op = is_add ? Opcode::ADDA : Opcode::SUBA;
                insn.size = (opmode == 3) ? Size::Word : Size::Long;
                insn.reg = rx;
                insn.src = decode_ea(r, insn, em, er, insn.size);
                return insn;
            }
            if ((op & 0x0100u) != 0 && (em == 0 || em == 1)) {
                insn.op = is_add ? Opcode::ADDX : Opcode::SUBX;
                insn.size = size_from_2bit(opmode & 3u);
                insn.reg = rx;
                insn.imm8 = er;
                insn.is_reg_op = (em == 0);
                return insn;
            }
            const bool to_mem = (opmode & 4u) != 0;
            insn.op = is_add ? Opcode::ADD : Opcode::SUB;
            insn.size = size_from_2bit(opmode & 3u);
            insn.reg = rx;
            insn.imm8 = to_mem ? 1 : 0;
            if (to_mem) insn.dst = decode_ea(r, insn, em, er, insn.size);
            else insn.src = decode_ea(r, insn, em, er, insn.size);
            return insn;
        }
        case 0xA:
            insn.op = Opcode::LINE_A;
            return insn;
        case 0xB: {
            if (opmode == 3 || opmode == 7) {
                insn.op = Opcode::CMPA;
                insn.size = (opmode == 3) ? Size::Word : Size::Long;
                insn.reg = rx;
                insn.src = decode_ea(r, insn, em, er, insn.size);
                return insn;
            }
            if ((op & 0x0100u) != 0) {
                if (em == 1) {
                    insn.op = Opcode::CMPM;
                    insn.size = size_from_2bit(opmode & 3u);
                    insn.reg = rx;
                    insn.imm8 = er;
                    return insn;
                }
                insn.op = Opcode::EOR;
                insn.size = size_from_2bit(opmode & 3u);
                insn.reg = rx;
                insn.dst = decode_ea(r, insn, em, er, insn.size);
                return insn;
            }
            insn.op = Opcode::CMP;
            insn.size = size_from_2bit(opmode & 3u);
            insn.reg = rx;
            insn.src = decode_ea(r, insn, em, er, insn.size);
            return insn;
        }
        case 0xC: {
            if (opmode == 3) { insn.op = Opcode::MULU; insn.size = Size::Word; insn.reg = rx; insn.src = decode_ea(r, insn, em, er, Size::Word); return insn; }
            if (opmode == 7) { insn.op = Opcode::MULS; insn.size = Size::Word; insn.reg = rx; insn.src = decode_ea(r, insn, em, er, Size::Word); return insn; }
            if ((op & 0x01F0u) == 0x0100u) {
                insn.op = Opcode::ABCD;
                insn.size = Size::Byte;
                insn.reg = rx;
                insn.imm8 = er;
                insn.is_reg_op = (em == 0);
                return insn;
            }
            if ((op & 0x0130u) == 0x0100u && (opmode == 5 || opmode == 6)) {
                insn.op = Opcode::EXG;
                insn.size = Size::Long;
                insn.reg = rx;
                insn.imm8 = er;
                // cc encodes EXG mode: 0x08=Dx/Dy, 0x09=Ax/Ay, 0x11=Dx/Ay
                insn.cc = static_cast<uint8_t>((op >> 3) & 0x1Fu);
                return insn;
            }
            if ((op & 0x01F8u) == 0x0188u) {
                insn.op = Opcode::EXG;
                insn.size = Size::Long;
                insn.reg = rx;
                insn.imm8 = er;
                insn.cc = 0x11u; // Dx, Ay
                return insn;
            }
            const bool to_mem = (opmode & 4u) != 0;
            insn.op = Opcode::AND;
            insn.size = size_from_2bit(opmode & 3u);
            insn.reg = rx;
            insn.imm8 = to_mem ? 1 : 0;
            if (to_mem) insn.dst = decode_ea(r, insn, em, er, insn.size);
            else insn.src = decode_ea(r, insn, em, er, insn.size);
            return insn;
        }
        case 0xE: {
            if ((op & 0x00C0u) == 0x00C0u) {
                // Memory shift/rotate (always Word, count = 1)
                insn.is_mem_shift = true;
                insn.size = Size::Word;
                insn.imm8 = 1;
                const bool left = (op & 0x0100u) != 0;
                switch ((op >> 9) & 3u) {
                    case 0: insn.op = left ? Opcode::ASL : Opcode::ASR; break;
                    case 1: insn.op = left ? Opcode::LSL : Opcode::LSR; break;
                    case 2: insn.op = left ? Opcode::ROXL : Opcode::ROXR; break;
                    case 3: insn.op = left ? Opcode::ROL : Opcode::ROR; break;
                }
                insn.dst = decode_ea(r, insn, em, er, Size::Word);
                return insn;
            }
            const bool left = (op & 0x0100u) != 0;
            insn.size = size_from_2bit(opmode & 3u);
            insn.reg = er;
            insn.is_reg_count = (op & 0x0020u) != 0;
            insn.imm8 = insn.is_reg_count ? rx : ((rx == 0) ? 8 : rx);
            switch ((op >> 3) & 3u) {
                case 0: insn.op = left ? Opcode::ASL : Opcode::ASR; break;
                case 1: insn.op = left ? Opcode::LSL : Opcode::LSR; break;
                case 2: insn.op = left ? Opcode::ROXL : Opcode::ROXR; break;
                case 3: insn.op = left ? Opcode::ROL : Opcode::ROR; break;
            }
            return insn;
        }
        case 0xF:
            insn.op = Opcode::LINE_F;
            return insn;
    }
    insn.op = Opcode::ILLEGAL;
    insn.fallthrough = false;
    return insn;
}

const char* size_suffix(Size sz) {
    switch (sz) {
        case Size::Byte: return ".B";
        case Size::Word: return ".W";
        case Size::Long: return ".L";
        default: return "";
    }
}

const char* cc_name(uint8_t cc) {
    static const char* kNames[16] = {
        "T","F","HI","LS","CC","CS","NE","EQ","VC","VS","PL","MI","GE","LT","GT","LE"
    };
    return kNames[cc & 15u];
}

std::string fmt_ea(const Ea& ea) {
    char buf[64];
    switch (ea.mode) {
        case EaMode::Dn: std::snprintf(buf, sizeof(buf), "D%u", ea.reg); return buf;
        case EaMode::An: std::snprintf(buf, sizeof(buf), "A%u", ea.reg); return buf;
        case EaMode::Ind: std::snprintf(buf, sizeof(buf), "(A%u)", ea.reg); return buf;
        case EaMode::PostInc: std::snprintf(buf, sizeof(buf), "(A%u)+", ea.reg); return buf;
        case EaMode::PreDec: std::snprintf(buf, sizeof(buf), "-(A%u)", ea.reg); return buf;
        case EaMode::Disp: std::snprintf(buf, sizeof(buf), "%d(A%u)", ea.disp, ea.reg); return buf;
        case EaMode::Index:
            std::snprintf(buf, sizeof(buf), "%d(A%u,%c%u.%c)", ea.disp, ea.reg,
                          ea.idx_is_addr ? 'A' : 'D', ea.idx_reg, ea.idx_long ? 'L' : 'W');
            return buf;
        case EaMode::AbsW: std::snprintf(buf, sizeof(buf), "$%04X.W", ea.imm & 0xFFFFu); return buf;
        case EaMode::AbsL: std::snprintf(buf, sizeof(buf), "$%06X", ea.imm & 0x00FFFFFFu); return buf;
        case EaMode::PcDisp: std::snprintf(buf, sizeof(buf), "$%06X(PC)", ea.imm & 0x00FFFFFFu); return buf;
        case EaMode::PcIndex:
            std::snprintf(buf, sizeof(buf), "%d(PC,%c%u.%c)", ea.disp,
                          ea.idx_is_addr ? 'A' : 'D', ea.idx_reg, ea.idx_long ? 'L' : 'W');
            return buf;
        case EaMode::Imm: std::snprintf(buf, sizeof(buf), "#$%X", ea.imm); return buf;
        default: return "";
    }
}

} // namespace

M68kInsn M68kDecoder::decode(std::span<const uint8_t> mem, uint32_t pc) {
    SpanReader r(mem);
    return decode_impl(r, pc);
}

M68kInsn M68kDecoder::decode(M68kBus& bus, uint32_t pc) {
    BusReader r(bus);
    return decode_impl(r, pc);
}

std::string M68kDecoder::format(const M68kInsn& i) {
    char buf[128];
    const char* sfx = size_suffix(i.size);
    switch (i.op) {
        case Opcode::NOP: return "NOP";
        case Opcode::RESET: return "RESET";
        case Opcode::RTS: return "RTS";
        case Opcode::RTE: return "RTE";
        case Opcode::RTR: return "RTR";
        case Opcode::TRAPV: return "TRAPV";
        case Opcode::ILLEGAL: std::snprintf(buf, sizeof(buf), "ILLEGAL ($%04X)", i.raw); return buf;
        case Opcode::LINE_A: std::snprintf(buf, sizeof(buf), "LINE_A $%04X", i.raw); return buf;
        case Opcode::LINE_F: std::snprintf(buf, sizeof(buf), "LINE_F $%04X", i.raw); return buf;
        case Opcode::STOP: std::snprintf(buf, sizeof(buf), "STOP #$%04X", i.src.imm); return buf;
        case Opcode::TRAP: std::snprintf(buf, sizeof(buf), "TRAP #%u", i.imm8); return buf;
        case Opcode::BRA: std::snprintf(buf, sizeof(buf), "BRA $%06X", i.target); return buf;
        case Opcode::BSR: std::snprintf(buf, sizeof(buf), "BSR $%06X", i.target); return buf;
        case Opcode::BCC: std::snprintf(buf, sizeof(buf), "B%s $%06X", cc_name(i.cc), i.target); return buf;
        case Opcode::DBCC: std::snprintf(buf, sizeof(buf), "DB%s D%u,$%06X", cc_name(i.cc), i.reg, i.target); return buf;
        case Opcode::SCC: std::snprintf(buf, sizeof(buf), "S%s %s", cc_name(i.cc), fmt_ea(i.dst).c_str()); return buf;
        case Opcode::JMP: std::snprintf(buf, sizeof(buf), "JMP %s", fmt_ea(i.dst).c_str()); return buf;
        case Opcode::JSR: std::snprintf(buf, sizeof(buf), "JSR %s", fmt_ea(i.dst).c_str()); return buf;
        case Opcode::MOVE: std::snprintf(buf, sizeof(buf), "MOVE%s %s,%s", sfx, fmt_ea(i.src).c_str(), fmt_ea(i.dst).c_str()); return buf;
        case Opcode::MOVEA: std::snprintf(buf, sizeof(buf), "MOVEA%s %s,A%u", sfx, fmt_ea(i.src).c_str(), i.dst.reg); return buf;
        case Opcode::MOVEQ: std::snprintf(buf, sizeof(buf), "MOVEQ #$%X,D%u", i.src.imm & 0xFFu, i.reg); return buf;
        case Opcode::LEA: std::snprintf(buf, sizeof(buf), "LEA %s,A%u", fmt_ea(i.dst).c_str(), i.reg); return buf;
        case Opcode::PEA: std::snprintf(buf, sizeof(buf), "PEA %s", fmt_ea(i.dst).c_str()); return buf;
        case Opcode::LINK: std::snprintf(buf, sizeof(buf), "LINK A%u,#%d", i.reg, static_cast<int32_t>(i.src.imm)); return buf;
        case Opcode::UNLK: std::snprintf(buf, sizeof(buf), "UNLK A%u", i.reg); return buf;
        case Opcode::MOVEM_TO_MEM: std::snprintf(buf, sizeof(buf), "MOVEM%s #$%04X,%s", sfx, i.mask, fmt_ea(i.dst).c_str()); return buf;
        case Opcode::MOVEM_TO_REG: std::snprintf(buf, sizeof(buf), "MOVEM%s %s,#$%04X", sfx, fmt_ea(i.dst).c_str(), i.mask); return buf;
        case Opcode::MOVEP:
            if (i.imm8) std::snprintf(buf, sizeof(buf), "MOVEP%s D%u,%s", sfx, i.reg, fmt_ea(i.dst).c_str());
            else std::snprintf(buf, sizeof(buf), "MOVEP%s %s,D%u", sfx, fmt_ea(i.dst).c_str(), i.reg);
            return buf;
        case Opcode::MOVE_FROM_SR: std::snprintf(buf, sizeof(buf), "MOVE SR,%s", fmt_ea(i.dst).c_str()); return buf;
        case Opcode::MOVE_TO_CCR: std::snprintf(buf, sizeof(buf), "MOVE %s,CCR", fmt_ea(i.src).c_str()); return buf;
        case Opcode::MOVE_TO_SR: std::snprintf(buf, sizeof(buf), "MOVE %s,SR", fmt_ea(i.src).c_str()); return buf;
        case Opcode::MOVE_TO_USP: std::snprintf(buf, sizeof(buf), "MOVE A%u,USP", i.reg); return buf;
        case Opcode::MOVE_FROM_USP: std::snprintf(buf, sizeof(buf), "MOVE USP,A%u", i.reg); return buf;
        case Opcode::SWAP: std::snprintf(buf, sizeof(buf), "SWAP D%u", i.reg); return buf;
        case Opcode::EXT: std::snprintf(buf, sizeof(buf), "EXT%s D%u", sfx, i.reg); return buf;
        case Opcode::CLR: std::snprintf(buf, sizeof(buf), "CLR%s %s", sfx, fmt_ea(i.dst).c_str()); return buf;
        case Opcode::NEG: std::snprintf(buf, sizeof(buf), "NEG%s %s", sfx, fmt_ea(i.dst).c_str()); return buf;
        case Opcode::NEGX: std::snprintf(buf, sizeof(buf), "NEGX%s %s", sfx, fmt_ea(i.dst).c_str()); return buf;
        case Opcode::NOT: std::snprintf(buf, sizeof(buf), "NOT%s %s", sfx, fmt_ea(i.dst).c_str()); return buf;
        case Opcode::TST: std::snprintf(buf, sizeof(buf), "TST%s %s", sfx, fmt_ea(i.dst).c_str()); return buf;
        case Opcode::TAS: std::snprintf(buf, sizeof(buf), "TAS %s", fmt_ea(i.dst).c_str()); return buf;
        case Opcode::NBCD: std::snprintf(buf, sizeof(buf), "NBCD %s", fmt_ea(i.dst).c_str()); return buf;
        case Opcode::ADDQ: std::snprintf(buf, sizeof(buf), "ADDQ%s #%u,%s", sfx, i.imm8, fmt_ea(i.dst).c_str()); return buf;
        case Opcode::SUBQ: std::snprintf(buf, sizeof(buf), "SUBQ%s #%u,%s", sfx, i.imm8, fmt_ea(i.dst).c_str()); return buf;
        case Opcode::ADDI: std::snprintf(buf, sizeof(buf), "ADDI%s %s,%s", sfx, fmt_ea(i.src).c_str(), fmt_ea(i.dst).c_str()); return buf;
        case Opcode::SUBI: std::snprintf(buf, sizeof(buf), "SUBI%s %s,%s", sfx, fmt_ea(i.src).c_str(), fmt_ea(i.dst).c_str()); return buf;
        case Opcode::CMPI: std::snprintf(buf, sizeof(buf), "CMPI%s %s,%s", sfx, fmt_ea(i.src).c_str(), fmt_ea(i.dst).c_str()); return buf;
        case Opcode::ANDI: std::snprintf(buf, sizeof(buf), "ANDI%s %s,%s", sfx, fmt_ea(i.src).c_str(), fmt_ea(i.dst).c_str()); return buf;
        case Opcode::ORI:  std::snprintf(buf, sizeof(buf), "ORI%s %s,%s", sfx, fmt_ea(i.src).c_str(), fmt_ea(i.dst).c_str()); return buf;
        case Opcode::EORI: std::snprintf(buf, sizeof(buf), "EORI%s %s,%s", sfx, fmt_ea(i.src).c_str(), fmt_ea(i.dst).c_str()); return buf;
        case Opcode::ANDI_CCR: std::snprintf(buf, sizeof(buf), "ANDI #$%02X,CCR", i.src.imm); return buf;
        case Opcode::ANDI_SR:  std::snprintf(buf, sizeof(buf), "ANDI #$%04X,SR", i.src.imm); return buf;
        case Opcode::ORI_CCR:  std::snprintf(buf, sizeof(buf), "ORI #$%02X,CCR", i.src.imm); return buf;
        case Opcode::ORI_SR:   std::snprintf(buf, sizeof(buf), "ORI #$%04X,SR", i.src.imm); return buf;
        case Opcode::EORI_CCR: std::snprintf(buf, sizeof(buf), "EORI #$%02X,CCR", i.src.imm); return buf;
        case Opcode::EORI_SR:  std::snprintf(buf, sizeof(buf), "EORI #$%04X,SR", i.src.imm); return buf;
        case Opcode::ADDA: std::snprintf(buf, sizeof(buf), "ADDA%s %s,A%u", sfx, fmt_ea(i.src).c_str(), i.reg); return buf;
        case Opcode::SUBA: std::snprintf(buf, sizeof(buf), "SUBA%s %s,A%u", sfx, fmt_ea(i.src).c_str(), i.reg); return buf;
        case Opcode::CMPA: std::snprintf(buf, sizeof(buf), "CMPA%s %s,A%u", sfx, fmt_ea(i.src).c_str(), i.reg); return buf;
        case Opcode::CMP:  std::snprintf(buf, sizeof(buf), "CMP%s %s,D%u", sfx, fmt_ea(i.src).c_str(), i.reg); return buf;
        case Opcode::CMPM: std::snprintf(buf, sizeof(buf), "CMPM%s (A%u)+,(A%u)+", sfx, i.imm8, i.reg); return buf;
        case Opcode::ADD:
        case Opcode::SUB:
        case Opcode::AND:
        case Opcode::OR: {
            const char* mn = (i.op == Opcode::ADD) ? "ADD" : (i.op == Opcode::SUB ? "SUB" : (i.op == Opcode::AND ? "AND" : "OR"));
            if (i.imm8) std::snprintf(buf, sizeof(buf), "%s%s D%u,%s", mn, sfx, i.reg, fmt_ea(i.dst).c_str());
            else std::snprintf(buf, sizeof(buf), "%s%s %s,D%u", mn, sfx, fmt_ea(i.src).c_str(), i.reg);
            return buf;
        }
        case Opcode::EOR: std::snprintf(buf, sizeof(buf), "EOR%s D%u,%s", sfx, i.reg, fmt_ea(i.dst).c_str()); return buf;
        case Opcode::MULU: std::snprintf(buf, sizeof(buf), "MULU %s,D%u", fmt_ea(i.src).c_str(), i.reg); return buf;
        case Opcode::MULS: std::snprintf(buf, sizeof(buf), "MULS %s,D%u", fmt_ea(i.src).c_str(), i.reg); return buf;
        case Opcode::DIVU: std::snprintf(buf, sizeof(buf), "DIVU %s,D%u", fmt_ea(i.src).c_str(), i.reg); return buf;
        case Opcode::DIVS: std::snprintf(buf, sizeof(buf), "DIVS %s,D%u", fmt_ea(i.src).c_str(), i.reg); return buf;
        case Opcode::CHK:  std::snprintf(buf, sizeof(buf), "CHK %s,D%u", fmt_ea(i.src).c_str(), i.reg); return buf;
        case Opcode::ADDX:
        case Opcode::SUBX:
        case Opcode::ABCD:
        case Opcode::SBCD: {
            const char* mn = (i.op == Opcode::ADDX) ? "ADDX" : (i.op == Opcode::SUBX ? "SUBX" : (i.op == Opcode::ABCD ? "ABCD" : "SBCD"));
            if (i.is_reg_op) std::snprintf(buf, sizeof(buf), "%s%s D%u,D%u", mn, sfx, i.imm8, i.reg);
            else std::snprintf(buf, sizeof(buf), "%s%s -(A%u),-(A%u)", mn, sfx, i.imm8, i.reg);
            return buf;
        }
        case Opcode::EXG: std::snprintf(buf, sizeof(buf), "EXG r%u,r%u (m=%02X)", i.reg, i.imm8, i.cc); return buf;
        case Opcode::BTST:
        case Opcode::BCHG:
        case Opcode::BCLR:
        case Opcode::BSET: {
            const char* mn = (i.op == Opcode::BTST) ? "BTST" : (i.op == Opcode::BCHG ? "BCHG" : (i.op == Opcode::BCLR ? "BCLR" : "BSET"));
            std::snprintf(buf, sizeof(buf), "%s %s,%s", mn, fmt_ea(i.src).c_str(), fmt_ea(i.dst).c_str());
            return buf;
        }
        case Opcode::ASL:
        case Opcode::ASR:
        case Opcode::LSL:
        case Opcode::LSR:
        case Opcode::ROL:
        case Opcode::ROR:
        case Opcode::ROXL:
        case Opcode::ROXR: {
            const char* mn = nullptr;
            switch (i.op) {
                case Opcode::ASL: mn = "ASL"; break; case Opcode::ASR: mn = "ASR"; break;
                case Opcode::LSL: mn = "LSL"; break; case Opcode::LSR: mn = "LSR"; break;
                case Opcode::ROL: mn = "ROL"; break; case Opcode::ROR: mn = "ROR"; break;
                case Opcode::ROXL: mn = "ROXL"; break; case Opcode::ROXR: mn = "ROXR"; break;
                default: mn = "?"; break;
            }
            if (i.is_mem_shift) std::snprintf(buf, sizeof(buf), "%s %s", mn, fmt_ea(i.dst).c_str());
            else if (i.is_reg_count) std::snprintf(buf, sizeof(buf), "%s%s D%u,D%u", mn, sfx, i.imm8, i.reg);
            else std::snprintf(buf, sizeof(buf), "%s%s #%u,D%u", mn, sfx, i.imm8, i.reg);
            return buf;
        }
    }
    return "?";
}

} // namespace sh::m68k
