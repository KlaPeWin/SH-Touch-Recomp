#include "recompiler/cfg_analyzer.hpp"

#include <algorithm>
#include <deque>

namespace sh::recomp {

namespace {

inline uint32_t read_be32(std::span<const uint8_t> mem, uint32_t addr) {
    if (static_cast<size_t>(addr) + 4 > mem.size()) return 0xFFFFFFFFu;
    return (static_cast<uint32_t>(mem[addr]) << 24) |
           (static_cast<uint32_t>(mem[addr + 1]) << 16) |
           (static_cast<uint32_t>(mem[addr + 2]) << 8) |
           mem[addr + 3];
}

inline int16_t read_be16s(std::span<const uint8_t> mem, uint32_t addr) {
    if (static_cast<size_t>(addr) + 2 > mem.size()) return 0;
    return static_cast<int16_t>((static_cast<uint16_t>(mem[addr]) << 8) | mem[addr + 1]);
}

inline bool valid_rom_pc(std::span<const uint8_t> rom, uint32_t pc) {
    return (pc & 1u) == 0 && (pc + 2 <= rom.size());
}

// Conservative check that a decoded sequence looks like valid 68k code (used for jump table scanning)
bool looks_like_code(std::span<const uint8_t> rom, uint32_t pc) {
    if (!valid_rom_pc(rom, pc)) return false;
    uint32_t cur = pc;
    for (int k = 0; k < 2; ++k) {
        if (!valid_rom_pc(rom, cur)) return false;
        const auto insn = m68k::M68kDecoder::decode(rom, cur);
        if (insn.op == m68k::Opcode::ILLEGAL || insn.op == m68k::Opcode::LINE_A || insn.op == m68k::Opcode::LINE_F) {
            return false;
        }
        if (cur + insn.length > rom.size()) return false;
        if (!insn.fallthrough || insn.is_return) return true;
        cur += insn.length;
    }
    return true;
}

} // namespace

CfgResult CfgAnalyzer::analyze(std::span<const uint8_t> rom, const std::vector<uint32_t>& extra_seeds) {
    CfgResult res;
    std::deque<uint32_t> work;

    auto enqueue = [&](uint32_t pc) {
        pc &= 0x00FFFFFFu;
        if (!valid_rom_pc(rom, pc)) return;
        res.block_leaders.insert(pc);
        if (res.seeds.insert(pc).second) {
            work.push_back(pc);
        }
    };

    // 1. Seed from exception vectors 1..63 (skip vector 0 which is initial SSP)
    for (uint32_t vec = 1; vec < 64; ++vec) {
        const uint32_t addr = read_be32(rom, vec * 4);
        if (valid_rom_pc(rom, addr)) {
            enqueue(addr);
        }
    }

    // 2. Seed from external runtime trace PCs (2nd-pass feedback)
    for (uint32_t pc : extra_seeds) {
        if (valid_rom_pc(rom, pc)) {
            enqueue(pc);
        }
    }

    // 3. Recursive descent disassembly with jump-table heuristics
    std::vector<m68k::M68kInsn> recent;
    while (!work.empty()) {
        uint32_t pc = work.front();
        work.pop_front();
        recent.clear();

        while (valid_rom_pc(rom, pc)) {
            if (res.insns.count(pc)) break;
            const auto insn = m68k::M68kDecoder::decode(rom, pc);
            if (pc + insn.length > rom.size()) break;
            res.insns[pc] = insn;
            recent.push_back(insn);
            if (recent.size() > 8) recent.erase(recent.begin());

            const uint32_t next_pc = (pc + insn.length) & 0x00FFFFFFu;

            // Stop at illegal/line-a/line-f (avoid runaway decoding into data)
            if (insn.op == m68k::Opcode::ILLEGAL || insn.op == m68k::Opcode::LINE_A || insn.op == m68k::Opcode::LINE_F) {
                break;
            }

            if (insn.has_direct_target) {
                if (valid_rom_pc(rom, insn.target)) {
                    enqueue(insn.target);
                }
            }
            // Catch PEA <ROM addr> (used by Space Harrier boot for `PEA $100C; MOVE #$700,-(SP); RTE`
            // and callback registration) and LEA <ROM addr>, An
            if ((insn.op == m68k::Opcode::PEA || insn.op == m68k::Opcode::LEA) &&
                (insn.dst.mode == m68k::EaMode::AbsL || insn.dst.mode == m68k::EaMode::AbsW ||
                 insn.dst.mode == m68k::EaMode::PcDisp)) {
                const uint32_t candidate = insn.dst.imm & 0x00FFFFFFu;
                if (valid_rom_pc(rom, candidate) && candidate >= 0x400 && looks_like_code(rom, candidate)) {
                    if (insn.op == m68k::Opcode::PEA) {
                        enqueue(candidate);
                    }
                }
            }

            // Return addresses of JSR/BSR/TRAP/CHK must be block leaders so dispatcher can resume natively
            if (insn.is_call || insn.op == m68k::Opcode::TRAP || insn.op == m68k::Opcode::TRAPV ||
                insn.op == m68k::Opcode::CHK || insn.op == m68k::Opcode::STOP) {
                if (valid_rom_pc(rom, next_pc)) {
                    res.block_leaders.insert(next_pc);
                }
            }

            // Jump-table pattern detection
            if (insn.op == m68k::Opcode::JMP && insn.is_indirect) {
                // Pattern A: JMP d(PC, Xn) followed immediately by table of BRA.W / JMP.L / word offsets
                if (insn.dst.mode == m68k::EaMode::PcIndex) {
                    const uint32_t table_addr = (insn.dst.ext_pc + static_cast<uint32_t>(insn.dst.disp)) & 0x00FFFFFFu;
                    if (valid_rom_pc(rom, table_addr)) {
                        // Case A1: contiguous table of BRA.W (0x6000 xxxx) or BRA.S (0x60xx) instructions (e.g. 0x2D88)
                        size_t found = 0;
                        if (insn.dst.disp == 2 && (insn.dst.ext_pc + 2 <= rom.size())) {
                            uint32_t e = table_addr;
                            while (found < 64 && valid_rom_pc(rom, e)) {
                                const uint16_t w = static_cast<uint16_t>((static_cast<uint16_t>(rom[e]) << 8) | rom[e + 1]);
                                if (w == 0x6000u && e + 4 <= rom.size()) {
                                    const int16_t off = read_be16s(rom, e + 2);
                                    const uint32_t target = (e + 2 + static_cast<uint32_t>(off)) & 0x00FFFFFFu;
                                    if (looks_like_code(rom, target)) {
                                        enqueue(e);
                                        enqueue(target);
                                        ++found;
                                        e += 4;
                                        continue;
                                    }
                                    break;
                                } else if ((w & 0xFF00u) == 0x6000u && (w & 0x00FFu) != 0) {
                                    const int8_t off = static_cast<int8_t>(w & 0xFFu);
                                    const uint32_t target = (e + 2 + static_cast<uint32_t>(off)) & 0x00FFFFFFu;
                                    if (looks_like_code(rom, target)) {
                                        enqueue(e);
                                        enqueue(target);
                                        ++found;
                                        e += 2;
                                        continue;
                                    }
                                    break;
                                }
                                break;
                            }
                        } else if (insn.dst.disp == 0) {
                            // Try stepping by 2-byte word offsets
                            for (size_t idx = 0; idx < 64; ++idx) {
                                const uint32_t e = table_addr + static_cast<uint32_t>(idx * 2);
                                if (!valid_rom_pc(rom, e)) break;
                                const int16_t off = read_be16s(rom, e);
                                const uint32_t target = (table_addr + static_cast<uint32_t>(off)) & 0x00FFFFFFu;
                                if (off > 0 && off < 0x4000 && looks_like_code(rom, target)) {
                                    enqueue(target);
                                    ++found;
                                } else {
                                    break;
                                }
                            }
                        }
                        if (found > 0) {
                            ++res.jump_tables_found;
                            res.jump_table_targets += found;
                        }
                    }
                }
                // Pattern B: MOVE.W table(PC, Dn), Dn ; JMP base(PC, Dn) or LEA table(PC), An ; MOVE.L (An,Dn), An ; JMP (An)
                for (auto it = recent.rbegin(); it != recent.rend(); ++it) {
                    if (it->op == m68k::Opcode::LEA && it->dst.mode == m68k::EaMode::PcDisp) {
                        const uint32_t tbl = it->dst.imm;
                        if (!valid_rom_pc(rom, tbl)) continue;
                        size_t found = 0;
                        for (uint32_t idx = 0; idx < 128; ++idx) {
                            const uint32_t target = read_be32(rom, tbl + idx * 4);
                            if (valid_rom_pc(rom, target) && target >= 0x400 && looks_like_code(rom, target)) {
                                enqueue(target);
                                ++found;
                            } else {
                                break;
                            }
                        }
                        if (found >= 2) {
                            ++res.jump_tables_found;
                            res.jump_table_targets += found;
                            break;
                        }
                    }
                }
                // Pattern C: inline word-offset table right after MOVE.W table(PC,Dn),Dn; JMP d(PC,Dn)
                if (recent.size() >= 2 && insn.dst.mode == m68k::EaMode::PcIndex) {
                    const auto& prev = recent[recent.size() - 2];
                    if (prev.op == m68k::Opcode::MOVE && prev.size == m68k::Size::Word &&
                        prev.src.mode == m68k::EaMode::PcIndex) {
                        const uint32_t tbl = (prev.src.ext_pc + static_cast<uint32_t>(prev.src.disp)) & 0x00FFFFFFu;
                        const uint32_t base = (insn.dst.ext_pc + static_cast<uint32_t>(insn.dst.disp)) & 0x00FFFFFFu;
                        size_t found = 0;
                        for (uint32_t idx = 0; idx < 128; ++idx) {
                            if (tbl + idx * 2 + 2 > rom.size()) break;
                            const int16_t off = read_be16s(rom, tbl + idx * 2);
                            const uint32_t target = (base + static_cast<uint32_t>(off)) & 0x00FFFFFFu;
                            if (off != 0 && off > -0x4000 && off < 0x4000 && looks_like_code(rom, target)) {
                                enqueue(target);
                                ++found;
                            } else {
                                break;
                            }
                        }
                        if (found >= 2) {
                            ++res.jump_tables_found;
                            res.jump_table_targets += found;
                        }
                    }
                }
            }

            // Conditional branch creates a block leader on fallthrough
            if (insn.op == m68k::Opcode::BCC || insn.op == m68k::Opcode::DBCC) {
                if (valid_rom_pc(rom, next_pc)) {
                    res.block_leaders.insert(next_pc);
                }
            }

            if (!insn.fallthrough || insn.is_return) {
                break;
            }
            pc = next_pc;
        }
    }

    // 4. Build basic blocks from decoded instructions + leaders
    for (uint32_t leader : res.block_leaders) {
        if (!res.insns.count(leader)) continue;
        BasicBlock bb;
        bb.start_pc = leader;
        uint32_t cur = leader;
        for (auto it = res.insns.find(cur); it != res.insns.end(); it = res.insns.find(cur)) {
            const auto& insn = it->second;
            bb.insns.push_back(insn);
            const uint32_t next_pc = (cur + insn.length) & 0x00FFFFFFu;
            bb.end_pc = next_pc;
            if (!insn.fallthrough || insn.is_return) {
                if (insn.has_direct_target) bb.successors.push_back(insn.target);
                break;
            }
            if (insn.has_direct_target) bb.successors.push_back(insn.target);
            if (res.block_leaders.count(next_pc)) {
                bb.successors.push_back(next_pc);
                break;
            }
            cur = next_pc;
        }
        if (!bb.insns.empty()) {
            res.blocks[leader] = std::move(bb);
        }
    }

    return res;
}

} // namespace sh::recomp
