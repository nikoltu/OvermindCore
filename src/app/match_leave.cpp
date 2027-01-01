#include "omc/app/match_leave.hpp"

#include <cstdlib>
#include <string>

#include "omc/app/front_end.hpp"
#include "omc/app/melee_game.hpp"

namespace omc::app {

bool leave_result_old() {
    const char* e = std::getenv("OMC_LEAVE_RESULT_OLD");
    return e && std::string(e) != "dialog";
}
bool leave_dialog_old() { return std::getenv("OMC_LEAVE_RESULT_OLD") != nullptr; }

bool undecided_result_old() { return std::getenv("OMC_UNDECIDED_RESULT_OLD") != nullptr; }

bool leave_watch_old() { return leave_result_old() || std::getenv("OMC_LEAVE_WATCH_OLD") != nullptr; }

bool menu_under_old() {
    static const bool old = std::getenv("OMC_MENU_UNDER_WINDOWS_OLD") != nullptr || std::getenv("OMC_MENU_OVER_WINDOW_OLD") != nullptr;
    return old;
}

bool menu_close_old() {
    static const bool old = std::getenv("OMC_MENU_CLOSE_THROUGH_OLD") != nullptr;
    return old;
}

bool menu_time_old() {
    static const bool old = std::getenv("OMC_MENU_TIME_OLD") != nullptr;
    return old;
}

LeaveRoad leave_road(bool replay, MatchResult::Outcome outcome) {
    if (leave_result_old()) return LeaveRoad::Menu;
    if (replay) return LeaveRoad::ScorePage;
    return outcome == MatchResult::Outcome::Ongoing ? LeaveRoad::Menu : LeaveRoad::Result;
}

bool defeat_retry_old() {
    static const bool old = std::getenv("OMC_DEFEAT_RETRY_OLD") != nullptr;
    return old;
}

bool result_bar_old() {
    static const bool old = std::getenv("OMC_RESULT_BAR_OLD") != nullptr;
    return old;
}

bool side_map_leads_back(bool campaign_active, bool campaign_mission, bool replay, bool room) {
    return campaign_active && !campaign_mission && !replay && !room && std::getenv("OMC_SIDE_MAP_LEAVE_OLD") == nullptr;
}

bool offers_end_game(bool campaign_mission, bool replay, bool room) { return campaign_mission && !replay && !room && !defeat_retry_old(); }

std::vector<LostRow> lost_mission_rows(MatchResult::Outcome outcome, bool campaign_mission) {
    const bool lost = outcome == MatchResult::Outcome::Defeat || outcome == MatchResult::Outcome::Draw;
    if (!lost || !campaign_mission || defeat_retry_old()) return {};
    return {LostRow::Options, LostRow::Load, LostRow::Restart, LostRow::Abort, LostRow::QuitCampaign};
}

void MeleeGame::show_save_result(bool saved) {
    messages_.emit(save_result_zone(saved), saved ? "Game saved" : "Game could not be saved", 5.0f);
}

void MeleeGame::leave_match() {
    if (leave_result_old()) {
        if (cfg_.human_player >= 0) surrender(cfg_.human_player);
        return;
    }
    if (!replay_drive_ && cfg_.human_player >= 0) {
        if (mission_view_.hooks.input && outcome_ == MatchResult::Outcome::Ongoing) mission_input({MissionInputKind::AbortMission});
        if (outcome_ == MatchResult::Outcome::Ongoing && !cfg_.no_victory &&
            MatchResult::evaluate(world_, cfg_.human_player, stalemate_ticks_) == MatchResult::Outcome::Victory)
            outcome_ = MatchResult::Outcome::Victory;
        surrender(cfg_.human_player);
    }
    pause_menu_open_ = false;
    HudMenuUi& m = hud_ui_.menu;
    m.paused_by_key = m.help_open = m.social_open = m.chat_panel_open = m.message_log_open = false;
    hud_ui_.chat.open = false;
    hud_ui_.chat.buffer.clear();
    ctx_.clock.set_paused(false);
}

void FrontEnd::remember_watched_match() {
    recordings_.watched_match.reset();
    if (leave_result_old() || !skirmish_) return;
    ShellSettings::LastMatch m;
    for (const platform::MapEntry& e : setup_.maps)
        if (e.path == load_.match_map_path) {
            m.map = e.name;
            break;
        }
    m.race[0] = int(race_of(std::size_t(own_seat())));
    m.race[1] = int(race_of(std::size_t(rival_seat())));
    m.ticks = static_cast<long long>(skirmish_->world().tick());
    m.replay = skirmish_->replay_active() ? recordings_.replay_path : recordings_.last_recorded_replay;
    recordings_.watched_match = m;
}

void FrontEnd::finish_watched_match() {
    host_.last_outcome = skirmish_->outcome();
    remember_watched_match();
    release_match();
    if (!leave_result_old() && host_.last_outcome != MatchResult::Outcome::Ongoing) router_.replace(ScreenId::GameResult);
    else if (!router_.follow("end of replay")) router_.replace(ScreenId::Score);
}

bool FrontEnd::replay_complete() const {
    return skirmish_ && skirmish_->replay_active() && skirmish_->world().tick() >= skirmish_->replay_total_ticks();
}

std::string FrontEnd::replay_complete_text() const {
    const std::string* s = cat_.strings().find("UI/ReplayComplete");
    return s && !s->empty() ? *s : std::string("Replay complete");
}

void FrontEnd::finish_returned_match() {
    if (router_.top() == ScreenId::PauseMenu) router_.follow("Resume");
    if (!recordings_.last_recorded_replay.empty()) write_match_log(recordings_.last_recorded_replay, {});
    ShellSettings::LastMatch m = settings_.last_match();
    m.ticks = static_cast<long long>(skirmish_->world().tick());
    settings_.set_last_match(m);
    release_match();
    router_.replace(ScreenId::GameResult);
}

void FrontEnd::end_mission(EndGameChoice choice) {
    if (router_.top() == ScreenId::PauseMenu) router_.follow("Resume");
    record_match_replay();
    if (campaign_.mission_match) campaign_.keep_script_pages(campaign_.mission_match->script());
    if (choice == EndGameChoice::Restart) forget_lost_try();
    if (choice == EndGameChoice::Restart && skirmish_ && skirmish_->end_items().levels) campaign_.camp_difficulty = std::clamp(skirmish_->end_page().level, 1, 4);
    release_match();
    if (choice == EndGameChoice::Restart && restart_last_mission("story map leads on")) return;
    leave_mission();
    router_.follow("story map closed");
}

bool FrontEnd::lost_mission_window() const {
    return result_over_match() && campaign_.camp_active && !lost_mission_rows(host_.last_outcome, campaign_.picked() != nullptr).empty();
}

bool FrontEnd::leave_result_dialog() {
    if (leave_result_old() || !result_over_match() || campaign_.camp_active) return false;
    host_.result_kept = false;
    release_match();
    return true;
}

}
