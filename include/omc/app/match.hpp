#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "omc/ai/melee_ai.hpp"
#include "omc/app/cast_policy.hpp"
#include "omc/app/melee.hpp"
#include "omc/app/melee_research.hpp"
#include "omc/app/replay.hpp"
#include "omc/data/catalog.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

struct MatchConfig {
    int human_player = -1;
    std::uint64_t seed = 1;
    int ai_period_ticks = 8;
    bool mission = false;
    std::vector<int> human_slots;
};

struct AiResearchPlan {
    std::vector<std::string> upgrades;
    std::string tech_id;
};

class MatchRules {
public:
    virtual ~MatchRules() = default;
    virtual void on_start_grants() = 0;
    virtual void before_world() = 0;
    virtual void deferred(std::uint32_t, const std::string&) = 0;
    virtual void after_world() = 0;
    virtual void after_research() = 0;
    virtual void end_of_tick() = 0;
};

class Match {
public:
    explicit Match(const MatchConfig& cfg) : cfg_(cfg), world_(cfg.seed) {}
    Match(const Match&) = delete;
    Match& operator=(const Match&) = delete;

    const MatchConfig& config() const { return cfg_; }
    sim::World& world() { return world_; }
    const sim::World& world() const { return world_; }

    void tick(MatchRules& rules);

    void create_ais(const MeleeLayout& layout, float map_w, float map_h, int ai_difficulty,
                    const std::vector<int>& slot_difficulty);

    static bool defeat_per_frame_old();
    std::size_t players() const { return players_; }

    void apply_start_grants();
    void apply_start_rally();
    void auto_rally_hall(std::uint32_t hall_id, bool replace);
    void maybe_ai_research(int player);
    void run_ai_inject(int player);

    std::vector<std::unique_ptr<ai::MeleeAI>>& ais() { return ais_; }
    std::unique_ptr<MeleeResearchDriver>& research() { return research_; }
    std::unique_ptr<CastPolicy>& cast_policy() { return cast_policy_; }
    std::vector<AiResearchPlan>& ai_research() { return ai_research_; }
    const data::Catalog*& catalog() { return cat_; }
    bool& replay_drive() { return replay_drive_; }
    bool& upgrade_fold_new() { return upgrade_fold_new_; }
    bool& ai_paused() { return ai_paused_; }
    bool& ai_inject() { return ai_inject_; }
    int& ai_injects() { return ai_injects_; }
    std::map<std::string, std::string>& inject_abilities() { return inject_abil_; }
    std::size_t& autocast_primed() { return autocast_primed_; }

    using CommandSender = std::function<void(const TimedOrder&)>;
    using ActionRunner = std::function<bool(std::int32_t, const ClientAction&)>;
    static bool command_bus_old();
    static bool action_bus_old();
    static bool executor_check_old();
    void set_command_sender(CommandSender s) { sender_ = std::move(s); }
    void set_action_runner(ActionRunner r) { runner_ = std::move(r); }
    bool command(std::int32_t player, TimedOrder t);
    bool execute(std::int32_t player, TimedOrder t);
    bool owned(std::int32_t player, const TimedOrder& t) const;
    bool admitted(const TimedOrder& t) const;
    bool is_human(std::int32_t player) const;
    std::vector<int> humans() const;
    bool executing() const { return nested_ > 0; }
    std::uint64_t commands_executed() const { return executed_; }
    std::uint64_t commands_refused() const { return refused_; }
    std::uint64_t commands_sent() const { return sent_; }
    std::uint64_t commands_not_admitted() const { return not_admitted_; }

private:
    MatchConfig cfg_;
    sim::World world_;
    std::vector<std::unique_ptr<ai::MeleeAI>> ais_;
    std::unique_ptr<MeleeResearchDriver> research_;
    std::vector<AiResearchPlan> ai_research_;
    std::unique_ptr<CastPolicy> cast_policy_;
    std::size_t autocast_primed_ = 0;
    std::vector<std::size_t> slot_primed_;
    const data::Catalog* cat_ = nullptr;
    std::size_t players_ = 0;
    bool replay_drive_ = false;
    bool upgrade_fold_new_ = false;
    bool start_grants_done_ = false;
    bool start_rally_done_ = false;
    int tick_counter_ = 0;
    std::vector<int> ai_own_period_;
    std::vector<int> ai_own_counter_;
    bool ai_paused_ = false;
    bool ai_inject_ = false;
    int ai_injects_ = 0;
    std::map<std::string, std::string> inject_abil_;
    bool run(std::int32_t player, const TimedOrder& t);

    CommandSender sender_;
    ActionRunner runner_;
    int nested_ = 0;
    std::uint64_t not_admitted_ = 0;
    std::uint64_t executed_ = 0;
    std::uint64_t refused_ = 0;
    std::uint64_t sent_ = 0;
};

}
