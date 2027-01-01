#include "omc/platform/disk_room.hpp"
#include "omc/app/front_end.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <utility>

#include "omc/app/recording_list.hpp"
#include "omc/core/version.hpp"
#include "omc/platform/file.hpp"

#include "front_end_internal.hpp"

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
    if (campaign_.mission_match->victory_left && !campaign::native_switch("OMC_ENDING_SAVE_OLD")) return "This mission is won and left, so it can no longer be saved.";
    return std::string();
}

std::string FrontEnd::save_trouble(const std::string& words) const {
    return omc::platform::why_not_written(recordings_.saves_dir, omc::platform::last_unwritten(), words);
}

std::string FrontEnd::save_game_as(const std::string& name, std::string* why, std::function<void(bool)> done) {
    std::string problem;
    if (!skirmish_ || skirmish_->replay_active()) problem = "There is no running game to save.";
    else if (recordings_.saves_dir.empty()) problem = "No saves folder is configured.";
    else if (!save_name_allowed(name)) problem = "This name cannot be used for a file.";
    else problem = mission_save_problem();
    if (problem.empty()) {
        std::error_code ec;
        fs::create_directories(omc::platform::u8path(recordings_.saves_dir), ec);
        const std::string path = recordings_.saves_dir + "/" + name + ".omcorders";
        bool good = true;
        const bool later = bool(done);
        const auto written = [this, path, later, &good, done = std::move(done)](bool ok) {
            if (ok) recordings_.recording_meta.erase(path), scan_saves();
            if (later) done(ok);
            else good = ok;
        };
        tell_room_of_save(false);
        const bool begun = write_match_log(path, written, &problem, true);
        tell_room_of_save(true);
        if (begun) {
            if (!later) recordings_.writer.wait();
            if (good) return path;
            problem = save_trouble(kFileNotWritten);
        }
    }
    if (why) *why = problem;
    return std::string();
}

void FrontEnd::report_bank_failure() {
    if (campaign_.take_bank_failure()) fx_.toast(omc::platform::why_not_written(campaign_bank_dir(), omc::platform::folder_bytes(campaign_bank_dir()), kFileNotWritten), true);
}

std::string FrontEnd::room_for_autosave(const char* moment) {
    const std::string path = recordings_.new_autosave(moment);
    std::error_code ec;
    if (const fs::space_info disk = fs::space(omc::platform::u8path(recordings_.autosave_dir()), ec); !ec) recordings_.make_room(disk.available, load_left_game().save);
    return path;
}

void FrontEnd::autosave(const char* moment) {
    if (recordings_.saves_dir.empty() || !mission_save_problem().empty()) return;
    const auto done = [this](bool good) {
        if (good) recordings_.trim_autosaves(load_left_game().save);
        else fx_.toast(save_trouble("The autosave could not be written."), true);
    };
    const std::string path = room_for_autosave(moment);
    const bool asked = std::string(moment) == "script";
    if (asked) tell_room_of_save(false);
    const bool begun = write_match_log(path, done, nullptr, true);
    if (asked) tell_room_of_save(true);
    if (!begun) done(false);
}

void FrontEnd::tell_room_of_save(bool done) {
    if (!campaign_.story_match || !campaign_.mission_match || campaign::native_switch("OMC_SAVE_EVENTS_OLD")) return;
    skirmish_->mission_input({MissionInputKind::SaveGame, 0, done ? 1 : 0});
}

void FrontEnd::keep_background(bool leaving) {
    if (campaign::native_switch("OMC_BACKGROUND_SAVE_OLD") || !skirmish_ || !campaign_.mission_match || skirmish_->replay_active() || router_.top() == ScreenId::Loading) return;
    if (skirmish_->outcome() != MatchResult::Outcome::Ongoing || recordings_.saves_dir.empty() || !mission_save_problem().empty()) return;
    recordings_.writer.wait();
    const LeftGame now{room_for_autosave("left"), load_.match_map_path};
    const auto done = [this, now](bool good) {
        const LeftGame before = load_left_game();
        if (!good || !keep_left_game(now)) return;
        std::error_code ec;
        const bool own = before.save == recordings_.own_left || campaign::native_switch("OMC_LEFT_FILE_OF_OTHER_OLD");
        if (own && before.save.find("-left") != std::string::npos) fs::remove(omc::platform::u8path(before.save), ec);
        recordings_.own_left = now.save;
        recordings_.trim_autosaves(load_left_game().save);
    };
    write_match_log(now.save, done, nullptr, true);
    if (leaving) recordings_.writer.wait();
}

