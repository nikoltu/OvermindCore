#include "omc/app/campaign_shelf.hpp"
#include "omc/app/mission_rerun.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <utility>

#include "omc/app/match_bytes.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/campaign/good_banks.hpp"

namespace omc::app {

bool mission_save_old() {
    static const bool old = [] {
        const char* e = std::getenv("OMC_MISSION_SAVE_OLD");
        return e && *e && *e != '0';
    }();
    return old;
}

void MissionMatch::start_record(const MissionStart& start, int difficulty) {
    MissionRecord r;
    if (start.saved) {
        r = *start.saved;
    } else {
        r.campaign = start.campaign;
        r.mission = start.mission;
        r.campaign_active = start.campaign_active;
        r.difficulty = difficulty;
        r.script_version = ms_->runtime().vm().run_version();
        r.room_rules = ms_->room_rules() && !campaign::native_switch("OMC_ROOM_RULES_OLD");
        r.script_speed = std::getenv("OMC_SCRIPT_SPEED_OLD") == nullptr;
        mend_campaign_banks();
        campaign::BankFiles stored = campaign::read_bank_files(campaign_bank_dir());
        campaign::keep_good_banks(campaign_bank_dir(), stored);
        for (campaign::BankFile& b : stored) r.banks.emplace_back(std::move(b.file), std::move(b.text));
    }
    ms_->runtime().vm().set_run_version(r.script_version);
    ms_->set_room_rules(r.room_rules);
    game_->set_first_script_orders(ms_->runtime().vm().first_run_version(), ms_->runtime().vm().trigger_rules());
    auto banks = std::make_shared<campaign::BankFiles>();
    for (const auto& [file, text] : r.banks) banks->push_back({file, text});
    ms_->set_bank_files(std::move(banks));
    ms_->set_bank_writes(start.saved == nullptr);
    game_->start_mission_record(std::move(r), start.saved != nullptr);
    if (MatchBytes::on()) start_sum_ = MatchBytes::start_of(*game_, *this);
}

bool MissionMatch::seal(OrderLog& log, std::string& why) const {
    MissionRecord& m = log.mission;
    if (!log.has_mission) {
        why = "This mission was started without a record.";
        return false;
    }
    if (!ms_->script_hash(m.script_hash)) {
        why = "The mission script is busy.";
        return false;
    }
    m.has_script_hash = true;
    if (MatchBytes::on()) {
        std::string gap;
        std::vector<std::uint8_t> bytes = MatchBytes::write(*game_, *this, gap);
        if (bytes.empty()) std::fprintf(stderr, "[save] without the state: %s\n", gap.c_str());
        else log.state = std::make_shared<const std::vector<std::uint8_t>>(std::move(bytes));
    }
    m.unit_count = std::uint32_t(game_->world().units().size());
    m.selection = game_->selection();
    m.speed = std::int32_t(game_->speed());
    const render::Vec3 view = game_->camera_control().focus;
    m.view_x = sim::Fixed::from_double(double(view.x));
    m.view_y = sim::Fixed::from_double(double(view.y));
    return true;
}

void MissionMatch::take_vision() {
    if (const bool vd = ms_->vision_disabled(); vd != vision_applied_) {
        if (vd) {
            vision_prev_ = game_->reveal_map();
            game_->set_reveal_map(true);
        } else {
            game_->set_reveal_map(vision_prev_);
        }
        vision_applied_ = vd;
    }
}

void MissionMatch::shown_again() {
    const int human = game_->human_player();
    take_vision();
    show(game_->world().tick(), ms_->script_player(human >= 0 ? human : 0));
}

MissionCopy MissionMatch::copy(const sim::World& from) const {
    MissionCopy out;
    out.world = std::make_unique<sim::World>(from);
    out.world->set_order_sink(nullptr);
    out.script = std::make_unique<campaign::MissionScript>(load_.compiled.program, *out.world, objects_, load_.regions, load_.trigger_strings, 1);
    campaign::MissionScript& copy = *out.script;
    copy.set_player_offset(1);
    copy.runtime().vm().set_run_version(ms_->runtime().vm().run_version());
    copy.set_room_rules(ms_->room_rules());
    copy.attach(load_);
    copy.set_catalog(game_->catalog());
    copy.set_difficulty(ms_->difficulty());
    MeleeGame* g = game_;
    copy.set_height_lookup([g](double x, double y) { return double(g->ground_z_at(float(x), float(y))); });
    return out;
}

bool MissionMatch::reward_ahead(int difficulty, campaign::RewardNote& out) const {
    const MissionCopy ahead = copy(game_->world());
    return ms_->reward_ahead(*ahead.script, difficulty, out);
}

void MissionRerun::start(MeleeGame& game, MissionMatch* mission, const OrderLog& log) {
    clear();
    game_ = &game;
    mission_ = mission;
    total_ = log.total_ticks;
    other_build_ = saved_by_other_build(log);
    has_state_hash_ = log.has_state_hash;
    state_hash_ = log.state_hash;
    has_script_hash_ = log.has_mission && log.mission.has_script_hash;
    script_hash_ = log.mission.script_hash;
    units_ = log.mission.unit_count;
    state_ = game.begin_fast_replay() ? State::Running : State::Failed;
    if (state_ == State::Failed) message_ = "The saved mission could not be started.";
    else by_state_ = take_state(log);
}

bool MissionRerun::take_state(const OrderLog& log) {
    if (!log.state || !mission_ || other_build_ || !MatchBytes::on() || !MatchBytes::read(*game_, *mission_, *log.state)) return false;
    return game_->fast_replay(0);
}

int MissionRerun::tick() const { return game_ ? game_->world().tick() : 0; }

MissionRerun::State MissionRerun::step(double budget_ms) {
    if (state_ != State::Running) return state_;
    const auto begin = std::chrono::steady_clock::now();
    bool reached = false;
    do {
        reached = game_->fast_replay(kChunkTicks);
    } while (!reached && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count() < budget_ms);
    if (!reached) return state_;
    game_->end_fast_replay();
    const RerunFacts end = facts();
    message_ = rerun_refusal(end);
    if (!message_.empty()) return state_ = State::Failed;
    if (before_live_ && !before_live_()) {
        message_ = campaign_trouble("The files of the campaign could not be changed over.");
        return state_ = State::Failed;
    }
    note_ = rerun_note(end);
    game_->resume_live();
    if (mission_ && by_state_) mission_->shown_again();
    else if (mission_ && !campaign::native_switch("OMC_LOAD_HELP_OLD")) game_->mission_hooks().forget_old_help(game_->world().tick());
    if (mission_) mission_->go_live();
    return state_ = State::Done;
}

RerunFacts MissionRerun::facts() const {
    RerunFacts f;
    f.tick = game_->world().tick();
    f.total = total_;
    f.units = game_->world().units().size();
    f.saved_units = units_;
    f.same_state = !has_state_hash_ || game_->match().state_matches(state_hash_);
    f.other_build = other_build_;
    f.ongoing = game_->outcome() == MatchResult::Outcome::Ongoing;
    std::uint64_t now = 0;
    f.same_script = !has_script_hash_ || (mission_ && mission_->script().script_hash(now) && now == script_hash_);
    return f;
}

bool saved_by_other_build(const OrderLog& log) {
    if (campaign::native_switch("OMC_OTHER_BUILD_SAVE_OLD")) return false;
    if (!log.has_session) return true;
    const SessionIdentity now = local_session_identity();
    const SessionIdentity& was = log.session;
    return was.engine_version != now.engine_version || was.commit != now.commit || was.dirty != now.dirty || was.diff_hash != now.diff_hash ||
           was.ruleset_hash != now.ruleset_hash;
}

std::string rerun_refusal(const RerunFacts& f) {
    const std::string at = " at tick " + std::to_string(f.total) + ", so it cannot be continued.";
    if (f.tick != f.total) return "The mission ended before the saved moment" + at;
    if (f.saved_units && f.units != f.saved_units)
        return "The mission has " + std::to_string(f.units) + " units instead of " + std::to_string(f.saved_units) + at;
    if (f.other_build && f.ongoing) return std::string();
    if (!f.same_state) return "The mission no longer matches the save" + at;
    if (!f.same_script) return "The mission script no longer matches the save" + at;
    return std::string();
}

std::string rerun_note(const RerunFacts& f) {
    if (f.same_state && f.same_script) return std::string();
    return "This game was saved by another version. Some details may differ from the saved moment.";
}

}
