#include "rom/zip_reader.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>
#include <zlib.h>

namespace sh::rom {

namespace {

inline uint16_t read_le16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t read_le32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

} // namespace

uint32_t ZipReader::compute_crc32(std::span<const uint8_t> data) {
    uLong crc = ::crc32(0L, Z_NULL, 0);
    if (!data.empty()) {
        crc = ::crc32(crc, data.data(), static_cast<uInt>(data.size()));
    }
    return static_cast<uint32_t>(crc);
}

bool ZipReader::open_file(const std::string& path, std::string& err) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        err = "Failed to open ZIP file: " + path;
        return false;
    }
    const auto sz = ifs.tellg();
    if (sz < 22) {
        err = "ZIP file too small: " + path;
        return false;
    }
    owned_buf_.resize(static_cast<size_t>(sz));
    ifs.seekg(0, std::ios::beg);
    if (!ifs.read(reinterpret_cast<char*>(owned_buf_.data()), sz)) {
        err = "Failed to read ZIP file: " + path;
        owned_buf_.clear();
        return false;
    }
    view_ = owned_buf_;
    return parse_directory(err);
}

bool ZipReader::open_memory(std::span<const uint8_t> data, std::string& err) {
    if (data.size() < 22) {
        err = "ZIP buffer too small";
        return false;
    }
    owned_buf_.clear();
    view_ = data;
    return parse_directory(err);
}

bool ZipReader::parse_directory(std::string& err) {
    entries_.clear();
    name_index_.clear();

    const size_t total = view_.size();
    const size_t min_pos = (total > 65557) ? (total - 65557) : 0;
    size_t eocd = total;
    for (size_t i = total - 22 + 1; i-- > min_pos;) {
        if (read_le32(view_.data() + i) == 0x06054b50u) {
            eocd = i;
            break;
        }
    }
    if (eocd == total) {
        err = "ZIP End-of-Central-Directory record not found";
        return false;
    }

    const uint16_t count = read_le16(view_.data() + eocd + 10);
    const uint32_t cd_size = read_le32(view_.data() + eocd + 12);
    const uint32_t cd_offset = read_le32(view_.data() + eocd + 16);
    if (static_cast<size_t>(cd_offset) + cd_size > total) {
        err = "ZIP Central Directory out of bounds";
        return false;
    }

    size_t pos = cd_offset;
    entries_.reserve(count);
    for (uint16_t i = 0; i < count; ++i) {
        if (pos + 46 > total || read_le32(view_.data() + pos) != 0x02014b50u) {
            err = "Corrupt ZIP Central Directory entry";
            return false;
        }
        ZipEntryInfo info;
        info.method = read_le16(view_.data() + pos + 10);
        info.crc32 = read_le32(view_.data() + pos + 16);
        info.compressed_size = read_le32(view_.data() + pos + 20);
        info.uncompressed_size = read_le32(view_.data() + pos + 24);
        const uint16_t name_len = read_le16(view_.data() + pos + 28);
        const uint16_t extra_len = read_le16(view_.data() + pos + 30);
        const uint16_t comment_len = read_le16(view_.data() + pos + 32);
        info.local_header_offset = read_le32(view_.data() + pos + 42);
        if (pos + 46 + name_len + extra_len + comment_len > total) {
            err = "ZIP entry metadata truncated";
            return false;
        }
        info.name.assign(reinterpret_cast<const char*>(view_.data() + pos + 46), name_len);
        const size_t idx = entries_.size();
        entries_.push_back(info);
        name_index_[to_lower(info.name)] = idx;
        // Also index basename if zip has subdirectories
        const size_t slash = info.name.find_last_of("/\\");
        if (slash != std::string::npos && slash + 1 < info.name.size()) {
            name_index_[to_lower(info.name.substr(slash + 1))] = idx;
        }
        pos += 46 + name_len + extra_len + comment_len;
    }
    return true;
}

const ZipEntryInfo* ZipReader::find(const std::string& name) const {
    auto it = name_index_.find(to_lower(name));
    if (it == name_index_.end()) return nullptr;
    return &entries_[it->second];
}

const ZipEntryInfo* ZipReader::find_by_crc(uint32_t crc32, uint32_t expected_size) const {
    for (const auto& e : entries_) {
        if (e.crc32 == crc32 && e.uncompressed_size == expected_size) {
            return &e;
        }
    }
    return nullptr;
}

bool ZipReader::extract(const ZipEntryInfo& entry, std::vector<uint8_t>& out, std::string& err) const {
    const size_t lho = entry.local_header_offset;
    if (lho + 30 > view_.size() || read_le32(view_.data() + lho) != 0x04034b50u) {
        err = "Invalid local file header for " + entry.name;
        return false;
    }
    const uint16_t name_len = read_le16(view_.data() + lho + 26);
    const uint16_t extra_len = read_le16(view_.data() + lho + 28);
    const size_t data_off = lho + 30 + name_len + extra_len;
    if (data_off + entry.compressed_size > view_.size()) {
        err = "Compressed data out of bounds for " + entry.name;
        return false;
    }

    const uint8_t* src = view_.data() + data_off;
    out.resize(entry.uncompressed_size);

    if (entry.method == 0) {
        if (entry.compressed_size != entry.uncompressed_size) {
            err = "Stored entry size mismatch for " + entry.name;
            return false;
        }
        if (!out.empty()) {
            std::memcpy(out.data(), src, out.size());
        }
    } else if (entry.method == 8) {
        z_stream zs{};
        zs.next_in = const_cast<Bytef*>(src);
        zs.avail_in = entry.compressed_size;
        zs.next_out = out.data();
        zs.avail_out = entry.uncompressed_size;
        if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
            err = "inflateInit2 failed for " + entry.name;
            return false;
        }
        const int rc = inflate(&zs, Z_FINISH);
        inflateEnd(&zs);
        if (rc != Z_STREAM_END || zs.total_out != entry.uncompressed_size) {
            err = "DEFLATE inflate failed for " + entry.name;
            return false;
        }
    } else {
        err = "Unsupported ZIP compression method " + std::to_string(entry.method) + " for " + entry.name;
        return false;
    }

    const uint32_t actual_crc = compute_crc32(out);
    if (actual_crc != entry.crc32) {
        err = "ZIP CRC32 mismatch inside archive for " + entry.name;
        return false;
    }
    return true;
}

} // namespace sh::rom
