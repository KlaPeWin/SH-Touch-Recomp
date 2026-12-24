#include "recompiler/cfg_analyzer.hpp"
#include "recompiler/cpp_emitter.hpp"
#include "rom/rom_set.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

std::vector<uint32_t> load_seeds(const std::string& path) {
    std::vector<uint32_t> out;
    if (path.empty()) return out;
    std::ifstream ifs(path);
    std::string line;
    while (std::getline(ifs, line)) {
        if (line.empty()) continue;
        unsigned long v = std::strtoul(line.c_str(), nullptr, 0);
        if (v != 0) out.push_back(static_cast<uint32_t>(v));
    }
    return out;
}

} // namespace

int main(int argc, char** argv) {
    std::string rom_path = R"(C:\emulation\roms\arcade\sharrier.zip)";
    std::string out_dir = R"(D:\SpaceHarrierRecomp\generated)";
    std::string main_seeds_path;
    std::string sub_seeds_path;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--rom" && i + 1 < argc) rom_path = argv[++i];
        else if (arg == "--out-dir" && i + 1 < argc) out_dir = argv[++i];
        else if (arg == "--main-seeds" && i + 1 < argc) main_seeds_path = argv[++i];
        else if (arg == "--sub-seeds" && i + 1 < argc) sub_seeds_path = argv[++i];
    }

    auto res = sh::rom::RomLoader::load_from_zip_file(rom_path, true);
    if (!res.ok) {
        for (const auto& e : res.errors) std::cerr << "[ERR] " << e << "\n";
        return 1;
    }

    std::filesystem::create_directories(out_dir);
    auto main_seeds = load_seeds(main_seeds_path);
    auto sub_seeds = load_seeds(sub_seeds_path);

    auto main_cfg = sh::recomp::CfgAnalyzer::analyze(res.roms.main_68k, main_seeds);
    auto sub_cfg = sh::recomp::CfgAnalyzer::analyze(res.roms.sub_68k, sub_seeds);

    std::cout << "[Main 68k] insns=" << main_cfg.insns.size()
              << " blocks=" << main_cfg.blocks.size()
              << " seeds=" << main_cfg.seeds.size()
              << " jump_tables=" << main_cfg.jump_tables_found
              << " (" << main_cfg.jump_table_targets << " targets)\n";
    std::cout << "[Sub  68k] insns=" << sub_cfg.insns.size()
              << " blocks=" << sub_cfg.blocks.size()
              << " seeds=" << sub_cfg.seeds.size()
              << " jump_tables=" << sub_cfg.jump_tables_found
              << " (" << sub_cfg.jump_table_targets << " targets)\n";

    std::string err;
    if (!sh::recomp::CppEmitter::emit_header(out_dir + "/recomp_entry.hpp", err) ||
        !sh::recomp::CppEmitter::emit_unit("main68k", res.roms.main_68k.size(), main_cfg, out_dir + "/main68k_recomp.cpp", err) ||
        !sh::recomp::CppEmitter::emit_unit("sub68k", res.roms.sub_68k.size(), sub_cfg, out_dir + "/sub68k_recomp.cpp", err)) {
        std::cerr << "[ERR] " << err << "\n";
        return 1;
    }

    std::cout << "Generated C++20 recompiler output in " << out_dir << "\n";
    return 0;
}
