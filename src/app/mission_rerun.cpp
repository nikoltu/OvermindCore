#include "omc/app/mission_rerun.hpp"

#include <chrono>
#include <cstdlib>
#include <memory>
#include <utility>

#include "omc/app/melee_game.hpp"
#include "omc/app/mission_overlay.hpp"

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
        for (campaign::BankFile& b : campaign::read_bank_files(campaign_bank_dir())) r.banks.emplace_back(std::move(b.file), std::move(b.text));
    }
    ms_->runtime().vm().set_run_version(r.script_version);
    ms_->set_room_rules(r.room_rules);
    game_->set_first_script_orders(ms_->runtime().vm().first_run_version(), ms_->runtime().vm().trigger_rules());
    auto banks = std::make_shared<campaign::BankFiles>();
    for (const auto& [file, text] : r.banks) banks->push_back({file, text});
    ms_->set_bank_files(std::move(banks));
    ms_->set_bank_writes(start.saved == nullptr);
    game_->start_mission_record(std::move(r), start.saved != nullptr);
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
    m.unit_count = std::uint32_t(game_->world().units().size());
    m.selection = game_->selection();
    m.speed = std::int32_t(game_->speed());
    const render::Vec3 view = game_->camera_control().focus;
    m.view_x = sim::Fixed::from_double(double(view.x));
    m.view_y = sim::Fixed::from_double(double(view.y));
    return true;
}

void MissionRerun::start(MeleeGame& game, MissionMatch* mission, const OrderLog& log) {
    clear();
    game_ = &game;
    mission_ = mission;
    total_ = log.total_ticks;
    has_state_hash_ = log.has_state_hash;
    state_hash_ = log.state_hash;
    has_script_hash_ = log.has_mission && log.mission.has_script_hash;
    script_hash_ = log.mission.script_hash;
    units_ = log.mission.unit_count;
    state_ = game.begin_fast_replay() ? State::Running : State::Failed;
    if (state_ == State::Failed) message_ = "The saved mission could not be started.";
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
    message_ = verdict();
    if (!message_.empty()) return state_ = State::Failed;
    game_->resume_live();
    if (mission_) mission_->go_live();
    return state_ = State::Done;
}

std::string MissionRerun::verdict() const {
    const std::string at = " at tick " + std::to_string(total_) + ", so it cannot be continued.";
    if (game_->world().tick() != total_) return "The mission ended before the saved moment" + at;
    if (game_->world().units().size() != units_)
        return "The mission has " + std::to_string(game_->world().units().size()) + " units instead of " + std::to_string(units_) + at;
    if (has_state_hash_ && !game_->match().state_matches(state_hash_)) return "The mission no longer matches the save" + at;
    if (has_script_hash_) {
        std::uint64_t now = 0;
        if (!mission_ || !mission_->script().script_hash(now) || now != script_hash_) return "The mission script no longer matches the save" + at;
    }
    return std::string();
}

}