void FrontEnd::keep_purchase(float dt_ms) {
    constexpr float kSettleMs = 1000.0f;
    if (!skirmish_ || !campaign_.mission_match || !campaign_.story_match || campaign::native_switch("OMC_PURCHASE_SAVE_OLD")) return;
    const std::size_t made = campaign_.mission_match->script().purchases();
    if (router_.top() == ScreenId::Loading) campaign_.purchases_kept = made;
    if (made != campaign_.purchases_kept) {
        campaign_.purchases_kept = made;
        campaign_.purchase_wait_ms = kSettleMs;
        return;
    }
    if (campaign_.purchase_wait_ms <= 0.0f) return;
    campaign_.purchase_wait_ms -= dt_ms;
    if (campaign_.purchase_wait_ms <= 0.0f) keep_background(false);
}

bool FrontEnd::scene_is_kept() {
    if (!campaign_.scene_kept || !skirmish_ || skirmish_->outcome() == MatchResult::Outcome::Victory) return false;
    recordings_.writer.wait();
    return !recordings_.own_left.empty() && load_left_game().save == recordings_.own_left;
}

void FrontEnd::keep_scene() {
    if (!skirmish_ || !campaign_.mission_match || !campaign_.story_match || campaign::native_switch("OMC_SCENE_LEFT_OLD")) return;
    if (router_.top() == ScreenId::Loading || skirmish_->outcome() != MatchResult::Outcome::Ongoing) return;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    const bool scene = script.skippable() || script.presentation().cinematic;
    const bool menu = skirmish_->pause_menu_open();
    const bool begins = scene && !std::exchange(campaign_.scene_was, scene);
    const bool opens = menu && !std::exchange(campaign_.scene_menu, menu);
    if (!scene) campaign_.scene_was = false;
    if (!menu) campaign_.scene_menu = false;
    if (begins || (opens && (scene || script.talking()))) {
        campaign_.scene_kept = true;
        keep_background(false);
    } else if (campaign_.scene_kept && !scene && !menu) {
        if (script.purchases()) keep_background(false);
        else if (scene_is_kept()) forget_left_game();
        campaign_.scene_kept = false;
    }
}

LeftGame FrontEnd::keep_before_load(std::string& problem) {
    static const bool old = std::getenv("OMC_LOAD_LOSES_GAME_OLD") != nullptr;
    if (old || !skirmish_ || skirmish_->replay_active() || router_.top() == ScreenId::Loading) return {};
    if (skirmish_->outcome() != MatchResult::Outcome::Ongoing || (campaign_.mission_match && campaign_.mission_match->victory_left)) return {};
    if (recordings_.saves_dir.empty()) problem = "There is no folder for saved games.";
    else if (!campaign_.mission_match && !mission_running()) problem = "Only missions are saved by themselves before another game is loaded.";
    else problem = mission_save_problem();
    if (!problem.empty()) return {};
    LeftGame now{recordings_.new_autosave("left"), load_.match_map_path};
    bool good = false;
    if (!write_match_log(now.save, [&good](bool written) { good = written; }, &problem, true)) return {};
    recordings_.writer.wait();
    if (!good) {
        problem = save_trouble(kFileNotWritten);
        return {};
    }
    recordings_.saves_scanned = false;
    return now;
}

void FrontEnd::drop_kept_before_load() {
    if (recordings_.left_to_load.empty()) return;
    forget_left_game_at(recordings_.left_to_load);
    std::error_code ec;
    fs::remove(omc::platform::u8path(recordings_.left_to_load), ec);
    recordings_.left_to_load.clear();
    recordings_.saves_scanned = false;
}

