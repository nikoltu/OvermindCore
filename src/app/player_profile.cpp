#include "omc/app/player_profile.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>

#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

#include "omc/app/shell_ui.hpp"
#include "omc/platform/file.hpp"

namespace omc::app {
namespace {

namespace fs = std::filesystem;

constexpr char kFormat[] = "1";
constexpr char kImportedKey[] = "match.imported";
constexpr char kRaceLetter[3] = {'T', 'P', 'Z'};

std::string escape(const std::string& s) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        if (u < 0x20 || c == '|' || c == '%') {
            out += '%';
            out += kHex[u >> 4];
            out += kHex[u & 15];
        } else out += c;
    }
    return out;
}

int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

std::string unescape(const std::string& s) {
    std::string out;
    for (std::size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0) {
            out += char(hex(s[i + 1]) * 16 + hex(s[i + 2]));
            i += 2;
        } else out += s[i];
    }
    return out;
}

std::string check_sum(const std::string& body) {
    std::uint32_t h = 2166136261u;
    for (const char c : body) h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
    char buf[16];
    std::snprintf(buf, sizeof buf, "%08x", static_cast<unsigned>(h));
    return buf;
}

std::FILE* open_binary(const std::string& path, bool append) {
    const fs::path p = omc::platform::u8path(path);
#ifdef _WIN32
    return ::_wfopen(p.c_str(), append ? L"ab" : L"wb");
#else
    return std::fopen(p.c_str(), append ? "ab" : "wb");
#endif
}

bool write_through(const std::string& path, bool append, const std::string& bytes) {
    std::FILE* f = open_binary(path, append);
    if (!f) return false;
    bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    ok = std::fflush(f) == 0 && ok;
#ifdef _WIN32
    ok = ::_commit(::_fileno(f)) == 0 && ok;
#else
    ok = ::fsync(::fileno(f)) == 0 && ok;
#endif
    return std::fclose(f) == 0 && ok;
}

bool ends_mid_line(const fs::path& file, std::uintmax_t bytes) {
    if (bytes == 0) return false;
    std::ifstream in(file, std::ios::binary);
    in.seekg(std::streamoff(bytes - 1));
    char last = '\n';
    return in.get(last) && last != '\n';
}

char race_letter(const std::string& word) {
    return word == "Terran" ? 'T' : word == "Protoss" ? 'P' : word == "Zerg" ? 'Z' : char(0);
}

std::string& history_path() {
    static std::string path;
    return path;
}

MatchHistory& shared_history() {
    static MatchHistory h;
    return h;
}

bool& shared_loaded() {
    static bool loaded = false;
    return loaded;
}

MatchHistory& loaded_history(ShellSettings& settings) {
    MatchHistory& h = shared_history();
    if (match_history_file_active()) {
        if (shared_loaded()) return h;
        shared_loaded() = true;
        h.open(history_path());
        if (h.file_present() || !settings.get(kImportedKey).empty()) return h;
    }
    std::vector<MatchEntry> old;
    for (const MatchRecord& r : settings.match_log()) old.push_back(match_from_record(r));
    std::reverse(old.begin(), old.end());
    if (!match_history_file_active()) h.adopt(std::move(old));
    else if (!old.empty() && h.import(std::move(old))) settings.set(kImportedKey, "1");
    return h;
}

}

std::string encode_match(const MatchEntry& e) {
    const std::string body = std::string(kFormat) + "|" + std::to_string(e.when) + "|" + escape(e.type) + "|" + escape(e.result) + "|" + escape(e.map) + "|" +
                             (e.race ? std::string(1, e.race) : std::string()) + "|" + escape(e.allies) + "|" + escape(e.foes) + "|" + std::to_string(e.tier) + "|" +
                             std::to_string(e.ticks);
    return body + "|" + check_sum(body);
}

bool decode_match(const std::string& line, MatchEntry& out) {
    const std::size_t cut = line.rfind('|');
    if (cut == std::string::npos || line.substr(cut + 1) != check_sum(line.substr(0, cut))) return false;
    std::vector<std::string> f;
    for (std::size_t at = 0; at <= cut;) {
        const std::size_t bar = line.find('|', at);
        f.push_back(line.substr(at, bar - at));
        at = bar + 1;
    }
    if (f.size() != 10 || f[0] != kFormat) return false;
    out = MatchEntry{};
    out.when = std::atoll(f[1].c_str());
    out.type = unescape(f[2]);
    out.result = unescape(f[3]);
    out.map = unescape(f[4]);
    out.race = f[5].empty() ? char(0) : f[5][0];
    out.allies = unescape(f[6]);
    out.foes = unescape(f[7]);
    out.tier = std::atoi(f[8].c_str());
    out.ticks = std::atoll(f[9].c_str());
    return true;
}

MatchEntry match_from_record(const MatchRecord& r) {
    MatchEntry e;
    e.when = r.when;
    e.type = r.type;
    e.result = r.result;
    e.map = r.map;
    e.race = race_letter(r.players.substr(0, r.players.find(' ')));
    return e;
}

bool match_entry_from_slots(const std::vector<MeleeSlot>& slots, int human, const std::function<int(int)>& alliance, MatchResult::Outcome outcome,
                            int default_tier, MatchEntry& out) {
    if (human < 0 || std::size_t(human) >= slots.size() || outcome == MatchResult::Outcome::Ongoing) return false;
    out.result = outcome == MatchResult::Outcome::Victory ? "Win" : outcome == MatchResult::Outcome::Draw ? "Draw" : "Loss";
    out.race = kRaceLetter[int(slots[std::size_t(human)].race)];
    out.allies.clear();
    out.foes.clear();
    out.tier = 0;
    for (std::size_t p = 0; p < slots.size(); ++p) {
        const MeleeSlot& s = slots[p];
        if (int(p) == human || s.controller == MeleeSlot::Controller::Closed) continue;
        const bool ally = alliance(int(p)) == alliance(human);
        (ally ? out.allies : out.foes) += kRaceLetter[int(s.race)];
        if (!ally && s.controller == MeleeSlot::Controller::AI) out.tier = std::max(out.tier, s.difficulty > 0 ? s.difficulty : default_tier);
    }
    return true;
}

