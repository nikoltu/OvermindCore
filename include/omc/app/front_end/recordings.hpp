#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "omc/app/background_list.hpp"
#include "omc/app/front_end/save_writer.hpp"
#include "omc/app/recording_list.hpp"
#include "omc/session/replay.hpp"
#include "omc/app/replay_bar.hpp"
#include "omc/app/shell_ui.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::app {

struct ReplayEntry {
    std::string path;
    std::string name;
    std::string date;
    bool autosave = false;
};

struct ReplayAgain {
    int tick = -1;
    int view = -1;
    int speed = -1;
    bool paused = false;
};

using RecordingMeta = RecordingHead;

enum class SaveWindow : std::uint8_t { None, Save, Load };

bool mission_map_present(const casc::Storage& store, const std::string& map_path);

struct ReplaySaves {
    static constexpr std::size_t kAutosavesKept = 10;

    static std::string recording_date(const std::filesystem::path& file, const std::string& name);
    static std::string new_file(const std::string& dir);
    std::string autosave_dir() const;
    std::string new_autosave(const char* moment) const;
    bool of_other_campaign(const std::string& path, const std::string& campaign) const;
    void trim_autosaves(const std::string& left);
    void make_room(std::uintmax_t available, const std::string& left) const;
    void drop_parts() const;
    std::string newest_save() const;
    std::string start_save_of(const std::string& map_id, const std::string& failed) const;

    void ask_replays();
    void ask_saves();
    int poll(const casc::Storage& store);
    const RecordingMeta& meta(const casc::Storage& store, const std::string& path);
    void drop(const std::string& path);

    void queue(OrderLog log, bool resume);
    std::optional<OrderLog> start_log;
    bool start_log_wanted = false;
    void drop_pending();

    ReplayBar replay_bar;
    ReplayAgain replay_again;
    BackgroundList<RecordingFile> replay_files, save_files;
    std::map<std::string, RecordingMeta> recording_meta;
    std::vector<ReplayEntry> saves;
    bool saves_scanned = false;
    SaveWindow save_window = SaveWindow::None;
    bool saves_opened_to_save = false;
    std::string replays_dir;
    std::vector<ReplayEntry> replays;
    int sel_replay = -1;
    bool replays_scanned = false;
    bool replay_pending = false;
    OrderLog replay_log_pending;
    std::string load_failure, loading_path, start_save, left_to_load, own_left, load_question, load_asked_for;
    bool load_anyway = false;
    bool resume_pending = false;
    std::string load_pending_path;
    std::string saves_dir;
    std::string replay_name;
    std::string replay_path;
    std::optional<ShellSettings::LastMatch> watched_match;
    std::string last_recorded_replay;
    SaveWriter writer;
};

}
