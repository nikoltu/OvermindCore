#include "omc/app/setting_trouble.hpp"
#include "omc/app/front_end.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>

#include "omc/app/player_profile.hpp"
#include "omc/platform/file.hpp"

#include "front_end_internal.hpp"
#include "page_kit.hpp"

namespace omc::app {

using sim::Unit;
using namespace front_page;

int FrontEnd::score_seat(int side) const {
    static const bool old = std::getenv("OMC_REPLAY_RESULT_SEAT_OLD") != nullptr;
    if (old || shell_v1()) return side;
    return side ? rival_seat() : own_seat();
}

void FrontEnd::capture_score() {
    if (skirmish_) host_.keep_score(*skirmish_, score_seat(0), score_seat(1));
}

static void stamp_replay_meta(MeleeGame& g, const std::string& map_id, const std::vector<MeleeSlot>& slots, bool any_start_pair) {
    std::vector<std::int32_t> races, teams, ctls, colours;
    for (const MeleeSlot& sl : slots) {
        races.push_back(std::int32_t(sl.race));
        teams.push_back(sl.team);
        ctls.push_back(sl.controller == MeleeSlot::Controller::Human ? 0 : 1);
        colours.push_back(sl.colour);
    }
    g.set_replay_meta(map_id, std::move(races), std::move(teams), std::move(ctls), any_start_pair, std::move(colours));
}

void FrontEnd::capture_players() {
    if (skirmish_) host_.keep_players(*skirmish_, lobby_.slots, settings_.ai_difficulty());
}

std::string FrontEnd::save_game() {
    if (!skirmish_ || skirmish_->replay_active() || recordings_.saves_dir.empty()) return std::string();
    if (const std::string problem = mission_save_problem(); !problem.empty()) {
        fx_.warn(problem);
        return std::string();
    }
    const std::string path = ReplaySaves::new_file(recordings_.saves_dir);
    bool good = false;
    if (write_match_log(path, [&good](bool written) { good = written; })) recordings_.writer.wait();
    return good ? path : std::string();
}

bool FrontEnd::load_save(const std::string& path, std::string* why, bool anyway) {
    OrderLog log;
    recordings_.writer.wait();
    if (const LogRead read = check_order_log_file(path, log); read != LogRead::Ok) {
        if (why) *why = std::string("That saved game could not be read. ") + log_read_text(read);
        return false;
    }
    return resume_log(std::move(log), path, why, anyway);
}

bool FrontEnd::resume_log(OrderLog log, const std::string& path, std::string* why, bool anyway) {
    int map_index = (log.map_id.empty() && arena_) || (log.has_mission && mission_map_present(log.map_id)) ? 0 : -1;
    if (!log.map_id.empty())
        for (std::size_t i = 0; i < setup_.maps.size(); ++i)
            if (!log.has_mission && setup_.maps[i].path == log.map_id) map_index = int(i);
    if (map_index < 0) {
        if (why) *why = "Its map is not in the map library.";
        return false;
    }
    std::string problem;
    const LeftGame left = anyway ? LeftGame{} : keep_before_load(problem);
    if (!problem.empty() && !campaign::native_switch("OMC_LOAD_ASK_OLD")) {
        recordings_.load_question = "The running game could not be saved first. " + problem + "\nIf you load now, it is lost.";
        recordings_.load_asked_for = path;
        return true;
    }
    if (skirmish_) end_match();
    recordings_.left_to_load = !left.save.empty() && keep_left_game(left) ? left.save : std::string();
    leave_mission();
    if (log.has_mission) restore_mission_choice(log);
    recordings_.queue(std::move(log), true);
    recordings_.loading_path = path;
    setup_.sel_map = map_index;
    slots_from_log(recordings_.replay_log_pending);
    load_.match_error.clear();
    load_.restart();
    if (recordings_.replay_log_pending.map_id.empty() && (lobby_.slots.size() > 2 || (!flow_old() && recordings_.replay_log_pending.player_races.size() == 2))) {
        if (lobby_.slots.size() == 2) lobby_.p0_pick = LobbyRace(int(lobby_.slots[0].race)), lobby_.p1_pick = LobbyRace(int(lobby_.slots[1].race));
        clear_score();
        setup_.sel_map = 0;
        begin_match();
    } else if (recordings_.replay_log_pending.map_id.empty()) start_skirmish();
    else router_.replace(ScreenId::Loading);
    if (router_.top() != ScreenId::Loading && !skirmish_) drop_pending_replay();
    return true;
}

bool FrontEnd::write_match_log(const std::string& path, std::function<void(bool)> done, std::string* why, bool view) {
    stamp_replay_meta(*skirmish_, load_.match_map_path, lobby_.slots, load_.match_any_pair);
    if (lobby_.net_seat >= 0) {
        std::vector<std::string> names;
        for (std::size_t p = 0; p < lobby_.slots.size(); ++p)
            names.push_back(lobby_.slots[p].controller == MeleeSlot::Controller::Human ? seat_name(int(p)) : std::string());
        skirmish_->set_replay_players(std::move(names), lobby_.net_seat);
    }
    SaveJob job;
    job.log = skirmish_->replay_log_head(job.live);
    OrderLog& log = job.log;
    std::string problem;
    if (log.has_mission && campaign_.mission_match && !campaign_.mission_match->seal(log, problem)) {
        if (why) *why = problem;
        return false;
    }
    if (log.has_mission) campaign_.note_page(log.mission);
    if (view) skirmish_->note_view(log);
    log.has_session = true;
    log.session = local_session_identity();
    log.session.map_id = log.map_id;
    job.last = std::move(log.orders);
    job.orders = job.live->size();
    job.path = path;
    job.done = std::move(done);
    recordings_.writer.add(std::move(job));
    return true;
}

void FrontEnd::record_match_replay() {
    recordings_.last_recorded_replay.clear();
    if (!skirmish_ || skirmish_->replay_active() || recordings_.replays_dir.empty()) return;
    const std::string path = ReplaySaves::new_file(recordings_.replays_dir);
    recordings_.last_recorded_replay = path;
    const auto done = [this, path](bool good) {
        if (good) return;
        if (recordings_.last_recorded_replay == path) recordings_.last_recorded_replay.clear();
        ShellSettings::LastMatch last = settings_.last_match();
        if (last.replay != path) return;
        last.replay.clear();
        settings_.set_last_match(last);
    };
    if (!write_match_log(path, done)) done(false);
}

void FrontEnd::remember_last_match() {
    if (shell_v1() || !skirmish_ || skirmish_->replay_active()) return;
    const MatchResult::Outcome o = skirmish_->outcome();
    if (o == MatchResult::Outcome::Ongoing) return;
    const bool drawn = o == MatchResult::Outcome::Draw && !draw_result_old();
    ShellSettings::LastMatch m;
    m.outcome = o == MatchResult::Outcome::Victory ? "victory" : drawn ? "draw" : "defeat";
    for (const platform::MapEntry& e : setup_.maps)
        if (e.path == load_.match_map_path) {
            m.map = e.name;
            break;
        }
    m.race[0] = int(race_of(std::size_t(own_seat())));
    m.race[1] = int(race_of(std::size_t(rival_seat())));
    m.ticks = static_cast<long long>(skirmish_->world().tick());
    m.replay = recordings_.last_recorded_replay;
    m.tier = settings_.ai_difficulty();
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    char stamp[32];
    std::tm tmv{};
#ifdef _WIN32
    localtime_s(&tmv, &now);
#else
    localtime_r(&now, &tmv);
#endif
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);
    m.time = stamp;
    settings_.set_last_match(m);
    if (!std::getenv("OMC_MATCH_LOG_OLD")) {
        MatchRecord rec;
        rec.when = static_cast<long long>(now);
        rec.type = campaign_.camp_active ? "Campaign" : (lobby_.setup_screen == ScreenId::Custom ? "Custom" : "Versus A.I.");
        rec.result = o == MatchResult::Outcome::Victory ? "Win" : drawn ? "Draw" : "Loss";
        rec.map = m.map;
        const char* const kRaceWord[4] = {"Terran", "Protoss", "Zerg", "Random"};
        rec.players = std::string(kRaceWord[std::max(0, std::min(3, m.race[0]))]) + " vs " + kRaceWord[std::max(0, std::min(3, m.race[1]))];
        if (!match_history_file_active()) {
            settings_.log_match(rec);
            return;
        }
        MatchEntry entry;
        entry.when = rec.when;
        entry.type = rec.type;
        entry.map = rec.map;
        entry.ticks = m.ticks;
        if (campaign_.camp_active)
            if (const campaign::MissionInfo* mission = campaign_.picked(); mission && !mission->title.empty()) entry.map = mission->title;
        if (entry.map.empty()) entry.map = omc::platform::u8string(omc::platform::u8path(load_.match_map_path).stem());
        const sim::World& world = skirmish_->world();
        const auto alliance = [&world](int p) { return int(world.alliance_key(p)); };
        if (match_entry_from_slots(lobby_.slots, skirmish_->human_player(), alliance, o, settings_.ai_difficulty(), entry) && !save_match(settings_, entry))
            fx_.toast(setting_trouble("The match history could not be saved"), true);
    }
}

}
