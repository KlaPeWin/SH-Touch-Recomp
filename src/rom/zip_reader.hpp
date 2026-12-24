#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace sh::rom {

struct ZipEntryInfo {
    std::string name;
    uint32_t crc32 = 0;
    uint32_t compressed_size = 0;
    uint32_t uncompressed_size = 0;
    uint16_t method = 0;
    uint32_t local_header_offset = 0;
};

class ZipReader {
public:
    bool open_file(const std::string& path, std::string& err);
    bool open_memory(std::span<const uint8_t> data, std::string& err);

    const std::vector<ZipEntryInfo>& entries() const { return entries_; }
    const ZipEntryInfo* find(const std::string& name) const;
    const ZipEntryInfo* find_by_crc(uint32_t crc32, uint32_t expected_size) const;

    bool extract(const ZipEntryInfo& entry, std::vector<uint8_t>& out, std::string& err) const;

    static uint32_t compute_crc32(std::span<const uint8_t> data);

private:
    bool parse_directory(std::string& err);

    std::vector<uint8_t> owned_buf_;
    std::span<const uint8_t> view_;
    std::vector<ZipEntryInfo> entries_;
    std::unordered_map<std::string, size_t> name_index_;
};

} // namespace sh::rom
