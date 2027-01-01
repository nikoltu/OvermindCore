#include "omc/app/front_end/recordings.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <iterator>
#include <system_error>
#include <utility>

#include "omc/app/campaign_shelf.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/recording_list.hpp"
#include "omc/casc/storage.hpp"
#include "omc/platform/file.hpp"

namespace omc::app {

namespace fs = std::filesystem;

namespace {

std::string date_text(std::time_t t, const char* format) {
    std::tm tmv{};
#ifdef _WIN32
    localtime_s(&tmv, &t);
#else
    localtime_r(&t, &tmv);
#endif
    char out[32];
    return std::string(out, std::strftime(out, sizeof out, format, &tmv));
}

bool stamp_name(const std::string& s) {
    if (s.size() < 15 || s[8] != '-') return false;
    for (std::size_t i = 0; i < 15; ++i)
        if (i != 8 && (s[i] < '0' || s[i] > '9')) return false;
    return s.size() == 15 || s[15] == '-';
}

const char* const kStamp = "%Y%m%d-%H%M%S";

std::string stamp_now() { return date_text(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()), kStamp); }

}

bool mission_map_present(const casc::Storage& store, const std::string& map_path) {
    if (!is_mission_map_path(map_path)) return false;
    std::string base = map_path;
    while (!base.empty() && (base.back() == '/' || base.back() == '\\')) base.pop_back();
    try {
        return !store.read_by_name(base + "/MapInfo").empty();
    } catch (const std::exception&) {
        return false;
    }
}

std::string ReplaySaves::autosave_dir() const { return saves_dir.empty() ? std::string() : saves_dir + "/Autosaves"; }

void ReplaySaves::ask_replays() {
    replays_scanned = true;
    sel_replay = -1;
    replay_files.refresh(false);
}

void ReplaySaves::ask_saves() {
    saves_scanned = true;
    save_files.refresh(false);
}

int ReplaySaves::poll(const casc::Storage& store) {
    static const bool here = std::getenv("OMC_RECORDINGS_THREAD_OLD") != nullptr;
    int shown = 0;
    const auto show = [this, &store, &shown](const std::vector<RecordingFile>& files, std::vector<ReplayEntry>& rows) {
        rows.clear();
        for (const RecordingFile& f : files) {
            rows.push_back({f.path, f.name, f.date, f.automatic});
            RecordingMeta m = f.head;
            m.map_missing = m.mission && !mission_map_present(store, m.map_id);
            recording_meta[f.path] = std::move(m);
        }
        ++shown;
    };
    if (replay_files.poll(recording_scan(replays_dir, std::string(), false, &ReplaySaves::recording_date), here)) show(replay_files.items(), replays);
    if (save_files.poll(recording_scan(saves_dir, autosave_dir(), true, &ReplaySaves::recording_date), here)) show(save_files.items(), saves);
    return shown;
}

void ReplaySaves::drop(const std::string& path) {
    const auto gone = [&](const auto& f) { return f.path == path; };
    recording_meta.erase(path);
    replays.erase(std::remove_if(replays.begin(), replays.end(), gone), replays.end());
    saves.erase(std::remove_if(saves.begin(), saves.end(), gone), saves.end());
    replay_files.drop(gone);
    save_files.drop(gone);
}

const RecordingMeta& ReplaySaves::meta(const casc::Storage& store, const std::string& path) {
    const auto it = recording_meta.find(path);
    if (it != recording_meta.end()) return it->second;
    RecordingMeta m = read_recording_head(path);
    m.map_missing = m.mission && !mission_map_present(store, m.map_id);
    return recording_meta.emplace(path, std::move(m)).first->second;
}

std::string ReplaySaves::recording_date(const fs::path& file, const std::string& name) {
    const std::string& t = name;
    if (stamp_name(t)) return t.substr(0, 4) + "-" + t.substr(4, 2) + "-" + t.substr(6, 2) + " " + t.substr(9, 2) + ":" + t.substr(11, 2);
    std::error_code ec;
    const fs::file_time_type written = fs::last_write_time(file, ec);
    if (ec) return std::string();
    const auto age = fs::file_time_type::clock::now() - written;
    const auto when = std::chrono::system_clock::now() - std::chrono::duration_cast<std::chrono::system_clock::duration>(age);
    return date_text(std::chrono::system_clock::to_time_t(when), "%Y-%m-%d %H:%M");
}

std::string ReplaySaves::newest_save() const {
    if (saves_dir.empty()) return std::string();
    std::error_code ec;
    if (!fs::is_directory(omc::platform::u8path(saves_dir), ec)) return std::string();
    std::string best;
    for (fs::directory_iterator it(omc::platform::u8path(saves_dir), ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->path().extension().string() != ".omcorders") continue;
        const std::string p = omc::platform::u8string(it->path());
        if (best.empty() || omc::platform::u8string(it->path().filename()) > omc::platform::u8string(omc::platform::u8path(best).filename())) best = p;
    }
    return best;
}

