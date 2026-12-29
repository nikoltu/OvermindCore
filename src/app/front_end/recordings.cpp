#include "omc/app/front_end/recordings.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <system_error>
#include <utility>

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

void ReplaySaves::trim_autosaves() {
    const fs::path dir = omc::platform::u8path(autosave_dir());
    std::error_code ec;
    std::vector<std::pair<std::string, fs::path>> kept;
    for (fs::directory_iterator it(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code type;
        const std::string name = omc::platform::u8string(it->path().stem());
        if (it->is_regular_file(type) && it->path().extension() == ".omcorders" && stamp_name(name)) kept.emplace_back(name, it->path());
    }
    std::sort(kept.begin(), kept.end());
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
