#pragma once

#include <array>
#include <cstdint>

namespace sh::rom {

enum class RomRegion : uint8_t {
    Main68kEven,  // HI byte (even addresses in big-endian 68k space)
    Main68kOdd,   // LO byte (odd addresses in big-endian 68k space)
    Sub68kEven,
    Sub68kOdd,
    Z80,
    SegaPcm,
    Tiles3bpp,
    Sprites,
    Road,
    Zoom,
};

struct RomEntrySpec {
    const char* filename;
    RomRegion region;
    uint32_t offset;   // Bank offset or index within region
    uint32_t size;
    uint32_t crc32;
};

// Space Harrier (Rev A, `sharrier`) verified ROM manifest (51 files).
inline constexpr std::array<RomEntrySpec, 51> kSharrierManifest = {{
    // Main 68000 (256 KB total, 16-bit interleaved BE: HI=even, LO=odd)
    {"epr-7188a.ic97", RomRegion::Main68kEven, 0x00000, 0x8000, 0x45e173c3u},
    {"epr-7184a.ic84", RomRegion::Main68kOdd,  0x00000, 0x8000, 0xe1934a51u},
    {"epr-7189.ic98",  RomRegion::Main68kEven, 0x10000, 0x8000, 0x40b1309fu},
    {"epr-7185.ic85",  RomRegion::Main68kOdd,  0x10000, 0x8000, 0xce78045cu},
    {"epr-7190.ic99",  RomRegion::Main68kEven, 0x20000, 0x8000, 0xf6391091u},
    {"epr-7186.ic86",  RomRegion::Main68kOdd,  0x20000, 0x8000, 0x79b367d7u},
    {"epr-7191.ic100", RomRegion::Main68kEven, 0x30000, 0x8000, 0x6171e9d3u},
    {"epr-7187.ic87",  RomRegion::Main68kOdd,  0x30000, 0x8000, 0x70cb72efu},

    // Sub 68000 (64 KB total, 16-bit interleaved BE: HI=even, LO=odd)
    {"epr-7182.ic54",  RomRegion::Sub68kEven,  0x00000, 0x8000, 0xd7c535b6u},
    {"epr-7183.ic67",  RomRegion::Sub68kOdd,   0x00000, 0x8000, 0xa6153af8u},

    // Z80 sound CPU (32 KB)
    {"epr-7234.ic73",  RomRegion::Z80,         0x0000,  0x4000, 0xd6397933u},
    {"epr-7233.ic72",  RomRegion::Z80,         0x4000,  0x4000, 0x504e76d9u},

    // SegaPCM sample ROMs (64 KB)
    {"epr-7231.ic5",   RomRegion::SegaPcm,     0x00000, 0x8000, 0x871c6b14u},
    {"epr-7232.ic6",   RomRegion::SegaPcm,     0x08000, 0x8000, 0x4b59340cu},

    // 3bpp planar tilemap / text ROMs (3 x 32 KB)
    {"epr-7196.ic31",  RomRegion::Tiles3bpp,   0,       0x8000, 0x347fa325u},
    {"epr-7197.ic46",  RomRegion::Tiles3bpp,   1,       0x8000, 0x39d98bd1u},
    {"epr-7198.ic60",  RomRegion::Tiles3bpp,   2,       0x8000, 0x3da3ea6bu},

    // Super-Scaler Sprite ROMs (32 x 32 KB = 1 MB; offset = logical bank index 0..31)
    {"epr-7199.ic1",   RomRegion::Sprites,     0,       0x8000, 0xb191e22fu},
    {"epr-7200.ic2",   RomRegion::Sprites,     1,       0x8000, 0xfc3bf8f3u},
    {"epr-7201.ic3",   RomRegion::Sprites,     2,       0x8000, 0xf5ba4e08u},
    {"epr-7202.ic4",   RomRegion::Sprites,     3,       0x8000, 0xb537d082u},
    {"epr-7203.ic5",   RomRegion::Sprites,     4,       0x8000, 0x70fb5ebbu},
    {"epr-7204.ic6",   RomRegion::Sprites,     5,       0x8000, 0x3711105cu},
    {"epr-7205.ic7",   RomRegion::Sprites,     6,       0x8000, 0xdcaa2ebfu},
    {"epr-7206.ic8",   RomRegion::Sprites,     7,       0x8000, 0x22844fa4u},
    {"epr-7207.ic11",  RomRegion::Sprites,     8,       0x8000, 0xa2c07741u},
    {"epr-7208.ic12",  RomRegion::Sprites,     9,       0x8000, 0x0f732717u},
    {"epr-7209.ic13",  RomRegion::Sprites,     10,      0x8000, 0x7a2dad15u},
    {"epr-7210.ic14",  RomRegion::Sprites,     11,      0x8000, 0x24596a8bu},
    {"epr-7211.ic15",  RomRegion::Sprites,     12,      0x8000, 0x60737b98u},
    {"epr-7212.ic16",  RomRegion::Sprites,     13,      0x8000, 0x9c782295u},
    {"epr-7213.ic17",  RomRegion::Sprites,     14,      0x8000, 0x5bb09a67u},
    {"epr-7214.ic18",  RomRegion::Sprites,     15,      0x8000, 0xe8c537d8u},
    {"epr-7215.ic21",  RomRegion::Sprites,     16,      0x8000, 0xdfe75f3du},
    {"epr-7216.ic22",  RomRegion::Sprites,     17,      0x8000, 0x6d4a7d7au},
    {"epr-7217.ic23",  RomRegion::Sprites,     18,      0x8000, 0x510e5e10u},
    {"epr-7218.ic24",  RomRegion::Sprites,     19,      0x8000, 0xcebf797cu},
    {"epr-7219.ic25",  RomRegion::Sprites,     20,      0x8000, 0xf6330038u},
    {"epr-7220.ic26",  RomRegion::Sprites,     21,      0x8000, 0xac62ae2eu},
    {"epr-7221.ic27",  RomRegion::Sprites,     22,      0x8000, 0x41f25a9cu},
    {"epr-7222.ic28",  RomRegion::Sprites,     23,      0x8000, 0xedbf5fc3u},
    {"epr-7223.ic29",  RomRegion::Sprites,     24,      0x8000, 0xed51fdc4u},
    {"epr-7224.ic30",  RomRegion::Sprites,     25,      0x8000, 0xec42c9efu},
    {"epr-7225.ic31",  RomRegion::Sprites,     26,      0x8000, 0x5e784271u},
    {"epr-7226.ic32",  RomRegion::Sprites,     27,      0x8000, 0x6d7b5c97u},
    {"epr-7227.ic33",  RomRegion::Sprites,     28,      0x8000, 0x60d7c1bbu},
    {"epr-7228.ic34",  RomRegion::Sprites,     29,      0x8000, 0xd5e15e66u},
    {"epr-7229.ic35",  RomRegion::Sprites,     30,      0x8000, 0xcd6e7500u},
    {"epr-7230.ic36",  RomRegion::Sprites,     31,      0x8000, 0x93e2d264u},

    // Road pattern ROM (32 KB) & Zoom lookup ROM (8 KB)
    {"epr-7181.ic2",   RomRegion::Road,        0,       0x8000, 0xb4740419u},
    {"epr-6844.ic123", RomRegion::Zoom,        0,       0x2000, 0xe3ec7bd6u},
}};

} // namespace sh::rom
