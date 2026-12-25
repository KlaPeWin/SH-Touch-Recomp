#include "recompiler/cpp_emitter.hpp"
#include "m68k/widescreen_hooks.hpp"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace sh::recomp {

namespace {

std::string hex(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "0x%Xu", v);
    return b;
}

std::string hex_lbl(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof(b), "L_%06X", v);
    return b;
}

const char* sz_enum(m68k::Size sz) {
    switch (sz) {
        case m68k::Size::Byte: return "Size::Byte";
        case m68k::Size::Word: return "Size::Word";
        case m68k::Size::Long: return "Size::Long";
        default: return "Size::None";
    }
}

const char* op_enum(m68k::Opcode op) {
    switch (op) {
        case m68k::Opcode::ASL: return "Opcode::ASL";
        case m68k::Opcode::ASR: return "Opcode::ASR";
        case m68k::Opcode::LSL: return "Opcode::LSL";
        case m68k::Opcode::LSR: return "Opcode::LSR";
        case m68k::Opcode::ROL: return "Opcode::ROL";
        case m68k::Opcode::ROR: return "Opcode::ROR";
        case m68k::Opcode::ROXL: return "Opcode::ROXL";
        case m68k::Opcode::ROXR: return "Opcode::ROXR";
        default: return "Opcode::LSL";
    }
}

std::string mask_expr(m68k::Size sz) {
    return sz == m68k::Size::Byte ? "0xFFu" : (sz == m68k::Size::Word ? "0xFFFFu" : "0xFFFFFFFFu");
}

std::string read_bus_expr(const std::string& addr, m68k::Size sz) {
    if (sz == m68k::Size::Byte) return "bus.read8((" + addr + ") & 0x00FFFFFFu)";
    if (sz == m68k::Size::Word) return "bus.read16((" + addr + ") & 0x00FFFFFFu)";
    return "bus.read32((" + addr + ") & 0x00FFFFFFu)";
}

std::string write_bus_stmt(const std::string& addr, m68k::Size sz, const std::string& val) {
    if (sz == m68k::Size::Byte) return "bus.write8((" + addr + ") & 0x00FFFFFFu, static_cast<uint8_t>(" + val + "));";
    if (sz == m68k::Size::Word) return "bus.write16((" + addr + ") & 0x00FFFFFFu, static_cast<uint16_t>(" + val + "));";
    return "bus.write32((" + addr + ") & 0x00FFFFFFu, " + val + ");";
}

// Emits a C++ expression computing EA address (with optional PreDec/PostInc side effects stored into tmp addr_var)
std::string emit_ea_addr(std::ostream& os, const m68k::Ea& ea, m68k::Size sz, bool side_fx, const std::string& var) {
    const uint32_t step = (sz == m68k::Size::Byte && ea.reg == 7) ? 2u : static_cast<uint32_t>(sz);
    switch (ea.mode) {
        case m68k::EaMode::Ind:
            os << "uint32_t " << var << " = s.a[" << int(ea.reg) << "] & 0x00FFFFFFu;\n";
            break;
        case m68k::EaMode::PostInc:
            os << "uint32_t " << var << " = s.a[" << int(ea.reg) << "] & 0x00FFFFFFu;\n";
            if (side_fx) os << "s.a[" << int(ea.reg) << "] += " << step << "u;\n";
            break;
        case m68k::EaMode::PreDec:
            if (side_fx) os << "s.a[" << int(ea.reg) << "] -= " << step << "u;\n";
            os << "uint32_t " << var << " = s.a[" << int(ea.reg) << "] & 0x00FFFFFFu;\n";
            break;
        case m68k::EaMode::Disp:
            os << "uint32_t " << var << " = (s.a[" << int(ea.reg) << "] + " << hex(static_cast<uint32_t>(ea.disp)) << ") & 0x00FFFFFFu;\n";
            break;
        case m68k::EaMode::Index: {
            const std::string idx = ea.idx_is_addr ? ("s.a[" + std::to_string(ea.idx_reg) + "]") : ("s.d[" + std::to_string(ea.idx_reg) + "]");
            const std::string sx_idx = ea.idx_long ? ("static_cast<int32_t>(" + idx + ")") : ("static_cast<int32_t>(static_cast<int16_t>(" + idx + "))");
            os << "uint32_t " << var << " = (s.a[" << int(ea.reg) << "] + static_cast<uint32_t>(" << sx_idx << ") + " << hex(static_cast<uint32_t>(ea.disp)) << ") & 0x00FFFFFFu;\n";
            break;
        }
        case m68k::EaMode::AbsW:
        case m68k::EaMode::AbsL:
        case m68k::EaMode::PcDisp:
            os << "uint32_t " << var << " = " << hex(ea.imm & 0x00FFFFFFu) << ";\n";
            break;
        case m68k::EaMode::PcIndex: {
            const std::string idx = ea.idx_is_addr ? ("s.a[" + std::to_string(ea.idx_reg) + "]") : ("s.d[" + std::to_string(ea.idx_reg) + "]");
            const std::string sx_idx = ea.idx_long ? ("static_cast<int32_t>(" + idx + ")") : ("static_cast<int32_t>(static_cast<int16_t>(" + idx + "))");
            os << "uint32_t " << var << " = (" << hex(ea.ext_pc) << " + static_cast<uint32_t>(" << sx_idx << ") + " << hex(static_cast<uint32_t>(ea.disp)) << ") & 0x00FFFFFFu;\n";
            break;
        }
        default:
            os << "uint32_t " << var << " = 0;\n";
            break;
    }
    return var;
}

std::string emit_read_ea(std::ostream& os, const m68k::Ea& ea, m68k::Size sz, const std::string& val_var, const std::string* save_addr = nullptr) {
    if (ea.mode == m68k::EaMode::Dn) {
        os << "uint32_t " << val_var << " = s.d[" << int(ea.reg) << "] & " << mask_expr(sz) << ";\n";
    } else if (ea.mode == m68k::EaMode::An) {
        os << "uint32_t " << val_var << " = s.a[" << int(ea.reg) << "] & " << mask_expr(sz) << ";\n";
    } else if (ea.mode == m68k::EaMode::Imm) {
        const uint32_t m = sz == m68k::Size::Byte ? 0xFFu : (sz == m68k::Size::Word ? 0xFFFFu : 0xFFFFFFFFu);
        os << "uint32_t " << val_var << " = " << hex(ea.imm & m) << ";\n";
    } else {
        const std::string avar = save_addr ? *save_addr : (val_var + "_a");
        emit_ea_addr(os, ea, sz, true, avar);
        os << "uint32_t " << val_var << " = " << read_bus_expr(avar, sz) << ";\n";
    }
    return val_var;
}

