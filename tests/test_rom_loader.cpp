#include "rom/rom_set.hpp"
#include "rom/zip_reader.hpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#ifdef SH_TEST_M68K
int run_m68k_tests(const sh::rom::RomSet& roms);
#endif

static int g_failures = 0;

static void check(bool cond, const char* msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

int main() {
    const char* env_rom = std::getenv("SH_TEST_ROM");
    const std::string rom_path = env_rom ? env_rom : R"(C:\emulation\roms\arcade\sharrier.zip)";

    std::cout << "=== Phase 1: ROM Loader Tests (" << rom_path << ") ===\n";
    auto res = sh::rom::RomLoader::load_from_zip_file(rom_path, true);
    for (const auto& w : res.warnings) std::cout << "[WARN] " << w << "\n";
    for (const auto& e : res.errors) std::cerr << "[ERR]  " << e << "\n";

    check(res.ok, "load_from_zip_file returned ok");
    check(res.matched_count == 51, "matched all 51 ROM files");
    check(res.roms.main_68k.size() == sh::rom::RomSet::kMain68kSize, "main_68k size is 256KB");
    check(res.roms.sub_68k.size() == sh::rom::RomSet::kSub68kSize, "sub_68k size is 64KB");
    check(res.roms.read_main_be32(0) == 0x00044000u, "main_68k reset SSP == 0x00044000");
    check(res.roms.read_main_be32(4) == 0x00001000u, "main_68k reset PC  == 0x00001000");
    check(res.roms.read_sub_be32(0)  == 0x00c80000u, "sub_68k  reset SSP == 0x00c80000");
    check(res.roms.read_sub_be32(4)  == 0x00001000u, "sub_68k  reset PC  == 0x00001000");
    check(res.roms.z80[0] == 0xF3 && res.roms.z80[1] == 0xED && res.roms.z80[2] == 0x56,
          "z80 starts with DI; IM 1");

    // Also test in-memory loading (simulates Android SAF byte[])
    std::ifstream ifs(rom_path, std::ios::binary | std::ios::ate);
    check(static_cast<bool>(ifs), "open rom zip for memory test");
    if (ifs) {
        std::vector<uint8_t> buf(static_cast<size_t>(ifs.tellg()));
        ifs.seekg(0);
        ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
        auto mem_res = sh::rom::RomLoader::load_from_zip_memory(buf, true);
        check(mem_res.ok, "load_from_zip_memory returned ok");
        check(mem_res.matched_count == 51, "memory loader matched all 51 ROM files");
        check(mem_res.roms.main_68k == res.roms.main_68k, "memory vs file main_68k identical");
    }

    if (res.ok) {
        std::cout << "[PASS] ROM Loader: " << res.matched_count << "/" << res.total_expected
                  << " verified, main SSP=0x" << std::hex << res.roms.read_main_be32(0)
                  << " PC=0x" << res.roms.read_main_be32(4)
                  << " | sub SSP=0x" << res.roms.read_sub_be32(0)
                  << " PC=0x" << res.roms.read_sub_be32(4) << std::dec << "\n";
    }

#ifdef SH_TEST_M68K
    g_failures += run_m68k_tests(res.roms);
#endif

    if (g_failures == 0) {
        std::cout << "ALL TESTS PASSED!\n";
        return 0;
    }
    std::cerr << g_failures << " TEST(S) FAILED!\n";
    return 1;
}
