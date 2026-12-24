#pragma once

#include "m68k/m68k_decoder.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <span>
#include <vector>

namespace sh::recomp {

struct BasicBlock {
    uint32_t start_pc = 0;
    uint32_t end_pc = 0; // exclusive
    std::vector<m68k::M68kInsn> insns;
    std::vector<uint32_t> successors;
};

struct CfgResult {
    std::map<uint32_t, m68k::M68kInsn> insns;
    std::set<uint32_t> block_leaders;
    std::map<uint32_t, BasicBlock> blocks;
    std::set<uint32_t> seeds;
    size_t jump_tables_found = 0;
    size_t jump_table_targets = 0;
};

class CfgAnalyzer {
public:
    static CfgResult analyze(std::span<const uint8_t> rom, const std::vector<uint32_t>& extra_seeds = {});
};

} // namespace sh::recomp