void emit_write_ea(std::ostream& os, const m68k::Ea& ea, m68k::Size sz, const std::string& val) {
    if (ea.mode == m68k::EaMode::Dn) {
        if (sz == m68k::Size::Byte) os << "s.d[" << int(ea.reg) << "] = (s.d[" << int(ea.reg) << "] & 0xFFFFFF00u) | ((" << val << ") & 0xFFu);\n";
        else if (sz == m68k::Size::Word) os << "s.d[" << int(ea.reg) << "] = (s.d[" << int(ea.reg) << "] & 0xFFFF0000u) | ((" << val << ") & 0xFFFFu);\n";
        else os << "s.d[" << int(ea.reg) << "] = " << val << ";\n";
    } else if (ea.mode == m68k::EaMode::An) {
        if (sz == m68k::Size::Word) os << "s.a[" << int(ea.reg) << "] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(" << val << ")));\n";
        else os << "s.a[" << int(ea.reg) << "] = " << val << ";\n";
    } else {
        emit_ea_addr(os, ea, sz, true, "wa");
        os << write_bus_stmt("wa", sz, val) << "\n";
    }
}

void emit_write_rmw(std::ostream& os, const m68k::Ea& ea, m68k::Size sz, const std::string& addr_var, const std::string& val) {
    if (ea.mode == m68k::EaMode::Dn) {
        emit_write_ea(os, ea, sz, val);
    } else if (ea.mode == m68k::EaMode::An) {
        os << "s.a[" << int(ea.reg) << "] = " << val << ";\n";
    } else {
        os << write_bus_stmt(addr_var, sz, val) << "\n";
    }
}

void emit_write_dn(std::ostream& os, uint8_t reg, m68k::Size sz, const std::string& val) {
    if (sz == m68k::Size::Byte) os << "s.d[" << int(reg) << "] = (s.d[" << int(reg) << "] & 0xFFFFFF00u) | ((" << val << ") & 0xFFu);\n";
    else if (sz == m68k::Size::Word) os << "s.d[" << int(reg) << "] = (s.d[" << int(reg) << "] & 0xFFFF0000u) | ((" << val << ") & 0xFFFFu);\n";
    else os << "s.d[" << int(reg) << "] = " << val << ";\n";
}

void emit_branch_to(std::ostream& os, uint32_t target, int current_chunk,
                    const std::unordered_map<uint32_t, int>& pc_to_chunk, bool check_yield) {
    auto it = pc_to_chunk.find(target);
    if (it != pc_to_chunk.end() && it->second == current_chunk) {
        if (check_yield) {
            os << "if (sh_yield(s, end_cyc)) { s.pc = " << hex(target) << "; return; }\n";
        }
        os << "goto " << hex_lbl(target) << ";\n";
    } else {
        os << "s.pc = " << hex(target) << "; return;\n";
    }
}

