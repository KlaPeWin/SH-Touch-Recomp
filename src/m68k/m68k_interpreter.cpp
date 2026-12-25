#include "m68k/m68k_interpreter.hpp"
#include "m68k/widescreen_hooks.hpp"

#include <climits>

namespace sh::m68k {

namespace {

uint32_t read_ea(M68kState& s, M68kBus& bus, const Ea& ea, Size sz, uint32_t* out_addr = nullptr) {
    if (ea.mode == EaMode::Dn) return s.d[ea.reg] & alu::size_mask(sz);
    if (ea.mode == EaMode::An) return s.a[ea.reg] & alu::size_mask(sz);
    if (ea.mode == EaMode::Imm) return ea.imm & alu::size_mask(sz);
    const uint32_t addr = alu::calc_ea_addr(s, ea, sz, true);
    if (out_addr) *out_addr = addr;
    return alu::read_sized(bus, addr, sz);
}

void write_ea(M68kState& s, M68kBus& bus, const Ea& ea, Size sz, uint32_t val) {
    if (ea.mode == EaMode::Dn) { alu::write_dn_sized(s, ea.reg, sz, val); return; }
    if (ea.mode == EaMode::An) { s.a[ea.reg] = (sz == Size::Word) ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(val))) : val; return; }
    const uint32_t addr = alu::calc_ea_addr(s, ea, sz, true);
    alu::write_sized(bus, addr, sz, val);
}

void write_rmw_ea(M68kState& s, M68kBus& bus, const Ea& ea, Size sz, uint32_t addr, uint32_t val) {
    if (ea.mode == EaMode::Dn) { alu::write_dn_sized(s, ea.reg, sz, val); return; }
    if (ea.mode == EaMode::An) { s.a[ea.reg] = val; return; }
    alu::write_sized(bus, addr, sz, val);
}

void push32(M68kState& s, M68kBus& bus, uint32_t v) {
    s.a[7] -= 4;
    bus.write32(s.a[7] & 0x00FFFFFFu, v);
}

uint16_t pop16(M68kState& s, M68kBus& bus) {
    const uint16_t v = bus.read16(s.a[7] & 0x00FFFFFFu);
    s.a[7] += 2;
    return v;
}

uint32_t pop32(M68kState& s, M68kBus& bus) {
    const uint32_t v = bus.read32(s.a[7] & 0x00FFFFFFu);
    s.a[7] += 4;
    return v;
}

} // namespace

