#include "rom/rom_set.hpp"
#include "rom/rom_manifest.hpp"
#include "rom/zip_reader.hpp"

#include <cstdio>
#include <cstring>

namespace sh::rom {

namespace {

std::string hex32(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08x", v);
    return buf;
}

uint32_t read_be32_vec(const std::vector<uint8_t>& v, uint32_t addr) {
    if (static_cast<size_t>(addr) + 4 > v.size()) return 0;
    return (static_cast<uint32_t>(v[addr]) << 24) |
           (static_cast<uint32_t>(v[addr + 1]) << 16) |
           (static_cast<uint32_t>(v[addr + 2]) << 8) |
           static_cast<uint32_t>(v[addr + 3]);
}

} // namespace

uint32_t RomSet::read_main_be32(uint32_t addr) const {
    return read_be32_vec(main_68k, addr);
}

uint32_t RomSet::read_sub_be32(uint32_t addr) const {
    return read_be32_vec(sub_68k, addr);
}

RomLoadResult RomLoader::load_from_zip_file(const std::string& path, bool strict_crc) {
    RomLoadResult res;
    res.total_expected = kSharrierManifest.size();
    ZipReader zip;
    std::string err;
    if (!zip.open_file(path, err)) {
        res.errors.push_back(err);
        return res;
    }
    return load_internal(zip, strict_crc);
}

RomLoadResult RomLoader::load_from_zip_memory(std::span<const uint8_t> zip_bytes, bool strict_crc) {
    RomLoadResult res;
    res.total_expected = kSharrierManifest.size();
    ZipReader zip;
    std::string err;
    if (!zip.open_memory(zip_bytes, err)) {
        res.errors.push_back(err);
        return res;
    }
    return load_internal(zip, strict_crc);
}

RomLoadResult RomLoader::load_internal(ZipReader& zip, bool strict_crc) {
    RomLoadResult res;
    res.total_expected = kSharrierManifest.size();

    auto& r = res.roms;
    r.main_68k.assign(RomSet::kMain68kSize, 0);
    r.sub_68k.assign(RomSet::kSub68kSize, 0);
    r.z80.assign(RomSet::kZ80Size, 0);
    r.pcm.assign(RomSet::kPcmSize, 0x80);
    for (auto& t : r.tiles_raw) t.assign(RomSet::kTilePlaneSz, 0);
    for (auto& s : r.sprites_raw) s.assign(0x8000, 0xFF);
    r.road.assign(RomSet::kRoadSize, 0);
    r.zoom.assign(RomSet::kZoomSize, 0);

    std::vector<uint8_t> data;
    for (const auto& spec : kSharrierManifest) {
        const ZipEntryInfo* entry = zip.find(spec.filename);
        if (!entry) {
            entry = zip.find_by_crc(spec.crc32, spec.size);
            if (entry) {
                res.warnings.push_back(std::string("Matched ") + spec.filename + " via CRC32 as " + entry->name);
            }
        }
        if (!entry) {
            res.errors.push_back(std::string("Missing ROM file: ") + spec.filename + " (expected CRC " + hex32(spec.crc32) + ")");
            continue;
        }
        if (entry->uncompressed_size != spec.size) {
            res.errors.push_back(std::string("Size mismatch for ") + spec.filename + ": got " +
                                 std::to_string(entry->uncompressed_size) + ", expected " + std::to_string(spec.size));
            continue;
        }
        std::string err;
        if (!zip.extract(*entry, data, err)) {
            res.errors.push_back(err);
            continue;
        }
        if (entry->crc32 != spec.crc32) {
            std::string msg = std::string("CRC32 mismatch for ") + spec.filename + ": got " +
                              hex32(entry->crc32) + ", expected " + hex32(spec.crc32);
            if (strict_crc) {
                res.errors.push_back(msg);
                continue;
            } else {
                res.warnings.push_back(msg);
            }
        }

        switch (spec.region) {
            case RomRegion::Main68kEven:
                for (size_t i = 0; i < data.size(); ++i) r.main_68k[spec.offset + i * 2] = data[i];
                break;
            case RomRegion::Main68kOdd:
                for (size_t i = 0; i < data.size(); ++i) r.main_68k[spec.offset + i * 2 + 1] = data[i];
                break;
            case RomRegion::Sub68kEven:
                for (size_t i = 0; i < data.size(); ++i) r.sub_68k[spec.offset + i * 2] = data[i];
                break;
            case RomRegion::Sub68kOdd:
                for (size_t i = 0; i < data.size(); ++i) r.sub_68k[spec.offset + i * 2 + 1] = data[i];
                break;
            case RomRegion::Z80:
                std::memcpy(r.z80.data() + spec.offset, data.data(), data.size());
                break;
            case RomRegion::SegaPcm:
                std::memcpy(r.pcm.data() + spec.offset, data.data(), data.size());
                break;
            case RomRegion::Tiles3bpp:
                r.tiles_raw[spec.offset] = data;
                break;
            case RomRegion::Sprites:
                r.sprites_raw[spec.offset] = data;
                break;
            case RomRegion::Road:
                r.road = data;
                break;
            case RomRegion::Zoom:
                r.zoom = data;
                break;
        }
        ++res.matched_count;
    }

    if (!res.errors.empty()) {
        res.ok = false;
        r.valid = false;
        return res;
    }

    decode_tiles(r);
    pack_sprites(r);

    // Sanity check CPU reset vectors
    const uint32_t main_ssp = r.read_main_be32(0);
    const uint32_t main_pc  = r.read_main_be32(4);
    const uint32_t sub_ssp  = r.read_sub_be32(0);
    const uint32_t sub_pc   = r.read_sub_be32(4);
    if (main_pc == 0 || main_pc >= RomSet::kMain68kSize || sub_pc == 0 || sub_pc >= RomSet::kSub68kSize) {
        res.errors.push_back("Invalid 68k reset vector after interleaving (main_pc=" +
                             hex32(main_pc) + ", sub_pc=" + hex32(sub_pc) + ")");
        return res;
    }
    (void)main_ssp;
    (void)sub_ssp;

    r.valid = true;
    res.ok = true;
    return res;
}

void RomLoader::decode_tiles(RomSet& roms) {
    // Sega System 16 / Hang-On 3bpp planar 8x8 tiles (3 ROMs: ic31, ic46, ic60)
    // Plane 0: ic31, Plane 1: ic46, Plane 2: ic60; 8 bytes per tile, MSB = leftmost pixel
    roms.tiles_8bpp.assign(RomSet::kTileCount * 64, 0);
    for (size_t tile = 0; tile < RomSet::kTileCount; ++tile) {
        for (size_t row = 0; row < 8; ++row) {
            const size_t off = tile * 8 + row;
            const uint8_t p0 = roms.tiles_raw[0][off];
            const uint8_t p1 = roms.tiles_raw[1][off];
            const uint8_t p2 = roms.tiles_raw[2][off];
            for (size_t col = 0; col < 8; ++col) {
                const uint8_t bit = static_cast<uint8_t>(7 - col);
                const uint8_t px = static_cast<uint8_t>(
                    ((p0 >> bit) & 1u) |
                    (((p1 >> bit) & 1u) << 1) |
                    (((p2 >> bit) & 1u) << 2));
                roms.tiles_8bpp[tile * 64 + row * 8 + col] = px;
            }
        }
    }
}

void RomLoader::pack_sprites(RomSet& roms) {
    // Space Harrier sprite ROMs: 32 x 32 KB = 1 MB organized as 4 banks of 256 KB.
    // Within each bank of 8 ROMs (4 x 16-bit pairs? or 32-bit 4-lane):
    // Store bank-paired 16-bit big-endian words preserving raw access too.
    // Verified directly during Phase 3 sprite inspection.
    roms.sprites_16.assign(RomSet::kSpriteRomSz / 2, 0);
    for (size_t bank = 0; bank < 4; ++bank) {
        // 8 ROMs per bank -> 4 pairs of 32 KB = 64K words (128 KB? No: 8*32KB = 256KB = 128K words)
        const size_t base_rom = bank * 8;
        const size_t base_word = bank * 0x20000;
        for (size_t pair = 0; pair < 4; ++pair) {
            const auto& a = roms.sprites_raw[base_rom + pair];
            const auto& b = roms.sprites_raw[base_rom + pair + 4];
            for (size_t i = 0; i < 0x8000; ++i) {
                roms.sprites_16[base_word + pair * 0x8000 + i] =
                    static_cast<uint16_t>((a[i] << 8) | b[i]);
            }
        }
    }
}

} // namespace sh::rom
