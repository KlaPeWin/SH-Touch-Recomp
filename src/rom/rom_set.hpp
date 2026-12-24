#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace sh::rom {

struct RomSet {
    static constexpr size_t kMain68kSize = 0x40000;   // 256 KB
    static constexpr size_t kSub68kSize  = 0x10000;   // 64 KB
    static constexpr size_t kZ80Size     = 0x08000;   // 32 KB
    static constexpr size_t kPcmSize     = 0x10000;   // 64 KB
    static constexpr size_t kTilePlaneSz = 0x08000;   // 32 KB per plane (4096 8x8 tiles)
    static constexpr size_t kTileCount   = 4096;
    static constexpr size_t kSpriteRomSz = 0x100000;  // 1 MB total (32 x 32 KB)
    static constexpr size_t kRoadSize    = 0x08000;   // 32 KB
    static constexpr size_t kZoomSize    = 0x02000;   // 8 KB

    std::vector<uint8_t> main_68k;     // Big-endian interleaved
    std::vector<uint8_t> sub_68k;      // Big-endian interleaved
    std::vector<uint8_t> z80;
    std::vector<uint8_t> pcm;
    std::array<std::vector<uint8_t>, 3> tiles_raw;
    std::vector<uint8_t> tiles_8bpp;   // 4096 * 64 bytes (values 0..7)
    std::array<std::vector<uint8_t>, 32> sprites_raw;
    std::vector<uint16_t> sprites_16;  // Packed 16-bit sprite data (512K words)
    std::vector<uint8_t> road;
    std::vector<uint8_t> zoom;

    bool valid = false;

    uint32_t read_main_be32(uint32_t addr) const;
    uint32_t read_sub_be32(uint32_t addr) const;
};

struct RomLoadResult {
    bool ok = false;
    size_t matched_count = 0;
    size_t total_expected = 0;
    std::vector<std::string> warnings;
    std::vector<std::string> errors;
    RomSet roms;
};

class RomLoader {
public:
    static RomLoadResult load_from_zip_file(const std::string& path, bool strict_crc = true);
    static RomLoadResult load_from_zip_memory(std::span<const uint8_t> zip_bytes, bool strict_crc = true);

private:
    static RomLoadResult load_internal(class ZipReader& zip, bool strict_crc);
    static void decode_tiles(RomSet& roms);
    static void pack_sprites(RomSet& roms);
};

} // namespace sh::rom
