#include "m68k/m68k_decoder.hpp"
#include "rom/rom_set.hpp"

#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "Usage: sh_disasm <rom.zip> <main|sub> <start_hex> [count=64]\n";
        return 1;
    }
    const std::string rom_path = argv[1];
    const std::string cpu = argv[2];
    uint32_t pc = static_cast<uint32_t>(std::strtoul(argv[3], nullptr, 16));
    const int count = (argc >= 5) ? std::atoi(argv[4]) : 64;

    auto res = sh::rom::RomLoader::load_from_zip_file(rom_path, true);
    if (!res.ok) {
        for (const auto& e : res.errors) std::cerr << e << "\n";
        return 1;
    }
    const auto& mem = (cpu == "sub") ? res.roms.sub_68k : res.roms.main_68k;
    for (int i = 0; i < count && pc + 2 <= mem.size(); ++i) {
        const auto insn = sh::m68k::M68kDecoder::decode(mem, pc);
        std::printf("%06X: %-28s ;", pc, sh::m68k::M68kDecoder::format(insn).c_str());
        for (uint8_t b = 0; b < insn.length; b += 2) {
            if (pc + b + 2 <= mem.size()) {
                std::printf(" %02X%02X", mem[pc + b], mem[pc + b + 1]);
            }
        }
        std::printf("\n");
        pc += insn.length;
    }
    return 0;
}