std::string ReplaySaves::start_save_of(const std::string& map_id, const std::string& failed) const {
    if (saves_dir.empty() || map_id.empty()) return std::string();
    std::error_code ec, none;
    const fs::path lost = omc::platform::u8path(failed);
    const fs::file_time_type limit = fs::last_write_time(lost, none);
    std::vector<std::pair<std::string, fs::path>> starts;
    for (fs::directory_iterator it(omc::platform::u8path(autosave_dir()), ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const std::string name = omc::platform::u8string(it->path().stem());
        std::error_code type;
        if (!it->is_regular_file(type) || it->path().extension() != ".omcorders" || !stamp_name(name) || name.find("-start") == std::string::npos) continue;
        if (fs::equivalent(it->path(), lost, type)) continue;
        starts.emplace_back(name, it->path());
    }
    std::sort(starts.rbegin(), starts.rend());
    std::string newest;
    for (const auto& [name, path] : starts) {
        const std::string file = omc::platform::u8string(path);
        if (read_recording_head(file).map_id != map_id) continue;
        std::error_code age;
        if (none || (fs::last_write_time(path, age) <= limit && !age)) return file;
        if (newest.empty()) newest = file;
    }
    return newest;
}

std::string ReplaySaves::new_file(const std::string& dir) {
    std::error_code ec;
    fs::create_directories(omc::platform::u8path(dir), ec);
    const std::string stamp = stamp_now();
    std::string path = dir + "/" + stamp + ".omcorders";
    for (int n = 1; fs::exists(omc::platform::u8path(path), ec) && n < 100; ++n) path = dir + "/" + stamp + "-" + std::to_string(n) + ".omcorders";
    return path;
}

std::string ReplaySaves::new_autosave(const char* moment) const {
    std::error_code ec;
    fs::create_directories(omc::platform::u8path(autosave_dir()), ec);
    const std::string stamp = stamp_now();
    std::string path = autosave_dir() + "/" + stamp + "-" + moment + ".omcorders";
    for (int n = 1; n < 100 && fs::exists(omc::platform::u8path(path), ec); ++n)
        path = autosave_dir() + "/" + stamp + "-" + moment + "-" + std::to_string(n) + ".omcorders";
    return path;
}

static bool autosave_rules_old() {
    static const bool old = std::getenv("OMC_AUTOSAVE_ROOM_OLD") != nullptr;
    return old;
}

static bool same_file(const fs::path& a, const std::string& b) {
    std::error_code ec;
    return !b.empty() && fs::equivalent(a, omc::platform::u8path(b), ec) && !ec;
}

void ReplaySaves::drop_parts() const {
    if (autosave_rules_old()) return;
    for (const std::string& dir : {autosave_dir(), saves_dir, replays_dir}) {
        std::error_code ec, type;
        std::vector<fs::path> parts;
        if (!dir.empty())
            for (fs::directory_iterator it(omc::platform::u8path(dir), ec); !ec && it != fs::directory_iterator(); it.increment(ec))
                if (it->is_regular_file(type) && it->path().extension() == ".tmp" && it->path().stem().extension() == ".omcorders") parts.push_back(it->path());
        for (const fs::path& part : parts) fs::remove(part, type);
    }
}

void ReplaySaves::make_room(std::uintmax_t available, const std::string& left) const {
    if (autosave_rules_old()) return;
    std::error_code ec, none;
    std::map<std::string, std::pair<fs::path, std::uintmax_t>> all;
    std::uintmax_t largest = 0;
    for (fs::directory_iterator it(omc::platform::u8path(autosave_dir()), ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        const std::string name = omc::platform::u8string(it->path().stem());
        if (!it->is_regular_file(none) || it->path().extension() != ".omcorders" || !stamp_name(name)) continue;
        const std::uintmax_t bytes = it->file_size(none);
        if (none) continue;
        largest = std::max(largest, bytes);
        all[name] = {it->path(), bytes};
    }
    if (!all.empty()) all.erase(std::prev(all.end()));
    for (const auto& [name, file] : all) {
        if (available / 2 >= largest) return;
        if (!same_file(file.first, left) && fs::remove(file.first, none)) available += file.second;
    }
}

bool ReplaySaves::of_other_campaign(const std::string& path, const std::string& campaign) const {
    const auto known = recording_meta.find(path);
    const RecordingMeta m = known != recording_meta.end() ? known->second : read_recording_head(path);
    return m.ok && m.mission && m.campaign != campaign;
}

void ReplaySaves::trim_autosaves(const std::string& left) {
    drop_parts();
    const fs::path dir = omc::platform::u8path(autosave_dir());
    std::error_code ec;
    std::vector<std::pair<std::string, fs::path>> kept;
    const bool shelf = !campaign_shelf_old();
    const std::string campaign = shelf ? campaign_id_now() : std::string();
    for (fs::directory_iterator it(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code type;
        const std::string name = omc::platform::u8string(it->path().stem());
        if (it->is_regular_file(type) && it->path().extension() == ".omcorders" && stamp_name(name) && (autosave_rules_old() || !same_file(it->path(), left)) && (!shelf || !of_other_campaign(omc::platform::u8string(it->path()), campaign))) kept.emplace_back(name, it->path());
    }
    std::sort(kept.begin(), kept.end());
    bool room_kept = false;
    for (std::size_t i = kept.size(); i-- > 0;) {
        if (kept[i].first.find("-room") == std::string::npos) continue;
        if (room_kept) {
            fs::remove(kept[i].second, ec);
            kept.erase(kept.begin() + std::ptrdiff_t(i));
        }
        room_kept = true;
    }
    for (std::size_t i = 0; i + kAutosavesKept < kept.size(); ++i) fs::remove(kept[i].second, ec);
    saves_scanned = false;
}

void ReplaySaves::queue(OrderLog log, bool resume) {
    replay_log_pending = std::move(log);
    replay_pending = true;
    resume_pending = resume;
}

void ReplaySaves::drop_pending() {
    replay_pending = false;
    resume_pending = false;
}

}