void MatchHistory::open(const std::string& path) {
    path_ = path;
    unsaved_.clear();
    reload();
}

void MatchHistory::adopt(std::vector<MatchEntry> entries) {
    path_.clear();
    unsaved_.clear();
    entries_ = std::move(entries);
    bytes_ = 0;
    damaged_ = 0;
    present_ = false;
    ++revision_;
}

void MatchHistory::reload() {
    ++revision_;
    entries_.clear();
    damaged_ = 0;
    bytes_ = 0;
    const fs::path file = omc::platform::u8path(path_);
    std::error_code ec;
    present_ = fs::exists(file, ec) || ec;
    std::ifstream in(file, std::ios::binary);
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    bytes_ = text.size();
    std::set<std::string> seen;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = std::min(text.find('\n', at), text.size());
        const std::string row = text.substr(at, end - at);
        at = end + 1;
        if (row.empty()) continue;
        MatchEntry e;
        if (!decode_match(row, e)) ++damaged_;
        else if (seen.insert(row).second) entries_.push_back(std::move(e));
    }
    unsaved_.erase(std::remove_if(unsaved_.begin(), unsaved_.end(), [&seen](const std::string& row) { return seen.count(row) != 0; }), unsaved_.end());
    for (const std::string& row : unsaved_) {
        MatchEntry e;
        if (decode_match(row, e)) entries_.push_back(std::move(e));
    }
}

bool MatchHistory::import(std::vector<MatchEntry> entries) {
    if (path_.empty() || present_) return false;
    std::string bytes;
    for (const MatchEntry& e : entries) bytes += encode_match(e) + "\n";
    const std::string part = path_ + ".tmp";
    const fs::path from = omc::platform::u8path(part), to = omc::platform::u8path(path_);
    std::error_code ec;
    bool ok = write_through(part, false, bytes);
    if (ok) {
        fs::rename(from, to, ec);
        ok = !ec;
    }
    if (!ok) fs::remove(from, ec);
    entries_ = std::move(entries);
    ++revision_;
    if (ok) {
        present_ = true;
        bytes_ = bytes.size();
    } else {
        for (const MatchEntry& e : entries_) unsaved_.push_back(encode_match(e));
    }
    return ok;
}

bool MatchHistory::append(const MatchEntry& e) {
    const fs::path file = omc::platform::u8path(path_);
    std::error_code ec;
    std::uintmax_t size = fs::file_size(file, ec);
    if (ec) size = 0;
    if (size != bytes_) reload();
    entries_.push_back(e);
    unsaved_.push_back(encode_match(e));
    ++revision_;
    if (path_.empty()) return false;
    std::string bytes = ends_mid_line(file, size) ? "\n" : "";
    for (const std::string& row : unsaved_) bytes += row + "\n";
    if (!write_through(path_, true, bytes)) return false;
    unsaved_.clear();
    present_ = true;
    bytes_ = size + bytes.size();
    return true;
}

void MatchTally::add(const MatchEntry& e) {
    ++played;
    if (e.result == "Win") ++wins;
    else if (e.result == "Draw") ++draws;
    else ++losses;
    ticks += e.ticks;
}

std::string MatchTally::win_rate() const {
    return played > 0 ? std::to_string((wins * 100 + played / 2) / played) + " %" : std::string("-");
}

bool MatchFilter::accepts(const MatchEntry& e) const {
    if (!campaign && e.campaign()) return false;
    if (!type.empty() && e.type != type) return false;
    return mode == Mode::All || (mode == Mode::OneOnOne ? e.one_on_one() : e.with_allies());
}

int race_index(char letter) {
    for (int i = 0; i < 3; ++i)
        if (letter == kRaceLetter[i]) return i;
    return -1;
}

MatchStats match_stats(const std::vector<MatchEntry>& entries, const MatchFilter& filter) {
    MatchStats s;
    std::map<std::string, MatchTally> maps;
    int streak = 0;
    for (const MatchEntry& e : entries) {
        if (!filter.accepts(e)) continue;
        s.total.add(e);
        streak = e.result == "Win" ? streak + 1 : 0;
        s.best_streak = std::max(s.best_streak, streak);
        const int own = race_index(e.race);
        if (own >= 0) s.race[own].add(e);
        const int foe = e.one_on_one() ? race_index(e.foes[0]) : -1;
        if (own >= 0 && foe >= 0) s.versus[own][foe].add(e);
        if (!e.map.empty()) maps[e.map].add(e);
    }
    s.maps.assign(maps.begin(), maps.end());
    std::stable_sort(s.maps.begin(), s.maps.end(), [](const auto& a, const auto& b) { return a.second.played > b.second.played; });
    return s;
}

void set_match_history_path(const std::string& path) {
    history_path() = path;
    shared_loaded() = false;
}

bool match_history_file_active() {
    static const bool old = std::getenv("OMC_MATCH_HISTORY_FILE_OLD") != nullptr;
    return !old && !history_path().empty();
}

const MatchHistory& match_history(ShellSettings& settings) { return loaded_history(settings); }

bool save_match(ShellSettings& settings, const MatchEntry& e) {
    return match_history_file_active() && loaded_history(settings).append(e);
}

}
