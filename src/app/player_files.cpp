#include "omc/app/player_files.hpp"
#include "omc/platform/file.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>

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
    char buf[32];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02d %02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
    return buf;
}

// Map title and play time of a replay. Anything unreadable leaves the fields empty.
void read_replay(const std::string& path, PlayerFile& out) {
    try {
        std::ifstream f(omc::platform::u8path(path), std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (bytes.empty()) return;
        out.seconds = formats::decode_replay_version(bytes).elapsed_game_loops / 16;
        const formats::Mpq mpq = formats::Mpq::open(bytes);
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
        std::ifstream f(omc::platform::u8path(path), std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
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
        const formats::Mpq mpq = formats::Mpq::open(bytes);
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

std::vector<PlayerFile> scan(bool saves) {
    std::vector<PlayerFile> out;
    if (std::getenv("OMC_PLAYER_FILES_OLD")) return out;
    const std::string root = PlayerVariables::game_folder();
    if (root.empty()) return out;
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
                if (!it->is_regular_file(ec) || lower(it->path().extension().string()) != ext) continue;
                const fs::path rel = fs::relative(it->path(), base, ec);
                // Files at the top of Saves are the game's campaign archives, not saved games.
                if (saves && std::distance(rel.begin(), rel.end()) < 2) continue;
                PlayerFile pf;
                pf.path = omc::platform::u8string(it->path());
                pf.name = omc::platform::u8string(it->path().stem());
                std::string kind;
                for (const fs::path& part : rel) {
                    const std::string p = omc::platform::u8string(part);
                    if (lower(p) == "unsaved") continue;
                    if (part != rel.filename()) kind = p;
                    break;
                }
                pf.kind = kind;
                pf.date = stamp(fs::last_write_time(it->path(), ec));
                out.push_back(std::move(pf));
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const PlayerFile& a, const PlayerFile& b) { return a.date != b.date ? a.date > b.date : a.name < b.name; });
    static const bool lazy_old = std::getenv("OMC_PLAYER_FILES_LAZY_OLD") != nullptr;
    constexpr std::size_t kDetailed = 100;
    for (std::size_t i = 0; i < out.size(); ++i) {
        if (!lazy_old && i >= kDetailed) break;
        if (!saves) read_replay(out[i].path, out[i]);
        else if (!std::getenv("OMC_SAVE_DETAILS_OLD")) read_save(out[i].path, out[i]);
    }
    return out;
}

}  // namespace

namespace {
std::vector<PlayerFile>& cached(bool saves) {
    static const bool lazy_old = std::getenv("OMC_PLAYER_FILES_LAZY_OLD") != nullptr;
    static std::vector<PlayerFile> replays, saved;
    static bool have_replays = false, have_saved = false;
    if (lazy_old && !have_replays && !have_saved) {
        replays = scan(false);
        saved = scan(true);
        have_replays = have_saved = true;
    }
    bool& have = saves ? have_saved : have_replays;
    std::vector<PlayerFile>& v = saves ? saved : replays;
    if (!have) {
        v = scan(saves);
        have = true;
    }
    return v;
}
}

const std::vector<PlayerFile>& player_files(bool saves) { return cached(saves); }

void rescan_player_files() {
    cached(false) = scan(false);
    cached(true) = scan(true);
}

void rescan_player_files(bool saves) { cached(saves) = scan(saves); }

}  // namespace omc::app
