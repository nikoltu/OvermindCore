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

LeaveRoad leave_road(bool replay, MatchResult::Outcome outcome) {
    if (leave_result_old()) return LeaveRoad::Menu;
    if (replay) return LeaveRoad::ScorePage;
    return outcome == MatchResult::Outcome::Ongoing ? LeaveRoad::Menu : LeaveRoad::Result;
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
    if (!recordings_.last_recorded_replay.empty()) skirmish_->write_replay(recordings_.last_recorded_replay);
    ShellSettings::LastMatch m = settings_.last_match();
    m.ticks = static_cast<long long>(skirmish_->world().tick());
    settings_.set_last_match(m);
    release_match();
    router_.replace(ScreenId::GameResult);
}

bool FrontEnd::leave_result_dialog() {
    if (leave_result_old() || !result_over_match() || campaign_.camp_active) return false;
    host_.result_kept = false;
    release_match();
    return true;
}

}
