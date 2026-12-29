#include "omc/app/player_files.hpp"
#include "omc/platform/file.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <unordered_map>
#include <utility>

#include "omc/app/background_list.hpp"
#include "omc/app/install.hpp"
#include "omc/app/player_variables.hpp"
#include "omc/formats/mpq.hpp"
#include "omc/formats/replay_events.hpp"

namespace omc::app {
namespace {

namespace fs = std::filesystem;

std::string lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

std::string stamp(const fs::file_time_type& t) {
    const auto sys = std::chrono::time_point_cast<std::chrono::system_clock::duration>(t - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
    const std::time_t tt = std::chrono::system_clock::to_time_t(sys);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &tt);
#else
    localtime_r(&tt, &tm);
#endif
    char buf[80];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02d %02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
    return buf;
}

std::uint32_t le32(const std::vector<uint8_t>& b, std::size_t at) {
    return std::uint32_t(b.at(at)) | std::uint32_t(b.at(at + 1)) << 8 | std::uint32_t(b.at(at + 2)) << 16 | std::uint32_t(b.at(at + 3)) << 24;
}

const std::array<std::uint32_t, 0x500>& crypt_words() {
    static const std::array<std::uint32_t, 0x500> words = [] {
        std::array<std::uint32_t, 0x500> t{};
        std::uint32_t seed = 0x00100001u;
        const auto next = [&seed] { return (seed = (seed * 125 + 3) % 0x2AAAABu) & 0xFFFFu; };
        for (std::uint32_t i = 0; i < 0x100; ++i)
            for (std::uint32_t k = 0; k < 5; ++k) {
                const std::uint32_t high = next();
                t[i + k * 0x100] = high << 16 | next();
            }
        return t;
    }();
    return words;
}

std::uint32_t name_hash(const std::string& name, std::uint32_t kind) {
    std::uint32_t a = 0x7FED7FEDu, b = 0xEEEEEEEEu;
    for (const char raw : name) {
        std::uint32_t c = std::uint8_t(raw);
        if (c >= 'a' && c <= 'z') c -= 32;
        a = crypt_words()[kind + c] ^ (a + b);
        b = c + a + b + (b << 5) + 3;
    }
    return a;
}

std::vector<std::uint32_t> table_words(const std::vector<uint8_t>& raw, const char* key_name) {
    std::vector<std::uint32_t> out(raw.size() / 4);
    std::uint32_t key = name_hash(key_name, 0x300), seed = 0xEEEEEEEEu;
    for (std::size_t i = 0; i < out.size(); ++i) {
        seed += crypt_words()[0x400 + (key & 0xFF)];
        out[i] = le32(raw, i * 4) ^ (key + seed);
        key = ((~key << 21) + 0x11111111u) | (key >> 11);
        seed = out[i] + seed + (seed << 5) + 3;
    }
    return out;
}

class ArchiveHead {
public:
    explicit ArchiveHead(const std::string& path) : f_(omc::platform::u8path(path), std::ios::binary) {
        static const bool whole = std::getenv("OMC_PLAYER_FILES_HEAD_OLD") != nullptr;
        whole_ = whole;
        if (whole_) {
            head_.assign(std::istreambuf_iterator<char>(f_), std::istreambuf_iterator<char>());
            return;
        }
        f_.seekg(0, std::ios::end);
        const std::streamoff end = f_ ? std::streamoff(f_.tellg()) : 0;
        size_ = end > 0 ? std::uint64_t(end) : 0;
        grow(4096);
        if (head_.size() >= 16 && head_[0] == 'M' && head_[1] == 'P' && head_[2] == 'Q' && head_[3] == 0x1B) grow(16 + std::uint64_t(le32(head_, 12)));
    }

    const std::vector<uint8_t>& bytes() const { return head_; }