void emit_insn(std::ostream& os, const m68k::M68kInsn& i, int chunk_id,
               const std::unordered_map<uint32_t, int>& pc_to_chunk, bool is_main68k) {
    const uint32_t next_pc = (i.pc + i.length) & 0x00FFFFFFu;
    os << "{ // " << hex_lbl(i.pc) << ": " << m68k::M68kDecoder::format(i) << "\n";
    if (is_main68k && i.pc == 0x14AB6u) {
        os << "if (s.widescreen_margin_px > 0 && sh::m68k::widescreen::handle_hw_sprite_x_cull(s, bus)) return;\n";
    }
    if (is_main68k && i.pc == 0x14E2Eu) {
        os << "if (s.widescreen_margin_px > 0) sh::m68k::widescreen::mask_special_sprite_x(s);\n";
    }
    switch (i.op) {
        case m68k::Opcode::NOP: os << "s.cycles += 4;\n"; break;
        case m68k::Opcode::RESET: os << "s.cycles += 132;\n"; break;
        case m68k::Opcode::ILLEGAL:
            os << "s.raise_exception(bus, 4, " << hex(i.pc) << "); s.cycles += 34; return;\n"; break;
        case m68k::Opcode::LINE_A:
            os << "s.raise_exception(bus, 10, " << hex(i.pc) << "); s.cycles += 34; return;\n"; break;
        case m68k::Opcode::LINE_F:
            os << "s.raise_exception(bus, 11, " << hex(i.pc) << "); s.cycles += 34; return;\n"; break;
        case m68k::Opcode::TRAP:
            os << "s.raise_exception(bus, " << int(32 + i.imm8) << ", " << hex(next_pc) << "); s.cycles += 34; return;\n"; break;
        case m68k::Opcode::TRAPV:
            os << "if (s.flag_v()) { s.raise_exception(bus, 7, " << hex(next_pc) << "); s.cycles += 34; return; } s.cycles += 4;\n"; break;
        case m68k::Opcode::STOP:
            os << "if (!s.supervisor()) { s.raise_exception(bus, 8, " << hex(i.pc) << "); s.cycles += 34; return; }\n";
            os << "s.pc = " << hex(next_pc) << "; s.set_sr(" << hex(i.src.imm & 0xFFFFu) << "); s.stopped = true; s.cycles += 4; return;\n"; break;
        case m68k::Opcode::RTE:
            os << "if (!s.supervisor()) { s.raise_exception(bus, 8, " << hex(i.pc) << "); s.cycles += 34; return; }\n";
            os << "uint16_t nsr = bus.read16(s.a[7] & 0x00FFFFFFu); s.a[7] += 2;\n";
            os << "uint32_t npc = bus.read32(s.a[7] & 0x00FFFFFFu) & 0x00FFFFFFu; s.a[7] += 4;\n";
            os << "s.set_sr(nsr); s.pc = npc; s.cycles += 20; return;\n"; break;
        case m68k::Opcode::RTS:
            os << "s.pc = bus.read32(s.a[7] & 0x00FFFFFFu) & 0x00FFFFFFu; s.a[7] += 4; s.cycles += 16; return;\n"; break;
        case m68k::Opcode::RTR:
            os << "s.set_ccr(static_cast<uint8_t>(bus.read16(s.a[7] & 0x00FFFFFFu))); s.a[7] += 2;\n";
            os << "s.pc = bus.read32(s.a[7] & 0x00FFFFFFu) & 0x00FFFFFFu; s.a[7] += 4; s.cycles += 20; return;\n"; break;
        case m68k::Opcode::BRA:
            os << "s.cycles += 10;\n";
            emit_branch_to(os, i.target, chunk_id, pc_to_chunk, true);
            break;
        case m68k::Opcode::BSR:
            os << "s.a[7] -= 4; bus.write32(s.a[7] & 0x00FFFFFFu, " << hex(next_pc) << "); s.cycles += 18;\n";
            os << "s.pc = " << hex(i.target) << "; return;\n";
            break;
        case m68k::Opcode::BCC:
            os << "if (s.eval_cond(" << int(i.cc) << ")) { s.cycles += 10; ";
            emit_branch_to(os, i.target, chunk_id, pc_to_chunk, i.target <= i.pc);
            os << "} s.cycles += 8;\n";
            break;
        case m68k::Opcode::DBCC:
            os << "if (!s.eval_cond(" << int(i.cc) << ")) {\n";
            os << "  uint16_t cnt = static_cast<uint16_t>((s.d[" << int(i.reg) << "] - 1u) & 0xFFFFu);\n";
            os << "  s.d[" << int(i.reg) << "] = (s.d[" << int(i.reg) << "] & 0xFFFF0000u) | cnt;\n";
            os << "  if (cnt != 0xFFFFu) { s.cycles += 10; ";
            emit_branch_to(os, i.target, chunk_id, pc_to_chunk, true);
            os << "  } else { s.cycles += 14; }\n";
            os << "} else { s.cycles += 12; }\n";
            break;
        case m68k::Opcode::SCC:
            os << "uint8_t sv = s.eval_cond(" << int(i.cc) << ") ? 0xFFu : 0x00u;\n";
            emit_write_ea(os, i.dst, m68k::Size::Byte, "sv");
            if (i.dst.mode == m68k::EaMode::Dn) os << "s.cycles += sv ? 6 : 4;\n";
            else os << "s.cycles += 8;\n";
            break;
        case m68k::Opcode::JMP:
            emit_ea_addr(os, i.dst, m68k::Size::Long, false, "jt");
            os << "s.cycles += 8; s.pc = jt; return;\n";
            break;
        case m68k::Opcode::JSR:
            emit_ea_addr(os, i.dst, m68k::Size::Long, false, "jt");
            os << "s.a[7] -= 4; bus.write32(s.a[7] & 0x00FFFFFFu, " << hex(next_pc) << ");\n";
            os << "s.cycles += 16; s.pc = jt; return;\n";
            break;
        case m68k::Opcode::LEA:
            emit_ea_addr(os, i.dst, m68k::Size::Long, false, "la");
            os << "s.a[" << int(i.reg) << "] = la; s.cycles += 8;\n";
            break;
        case m68k::Opcode::PEA:
            emit_ea_addr(os, i.dst, m68k::Size::Long, false, "pa");
            os << "s.a[7] -= 4; bus.write32(s.a[7] & 0x00FFFFFFu, pa); s.cycles += 12;\n";
            break;
        case m68k::Opcode::LINK:
            os << "uint32_t lv = (" << int(i.reg) << " == 7) ? (s.a[7] - 4u) : s.a[" << int(i.reg) << "];\n";
            os << "s.a[7] -= 4; bus.write32(s.a[7] & 0x00FFFFFFu, lv);\n";
            os << "s.a[" << int(i.reg) << "] = s.a[7]; s.a[7] += " << hex(i.src.imm) << "; s.cycles += 16;\n";
            break;
        case m68k::Opcode::UNLK:
            os << "s.a[7] = s.a[" << int(i.reg) << "];\n";
            os << "s.a[" << int(i.reg) << "] = bus.read32(s.a[7] & 0x00FFFFFFu); s.a[7] += 4; s.cycles += 12;\n";
            break;
        case m68k::Opcode::MOVE:
            emit_read_ea(os, i.src, i.size, "mv");
            emit_write_ea(os, i.dst, i.size, "mv");
            os << "alu::set_logic(s, mv, " << sz_enum(i.size) << "); s.cycles += " << (i.size == m68k::Size::Long ? 12 : 8) << ";\n";
            break;
        case m68k::Opcode::MOVEA:
            emit_read_ea(os, i.src, i.size, "mv");
            if (i.size == m68k::Size::Word) os << "s.a[" << int(i.dst.reg) << "] = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(mv)));\n";
            else os << "s.a[" << int(i.dst.reg) << "] = mv;\n";
            os << "s.cycles += 8;\n";
            break;
        case m68k::Opcode::MOVEQ:
            os << "s.d[" << int(i.reg) << "] = " << hex(i.src.imm) << "; alu::set_logic(s, " << hex(i.src.imm) << ", Size::Long); s.cycles += 4;\n";
            break;
        case m68k::Opcode::MOVE_FROM_SR:
            emit_write_ea(os, i.dst, m68k::Size::Word, "s.sr");
            os << "s.cycles += 8;\n";
            break;
        case m68k::Opcode::MOVE_TO_CCR:
            emit_read_ea(os, i.src, m68k::Size::Word, "cv");
            os << "s.set_ccr(static_cast<uint8_t>(cv & 0xFFu)); s.cycles += 12;\n";
            break;
        case m68k::Opcode::MOVE_TO_SR:
            os << "if (!s.supervisor()) { s.raise_exception(bus, 8, " << hex(i.pc) << "); s.cycles += 34; return; }\n";
            emit_read_ea(os, i.src, m68k::Size::Word, "sv");
            os << "s.set_sr(static_cast<uint16_t>(sv)); s.cycles += 12;\n";
            break;
        case m68k::Opcode::MOVE_TO_USP:
            os << "if (!s.supervisor()) { s.raise_exception(bus, 8, " << hex(i.pc) << "); s.cycles += 34; return; }\n";
            os << "s.usp = s.a[" << int(i.reg) << "]; s.cycles += 4;\n";
            break;
        case m68k::Opcode::MOVE_FROM_USP:
            os << "if (!s.supervisor()) { s.raise_exception(bus, 8, " << hex(i.pc) << "); s.cycles += 34; return; }\n";
            os << "s.a[" << int(i.reg) << "] = s.usp; s.cycles += 4;\n";
            break;
        case m68k::Opcode::MOVEM_TO_MEM: {
            const uint32_t step = static_cast<uint32_t>(i.size);
            int extra = 8;
            if (i.dst.mode == m68k::EaMode::PreDec) {
                os << "uint32_t ma = s.a[" << int(i.dst.reg) << "];\n";
                for (int b = 0; b < 16; ++b) {
                    if (i.mask & (1u << b)) {
                        const int ridx = 15 - b;
                        os << "ma -= " << step << "u; " << write_bus_stmt("ma", i.size, ridx < 8 ? ("s.d[" + std::to_string(ridx) + "]") : ("s.a[" + std::to_string(ridx - 8) + "]")) << "\n";
                        extra += (i.size == m68k::Size::Long ? 8 : 4);
                    }
                }
                os << "s.a[" << int(i.dst.reg) << "] = ma; s.cycles += " << extra << ";\n";
            } else {
                emit_ea_addr(os, i.dst, i.size, false, "ma");
                for (int b = 0; b < 16; ++b) {
                    if (i.mask & (1u << b)) {
                        os << write_bus_stmt("ma", i.size, b < 8 ? ("s.d[" + std::to_string(b) + "]") : ("s.a[" + std::to_string(b - 8) + "]")) << " ma += " << step << "u;\n";
                        extra += (i.size == m68k::Size::Long ? 8 : 4);
                    }
                }
                os << "s.cycles += " << extra << ";\n";
            }
            break;
        }
        case m68k::Opcode::MOVEM_TO_REG: {
            const uint32_t step = static_cast<uint32_t>(i.size);
            int extra = 12;
            emit_ea_addr(os, i.dst, i.size, false, "ma");
            for (int b = 0; b < 16; ++b) {
                if (i.mask & (1u << b)) {
                    os << "uint32_t rv" << b << " = " << read_bus_expr("ma", i.size) << "; ma += " << step << "u;\n";
                    if (i.size == m68k::Size::Word) os << "rv" << b << " = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(rv" << b << ")));\n";
                    if (b < 8) os << "s.d[" << b << "] = rv" << b << ";\n";
                    else os << "s.a[" << (b - 8) << "] = rv" << b << ";\n";
                    extra += (i.size == m68k::Size::Long ? 8 : 4);
                }
            }
            if (i.dst.mode == m68k::EaMode::PostInc) os << "s.a[" << int(i.dst.reg) << "] = ma;\n";
            os << "s.cycles += " << extra << ";\n";
            break;
        }
        case m68k::Opcode::MOVEP: {
            os << "uint32_t ma = (s.a[" << int(i.dst.reg) << "] + " << hex(static_cast<uint32_t>(i.dst.disp)) << ") & 0x00FFFFFFu;\n";
            if (i.imm8) {
                if (i.size == m68k::Size::Word) {
                    os << "bus.write8(ma, static_cast<uint8_t>(s.d[" << int(i.reg) << "] >> 8)); bus.write8((ma+2)&0xFFFFFFu, static_cast<uint8_t>(s.d[" << int(i.reg) << "])); s.cycles += 16;\n";
                } else {
                    os << "bus.write8(ma, static_cast<uint8_t>(s.d[" << int(i.reg) << "] >> 24)); bus.write8((ma+2)&0xFFFFFFu, static_cast<uint8_t>(s.d[" << int(i.reg) << "] >> 16));\n";
                    os << "bus.write8((ma+4)&0xFFFFFFu, static_cast<uint8_t>(s.d[" << int(i.reg) << "] >> 8)); bus.write8((ma+6)&0xFFFFFFu, static_cast<uint8_t>(s.d[" << int(i.reg) << "])); s.cycles += 24;\n";
                }
            } else {
                if (i.size == m68k::Size::Word) {
                    os << "uint32_t pv = (uint32_t(bus.read8(ma))<<8)|bus.read8((ma+2)&0xFFFFFFu);\n";
                    emit_write_dn(os, i.reg, m68k::Size::Word, "pv");
                    os << "s.cycles += 16;\n";
                } else {
                    os << "s.d[" << int(i.reg) << "] = (uint32_t(bus.read8(ma))<<24)|(uint32_t(bus.read8((ma+2)&0xFFFFFFu))<<16)|(uint32_t(bus.read8((ma+4)&0xFFFFFFu))<<8)|bus.read8((ma+6)&0xFFFFFFu); s.cycles += 24;\n";
                }
            }
            break;
        }
        case m68k::Opcode::SWAP:
            os << "uint32_t sv = (s.d[" << int(i.reg) << "] >> 16) | (s.d[" << int(i.reg) << "] << 16); s.d[" << int(i.reg) << "] = sv; alu::set_logic(s, sv, Size::Long); s.cycles += 4;\n";
            break;
        case m68k::Opcode::EXT:
            if (i.size == m68k::Size::Word) {
                os << "uint32_t ev = static_cast<uint32_t>(static_cast<int16_t>(static_cast<int8_t>(s.d[" << int(i.reg) << "])));\n";
                emit_write_dn(os, i.reg, m68k::Size::Word, "ev");
                os << "alu::set_logic(s, ev, Size::Word); s.cycles += 4;\n";
            } else {
                os << "uint32_t ev = static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(s.d[" << int(i.reg) << "])));\n";
                os << "s.d[" << int(i.reg) << "] = ev; alu::set_logic(s, ev, Size::Long); s.cycles += 4;\n";
            }
            break;
        case m68k::Opcode::EXG:
            if (i.cc == 0x08u) os << "std::swap(s.d[" << int(i.reg) << "], s.d[" << int(i.imm8) << "]);\n";
            else if (i.cc == 0x09u) os << "std::swap(s.a[" << int(i.reg) << "], s.a[" << int(i.imm8) << "]);\n";
            else os << "std::swap(s.d[" << int(i.reg) << "], s.a[" << int(i.imm8) << "]);\n";
            os << "s.cycles += 6;\n";
            break;
        case m68k::Opcode::CLR:
            emit_write_ea(os, i.dst, i.size, "0");
            os << "s.set_flag(kFlagN, false); s.set_flag(kFlagZ, true); s.set_flag(kFlagV, false); s.set_flag(kFlagC, false); s.cycles += " << (i.dst.mode == m68k::EaMode::Dn ? 4 : 12) << ";\n";
            break;
        case m68k::Opcode::NEG: {
            const std::string addr = "ra";
            emit_read_ea(os, i.dst, i.size, "rv", &addr);
            os << "uint32_t res = alu::do_sub(s, rv, 0, " << sz_enum(i.size) << ", true);\n";
            emit_write_rmw(os, i.dst, i.size, addr, "res");
            os << "s.cycles += " << (i.dst.mode == m68k::EaMode::Dn ? 4 : 12) << ";\n";
            break;
        }
        case m68k::Opcode::NEGX: {
            const std::string addr = "ra";
            emit_read_ea(os, i.dst, i.size, "rv", &addr);
            os << "uint32_t res = alu::do_negx(s, rv, " << sz_enum(i.size) << ");\n";
            emit_write_rmw(os, i.dst, i.size, addr, "res");
            os << "s.cycles += " << (i.dst.mode == m68k::EaMode::Dn ? 4 : 12) << ";\n";
            break;
        }
        case m68k::Opcode::NOT: {
            const std::string addr = "ra";
            emit_read_ea(os, i.dst, i.size, "rv", &addr);
            os << "uint32_t res = (~rv) & " << mask_expr(i.size) << ";\n";
            emit_write_rmw(os, i.dst, i.size, addr, "res");
            os << "alu::set_logic(s, res, " << sz_enum(i.size) << "); s.cycles += " << (i.dst.mode == m68k::EaMode::Dn ? 4 : 12) << ";\n";
            break;
        }
        case m68k::Opcode::TST:
            emit_read_ea(os, i.dst, i.size, "tv");
            os << "alu::set_logic(s, tv, " << sz_enum(i.size) << "); s.cycles += " << (i.dst.mode == m68k::EaMode::Dn ? 4 : 8) << ";\n";
            break;
        case m68k::Opcode::TAS: {
            const std::string addr = "ra";
            emit_read_ea(os, i.dst, m68k::Size::Byte, "tv", &addr);
            os << "alu::set_logic(s, tv, Size::Byte);\n";
            emit_write_rmw(os, i.dst, m68k::Size::Byte, addr, "tv | 0x80u");
            os << "s.cycles += " << (i.dst.mode == m68k::EaMode::Dn ? 4 : 14) << ";\n";
            break;
        }
        case m68k::Opcode::NBCD: {
            const std::string addr = "ra";
            emit_read_ea(os, i.dst, m68k::Size::Byte, "nv", &addr);
            os << "uint8_t res = alu::do_sbcd(s, static_cast<uint8_t>(nv), 0);\n";
            emit_write_rmw(os, i.dst, m68k::Size::Byte, addr, "res");
            os << "s.cycles += " << (i.dst.mode == m68k::EaMode::Dn ? 6 : 12) << ";\n";
            break;
        }
        case m68k::Opcode::ADDQ:
        case m68k::Opcode::SUBQ: {
            const bool is_sub = (i.op == m68k::Opcode::SUBQ);
            if (i.dst.mode == m68k::EaMode::An) {
                os << "s.a[" << int(i.dst.reg) << "] " << (is_sub ? "-= " : "+= ") << int(i.imm8) << "u; s.cycles += 8;\n";
            } else {
                const std::string addr = "ra";
                emit_read_ea(os, i.dst, i.size, "qv", &addr);
                os << "uint32_t res = alu::" << (is_sub ? "do_sub" : "do_add") << "(s, " << int(i.imm8) << "u, qv, " << sz_enum(i.size) << ");\n";
                emit_write_rmw(os, i.dst, i.size, addr, "res");
                os << "s.cycles += " << (i.dst.mode == m68k::EaMode::Dn ? 4 : 12) << ";\n";
            }
            break;
        }
        case m68k::Opcode::ADDI:
        case m68k::Opcode::SUBI: {
            const std::string addr = "ra";
            emit_read_ea(os, i.dst, i.size, "dv", &addr);
            os << "uint32_t res = alu::" << (i.op == m68k::Opcode::SUBI ? "do_sub" : "do_add") << "(s, " << hex(i.src.imm) << ", dv, " << sz_enum(i.size) << ");\n";
            emit_write_rmw(os, i.dst, i.size, addr, "res");
            os << "s.cycles += 8;\n";
            break;
        }
        case m68k::Opcode::CMPI:
            emit_read_ea(os, i.dst, i.size, "dv");
            if (is_main68k && i.size == m68k::Size::Word && i.src.mode == m68k::EaMode::Imm &&
                i.dst.mode == m68k::EaMode::Dn && i.dst.reg == 0 &&
                m68k::widescreen::is_ws_cull_site(i.pc)) {
                os << "uint32_t cmp_imm = sh::m68k::widescreen::adjust_cull_bound("
                   << hex(i.pc) << ", " << hex(i.src.imm & 0xFFFFu) << ", s.widescreen_margin_px);\n";
                os << "(void)alu::do_sub(s, cmp_imm, dv, " << sz_enum(i.size) << ", false); s.cycles += 8;\n";
            } else {
                os << "(void)alu::do_sub(s, " << hex(i.src.imm) << ", dv, " << sz_enum(i.size) << ", false); s.cycles += 8;\n";
            }
            break;
        case m68k::Opcode::ANDI:
        case m68k::Opcode::ORI:
        case m68k::Opcode::EORI: {
            const char* bop = (i.op == m68k::Opcode::ANDI) ? "&" : (i.op == m68k::Opcode::ORI ? "|" : "^");
            const std::string addr = "ra";
            emit_read_ea(os, i.dst, i.size, "dv", &addr);
            os << "uint32_t res = dv " << bop << " " << hex(i.src.imm) << ";\n";
            emit_write_rmw(os, i.dst, i.size, addr, "res");
            os << "alu::set_logic(s, res, " << sz_enum(i.size) << "); s.cycles += 8;\n";
            break;
        }
        case m68k::Opcode::ANDI_CCR: os << "s.set_ccr(static_cast<uint8_t>(s.ccr() & " << hex(i.src.imm) << ")); s.cycles += 20;\n"; break;
        case m68k::Opcode::ORI_CCR:  os << "s.set_ccr(static_cast<uint8_t>(s.ccr() | " << hex(i.src.imm) << ")); s.cycles += 20;\n"; break;
        case m68k::Opcode::EORI_CCR: os << "s.set_ccr(static_cast<uint8_t>(s.ccr() ^ " << hex(i.src.imm) << ")); s.cycles += 20;\n"; break;
        case m68k::Opcode::ANDI_SR:
            os << "if (!s.supervisor()) { s.raise_exception(bus, 8, " << hex(i.pc) << "); s.cycles += 34; return; }\n";
            os << "s.set_sr(static_cast<uint16_t>(s.sr & " << hex(i.src.imm) << ")); s.cycles += 20;\n"; break;
        case m68k::Opcode::ORI_SR:
            os << "if (!s.supervisor()) { s.raise_exception(bus, 8, " << hex(i.pc) << "); s.cycles += 34; return; }\n";
            os << "s.set_sr(static_cast<uint16_t>(s.sr | " << hex(i.src.imm) << ")); s.cycles += 20;\n"; break;
        case m68k::Opcode::EORI_SR:
            os << "if (!s.supervisor()) { s.raise_exception(bus, 8, " << hex(i.pc) << "); s.cycles += 34; return; }\n";
            os << "s.set_sr(static_cast<uint16_t>(s.sr ^ " << hex(i.src.imm) << ")); s.cycles += 20;\n"; break;
        case m68k::Opcode::ADDA:
        case m68k::Opcode::SUBA: {
            emit_read_ea(os, i.src, i.size, "sv");
            const std::string rhs = (i.size == m68k::Size::Word) ? "static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(sv)))" : "sv";
            os << "s.a[" << int(i.reg) << "] " << (i.op == m68k::Opcode::ADDA ? "+= " : "-= ") << rhs << "; s.cycles += 8;\n";
            break;
        }
        case m68k::Opcode::CMPA: {
            emit_read_ea(os, i.src, i.size, "sv");
            const std::string rhs = (i.size == m68k::Size::Word) ? "static_cast<uint32_t>(static_cast<int32_t>(static_cast<int16_t>(sv)))" : "sv";
            os << "(void)alu::do_sub(s, " << rhs << ", s.a[" << int(i.reg) << "], Size::Long, false); s.cycles += 8;\n";
            break;
        }
        case m68k::Opcode::CMP:
            emit_read_ea(os, i.src, i.size, "sv");
            os << "(void)alu::do_sub(s, sv, s.d[" << int(i.reg) << "], " << sz_enum(i.size) << ", false); s.cycles += 6;\n";
            break;
        case m68k::Opcode::CMPM: {
            const uint32_t ss = (i.size == m68k::Size::Byte && i.imm8 == 7) ? 2u : static_cast<uint32_t>(i.size);
            const uint32_t sd = (i.size == m68k::Size::Byte && i.reg == 7) ? 2u : static_cast<uint32_t>(i.size);
            os << "uint32_t sv = " << read_bus_expr("s.a[" + std::to_string(i.imm8) + "]", i.size) << "; s.a[" << int(i.imm8) << "] += " << ss << "u;\n";
            os << "uint32_t dv = " << read_bus_expr("s.a[" + std::to_string(i.reg) + "]", i.size) << "; s.a[" << int(i.reg) << "] += " << sd << "u;\n";
            os << "(void)alu::do_sub(s, sv, dv, " << sz_enum(i.size) << ", false); s.cycles += 12;\n";
            break;
        }
        case m68k::Opcode::ADD:
        case m68k::Opcode::SUB: {
            const char* fn = (i.op == m68k::Opcode::ADD) ? "do_add" : "do_sub";
            if (i.imm8) {
                const std::string addr = "ra";
                emit_read_ea(os, i.dst, i.size, "dv", &addr);
                os << "uint32_t res = alu::" << fn << "(s, s.d[" << int(i.reg) << "], dv, " << sz_enum(i.size) << ");\n";
                emit_write_rmw(os, i.dst, i.size, addr, "res");
                os << "s.cycles += 12;\n";
            } else {
                emit_read_ea(os, i.src, i.size, "sv");
                os << "uint32_t res = alu::" << fn << "(s, sv, s.d[" << int(i.reg) << "], " << sz_enum(i.size) << ");\n";
                emit_write_dn(os, i.reg, i.size, "res");
                os << "s.cycles += 6;\n";
            }
            break;
        }
        case m68k::Opcode::AND:
        case m68k::Opcode::OR: {
            const char* bop = (i.op == m68k::Opcode::AND) ? "&" : "|";
            if (i.imm8) {
                const std::string addr = "ra";
                emit_read_ea(os, i.dst, i.size, "dv", &addr);
                os << "uint32_t res = dv " << bop << " (s.d[" << int(i.reg) << "] & " << mask_expr(i.size) << ");\n";
                emit_write_rmw(os, i.dst, i.size, addr, "res");
                os << "alu::set_logic(s, res, " << sz_enum(i.size) << "); s.cycles += 12;\n";
            } else {
                emit_read_ea(os, i.src, i.size, "sv");
                os << "uint32_t res = (s.d[" << int(i.reg) << "] " << bop << " sv) & " << mask_expr(i.size) << ";\n";
                emit_write_dn(os, i.reg, i.size, "res");
                os << "alu::set_logic(s, res, " << sz_enum(i.size) << "); s.cycles += 6;\n";
            }
            break;
        }
        case m68k::Opcode::EOR: {
            const std::string addr = "ra";
            emit_read_ea(os, i.dst, i.size, "dv", &addr);
            os << "uint32_t res = (dv ^ s.d[" << int(i.reg) << "]) & " << mask_expr(i.size) << ";\n";
            emit_write_rmw(os, i.dst, i.size, addr, "res");
            os << "alu::set_logic(s, res, " << sz_enum(i.size) << "); s.cycles += " << (i.dst.mode == m68k::EaMode::Dn ? 4 : 12) << ";\n";
            break;
        }
        case m68k::Opcode::ADDX:
        case m68k::Opcode::SUBX: {
            const char* fn = (i.op == m68k::Opcode::ADDX) ? "do_addx" : "do_subx";
            if (i.is_reg_op) {
                os << "uint32_t res = alu::" << fn << "(s, s.d[" << int(i.imm8) << "], s.d[" << int(i.reg) << "], " << sz_enum(i.size) << ");\n";
                emit_write_dn(os, i.reg, i.size, "res");
                os << "s.cycles += 4;\n";
            } else {
                const uint32_t ss = (i.size == m68k::Size::Byte && i.imm8 == 7) ? 2u : static_cast<uint32_t>(i.size);
                const uint32_t sd = (i.size == m68k::Size::Byte && i.reg == 7) ? 2u : static_cast<uint32_t>(i.size);
                os << "s.a[" << int(i.imm8) << "] -= " << ss << "u; uint32_t sv = " << read_bus_expr("s.a[" + std::to_string(i.imm8) + "]", i.size) << ";\n";
                os << "s.a[" << int(i.reg) << "] -= " << sd << "u; uint32_t dv = " << read_bus_expr("s.a[" + std::to_string(i.reg) + "]", i.size) << ";\n";
                os << "uint32_t res = alu::" << fn << "(s, sv, dv, " << sz_enum(i.size) << ");\n";
                os << write_bus_stmt("s.a[" + std::to_string(i.reg) + "]", i.size, "res") << " s.cycles += 18;\n";
            }
            break;
        }
        case m68k::Opcode::ABCD:
        case m68k::Opcode::SBCD: {
            const char* fn = (i.op == m68k::Opcode::ABCD) ? "do_abcd" : "do_sbcd";
            if (i.is_reg_op) {
                os << "uint8_t res = alu::" << fn << "(s, static_cast<uint8_t>(s.d[" << int(i.imm8) << "]), static_cast<uint8_t>(s.d[" << int(i.reg) << "]));\n";
                emit_write_dn(os, i.reg, m68k::Size::Byte, "res");
                os << "s.cycles += 6;\n";
            } else {
                const uint32_t ss = (i.imm8 == 7) ? 2u : 1u;
                const uint32_t sd = (i.reg == 7) ? 2u : 1u;
                os << "s.a[" << int(i.imm8) << "] -= " << ss << "u; uint8_t sv = bus.read8(s.a[" << int(i.imm8) << "] & 0x00FFFFFFu);\n";
                os << "s.a[" << int(i.reg) << "] -= " << sd << "u; uint8_t dv = bus.read8(s.a[" << int(i.reg) << "] & 0x00FFFFFFu);\n";
                os << "uint8_t res = alu::" << fn << "(s, sv, dv);\n";
                os << "bus.write8(s.a[" << int(i.reg) << "] & 0x00FFFFFFu, res); s.cycles += 18;\n";
            }
            break;
        }
        case m68k::Opcode::MULU:
            emit_read_ea(os, i.src, m68k::Size::Word, "sv");
            os << "s.d[" << int(i.reg) << "] = alu::do_mulu(s, static_cast<uint16_t>(sv), static_cast<uint16_t>(s.d[" << int(i.reg) << "])); s.cycles += 54;\n";
            break;
        case m68k::Opcode::MULS:
            emit_read_ea(os, i.src, m68k::Size::Word, "sv");
            os << "s.d[" << int(i.reg) << "] = alu::do_muls(s, static_cast<uint16_t>(sv), static_cast<uint16_t>(s.d[" << int(i.reg) << "])); s.cycles += 54;\n";
            break;
        case m68k::Opcode::DIVU:
            emit_read_ea(os, i.src, m68k::Size::Word, "sv");
            os << "if (!alu::do_divu(s, bus, static_cast<uint16_t>(sv), s.d[" << int(i.reg) << "], " << hex(next_pc) << ")) return;\n";
            os << "s.cycles += 100;\n";
            break;
        case m68k::Opcode::DIVS:
            emit_read_ea(os, i.src, m68k::Size::Word, "sv");
            os << "if (!alu::do_divs(s, bus, static_cast<uint16_t>(sv), s.d[" << int(i.reg) << "], " << hex(next_pc) << ")) return;\n";
            os << "s.cycles += 120;\n";
            break;
        case m68k::Opcode::CHK:
            emit_read_ea(os, i.src, m68k::Size::Word, "bd");
            os << "int16_t cv = static_cast<int16_t>(s.d[" << int(i.reg) << "]);\n";
            os << "if (cv < 0) { s.set_flag(kFlagN, true); s.raise_exception(bus, 6, " << hex(next_pc) << "); s.cycles += 40; return; }\n";
            os << "if (cv > static_cast<int16_t>(bd)) { s.set_flag(kFlagN, false); s.raise_exception(bus, 6, " << hex(next_pc) << "); s.cycles += 40; return; }\n";
            os << "s.cycles += 10;\n";
            break;
        case m68k::Opcode::BTST:
        case m68k::Opcode::BCHG:
        case m68k::Opcode::BCLR:
        case m68k::Opcode::BSET: {
            const bool is_reg = (i.dst.mode == m68k::EaMode::Dn);
            const m68k::Size bsz = is_reg ? m68k::Size::Long : m68k::Size::Byte;
            const std::string rawb = (i.src.mode == m68k::EaMode::Imm) ? hex(i.src.imm) : ("s.d[" + std::to_string(i.src.reg) + "]");
            const std::string addr = "ra";
            os << "uint32_t bit = (" << rawb << ") & " << (is_reg ? 31u : 7u) << "u; uint32_t msk = 1u << bit;\n";
            emit_read_ea(os, i.dst, bsz, "bv", &addr);
            os << "s.set_flag(kFlagZ, (bv & msk) == 0);\n";
            if (i.op == m68k::Opcode::BCHG) emit_write_rmw(os, i.dst, bsz, addr, "bv ^ msk");
            else if (i.op == m68k::Opcode::BCLR) emit_write_rmw(os, i.dst, bsz, addr, "bv & ~msk");
            else if (i.op == m68k::Opcode::BSET) emit_write_rmw(os, i.dst, bsz, addr, "bv | msk");
            os << "s.cycles += " << (is_reg ? 6 : 8) << ";\n";
            break;
        }
        case m68k::Opcode::ASL:
        case m68k::Opcode::ASR:
        case m68k::Opcode::LSL:
        case m68k::Opcode::LSR:
        case m68k::Opcode::ROL:
        case m68k::Opcode::ROR:
        case m68k::Opcode::ROXL:
        case m68k::Opcode::ROXR: {
            if (i.is_mem_shift) {
                const std::string addr = "ra";
                emit_read_ea(os, i.dst, m68k::Size::Word, "sv", &addr);
                os << "uint32_t res = alu::do_shift(s, " << op_enum(i.op) << ", sv, 1u, Size::Word);\n";
                emit_write_rmw(os, i.dst, m68k::Size::Word, addr, "res");
                os << "s.cycles += 12;\n";
            } else {
                const std::string cnt = i.is_reg_count ? ("(s.d[" + std::to_string(i.imm8) + "] & 63u)") : (std::to_string(i.imm8) + "u");
                os << "uint32_t cnt = " << cnt << ";\n";
                os << "uint32_t res = alu::do_shift(s, " << op_enum(i.op) << ", s.d[" << int(i.reg) << "], cnt, " << sz_enum(i.size) << ");\n";
                emit_write_dn(os, i.reg, i.size, "res");
                os << "s.cycles += 6 + static_cast<int>(cnt * 2);\n";
            }
            break;
        }
    }
    os << "}\n";
}

} // namespace

