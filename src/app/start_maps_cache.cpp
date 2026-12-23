#include <atomic>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>

#include "omc/app/start_maps.hpp"
#include "omc/casc/storage.hpp"
#include "omc/platform/file.hpp"

namespace omc::app {

namespace {

constexpr char kMagic[9] = "OMCMAPS2";
constexpr std::uint64_t kMaxFile = 64u << 20;

std::uint64_t sum_of(const std::string& s, std::size_t n) {
    std::uint64_t h = 1469598103934665603ull;
    for (std::size_t i = 0; i < n; ++i) h = (h ^ std::uint8_t(s[i])) * 1099511628211ull;
    return h;
}

void put_u64(std::string& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) out.push_back(char(v >> (8 * i)));
}

std::uint64_t u64_at(const std::string& s, std::size_t at) {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < 8; ++i) v |= std::uint64_t(std::uint8_t(s[at + i])) << (8 * i);
    return v;
}

void put_text(std::string& out, const std::string& s) {
    put_u64(out, s.size());
    out += s;
}

bool get_u64(const std::string& in, std::size_t& at, std::size_t end, std::uint64_t& v) {
    if (end - at < 8) return false;
    v = u64_at(in, at);
    at += 8;
    return true;
}

bool get_text(const std::string& in, std::size_t& at, std::size_t end, std::string& s) {
    std::uint64_t n = 0;
    if (!get_u64(in, at, end, n) || n > end - at) return false;
    s.assign(in, at, std::size_t(n));
    at += std::size_t(n);
    return true;
}

std::string list_key(const casc::Storage& store) {
    return store.root_ckey_hex() + "|" + store.text_locale() + "|" + std::to_string(store.index().size()) + (std::getenv("OMC_MISSION_MATCH_OLD") ? "|a" : "|b") +
           (std::getenv("OMC_START_MAP_NAMES_OLD") ? "a" : "b");
}

std::string list_file(const std::string& dir, const casc::Storage& store) {
    std::string tag;
    for (const char c : store.text_locale())
        if (std::isalnum(static_cast<unsigned char>(c))) tag.push_back(c);
    return dir + "/maps_" + (tag.empty() ? "base" : tag) + ".bin";
}

bool load_list(const std::string& file, const std::string& key, std::vector<platform::MapEntry>& out) {
    std::ifstream f(omc::platform::u8path(file), std::ios::binary | std::ios::ate);
    if (!f) return false;
    const std::streamoff size = f.tellg();
    if (size < 16 || std::uint64_t(size) > kMaxFile) return false;
    std::string in(std::size_t(size), '\0');
    f.seekg(0);
    f.read(in.data(), size);
    if (!f || in.compare(0, 8, kMagic, 8) != 0) return false;
    const std::size_t end = in.size() - 8;
    if (sum_of(in, end) != u64_at(in, end)) return false;
    std::size_t at = 8;
    std::string had;
    std::uint64_t count = 0;
    if (!get_text(in, at, end, had) || had != key || !get_u64(in, at, end, count) || count > (end - at) / 17) return false;
    std::vector<platform::MapEntry> list(static_cast<std::size_t>(count));
    for (platform::MapEntry& e : list) {
        if (!get_text(in, at, end, e.path) || !get_text(in, at, end, e.name) || at >= end) return false;
        const std::uint8_t bits = std::uint8_t(in[at++]);
        e.casc = bits & 1;
        e.folder = bits & 2;
    }
    if (at != end) return false;
    out = std::move(list);
    return true;
}

bool save_list(const std::string& file, const std::string& key, const std::vector<platform::MapEntry>& list) {
    std::string out(kMagic, 8);
    put_text(out, key);
    put_u64(out, list.size());
    for (const platform::MapEntry& e : list) {
        put_text(out, e.path);
        put_text(out, e.name);
        out.push_back(char((e.casc ? 1 : 0) | (e.folder ? 2 : 0)));
    }
    put_u64(out, sum_of(out, out.size()));
    static std::atomic<std::uint32_t> serial{0};
    const auto to = omc::platform::u8path(file);
    const auto tmp = omc::platform::u8path(file + "." + std::to_string(std::random_device{}()) + "." + std::to_string(serial.fetch_add(1)) + ".tmp");
    std::error_code ec, ignored;
    std::filesystem::create_directories(to.parent_path(), ec);
    std::ofstream f(tmp, std::ios::binary);
    f.write(out.data(), std::streamsize(out.size()));
    f.close();
    if (f) std::filesystem::rename(tmp, to, ec);
    if (!f || ec) {
        std::filesystem::remove(tmp, ignored);
        return false;
    }
    return true;
}

}

std::vector<platform::MapEntry> cached_store_maps(const casc::Storage& store, int threads, StartProgress& progress, const MapNamer& namer) {
    const std::string dir = std::getenv("OMC_START_MAPS_CACHE_OLD") ? std::string() : casc::cache_dir();
    if (dir.empty() || !store.has_mndx() || store.root_ckey_hex().empty() || store.overlay_size()) return scan_store_maps(store, threads, progress, namer);
    const std::string key = list_key(store), file = list_file(dir, store);
    std::vector<platform::MapEntry> list;
    if (load_list(file, key, list)) {
        progress.total.store(1);
        progress.done.store(1);
        return list;
    }
    list = scan_store_maps(store, threads, progress, namer);
    if (!progress.cancel.load() && !progress.unread.load()) save_list(file, key, list);
    return list;
}

}