    formats::Mpq open_for(const std::string& name) {
        if (whole_) return formats::Mpq::open(head_);
        const std::uint64_t base = archive_start();
        const std::uint32_t hash_count = le32(head_, std::size_t(base) + 24), block_count = le32(head_, std::size_t(base) + 28);
        const std::vector<uint8_t> hash_raw = range(base + le32(head_, std::size_t(base) + 16), std::uint64_t(hash_count) * 16);
        const std::vector<uint8_t> block_raw = range(base + le32(head_, std::size_t(base) + 20), std::uint64_t(block_count) * 16);
        const std::vector<std::uint32_t> hash = table_words(hash_raw, "(hash table)"), block = table_words(block_raw, "(block table)");
        const std::uint32_t index = block_of(hash, hash_count, name);
        if (index >= block_count) throw std::runtime_error("no entry");
        const std::size_t e = std::size_t(index) * 4;
        const bool packed = (block[e + 3] & 0x00000300u) != 0 || (block[e + 3] & 0x01000000u) != 0;
        const std::uint64_t at = base + block[e];
        const std::vector<uint8_t> data = range(at, packed ? block[e + 1] : block[e + 2]);
        const std::uint64_t end = std::max<std::uint64_t>(at + data.size(), base + 32);
        if (end - base + hash_raw.size() > 0xFFFFFFFFu) throw std::runtime_error("far entry");
        std::vector<uint8_t> image;
        image.reserve(std::size_t(end) + hash_raw.size() + block_raw.size());
        image.assign(head_.begin(), head_.begin() + std::ptrdiff_t(base + 32));
        image.resize(std::size_t(end));
        std::copy(data.begin(), data.end(), image.begin() + std::ptrdiff_t(at));
        put32(image, std::size_t(base) + 16, std::uint32_t(end - base));
        put32(image, std::size_t(base) + 20, std::uint32_t(end - base + hash_raw.size()));
        image.insert(image.end(), hash_raw.begin(), hash_raw.end());
        image.insert(image.end(), block_raw.begin(), block_raw.end());
        return formats::Mpq::open(std::move(image));
    }

private:
    static void put32(std::vector<uint8_t>& b, std::size_t at, std::uint32_t v) {
        for (int i = 0; i < 4; ++i) b[at + std::size_t(i)] = uint8_t(v >> (8 * i));
    }

    static std::uint32_t block_of(const std::vector<std::uint32_t>& hash, std::uint32_t count, const std::string& name) {
        const std::uint32_t a = name_hash(name, 0x100), b = name_hash(name, 0x200);
        const std::uint32_t start = count ? name_hash(name, 0) % count : 0;
        for (std::uint32_t i = 0; i < count; ++i) {
            const std::size_t e = std::size_t((std::uint64_t(start) + i) % count) * 4;
            if (hash[e + 3] == 0xFFFFFFFFu) break;
            if (hash[e + 3] != 0xFFFFFFFEu && hash[e] == a && hash[e + 1] == b) return hash[e + 3];
        }
        return 0xFFFFFFFFu;
    }

    std::vector<uint8_t> range(std::uint64_t at, std::uint64_t count) {
        if (at > size_ || count > size_ - at) throw std::runtime_error("short file");
        std::vector<uint8_t> out(static_cast<std::size_t>(count));
        f_.clear();
        f_.seekg(std::streamoff(at));
        if (count > 0 && !f_.read(reinterpret_cast<char*>(out.data()), std::streamsize(count))) throw std::runtime_error("short read");
        return out;
    }

    void grow(std::uint64_t want) {
        want = std::min(want, size_);
        if (want <= head_.size()) return;
        const std::vector<uint8_t> more = range(head_.size(), want - head_.size());
        head_.insert(head_.end(), more.begin(), more.end());
    }

    std::uint64_t archive_start() {
        for (std::uint64_t o = 0; o + 32 <= size_; o += 512) {
            if (o + 32 > head_.size()) grow(std::max<std::uint64_t>(o + 32, std::uint64_t(head_.size()) * 2));
            const std::size_t i = std::size_t(o);
            if (head_[i] == 'M' && head_[i + 1] == 'P' && head_[i + 2] == 'Q' && head_[i + 3] == 0x1A) return o;
        }
        throw std::runtime_error("no archive");
    }