void FrontEnd::forget_ended_match() {
    const bool kept = scene_is_kept();
    campaign_.scene_kept = campaign_.scene_was = campaign_.scene_menu = false;
    if (!campaign_.mission_match || router_.top() == ScreenId::Loading) return;
    campaign::drop_reward_note(campaign_bank_dir());
    if (!kept) forget_left_game();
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

void FrontEnd::remember_lost_try() {
    if (!campaign_.mission_match) return;
    campaign_.lost_try.clear();
    if (host_.last_outcome != MatchResult::Outcome::Victory) campaign_.lost_try = campaign_.mission_match->script().banks_of_this_try();
}

void FrontEnd::forget_lost_try() {
    if (campaign_.mission_match && host_.last_outcome != MatchResult::Outcome::Victory) campaign_.mission_match->script().take_back_banks();
    else if (!campaign_.mission_match && !campaign::give_back_banks(campaign_bank_dir(), campaign_.lost_try)) fx_.toast(kFileNotWritten, true);
    campaign_.lost_try.clear();
}

bool FrontEnd::restart_last_mission(const char* via) {
    if (!router_.edge_for(via) || (!defeat_retry_old() && campaign_.last_mission.map.empty())) return false;
    forget_lost_try();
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
        leave_rerun("Loading the saved game was cancelled.", false);
        return;
    }
    const MissionRerun::State state = campaign_.rerun.step(kRerunFrameMs);
    if (state == MissionRerun::State::Failed) {
        if (!rerun_without_state()) leave_rerun(campaign_.rerun.message());
    } else if (state == MissionRerun::State::Done) {
        campaign_.resumed_decided = skirmish_->outcome() != MatchResult::Outcome::Ongoing;
        if (!campaign_.rerun.note().empty()) fx_.toast(campaign_.rerun.note(), false);
        campaign_.rerun.clear();
        recordings_.own_left = recordings_.loading_path;
        drop_kept_before_load();
        if (campaign_.mission_match && !campaign::native_switch("OMC_LOAD_SAVES_AGAIN_OLD")) campaign_.mission_match->take_save_request();
        skirmish_->mission_input({MissionInputKind::LoadDone});
        router_.follow("load complete");
    }
}

bool FrontEnd::rerun_without_state() {
    if (!campaign_.rerun.by_state() || !recordings_.replay_log_pending.state) return false;
    std::fprintf(stderr, "[save] the state is not that of the recording, the recording is played\n");
    OrderLog log = recordings_.replay_log_pending;
    log.state = nullptr;
    const std::string path = recordings_.loading_path, left = recordings_.left_to_load;
    campaign_.rerun.clear();
    release_match();
    std::string why;
    if (!resume_log(std::move(log), path, &why, true)) return false;
    recordings_.left_to_load = left;
    return true;
}

void FrontEnd::leave_rerun(std::string message, bool failed) {
    const OrderLog& log = recordings_.replay_log_pending;
    const std::string wrote = log.has_session ? log.session.engine_version : std::string();
    if (failed) forget_left_game_at(recordings_.loading_path);
    const bool kept = !recordings_.left_to_load.empty();
    recordings_.left_to_load.clear();
    release_match();
    leave_mission();
    drop_pending_replay();
    load_.loading_frames = 0;
    router_.replace(lobby_.setup_screen);
    if (!failed || save_version_old() || shell_v1()) {
        if (failed) fx_.toast(std::move(message), true);
        else fx_.hint(std::move(message));
        return;
    }
    std::fprintf(stderr, "[save] not loaded: %s (saved by %s, running %s)\n", message.c_str(), wrote.empty() ? "an unknown version" : wrote.c_str(), kVersion);
    recordings_.load_failure = load_failure_text(message, wrote, kVersion);
    if (kept) recordings_.load_failure += "\nThe mission you were playing was saved first and can be continued.";
    recordings_.start_save.clear();
    recordings_.start_log.reset();
    if (log.has_mission && !campaign::native_switch("OMC_LOAD_RECORD_START_OLD") && !campaign::native_switch("OMC_LOAD_START_OLD")) {
        OrderLog start = log;
        start.orders.clear();
        start.speeds.clear();
        start.total_ticks = 0;
        start.has_state_hash = start.mission.has_script_hash = false;
        start.mission.unit_count = 0;
        start.mission.selection.clear();
        start.mission.samples.clear();
        start.mission.attach_answers.clear();
        recordings_.start_log = std::move(start);
    } else if (log.has_mission && !campaign::native_switch("OMC_LOAD_START_OLD")) recordings_.start_save = recordings_.start_save_of(log.map_id, recordings_.loading_path);
}

}