bool CppEmitter::emit_header(const std::string& out_hpp_path, std::string& err) {
    std::ofstream ofs(out_hpp_path);
    if (!ofs) {
        err = "Cannot open output header: " + out_hpp_path;
        return false;
    }
    ofs << "#pragma once\n\n"
        << "#include \"m68k/m68k_state.hpp\"\n"
        << "#include <cstdint>\n\n"
        << "namespace sh_recomp {\n\n"
        << "namespace main68k {\n"
        << "void run_cycles(sh::m68k::M68kState& s, sh::m68k::M68kBus& bus, int32_t budget);\n"
        << "bool is_compiled_pc(uint32_t pc);\n"
        << "} // namespace main68k\n\n"
        << "namespace sub68k {\n"
        << "void run_cycles(sh::m68k::M68kState& s, sh::m68k::M68kBus& bus, int32_t budget);\n"
        << "bool is_compiled_pc(uint32_t pc);\n"
        << "} // namespace sub68k\n\n"
        << "} // namespace sh_recomp\n";
    return true;
}

bool CppEmitter::emit_unit(const std::string& unit_name,
                           size_t rom_size,
                           const CfgResult& cfg,
                           const std::string& out_cpp_path,
                           std::string& err) {
    std::ofstream ofs(out_cpp_path);
    if (!ofs) {
        err = "Cannot open output file: " + out_cpp_path;
        return false;
    }

    constexpr size_t kBlocksPerChunk = 128;
    std::vector<std::vector<const BasicBlock*>> chunks;
    std::unordered_map<uint32_t, int> pc_to_chunk;

    size_t idx = 0;
    for (const auto& [addr, bb] : cfg.blocks) {
        if (idx % kBlocksPerChunk == 0) chunks.emplace_back();
        const int cid = static_cast<int>(chunks.size() - 1);
        chunks.back().push_back(&bb);
        pc_to_chunk[addr] = cid;
        ++idx;
    }

    ofs << "// AUTO-GENERATED by sh_recomp from user's local sharrier.zip. DO NOT COMMIT.\n"
        << "#include \"recomp_entry.hpp\"\n"
        << "#include \"m68k/m68k_interpreter.hpp\"\n"
        << "#include \"m68k/widescreen_hooks.hpp\"\n"
        << "#include <cstdint>\n"
        << "#include <utility>\n\n"
        << "namespace sh_recomp::" << unit_name << " {\n\n"
        << "using namespace sh::m68k;\n\n"
        << "static inline bool sh_yield(const M68kState& s, int64_t end_cyc) {\n"
        << "    return s.cycles >= end_cyc || s.halted || s.stopped ||\n"
        << "           (s.pending_irq && (s.pending_irq > s.ipl() || (s.pending_irq == 7 && s.nmi_pending)));\n"
        << "}\n\n";

    const bool is_main68k = (unit_name == "main68k");

    // Emit chunk functions
    for (size_t c = 0; c < chunks.size(); ++c) {
        ofs << "static void chunk_" << c << "(M68kState& s, M68kBus& bus, int64_t end_cyc) {\n";
        ofs << "    switch (s.pc) {\n";
        for (const auto* bb : chunks[c]) {
            ofs << "        case " << hex(bb->start_pc) << ": goto " << hex_lbl(bb->start_pc) << ";\n";
        }
        ofs << "        default: return;\n";
        ofs << "    }\n\n";

        for (size_t bi = 0; bi < chunks[c].size(); ++bi) {
            const BasicBlock* bb = chunks[c][bi];
            ofs << hex_lbl(bb->start_pc) << ":\n";
            ofs << "    if (sh_yield(s, end_cyc)) { s.pc = " << hex(bb->start_pc) << "; return; }\n";
            for (const auto& insn : bb->insns) {
                emit_insn(ofs, insn, static_cast<int>(c), pc_to_chunk, is_main68k);
            }
            const auto& last = bb->insns.back();
            if (last.fallthrough && !last.is_return) {
                const uint32_t next_pc = (last.pc + last.length) & 0x00FFFFFFu;
                // If the next block is immediately adjacent in the same chunk, fall straight through!
                if (bi + 1 < chunks[c].size() && chunks[c][bi + 1]->start_pc == next_pc) {
                    // natural fallthrough
                } else {
                    emit_branch_to(ofs, next_pc, static_cast<int>(c), pc_to_chunk, true);
                }
            }
        }
        ofs << "}\n\n";
    }

    // Function pointer table
    ofs << "using ChunkFn = void(*)(M68kState&, M68kBus&, int64_t);\n";
    ofs << "static const ChunkFn kChunks[] = {\n";
    if (chunks.empty()) {
        ofs << "    nullptr\n";
    } else {
        for (size_t c = 0; c < chunks.size(); ++c) {
            ofs << "    chunk_" << c << ",\n";
        }
    }
    ofs << "};\n\n";

    // Dense O(1) lookup table (pc >> 1) -> chunk id (0xFFFF = not compiled)
    const size_t entries = rom_size / 2;
    ofs << "static constexpr uint32_t kRomSize = " << hex(static_cast<uint32_t>(rom_size)) << ";\n";
    ofs << "static const uint16_t kPcToChunk[" << entries << "] = {\n";
    for (size_t i = 0; i < entries; ++i) {
        const uint32_t pc = static_cast<uint32_t>(i * 2);
        auto it = pc_to_chunk.find(pc);
        const uint16_t cid = (it != pc_to_chunk.end()) ? static_cast<uint16_t>(it->second) : 0xFFFFu;
        ofs << cid << ",";
        if ((i & 31u) == 31u) ofs << "\n";
    }
    ofs << "\n};\n\n";

    ofs << "bool is_compiled_pc(uint32_t pc) {\n"
        << "    pc &= 0x00FFFFFFu;\n"
        << "    if ((pc & 1u) != 0 || pc >= kRomSize) return false;\n"
        << "    return kPcToChunk[pc >> 1] != 0xFFFFu;\n"
        << "}\n\n"
        << "void run_cycles(M68kState& s, M68kBus& bus, int32_t budget) {\n"
        << "    const int64_t end_cyc = s.cycles + budget;\n"
        << "    while (s.cycles < end_cyc && !s.halted) {\n"
        << "        if (s.check_interrupts(bus)) continue;\n"
        << "        if (s.stopped) { s.cycles += 4; continue; }\n"
        << "        const uint32_t pc = s.pc & 0x00FFFFFFu;\n"
        << "        if ((pc & 1u) == 0 && pc < kRomSize) {\n"
        << "            const uint16_t cid = kPcToChunk[pc >> 1];\n"
        << "            if (cid != 0xFFFFu) {\n"
        << "                kChunks[cid](s, bus, end_cyc);\n"
        << "                continue;\n"
        << "            }\n"
        << "        }\n"
        << "        // Seamless interpreter fallback for RAM/undiscovered code\n"
        << "        ++s.fallback_count;\n"
        << "        if (s.on_fallback_pc) s.on_fallback_pc(pc);\n"
        << "        M68kInterpreter::step(s, bus);\n"
        << "    }\n"
        << "}\n\n"
        << "} // namespace sh_recomp::" << unit_name << "\n";

    return true;
}

} // namespace sh::recomp