    std::ifstream f_;
    std::uint64_t size_ = 0;
    std::vector<uint8_t> head_;
    bool whole_ = false;
};

// Map title and play time of a replay. Anything unreadable leaves the fields empty.
void read_replay(const std::string& path, PlayerFile& out) {
    try {
        ArchiveHead file(path);
        const std::vector<uint8_t>& bytes = file.bytes();
        if (bytes.empty()) return;
        out.seconds = formats::decode_replay_version(bytes).elapsed_game_loops / 16;
        const formats::Mpq mpq = file.open_for("replay.details");
        const formats::ReplayValue d = formats::decode_replay_details(mpq.read_file("replay.details"));
        out.map = d.field("m_title").bytes();
        for (const formats::ReplayValue& p : d.field("m_playerList").items()) {
            const std::string name = p.field("m_name").bytes();
            if (name.empty()) continue;
            const std::string race = p.field("m_race").bytes();
            out.players += (out.players.empty() ? "" : " vs ") + name + (race.empty() ? "" : " (" + race + ")");
        }
    } catch (const std::exception&) {
    }
}

struct VersionedReader {
    const std::vector<uint8_t>& d;
    size_t i = 0;
    uint8_t byte() {
        if (i >= d.size()) throw std::runtime_error("short");
        return d[i++];
    }
    int64_t vint() {
        uint8_t b = byte();
        const bool neg = (b & 1) != 0;
        int64_t v = (b >> 1) & 0x3f;
        int shift = 6;
        while (b & 0x80) {
            b = byte();
            v |= int64_t(b & 0x7f) << shift;
            shift += 7;
        }
        return neg ? -v : v;
    }
};

struct SaveField {
    std::map<int, std::string> text;
    std::map<int, int64_t> number;
    std::map<int, SaveField> sub;
};

SaveField read_value(VersionedReader& r, int depth, std::string* blob, int64_t* num) {
    SaveField out;
    if (depth > 8) throw std::runtime_error("deep");
    const uint8_t type = r.byte();
    switch (type) {
    case 0: {
        const int64_t n = r.vint();
        for (int64_t k = 0; k < n && k < 4096; ++k) read_value(r, depth + 1, nullptr, nullptr);
        break;
    }
    case 1: {
        const int64_t bits = r.vint();
        r.i += size_t((bits + 7) / 8);
        break;
    }
    case 2: {
        const int64_t n = r.vint();
        if (n < 0 || r.i + size_t(n) > r.d.size()) throw std::runtime_error("blob");
        if (blob) blob->assign(reinterpret_cast<const char*>(r.d.data()) + r.i, size_t(n));
        r.i += size_t(n);
        break;
    }
    case 3:
        r.vint();
        read_value(r, depth + 1, nullptr, nullptr);
        break;
    case 4:
        if (r.byte()) read_value(r, depth + 1, blob, num);
        break;
    case 5: {
        const int64_t n = r.vint();
        for (int64_t k = 0; k < n && k < 256; ++k) {
            const int tag = int(r.vint());
            std::string b;
            int64_t v = 0;
            SaveField inner = read_value(r, depth + 1, &b, &v);
            if (!b.empty()) out.text[tag] = b;
            out.number[tag] = v;
            for (auto& kv : inner.text) out.sub[tag].text[kv.first] = kv.second;
        }
        break;
    }
    case 6:
        if (num) *num = r.byte();
        else r.byte();
        break;
    case 7:
        r.i += 4;
        break;
    case 8:
        r.i += 8;
        break;
    case 9: {
        const int64_t v = r.vint();
        if (num) *num = v;
        break;
    }
    default:
        throw std::runtime_error("type");
    }
    return out;
}

void read_save(const std::string& path, PlayerFile& out) {
    try {
        ArchiveHead file(path);
        const std::vector<uint8_t>& bytes = file.bytes();
        if (bytes.empty()) return;
        const formats::ReplayVersion v = formats::decode_replay_version(bytes);
        if (bytes.size() > 16) {
            const std::uint32_t len = std::uint32_t(bytes[12]) | std::uint32_t(bytes[13]) << 8 | std::uint32_t(bytes[14]) << 16 | std::uint32_t(bytes[15]) << 24;
            if (len > 0 && size_t(len) + 16 <= bytes.size()) {
                const std::vector<uint8_t> head(bytes.begin() + 16, bytes.begin() + 16 + len);
                VersionedReader hr{head};
                const SaveField h = read_value(hr, 0, nullptr, nullptr);
                const auto it = h.number.find(2);
                if (it != h.number.end() && it->second > 0) out.seconds = it->second / 16;
            }
        }
        out.version = std::to_string(v.major) + "." + std::to_string(v.minor) + "." + std::to_string(v.revision) + "." + std::to_string(v.build);
        out.old_build = std::to_string(v.build) != supported_build();
        const formats::Mpq mpq = file.open_for("save.details");
        const std::vector<uint8_t> details = mpq.read_file("save.details");
        VersionedReader r{details};
        const SaveField d = read_value(r, 0, nullptr, nullptr);
        const auto text = [&](int tag) {
            const auto it = d.text.find(tag);
            return it == d.text.end() ? std::string() : it->second;
        };
        out.title = text(1);
        out.difficulty = text(2);
        const auto img = d.sub.find(3);
        if (img != d.sub.end() && img->second.text.count(0)) out.image = img->second.text.at(0);
        out.map = out.title;
    } catch (const std::exception&) {
    }
}

struct Found {
    PlayerFile file;
    fs::file_time_type time{};
    std::uintmax_t size = 0;
    bool detailed = false;