int M68kInterpreter::execute_insn(M68kState& s, M68kBus& bus, const M68kInsn& i) {
    const uint32_t next_pc = (i.pc + i.length) & 0x00FFFFFFu;
    s.pc = next_pc;
    int cyc = 4;

    switch (i.op) {
        case Opcode::NOP: cyc = 4; break;
        case Opcode::RESET: cyc = 132; break;
        case Opcode::ILLEGAL:
            s.raise_exception(bus, 4, i.pc);
            cyc = 34;
            break;
        case Opcode::LINE_A:
            s.raise_exception(bus, 10, i.pc);
            cyc = 34;
            break;
        case Opcode::LINE_F:
            s.raise_exception(bus, 11, i.pc);
            cyc = 34;
            break;
        case Opcode::TRAP:
            s.raise_exception(bus, static_cast<uint8_t>(32 + i.imm8), next_pc);
            cyc = 34;
            break;
        case Opcode::TRAPV:
            if (s.flag_v()) { s.raise_exception(bus, 7, next_pc); cyc = 34; }
            else cyc = 4;
            break;
        case Opcode::STOP:
            if (!s.supervisor()) { s.raise_exception(bus, 8, i.pc); cyc = 34; }
            else {
                s.set_sr(static_cast<uint16_t>(i.src.imm));
                s.stopped = true;
                cyc = 4;
            }
            break;
        case Opcode::RTE:
            if (!s.supervisor()) { s.raise_exception(bus, 8, i.pc); cyc = 34; }
            else {
                const uint16_t new_sr = pop16(s, bus);
                const uint32_t new_pc = pop32(s, bus) & 0x00FFFFFFu;
                s.set_sr(new_sr);
                s.pc = new_pc;
                cyc = 20;
            }
            break;
        case Opcode::RTS:
            s.pc = pop32(s, bus) & 0x00FFFFFFu;
            cyc = 16;
            break;
        case Opcode::RTR: {
            const uint16_t ccr = pop16(s, bus);
            s.set_ccr(static_cast<uint8_t>(ccr));
            s.pc = pop32(s, bus) & 0x00FFFFFFu;
            cyc = 20;
            break;
        }
        case Opcode::BRA:
            s.pc = i.target;
            cyc = 10;
            break;
        case Opcode::BSR:
            push32(s, bus, next_pc);
            s.pc = i.target;
            cyc = 18;
            break;
        case Opcode::BCC:
            if (s.eval_cond(i.cc)) { s.pc = i.target; cyc = 10; }
            else cyc = 8;
            break;
        case Opcode::DBCC:
            if (!s.eval_cond(i.cc)) {
                const uint16_t cnt = static_cast<uint16_t>((s.d[i.reg] - 1u) & 0xFFFFu);
                s.d[i.reg] = (s.d[i.reg] & 0xFFFF0000u) | cnt;
                if (cnt != 0xFFFFu) {
                    s.pc = i.target;
                    cyc = 10;
                } else {
                    cyc = 14;
                }
            } else {
                cyc = 12;
            }
            break;
        case Opcode::SCC: {
            const uint8_t v = s.eval_cond(i.cc) ? 0xFFu : 0x00u;
            write_ea(s, bus, i.dst, Size::Byte, v);
            cyc = (i.dst.mode == EaMode::Dn) ? (v ? 6 : 4) : 8;
            break;
        }
        case Opcode::JMP:
            s.pc = alu::calc_ea_addr(s, i.dst, Size::Long, false);
            cyc = 8;
            break;
        case Opcode::JSR: {
            const uint32_t target = alu::calc_ea_addr(s, i.dst, Size::Long, false);
            push32(s, bus, next_pc);
            s.pc = target;
            cyc = 16;
            break;
        }
        case Opcode::LEA:
            s.a[i.reg] = alu::calc_ea_addr(s, i.dst, Size::Long, false);
            cyc = 8;
            break;
        case Opcode::PEA: {
            const uint32_t addr = alu::calc_ea_addr(s, i.dst, Size::Long, false);
            push32(s, bus, addr);
            cyc = 12;
            break;
        }
        case Opcode::LINK: {
            push32(s, bus, (i.reg == 7) ? (s.a[7] - 4u) : s.a[i.reg]);
            s.a[i.reg] = s.a[7];
            s.a[7] += static_cast<uint32_t>(static_cast<int32_t>(i.src.imm));
            cyc = 16;
            break;
        }
        case Opcode::UNLK:
            s.a[7] = s.a[i.reg];
            s.a[i.reg] = pop32(s, bus);
            cyc = 12;
            break;
        case Opcode::MOVE: {
            const uint32_t v = read_ea(s, bus, i.src, i.size);
            write_ea(s, bus, i.dst, i.size, v);
            alu::set_logic(s, v, i.size);
            cyc = (i.size == Size::Long) ? 12 : 8;
            break;
        }
        case Opcode::MOVEA: {
            const uint32_t v = read_ea(s, bus, i.src, i.size);
            s.a[i.dst.reg] = (i.size == Size::Word)
                ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(v)))
                : v;
            cyc = 8;
            break;
        }
        case Opcode::MOVEQ:
            s.d[i.reg] = i.src.imm;
            alu::set_logic(s, i.src.imm, Size::Long);
            cyc = 4;
            break;
        case Opcode::MOVE_FROM_SR:
            write_ea(s, bus, i.dst, Size::Word, s.sr);
            cyc = 8;
            break;
        case Opcode::MOVE_TO_CCR: {
            const uint32_t v = read_ea(s, bus, i.src, Size::Word);
            s.set_ccr(static_cast<uint8_t>(v & 0xFFu));
            cyc = 12;
            break;
        }
        case Opcode::MOVE_TO_SR:
            if (!s.supervisor()) { s.raise_exception(bus, 8, i.pc); cyc = 34; }
            else {
                const uint32_t v = read_ea(s, bus, i.src, Size::Word);
                s.set_sr(static_cast<uint16_t>(v));
                cyc = 12;
            }
            break;
        case Opcode::MOVE_TO_USP:
            if (!s.supervisor()) { s.raise_exception(bus, 8, i.pc); cyc = 34; }
            else { s.usp = s.a[i.reg]; cyc = 4; }
            break;
        case Opcode::MOVE_FROM_USP:
            if (!s.supervisor()) { s.raise_exception(bus, 8, i.pc); cyc = 34; }
            else { s.a[i.reg] = s.usp; cyc = 4; }
            break;
        case Opcode::MOVEM_TO_MEM: {
            const uint32_t step = static_cast<uint32_t>(i.size);
            if (i.dst.mode == EaMode::PreDec) {
                uint32_t addr = s.a[i.dst.reg];
                // On 68000, predecrement writes A7..A0 then D7..D0 with bit 0 = A7, bit 15 = D0
                for (int b = 0; b < 16; ++b) {
                    if (i.mask & (1u << b)) {
                        addr -= step;
                        const int ridx = 15 - b;
                        const uint32_t val = (ridx < 8) ? s.d[ridx] : s.a[ridx - 8];
                        alu::write_sized(bus, addr, i.size, val);
                        cyc += (i.size == Size::Long) ? 8 : 4;
                    }
                }
                s.a[i.dst.reg] = addr;
            } else {
                uint32_t addr = alu::calc_ea_addr(s, i.dst, i.size, false);
                for (int b = 0; b < 16; ++b) {
                    if (i.mask & (1u << b)) {
                        const uint32_t val = (b < 8) ? s.d[b] : s.a[b - 8];
                        alu::write_sized(bus, addr, i.size, val);
                        addr += step;
                        cyc += (i.size == Size::Long) ? 8 : 4;
                    }
                }
            }
            cyc += 8;
            break;
        }
        case Opcode::MOVEM_TO_REG: {
            const uint32_t step = static_cast<uint32_t>(i.size);
            uint32_t addr = alu::calc_ea_addr(s, i.dst, i.size, false);
            for (int b = 0; b < 16; ++b) {
                if (i.mask & (1u << b)) {
                    uint32_t val = alu::read_sized(bus, addr, i.size);
                    if (i.size == Size::Word) {
                        val = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(val)));
                    }
                    if (b < 8) s.d[b] = val;
                    else s.a[b - 8] = val;
                    addr += step;
                    cyc += (i.size == Size::Long) ? 8 : 4;
                }
            }
            if (i.dst.mode == EaMode::PostInc) s.a[i.dst.reg] = addr;
            cyc += 12;
            break;
        }
        case Opcode::MOVEP: {
            uint32_t addr = (s.a[i.dst.reg] + static_cast<uint32_t>(i.dst.disp)) & 0x00FFFFFFu;
            if (i.imm8) {
                // Reg to mem
                if (i.size == Size::Word) {
                    bus.write8(addr, static_cast<uint8_t>(s.d[i.reg] >> 8));
                    bus.write8((addr + 2) & 0x00FFFFFFu, static_cast<uint8_t>(s.d[i.reg]));
                    cyc = 16;
                } else {
                    bus.write8(addr, static_cast<uint8_t>(s.d[i.reg] >> 24));
                    bus.write8((addr + 2) & 0x00FFFFFFu, static_cast<uint8_t>(s.d[i.reg] >> 16));
                    bus.write8((addr + 4) & 0x00FFFFFFu, static_cast<uint8_t>(s.d[i.reg] >> 8));
                    bus.write8((addr + 6) & 0x00FFFFFFu, static_cast<uint8_t>(s.d[i.reg]));
                    cyc = 24;
                }
            } else {
                // Mem to reg
                if (i.size == Size::Word) {
                    const uint32_t v = (static_cast<uint32_t>(bus.read8(addr)) << 8) |
                                       bus.read8((addr + 2) & 0x00FFFFFFu);
                    alu::write_dn_sized(s, i.reg, Size::Word, v);
                    cyc = 16;
                } else {
                    const uint32_t v = (static_cast<uint32_t>(bus.read8(addr)) << 24) |
                                       (static_cast<uint32_t>(bus.read8((addr + 2) & 0x00FFFFFFu)) << 16) |
                                       (static_cast<uint32_t>(bus.read8((addr + 4) & 0x00FFFFFFu)) << 8) |
                                       bus.read8((addr + 6) & 0x00FFFFFFu);
                    s.d[i.reg] = v;
                    cyc = 24;
                }
            }
            break;
        }
        case Opcode::SWAP: {
            const uint32_t v = (s.d[i.reg] >> 16) | (s.d[i.reg] << 16);
            s.d[i.reg] = v;
            alu::set_logic(s, v, Size::Long);
            cyc = 4;
            break;
        }
        case Opcode::EXT:
            if (i.size == Size::Word) {
                const uint32_t v = static_cast<uint32_t>(static_cast<int16_t>(static_cast<int8_t>(s.d[i.reg])));
                alu::write_dn_sized(s, i.reg, Size::Word, v);
                alu::set_logic(s, v, Size::Word);
            } else {
                const uint32_t v = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(s.d[i.reg])));
                s.d[i.reg] = v;
                alu::set_logic(s, v, Size::Long);
            }
            cyc = 4;
            break;
        case Opcode::EXG: {
            if (i.cc == 0x08u) std::swap(s.d[i.reg], s.d[i.imm8]);
            else if (i.cc == 0x09u) std::swap(s.a[i.reg], s.a[i.imm8]);
            else std::swap(s.d[i.reg], s.a[i.imm8]);
            cyc = 6;
            break;
        }
        case Opcode::CLR:
            write_ea(s, bus, i.dst, i.size, 0);
            s.set_flag(kFlagN, false);
            s.set_flag(kFlagZ, true);
            s.set_flag(kFlagV, false);
            s.set_flag(kFlagC, false);
            cyc = (i.dst.mode == EaMode::Dn) ? 4 : 12;
            break;
        case Opcode::NEG: {
            uint32_t addr = 0;
            const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
            const uint32_t r = alu::do_sub(s, v, 0, i.size, true);
            write_rmw_ea(s, bus, i.dst, i.size, addr, r);
            cyc = (i.dst.mode == EaMode::Dn) ? 4 : 12;
            break;
        }
        case Opcode::NEGX: {
            uint32_t addr = 0;
            const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
            const uint32_t r = alu::do_negx(s, v, i.size);
            write_rmw_ea(s, bus, i.dst, i.size, addr, r);
            cyc = (i.dst.mode == EaMode::Dn) ? 4 : 12;
            break;
        }
        case Opcode::NOT: {
            uint32_t addr = 0;
            const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
            const uint32_t r = (~v) & alu::size_mask(i.size);
            write_rmw_ea(s, bus, i.dst, i.size, addr, r);
            alu::set_logic(s, r, i.size);
            cyc = (i.dst.mode == EaMode::Dn) ? 4 : 12;
            break;
        }
        case Opcode::TST: {
            const uint32_t v = read_ea(s, bus, i.dst, i.size);
            alu::set_logic(s, v, i.size);
            cyc = (i.dst.mode == EaMode::Dn) ? 4 : 8;
            break;
        }
        case Opcode::TAS: {
            uint32_t addr = 0;
            const uint32_t v = read_ea(s, bus, i.dst, Size::Byte, &addr);
            alu::set_logic(s, v, Size::Byte);
            write_rmw_ea(s, bus, i.dst, Size::Byte, addr, v | 0x80u);
            cyc = (i.dst.mode == EaMode::Dn) ? 4 : 14;
            break;
        }
        case Opcode::NBCD: {
            uint32_t addr = 0;
            const uint8_t v = static_cast<uint8_t>(read_ea(s, bus, i.dst, Size::Byte, &addr));
            const uint8_t r = alu::do_sbcd(s, v, 0);
            write_rmw_ea(s, bus, i.dst, Size::Byte, addr, r);
            cyc = (i.dst.mode == EaMode::Dn) ? 6 : 12;
            break;
        }
        case Opcode::ADDQ:
        case Opcode::SUBQ: {
            const bool is_sub = (i.op == Opcode::SUBQ);
            if (i.dst.mode == EaMode::An) {
                // ADDQ/SUBQ to An never affects flags and is always 32-bit!
                if (is_sub) s.a[i.dst.reg] -= i.imm8;
                else s.a[i.dst.reg] += i.imm8;
                cyc = 8;
            } else {
                uint32_t addr = 0;
                const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
                const uint32_t r = is_sub ? alu::do_sub(s, i.imm8, v, i.size) : alu::do_add(s, i.imm8, v, i.size);
                write_rmw_ea(s, bus, i.dst, i.size, addr, r);
                cyc = (i.dst.mode == EaMode::Dn) ? 4 : 12;
            }
            break;
        }
        case Opcode::ADDI: {
            uint32_t addr = 0;
            const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
            const uint32_t r = alu::do_add(s, i.src.imm, v, i.size);
            write_rmw_ea(s, bus, i.dst, i.size, addr, r);
            cyc = 8;
            break;
        }
        case Opcode::SUBI: {
            uint32_t addr = 0;
            const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
            const uint32_t r = alu::do_sub(s, i.src.imm, v, i.size);
            write_rmw_ea(s, bus, i.dst, i.size, addr, r);
            cyc = 8;
            break;
        }
        case Opcode::CMPI: {
            const uint32_t v = read_ea(s, bus, i.dst, i.size);
            uint32_t sv = i.src.imm;
            if (s.widescreen_margin_px > 0 && i.size == Size::Word &&
                i.src.mode == EaMode::Imm && i.dst.mode == EaMode::Dn && i.dst.reg == 0) {
                sv = widescreen::adjust_cull_bound(i.pc, static_cast<uint16_t>(sv), s.widescreen_margin_px);
            }
            (void)alu::do_sub(s, sv, v, i.size, false);
            cyc = 8;
            break;
        }
        case Opcode::ANDI: {
            uint32_t addr = 0;
            const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
            const uint32_t r = v & i.src.imm;
            write_rmw_ea(s, bus, i.dst, i.size, addr, r);
            alu::set_logic(s, r, i.size);
            cyc = 8;
            break;
        }
        case Opcode::ORI: {
            uint32_t addr = 0;
            const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
            const uint32_t r = v | i.src.imm;
            write_rmw_ea(s, bus, i.dst, i.size, addr, r);
            alu::set_logic(s, r, i.size);
            cyc = 8;
            break;
        }
        case Opcode::EORI: {
            uint32_t addr = 0;
            const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
            const uint32_t r = v ^ i.src.imm;
            write_rmw_ea(s, bus, i.dst, i.size, addr, r);
            alu::set_logic(s, r, i.size);
            cyc = 8;
            break;
        }
        case Opcode::ANDI_CCR: s.set_ccr(static_cast<uint8_t>(s.ccr() & i.src.imm)); cyc = 20; break;
        case Opcode::ORI_CCR:  s.set_ccr(static_cast<uint8_t>(s.ccr() | i.src.imm)); cyc = 20; break;
        case Opcode::EORI_CCR: s.set_ccr(static_cast<uint8_t>(s.ccr() ^ i.src.imm)); cyc = 20; break;
        case Opcode::ANDI_SR:
            if (!s.supervisor()) { s.raise_exception(bus, 8, i.pc); cyc = 34; }
            else { s.set_sr(static_cast<uint16_t>(s.sr & i.src.imm)); cyc = 20; }
            break;
        case Opcode::ORI_SR:
            if (!s.supervisor()) { s.raise_exception(bus, 8, i.pc); cyc = 34; }
            else { s.set_sr(static_cast<uint16_t>(s.sr | i.src.imm)); cyc = 20; }
            break;
        case Opcode::EORI_SR:
            if (!s.supervisor()) { s.raise_exception(bus, 8, i.pc); cyc = 34; }
            else { s.set_sr(static_cast<uint16_t>(s.sr ^ i.src.imm)); cyc = 20; }
            break;
        case Opcode::ADDA: {
            const uint32_t v = read_ea(s, bus, i.src, i.size);
            s.a[i.reg] += (i.size == Size::Word) ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(v))) : v;
            cyc = 8;
            break;
        }
        case Opcode::SUBA: {
            const uint32_t v = read_ea(s, bus, i.src, i.size);
            s.a[i.reg] -= (i.size == Size::Word) ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(v))) : v;
            cyc = 8;
            break;
        }
        case Opcode::CMPA: {
            const uint32_t v = read_ea(s, bus, i.src, i.size);
            const uint32_t sxv = (i.size == Size::Word) ? static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(v))) : v;
            (void)alu::do_sub(s, sxv, s.a[i.reg], Size::Long, false);
            cyc = 8;
            break;
        }
        case Opcode::CMP: {
            uint32_t v = read_ea(s, bus, i.src, i.size);
            if (s.widescreen_margin_px > 0 && i.size == Size::Word &&
                i.src.mode == EaMode::Imm && i.dst.mode == EaMode::Dn && i.dst.reg == 0) {
                v = widescreen::adjust_cull_bound(i.pc, static_cast<uint16_t>(v), s.widescreen_margin_px);
            }
            (void)alu::do_sub(s, v, s.d[i.reg], i.size, false);
            cyc = 6;
            break;
        }
        case Opcode::CMPM: {
            const uint32_t step_s = (i.size == Size::Byte && i.imm8 == 7) ? 2u : static_cast<uint32_t>(i.size);
            const uint32_t step_d = (i.size == Size::Byte && i.reg == 7) ? 2u : static_cast<uint32_t>(i.size);
            const uint32_t sv = alu::read_sized(bus, s.a[i.imm8], i.size); s.a[i.imm8] += step_s;
            const uint32_t dv = alu::read_sized(bus, s.a[i.reg], i.size);  s.a[i.reg] += step_d;
            (void)alu::do_sub(s, sv, dv, i.size, false);
            cyc = 12;
            break;
        }
        case Opcode::ADD:
            if (i.imm8) {
                uint32_t addr = 0;
                const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
                const uint32_t r = alu::do_add(s, s.d[i.reg], v, i.size);
                write_rmw_ea(s, bus, i.dst, i.size, addr, r);
                cyc = 12;
            } else {
                const uint32_t v = read_ea(s, bus, i.src, i.size);
                const uint32_t r = alu::do_add(s, v, s.d[i.reg], i.size);
                alu::write_dn_sized(s, i.reg, i.size, r);
                cyc = 6;
            }
            break;
        case Opcode::SUB:
            if (i.imm8) {
                uint32_t addr = 0;
                const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
                const uint32_t r = alu::do_sub(s, s.d[i.reg], v, i.size);
                write_rmw_ea(s, bus, i.dst, i.size, addr, r);
                cyc = 12;
            } else {
                const uint32_t v = read_ea(s, bus, i.src, i.size);
                const uint32_t r = alu::do_sub(s, v, s.d[i.reg], i.size);
                alu::write_dn_sized(s, i.reg, i.size, r);
                cyc = 6;
            }
            break;
        case Opcode::AND:
            if (i.imm8) {
                uint32_t addr = 0;
                const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
                const uint32_t r = v & s.d[i.reg];
                write_rmw_ea(s, bus, i.dst, i.size, addr, r);
                alu::set_logic(s, r, i.size);
                cyc = 12;
            } else {
                const uint32_t v = read_ea(s, bus, i.src, i.size);
                const uint32_t r = s.d[i.reg] & v;
                alu::write_dn_sized(s, i.reg, i.size, r);
                alu::set_logic(s, r, i.size);
                cyc = 6;
            }
            break;
        case Opcode::OR:
            if (i.imm8) {
                uint32_t addr = 0;
                const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
                const uint32_t r = v | s.d[i.reg];
                write_rmw_ea(s, bus, i.dst, i.size, addr, r);
                alu::set_logic(s, r, i.size);
                cyc = 12;
            } else {
                const uint32_t v = read_ea(s, bus, i.src, i.size);
                const uint32_t r = s.d[i.reg] | v;
                alu::write_dn_sized(s, i.reg, i.size, r);
                alu::set_logic(s, r, i.size);
                cyc = 6;
            }
            break;
        case Opcode::EOR: {
            uint32_t addr = 0;
            const uint32_t v = read_ea(s, bus, i.dst, i.size, &addr);
            const uint32_t r = v ^ s.d[i.reg];
            write_rmw_ea(s, bus, i.dst, i.size, addr, r);
            alu::set_logic(s, r, i.size);
            cyc = (i.dst.mode == EaMode::Dn) ? 4 : 12;
            break;
        }
        case Opcode::ADDX:
        case Opcode::SUBX: {
            const bool is_sub = (i.op == Opcode::SUBX);
            if (i.is_reg_op) {
                const uint32_t r = is_sub
                    ? alu::do_subx(s, s.d[i.imm8], s.d[i.reg], i.size)
                    : alu::do_addx(s, s.d[i.imm8], s.d[i.reg], i.size);
                alu::write_dn_sized(s, i.reg, i.size, r);
                cyc = 4;
            } else {
                const uint32_t step_s = (i.size == Size::Byte && i.imm8 == 7) ? 2u : static_cast<uint32_t>(i.size);
                const uint32_t step_d = (i.size == Size::Byte && i.reg == 7) ? 2u : static_cast<uint32_t>(i.size);
                s.a[i.imm8] -= step_s;
                const uint32_t sv = alu::read_sized(bus, s.a[i.imm8], i.size);
                s.a[i.reg] -= step_d;
                const uint32_t dv = alu::read_sized(bus, s.a[i.reg], i.size);
                const uint32_t r = is_sub ? alu::do_subx(s, sv, dv, i.size) : alu::do_addx(s, sv, dv, i.size);
                alu::write_sized(bus, s.a[i.reg], i.size, r);
                cyc = 18;
            }
            break;
        }
        case Opcode::ABCD:
        case Opcode::SBCD: {
            const bool is_sub = (i.op == Opcode::SBCD);
            if (i.is_reg_op) {
                const uint8_t r = is_sub
                    ? alu::do_sbcd(s, static_cast<uint8_t>(s.d[i.imm8]), static_cast<uint8_t>(s.d[i.reg]))
                    : alu::do_abcd(s, static_cast<uint8_t>(s.d[i.imm8]), static_cast<uint8_t>(s.d[i.reg]));
                alu::write_dn_sized(s, i.reg, Size::Byte, r);
                cyc = 6;
            } else {
                const uint32_t step_s = (i.imm8 == 7) ? 2u : 1u;
                const uint32_t step_d = (i.reg == 7) ? 2u : 1u;
                s.a[i.imm8] -= step_s;
                const uint8_t sv = bus.read8(s.a[i.imm8] & 0x00FFFFFFu);
                s.a[i.reg] -= step_d;
                const uint8_t dv = bus.read8(s.a[i.reg] & 0x00FFFFFFu);
                const uint8_t r = is_sub ? alu::do_sbcd(s, sv, dv) : alu::do_abcd(s, sv, dv);
                bus.write8(s.a[i.reg] & 0x00FFFFFFu, r);
                cyc = 18;
            }
            break;
        }
        case Opcode::MULU: {
            const uint16_t v = static_cast<uint16_t>(read_ea(s, bus, i.src, Size::Word));
            s.d[i.reg] = alu::do_mulu(s, v, static_cast<uint16_t>(s.d[i.reg]));
            cyc = 54;
            break;
        }
        case Opcode::MULS: {
            const uint16_t v = static_cast<uint16_t>(read_ea(s, bus, i.src, Size::Word));
            s.d[i.reg] = alu::do_muls(s, v, static_cast<uint16_t>(s.d[i.reg]));
            cyc = 54;
            break;
        }
        case Opcode::DIVU: {
            const uint16_t v = static_cast<uint16_t>(read_ea(s, bus, i.src, Size::Word));
            alu::do_divu(s, bus, v, s.d[i.reg], next_pc);
            cyc = 100;
            break;
        }
        case Opcode::DIVS: {
            const uint16_t v = static_cast<uint16_t>(read_ea(s, bus, i.src, Size::Word));
            alu::do_divs(s, bus, v, s.d[i.reg], next_pc);
            cyc = 120;
            break;
        }
        case Opcode::CHK: {
            const int16_t bound = static_cast<int16_t>(read_ea(s, bus, i.src, Size::Word));
            const int16_t val = static_cast<int16_t>(s.d[i.reg]);
            if (val < 0) {
                s.set_flag(kFlagN, true);
                s.raise_exception(bus, 6, next_pc);
                cyc = 40;
            } else if (val > bound) {
                s.set_flag(kFlagN, false);
                s.raise_exception(bus, 6, next_pc);
                cyc = 40;
            } else {
                cyc = 10;
            }
            break;
        }
        case Opcode::BTST:
        case Opcode::BCHG:
        case Opcode::BCLR:
        case Opcode::BSET: {
            const uint32_t raw_bit = (i.src.mode == EaMode::Imm) ? i.src.imm : s.d[i.src.reg];
            const bool is_reg = (i.dst.mode == EaMode::Dn);
            const uint32_t bit = is_reg ? (raw_bit & 31u) : (raw_bit & 7u);
            const uint32_t mask = 1u << bit;
            uint32_t addr = 0;
            const uint32_t v = read_ea(s, bus, i.dst, is_reg ? Size::Long : Size::Byte, &addr);
            s.set_flag(kFlagZ, (v & mask) == 0);
            if (i.op == Opcode::BCHG) write_rmw_ea(s, bus, i.dst, is_reg ? Size::Long : Size::Byte, addr, v ^ mask);
            else if (i.op == Opcode::BCLR) write_rmw_ea(s, bus, i.dst, is_reg ? Size::Long : Size::Byte, addr, v & ~mask);
            else if (i.op == Opcode::BSET) write_rmw_ea(s, bus, i.dst, is_reg ? Size::Long : Size::Byte, addr, v | mask);
            cyc = is_reg ? 6 : 8;
            break;
        }
        case Opcode::ASL:
        case Opcode::ASR:
        case Opcode::LSL:
        case Opcode::LSR:
        case Opcode::ROL:
        case Opcode::ROR:
        case Opcode::ROXL:
        case Opcode::ROXR: {
            if (i.is_mem_shift) {
                uint32_t addr = 0;
                const uint32_t v = read_ea(s, bus, i.dst, Size::Word, &addr);
                const uint32_t r = alu::do_shift(s, i.op, v, 1, Size::Word);
                write_rmw_ea(s, bus, i.dst, Size::Word, addr, r);
                cyc = 12;
            } else {
                const uint32_t cnt = i.is_reg_count ? (s.d[i.imm8] & 63u) : i.imm8;
                const uint32_t r = alu::do_shift(s, i.op, s.d[i.reg], cnt, i.size);
                alu::write_dn_sized(s, i.reg, i.size, r);
                cyc = 6 + static_cast<int>(cnt * 2);
            }
            break;
        }
    }

    s.cycles += cyc;
    return cyc;
}

int M68kInterpreter::step(M68kState& s, M68kBus& bus) {
    if (s.halted) {
        s.cycles += 4;
        return 4;
    }
    if (s.check_interrupts(bus)) {
        return 44;
    }
    if (s.stopped) {
        s.cycles += 4;
        return 4;
    }
    if (s.widescreen_margin_px > 0) {
        const uint32_t pc = s.pc & 0x00FFFFFFu;
        if (pc == 0x14AB6u && widescreen::handle_hw_sprite_x_cull(s, bus)) {
            return 40;
        }
        if (pc == 0x14E2Eu) {
            widescreen::mask_special_sprite_x(s);
        }
    }
    const M68kInsn insn = M68kDecoder::decode(bus, s.pc);
    return execute_insn(s, bus, insn);
}

void M68kInterpreter::run_cycles(M68kState& s, M68kBus& bus, int32_t budget) {
    const int64_t end = s.cycles + budget;
    while (s.cycles < end && !s.halted) {
        step(s, bus);
    }
}

} // namespace sh::m68k
