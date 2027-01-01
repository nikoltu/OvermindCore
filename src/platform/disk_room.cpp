#include "omc/platform/disk_room.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <filesystem>

#include "omc/platform/file.hpp"

namespace fs = std::filesystem;

namespace omc::platform {

namespace {

constexpr std::uintmax_t kKilo = 1024, kMega = kKilo * kKilo, kBesides = 64 * kKilo;

std::atomic<std::uintmax_t>& unwritten() {
    static std::atomic<std::uintmax_t> bytes{0};
    return bytes;
}

bool free_bytes(const std::string& dir, std::uintmax_t& out) {
    if (const char* given = std::getenv("OMC_DISK_FREE"); given && *given) {
        out = std::strtoull(given, nullptr, 10);
        return true;
    }
    std::error_code ec;
    fs::path at = u8path(dir.empty() ? std::string(".") : dir);
    while (!fs::exists(at, ec) && at.has_parent_path() && at.parent_path() != at) at = at.parent_path();
    const fs::space_info disk = fs::space(at.empty() ? fs::path(".") : at, ec);
    out = disk.available;
    return !ec;
}

}

void note_unwritten(std::uintmax_t bytes) { unwritten().store(bytes); }

std::uintmax_t last_unwritten() { return unwritten().load(); }

std::uintmax_t folder_bytes(const std::string& dir) {
    std::uintmax_t sum = 0;
    std::error_code ec, one;
    for (fs::directory_iterator it(u8path(dir), ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(one)) {
            const std::uintmax_t n = it->file_size(one);
            if (!one) sum += n;
        }
    return sum;
}

std::string disk_words(std::uintmax_t bytes) {
    if (bytes < kMega) return std::to_string((bytes + kKilo - 1) / kKilo) + " KB";
    const std::uintmax_t tenths = (bytes * 10 + kMega - 1) / kMega;
    return std::to_string(tenths / 10) + (tenths % 10 ? "." + std::to_string(tenths % 10) : "") + " MB";
}

std::string why_not_written(const std::string& dir, std::uintmax_t needed, const std::string& otherwise) {
    static const bool old = std::getenv("OMC_DISK_FULL_WORDS_OLD") != nullptr;
    std::uintmax_t left = 0;
    const std::uintmax_t all = needed + kBesides;
    if (old || !free_bytes(dir, left) || left >= all) return otherwise;
    return "There is no room on the disk: " + disk_words(all) + " are needed, " + disk_words(left / kKilo * kKilo) + " are free.";
}

}