    bool same(const Found& o) const { return file.path == o.file.path && time == o.time && size == o.size && detailed == o.detailed; }
};

std::vector<Found> scan(bool saves, const std::string& root, const std::vector<Found>& before, const std::atomic<bool>& stop) {
    std::vector<Found> out;
    if (std::getenv("OMC_PLAYER_FILES_OLD")) return out;
    if (root.empty()) return out;
    std::unordered_map<std::string, const Found*> known;
    for (const Found& f : before) known.emplace(f.file.path, &f);
    std::error_code ec;
    const fs::path accounts = omc::platform::u8path(root) / "Accounts";
    if (!fs::is_directory(accounts, ec)) return out;
    const std::string ext = saves ? ".sc2save" : ".sc2replay";
    for (const fs::directory_entry& acc : fs::directory_iterator(accounts, ec)) {
        if (!acc.is_directory(ec)) continue;
        for (const fs::directory_entry& reg : fs::directory_iterator(acc.path(), ec)) {
            const fs::path base = reg.path() / (saves ? "Saves" : "Replays");
            if (!reg.is_directory(ec) || !fs::is_directory(base, ec)) continue;
            for (fs::recursive_directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
                if (!it->is_regular_file(ec) || lower(omc::platform::u8string(it->path().extension())) != ext) continue;
                const fs::path rel = it->path().lexically_relative(base);
                // Files at the top of Saves are the game's campaign archives, not saved games.
                if (saves && std::distance(rel.begin(), rel.end()) < 2) continue;
                if (stop.load()) return out;
                Found found;
                PlayerFile& pf = found.file;
                pf.path = omc::platform::u8string(it->path());
                std::error_code gone;
                found.time = fs::last_write_time(it->path(), gone);
                found.size = gone ? 0 : fs::file_size(it->path(), gone);
                if (gone) continue;
                const auto same = known.find(pf.path);
                if (same != known.end() && same->second->time == found.time && same->second->size == found.size) {
                    out.push_back(*same->second);
                    continue;
                }
                pf.name = omc::platform::u8string(it->path().stem());
                std::string kind;
                for (const fs::path& part : rel) {
                    const std::string p = omc::platform::u8string(part);
                    if (lower(p) == "unsaved") continue;
                    if (part != rel.filename()) kind = p;
                    break;
                }
                pf.kind = kind;
                pf.date = stamp(found.time);
                out.push_back(std::move(found));
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const Found& a, const Found& b) {
        if (a.file.date != b.file.date) return a.file.date > b.file.date;
        return a.file.name != b.file.name ? a.file.name < b.file.name : a.file.path < b.file.path;
    });
    static const bool lazy_old = std::getenv("OMC_PLAYER_FILES_LAZY_OLD") != nullptr;
    constexpr std::size_t kDetailed = 100;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if ((!lazy_old && i >= kDetailed) || stop.load()) break;
        if (std::exchange(out[i].detailed, true)) continue;
        if (!saves) read_replay(out[i].file.path, out[i].file);
        else if (!std::getenv("OMC_SAVE_DETAILS_OLD")) read_save(out[i].file.path, out[i].file);
    }
    return out;
}

}  // namespace

namespace {
bool lazy_old() {
    static const bool old = std::getenv("OMC_PLAYER_FILES_LAZY_OLD") != nullptr;
    return old;
}

std::uint32_t g_changes = 0;

bool thread_old() {
    static const bool old = std::getenv("OMC_PLAYER_FILES_THREAD_OLD") != nullptr;
    return old;
}

class Listing {
public:
    explicit Listing(bool saves) : saves_(saves) {}

    const std::vector<PlayerFile>& files() const { return files_; }
    void poll() { show(list_.poll(scanner(), thread_old())); }
    void wait() { show(list_.wait(scanner())); }
    void refresh() {
        folder_.reset();
        list_.refresh(true);
    }

private:
    BackgroundList<Found>::Scan scanner() {
        if (!folder_ || (folder_->empty() && list_.due())) folder_ = PlayerVariables::game_folder();
        return [saves = saves_, root = *folder_](const std::vector<Found>& before, const std::atomic<bool>& stop) { return scan(saves, root, before, stop); };
    }
    void show(bool changed) {
        if (!changed) return;
        files_.clear();
        for (const Found& f : list_.items()) files_.push_back(f.file);
        ++g_changes;
    }

    bool saves_;
    std::optional<std::string> folder_;
    std::vector<PlayerFile> files_;
    BackgroundList<Found> list_;
};

Listing& listing(bool saves) {
    static Listing replays(false), saved(true);
    return saves ? saved : replays;
}
}

const std::vector<PlayerFile>& player_files(bool saves) {
    if (lazy_old()) listing(!saves).poll();
    listing(saves).poll();
    return listing(saves).files();
}

std::uint32_t player_files_changes() { return g_changes; }

void wait_player_files(bool saves) { listing(saves).wait(); }

void rescan_player_files(bool saves) {
    listing(saves).refresh();
    if (lazy_old()) listing(saves).poll();
}

void rescan_player_files() {
    rescan_player_files(false);
    rescan_player_files(true);
}

}  // namespace omc::app
