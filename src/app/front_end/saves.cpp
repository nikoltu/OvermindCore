#include "omc/app/front_end.hpp"

#include <algorithm>
#include <cstdlib>
#include <filesystem>

#include "omc/platform/file.hpp"

namespace omc::app {

namespace fs = std::filesystem;

namespace {

constexpr double kRerunFrameMs = 25.0;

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

void FrontEnd::scan_replays() {
    recordings_.ask_replays();
    poll_recordings();
}

void FrontEnd::scan_saves() {
    recordings_.ask_saves();
    poll_recordings();
}

void FrontEnd::poll_recordings() {
    for (int n = recordings_.poll(store_); n > 0; --n) ++host_.ui.num["recordings/own"];
}

bool FrontEnd::save_name_allowed(const std::string& name) {
    return name.size() <= 60 && campaign::bank_name_allowed(name) && name.front() != ' ' && name.back() != ' ' && name.back() != '.';
}

std::string FrontEnd::mission_save_problem() const {
    if (!mission_running()) return std::string();
    if (mission_save_old()) return "A mission cannot be saved yet.";
    if (!campaign_.mission_match || !skirmish_->has_mission_record()) return "This mission runs without its script, so it cannot be saved.";
    return std::string();
}

std::string FrontEnd::save_game_as(const std::string& name, std::string* why) {
    std::string problem;
    if (!skirmish_ || skirmish_->replay_active()) problem = "There is no running game to save.";
    else if (recordings_.saves_dir.empty()) problem = "No saves folder is configured.";
    else if (!save_name_allowed(name)) problem = "This name cannot be used for a file.";
    else problem = mission_save_problem();
    if (problem.empty()) {
        std::error_code ec;
        fs::create_directories(omc::platform::u8path(recordings_.saves_dir), ec);
        const std::string path = recordings_.saves_dir + "/" + name + ".omcorders";
        if (write_match_log(path, &problem)) {
            recordings_.recording_meta.erase(path);
            scan_saves();
            return path;
        }
    }
    if (why) *why = problem;
    return std::string();
}

void FrontEnd::report_bank_failure() {
    if (campaign_.take_bank_failure()) fx_.toast(kFileNotWritten, true);
}

void FrontEnd::autosave(const char* moment) {
    if (recordings_.saves_dir.empty() || !mission_save_problem().empty()) return;
    if (!write_match_log(recordings_.new_autosave(moment))) {
        fx_.toast("The autosave could not be written.", true);
        return;
    }
    recordings_.trim_autosaves();
}

bool FrontEnd::mission_map_present(const std::string& map_path) const { return omc::app::mission_map_present(store_, map_path); }

void FrontEnd::restore_mission_choice(const OrderLog& log) {
    load_.api_map_bytes.clear();
    host_.last_outcome = MatchResult::Outcome::Ongoing;
    campaign_.restore(store_, log);
    lobby_.setup_screen = campaign_.camp_pick.empty() ? ScreenId::GlueRoot : ScreenId::Campaign;
}

bool FrontEnd::prepare_watch(OrderLog log, const std::string& name, std::string& why) {
    int map_index = log.has_mission ? (mission_map_present(log.map_id) ? 0 : -1) : log.map_id.empty() ? (arena_ ? 0 : -1) : -1;
    if (!log.has_mission && !log.map_id.empty())
        for (std::size_t i = 0; i < setup_.maps.size(); ++i)
            if (setup_.maps[i].path == log.map_id) map_index = int(i);
    if (map_index < 0 && !flow_old()) {
        why = "The map of this replay is not in the map library.";
        return false;
    }
    if (campaign_.camp_active || !flow_old()) leave_mission();
    if (log.has_mission) restore_mission_choice(log);
    slots_from_log(log);
    recordings_.replay_bar.reset();
    recordings_.replay_again = ReplayAgain{};
    recordings_.queue(std::move(log), false);
    recordings_.replay_name = name;
    setup_.sel_map = std::max(0, map_index);
    load_.match_error.clear();
    load_.restart();
    return true;
}

bool FrontEnd::restart_last_mission(const char* via) {
    if (!router_.edge_for(via)) return false;
    campaign_.choose_last();
    campaign_.restarting = true;
    load_.api_map_bytes.clear();
    drop_pending_replay();
    load_.match_seed = new_match_seed();
    load_.match_error.clear();
    host_.last_outcome = MatchResult::Outcome::Ongoing;
    load_.restart();
    return router_.follow(via);
}

void FrontEnd::open_saves_over_match() {
    if (router_.top() != ScreenId::PauseMenu || !router_.follow("SavesButton")) return;
    recordings_.saves_opened_to_save = recordings_.save_window == SaveWindow::Save;
    last_drawn_ = ScreenId::PauseMenu;
    scan_saves();
}

void FrontEnd::step_rerun(const render::InputState& in) {
    if (in.quit) {
        leave_rerun("Loading the saved game was cancelled.");
        return;
    }
    const MissionRerun::State state = campaign_.rerun.step(kRerunFrameMs);
    if (state == MissionRerun::State::Failed) {
        leave_rerun(campaign_.rerun.message());
    } else if (state == MissionRerun::State::Done) {
        campaign_.resumed_decided = skirmish_->outcome() != MatchResult::Outcome::Ongoing;
        campaign_.rerun.clear();
        skirmish_->mission_input({MissionInputKind::LoadDone});
        router_.follow("load complete");
    }
}

void FrontEnd::leave_rerun(std::string message) {
    release_match();
    leave_mission();
    drop_pending_replay();
    load_.loading_frames = 0;
    router_.replace(lobby_.setup_screen);
    fx_.toast(std::move(message), true);
}

}
