#include "omc/casc/idx.hpp"

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <stdexcept>

#include "omc/casc/encoding.hpp"

#include "omc/core/byte_reader.hpp"
#include "omc/core/par_rows.hpp"
#include "omc/platform/file.hpp"

namespace omc::casc {

using core::ByteReader;

static uint8_t hex_nibble(char c) {
    if (c >= '0' && c <= '9') return uint8_t(c - '0');
    if (c >= 'a' && c <= 'f') return uint8_t(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return uint8_t(c - 'A' + 10);
    throw std::runtime_error("bad hex digit");
}

EKey9 ekey9_from_hex(const std::string& hex) {
    if (hex.size() < 18) throw std::runtime_error("ekey hex too short");
    EKey9 k{};
    for (size_t i = 0; i < 9; ++i)
        k[i] = uint8_t(hex_nibble(hex[2 * i]) << 4 | hex_nibble(hex[2 * i + 1]));
    return k;
}

std::vector<std::pair<EKey9, Location>> IdxIndex::parse_idx(
    const std::vector<uint8_t>& blob) {
    ByteReader r(blob);
    if (blob.size() < 0x28) throw std::runtime_error("idx too small");

    r.seek(0x0C);
    uint8_t size_bytes = r.u8();
    uint8_t off_bytes = r.u8();
    uint8_t key_bytes = r.u8();
    uint8_t segment_bits = r.u8();

    r.seek(0x20);
    uint32_t entries_size = r.u32le();

    if (key_bytes < 9 || off_bytes == 0 || off_bytes > 8 || size_bytes == 0 ||
        size_bytes > 8 || segment_bits >= 64)
        throw std::runtime_error("idx: implausible field widths");

    const size_t entry_len = size_t(key_bytes) + off_bytes + size_bytes;
    const size_t count = entry_len ? entries_size / entry_len : 0;
    const uint64_t offset_mask =
        (segment_bits >= 64) ? ~0ull : ((1ull << segment_bits) - 1);

    if (count > (blob.size() - 0x28) / entry_len) throw std::runtime_error("idx: entries do not fit");

    std::vector<std::pair<EKey9, Location>> out;
    out.reserve(count);
    r.seek(0x28);
    for (size_t i = 0; i < count; ++i) {
        EKey9 key{};
        for (int b = 0; b < 9; ++b) key[b] = r.u8();
        for (int b = 9; b < key_bytes; ++b) r.u8();

        uint64_t packed = r.uint_be(off_bytes);
        uint64_t size = r.uint_le(size_bytes);

        Location loc;
        loc.file_index = uint32_t(packed >> segment_bits);
        loc.offset = packed & offset_mask;
        loc.size = uint32_t(size);
        out.emplace_back(key, loc);
    }
    return out;
}

namespace {

using IdxRows = std::vector<std::pair<EKey9, Location>>;

bool row_less(const IdxRows::value_type& a, const IdxRows::value_type& b) { return a.first < b.first; }
bool row_same(const IdxRows::value_type& a, const IdxRows::value_type& b) { return a.first == b.first; }

void keep_last(IdxRows& rows) {
    std::reverse(rows.begin(), rows.end());
    std::stable_sort(rows.begin(), rows.end(), row_less);
    rows.erase(std::unique(rows.begin(), rows.end(), row_same), rows.end());
}

IdxRows merge_files(std::vector<IdxRows> parts) {
    while (parts.size() > 1) {
        std::vector<IdxRows> next((parts.size() + 1) / 2);
        core::RowPool::instance().run(0, int(next.size()), 1, [&](int a, int b) {
            for (std::size_t i = std::size_t(a); i < std::size_t(b); ++i) {
                IdxRows& early = parts[i * 2];
                if (i * 2 + 1 == parts.size()) {
                    next[i] = std::move(early);
                    continue;
                }
                IdxRows& late = parts[i * 2 + 1];
                IdxRows& out = next[i];
                out.resize(early.size() + late.size());
                std::merge(late.begin(), late.end(), early.begin(), early.end(), out.begin(), row_less);
                out.erase(std::unique(out.begin(), out.end(), row_same), out.end());
                IdxRows().swap(early);
                IdxRows().swap(late);
            }
        });
        parts = std::move(next);
    }
    return parts.empty() ? IdxRows() : std::move(parts.front());
}

}

void IdxIndex::build(const std::string& data_dir) {
    data_dir_ = data_dir;
    map_.clear();
    sorted_.clear();
    const bool old = casc_index_maps_old();
    const std::vector<std::string> files = platform::list_dir(data_dir, ".idx");
    if (!old && !std::getenv("OMC_CASC_SERIAL_OLD")) {
        std::vector<IdxRows> parts(files.size());
        std::vector<std::exception_ptr> errors(files.size());
        core::RowPool::instance().run(0, int(files.size()), 1, [&](int a, int b) {
            for (std::size_t i = std::size_t(a); i < std::size_t(b); ++i) try {
                    parts[i] = parse_idx(platform::read_file(files[i]));
                    keep_last(parts[i]);
                } catch (...) {
                    errors[i] = std::current_exception();
                }
        });
        for (const std::exception_ptr& e : errors)
            if (e) std::rethrow_exception(e);
        sorted_ = merge_files(std::move(parts));
        sorted_.shrink_to_fit();
        return;
    }
    for (const auto& path : files) {
        auto blob = platform::read_file(path);
        for (auto& [key, loc] : parse_idx(blob)) {
            if (old) map_[key] = loc;
            else sorted_.emplace_back(key, loc);
        }
    }
    if (!old) {
        std::reverse(sorted_.begin(), sorted_.end());
        std::stable_sort(sorted_.begin(), sorted_.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        sorted_.erase(std::unique(sorted_.begin(), sorted_.end(), [](const auto& a, const auto& b) { return a.first == b.first; }), sorted_.end());
        sorted_.shrink_to_fit();
    }
}

const Location* IdxIndex::find(const EKey9& key) const {
    if (!map_.empty()) {
        auto it = map_.find(key);
        return it == map_.end() ? nullptr : &it->second;
    }
    auto it = std::lower_bound(sorted_.begin(), sorted_.end(), key, [](const auto& e, const EKey9& k) { return e.first < k; });
    return it != sorted_.end() && it->first == key ? &it->second : nullptr;
}

const Location* IdxIndex::find_hex(const std::string& ekey_hex) const {
    return find(ekey9_from_hex(ekey_hex));
}

}
