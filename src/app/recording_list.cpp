#include "omc/app/recording_list.hpp"

#include <algorithm>
#include <system_error>
#include <unordered_map>
#include <utility>

#include "omc/session/replay.hpp"
#include "omc/platform/file.hpp"

namespace omc::app {

namespace fs = std::filesystem;

RecordingHead read_recording_head(const std::string& path) {
    RecordingHead m;
    OrderLog log;
    const LogRead read = check_order_log_head_file(path, log);
    m.reason = log_read_text(read);
    if (read != LogRead::Ok) return m;
    m.ok = true;
    m.mission = log.has_mission;
    m.difficulty = log.has_mission ? log.mission.difficulty : log.has_difficulty ? log.ai_difficulty : 0;
    if (log.has_session) m.version = log.session.engine_version;
    m.map_id = log.map_id;
    m.races = log.player_races;
    m.teams = log.player_teams;
    for (std::size_t p = 0; p < log.player_races.size(); ++p) m.controllers.push_back(log.controller_of(p));
    for (std::size_t p = 0; p < log.player_races.size(); ++p) m.colours.push_back(log.colour_of(p));
    m.names = log.player_names;
    m.ticks = log.total_ticks;
    return m;
}

BackgroundList<RecordingFile>::Scan recording_scan(std::string dir, std::string automatic_dir, bool by_date,
                                                   std::string (*date)(const fs::path&, const std::string&)) {
    return [=](const std::vector<RecordingFile>& before, const std::atomic<bool>& stop) {
        std::unordered_map<std::string, const RecordingFile*> known;
        for (const RecordingFile& f : before) known.emplace(f.path, &f);
        std::vector<RecordingFile> out;
        for (const bool automatic : {false, true}) {
            const std::string& from = automatic ? automatic_dir : dir;
            std::error_code ec;
            if (from.empty() || !fs::is_directory(omc::platform::u8path(from), ec)) continue;
            for (fs::directory_iterator it(omc::platform::u8path(from), ec), end; !ec && it != end; it.increment(ec)) {
                if (stop.load()) return out;
                std::error_code gone;
                if (!it->is_regular_file(gone) || it->path().extension().string() != ".omcorders") continue;
                RecordingFile f;
                f.path = omc::platform::u8string(it->path());
                f.time = fs::last_write_time(it->path(), gone);
                if (!gone) f.size = fs::file_size(it->path(), gone);
                if (gone) continue;
                const auto old = known.find(f.path);
                if (old != known.end() && old->second->same(f)) {
                    out.push_back(*old->second);
                    continue;
                }
                f.name = omc::platform::u8string(it->path().stem());
                f.date = date(it->path(), f.name);
                f.automatic = automatic;
                f.head = read_recording_head(f.path);
                out.push_back(std::move(f));
            }
        }
        std::sort(out.begin(), out.end(), [by_date](const RecordingFile& a, const RecordingFile& b) {
            if (by_date && a.date != b.date) return a.date > b.date;
            return a.name != b.name ? a.name > b.name : a.path > b.path;
        });
        return out;
    };
}

}
