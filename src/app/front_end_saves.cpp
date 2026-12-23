#include "omc/app/front_end.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <exception>
#include <filesystem>
#include <system_error>
#include <utility>

#include "omc/app/shell_screens.hpp"
#include "omc/campaign/bank_files.hpp"
#include "omc/platform/file.hpp"

namespace omc::app {

namespace fs = std::filesystem;

namespace {

constexpr double kRerunFrameMs = 25.0;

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

}

namespace shell {

bool save_window_old() {
    static const bool old = [] {
        const char* e = std::getenv("OMC_SAVE_WINDOW_OLD");
        return e && *e && *e != '0';
    }();
    return old;
}

}

bool FrontEnd::flow_old() {
    static const bool old = [] {
        const char* e = std::getenv("OMC_FRONT_END_FLOW_OLD");
        return e && *e && *e != '0';
    }();
    return old;
}

std::string FrontEnd::recording_date(const fs::path& file, const std::string& name) {
    const std::string& t = name;
    if (stamp_name(t)) return t.substr(0, 4) + "-" + t.substr(4, 2) + "-" + t.substr(6, 2) + " " + t.substr(9, 2) + ":" + t.substr(11, 2);
    std::error_code ec;
    const fs::file_time_type written = fs::last_write_time(file, ec);
    if (ec) return std::string();
    const auto age = fs::file_time_type::clock::now() - written;
    const auto when = std::chrono::system_clock::now() - std::chrono::duration_cast<std::chrono::system_clock::duration>(age);
    return date_text(std::chrono::system_clock::to_time_t(when), "%Y-%m-%d %H:%M");
}

bool FrontEnd::save_name_allowed(const std::string& name) {
    return name.size() <= 60 && campaign::bank_name_allowed(name) && name.front() != ' ' && name.back() != ' ' && name.back() != '.';
}

std::string FrontEnd::mission_save_problem() const {
    if (!mission_running()) return std::string();
    if (mission_save_old()) return "A mission cannot be saved yet.";
    if (!mission_match_ || !skirmish_->has_mission_record()) return "This mission runs without its script, so it cannot be saved.";
    return std::string();
}

std::string FrontEnd::save_game_as(const std::string& name, std::string* why) {
    std::string problem;
    if (!skirmish_ || skirmish_->replay_active()) problem = "There is no running game to save.";
    else if (saves_dir_.empty()) problem = "No saves folder is configured.";
    else if (!save_name_allowed(name)) problem = "This name cannot be used for a file.";
    else problem = mission_save_problem();
    if (problem.empty()) {
        std::error_code ec;
        fs::create_directories(omc::platform::u8path(saves_dir_), ec);
        const std::string path = saves_dir_ + "/" + name + ".omcorders";
        if (write_match_log(path, &problem)) {
            recording_meta_.erase(path);
            scan_saves();
            return path;
        }
    }
    if (why) *why = problem;
    return std::string();
}

void FrontEnd::report_bank_failure() {
    if (bank_failure_shown_ || !mission_match_ || mission_match_->script().bank_write_failures() == 0) return;
    bank_failure_shown_ = true;
    fx_.toast(kFileNotWritten, true);
}

void FrontEnd::autosave(const char* moment) {
    if (saves_dir_.empty() || !mission_save_problem().empty()) return;
    const fs::path dir = omc::platform::u8path(autosave_dir());
    std::error_code ec;
    fs::create_directories(dir, ec);
    const std::string stamp = date_text(std::chrono::system_clock::to_time_t(std::chrono::system_clock::now()), "%Y%m%d-%H%M%S");
    std::string path = autosave_dir() + "/" + stamp + "-" + moment + ".omcorders";
    for (int n = 1; n < 100 && fs::exists(omc::platform::u8path(path), ec); ++n)
        path = autosave_dir() + "/" + stamp + "-" + moment + "-" + std::to_string(n) + ".omcorders";
    if (!write_match_log(path)) {
        fx_.toast("The autosave could not be written.", true);
        return;
    }
    std::vector<std::pair<std::string, fs::path>> kept;
    for (fs::directory_iterator it(dir, ec); !ec && it != fs::directory_iterator(); it.increment(ec)) {
        std::error_code type;
        const std::string name = omc::platform::u8string(it->path().stem());
        if (it->is_regular_file(type) && it->path().extension() == ".omcorders" && stamp_name(name)) kept.emplace_back(name, it->path());
    }
    std::sort(kept.begin(), kept.end());
    for (std::size_t i = 0; i + kAutosavesKept < kept.size(); ++i) fs::remove(kept[i].second, ec);
    saves_scanned_ = false;
}

bool FrontEnd::mission_map_present(const std::string& map_path) const {
    if (!is_mission_map_path(map_path)) return false;
    std::string base = map_path;
    while (!base.empty() && (base.back() == '/' || base.back() == '\\')) base.pop_back();
    try {
        return !store_.read_by_name(base + "/MapInfo").empty();
    } catch (const std::exception&) {
        return false;
    }
}

void FrontEnd::read_campaign_flows() {
    if (camp_flows_read_) return;
    camp_flows_read_ = true;
    try {
        camp_flows_ = campaign::load_campaign_flow(store_);
        for (const std::string& id : load_campaign_progress()) camp_done_.insert(id);
    } catch (const std::exception&) {
        camp_flows_.clear();
    }
}

MissionStart FrontEnd::mission_start() const {
    MissionStart s;
    s.campaign_active = camp_active_;
    if (camp_active_ && !camp_pick_.empty()) {
        s.mission = camp_pick_;
        if (camp_sel_ >= 0 && std::size_t(camp_sel_) < camp_flows_.size()) s.campaign = camp_flows_[std::size_t(camp_sel_)].name;
    }
    if (replay_pending_ && replay_log_pending_.has_mission) s.saved = &replay_log_pending_.mission;
    return s;
}

void FrontEnd::restore_mission_choice(const OrderLog& log) {
    const MissionRecord& m = log.mission;
    mission_map_path_ = log.map_id;
    api_map_bytes_.clear();
    last_outcome_ = MatchResult::Outcome::Ongoing;
    camp_active_ = m.campaign_active;
    camp_pick_ = m.campaign_active ? m.mission : std::string();
    setup_screen_ = camp_pick_.empty() ? ScreenId::GlueRoot : ScreenId::Campaign;
    if (camp_active_ && m.difficulty > 0) camp_difficulty_ = std::min(4, int(m.difficulty));
    if (camp_pick_.empty()) return;
    read_campaign_flows();
    for (std::size_t i = 0; i < camp_flows_.size(); ++i)
        if (camp_flows_[i].name == m.campaign) camp_sel_ = int(i);
}

bool FrontEnd::prepare_watch(OrderLog log, const std::string& name, std::string& why) {
    int map_index = log.has_mission ? (mission_map_present(log.map_id) ? 0 : -1) : log.map_id.empty() ? (arena_ ? 0 : -1) : -1;
    if (!log.has_mission && !log.map_id.empty())
        for (std::size_t i = 0; i < maps_.size(); ++i)
            if (maps_[i].path == log.map_id) map_index = int(i);
    if (map_index < 0 && !flow_old()) {
        why = "The map of this replay is not in the map library.";
        return false;
    }
    if (camp_active_ || !flow_old()) leave_mission();
    if (log.has_mission) restore_mission_choice(log);
    slots_from_log(log);
    replay_log_pending_ = std::move(log);
    replay_pending_ = true;
    resume_pending_ = false;
    replay_name_ = name;
    sel_map_ = std::max(0, map_index);
    match_error_.clear();
    loading_frames_ = 0;
    load_plan_.reset();
    return true;
}

bool FrontEnd::restart_last_mission(const char* via) {
    if (!router_.edge_for(via)) return false;
    mission_map_path_ = last_mission_.map;
    camp_active_ = last_mission_.campaign;
    camp_pick_ = last_mission_.pick;
    camp_sel_ = last_mission_.flow;
    api_map_bytes_.clear();
    drop_pending_replay();
    match_seed_ = new_match_seed();
    match_error_.clear();
    last_outcome_ = MatchResult::Outcome::Ongoing;
    loading_frames_ = 0;
    load_plan_.reset();
    return router_.follow(via);
}

void FrontEnd::open_saves_over_match() {
    if (router_.top() != ScreenId::PauseMenu || !router_.follow("SavesButton")) return;
    saves_opened_to_save_ = save_window_ == SaveWindow::Save;
    last_drawn_ = ScreenId::PauseMenu;
    scan_saves();
}

void FrontEnd::step_rerun(const render::InputState& in) {
    if (in.quit) {
        leave_rerun("Loading the saved game was cancelled.");
        return;
    }
    const MissionRerun::State state = rerun_.step(kRerunFrameMs);
    if (state == MissionRerun::State::Failed) {
        leave_rerun(rerun_.message());
    } else if (state == MissionRerun::State::Done) {
        resumed_decided_ = skirmish_->outcome() != MatchResult::Outcome::Ongoing;
        rerun_.clear();
        router_.follow("load complete");
    }
}

void FrontEnd::leave_rerun(std::string message) {
    release_match();
    leave_mission();
    drop_pending_replay();
    loading_frames_ = 0;
    router_.replace(setup_screen_);
    fx_.toast(std::move(message), true);
}

}
