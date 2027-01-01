#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "omc/ai/melee_ai.hpp"
#include "omc/app/cast_policy.hpp"
#include "omc/app/match_rules.hpp"
#include "omc/app/melee.hpp"
#include "omc/app/melee_research.hpp"
#include "omc/rules/player_catalog.hpp"
#include "omc/session/replay.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::sim {
class World;
}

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
    friend struct MatchBytes;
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
    const std::vector<std::unique_ptr<ai::MeleeAI>>& ais() const { return ais_; }
    std::unique_ptr<MeleeResearchDriver>& research() { return research_; }
    std::unique_ptr<CastPolicy>& cast_policy() { return cast_policy_; }
    std::vector<AiResearchPlan>& ai_research() { return ai_research_; }
    const data::Catalog*& catalog() { return cat_; }
    PlayerCatalogs& player_catalogs() { return player_catalogs_; }
    bool& replay_drive() { return replay_drive_; }
    bool& upgrade_fold_new() { return upgrade_fold_new_; }
    bool& ai_paused() { return ai_paused_; }
    bool& ai_inject() { return ai_inject_; }
    int& ai_injects() { return ai_injects_; }
    std::size_t& autocast_primed() { return autocast_primed_; }

    using CommandSender = std::function<void(const TimedOrder&)>;
    using ActionRunner = std::function<bool(std::int32_t, const ClientAction&)>;
    static bool command_bus_old();
    static bool action_bus_old();
    static bool executor_check_old();
    void set_command_sender(CommandSender s) { sender_ = std::move(s); }
    void set_action_runner(ActionRunner r) { runner_ = std::move(r); }
    enum class Localized : std::uint8_t { Refuse, Run, Done };
    using Localizer = std::function<Localized(std::int32_t, TimedOrder&)>;
    static bool net_price_old();
    void set_localizer(Localizer l) { localizer_ = std::move(l); }
    void set_tick_watcher(std::function<void()> f) { watcher_ = std::move(f); }
    using ReplayFeed = std::function<void(ReplayPhase)>;
    void set_recorder(LogRecorder* r) { recorder_ = r; }
    LogRecorder* recorder() const { return replay_drive_ ? nullptr : recorder_; }
    void set_replay_feed(ReplayFeed f) { feed_ = std::move(f); }
    bool command(std::int32_t player, TimedOrder t);
    bool execute(std::int32_t player, TimedOrder t);
    bool owned(std::int32_t player, const TimedOrder& t) const;
    bool admitted(const TimedOrder& t) const;
    const PlayerRules& player_rules() const { return player_rules_; }
    bool controls(std::int32_t player, std::uint32_t unit) const;
    bool leave(std::int32_t player);
    bool share_control(std::int32_t player, std::int32_t with, bool on);
    std::int32_t issuer(std::int32_t acting) const { return issuer_ >= 0 ? issuer_ : acting; }
    std::uint64_t state_hash() const { return player_rules_.mix_into(world_, world_.state_hash()); }
    bool state_matches(std::uint64_t recorded) const {
        return recorded == state_hash() || recorded == world_.state_hash();
    }
    bool is_human(std::int32_t player) const;
    bool autocasts(std::int32_t player) const;
    std::vector<int> humans() const;
    bool executing() const { return nested_ > 0; }
    std::uint64_t commands_executed() const { return executed_; }
    std::uint64_t commands_refused() const { return refused_; }
    std::uint64_t commands_sent() const { return sent_; }
    std::uint64_t commands_not_admitted() const { return not_admitted_; }

    struct Kept {
        PlayerRules rules;
        std::vector<std::size_t> slot_primed;
        std::vector<int> own_counter;
        std::size_t autocast_primed = 0;
        int tick_counter = 0;
        bool grants_done = false, rally_done = false;
    };
    Kept keep() const {
        return {player_rules_, slot_primed_, ai_own_counter_, autocast_primed_, tick_counter_, start_grants_done_, start_rally_done_};
    }
    void restore(const Kept& k) {
        player_rules_ = k.rules;
        slot_primed_ = k.slot_primed;
        ai_own_counter_ = k.own_counter;
        autocast_primed_ = k.autocast_primed;
        tick_counter_ = k.tick_counter;
        start_grants_done_ = k.grants_done;
        start_rally_done_ = k.rally_done;
    }

private:
    MatchConfig cfg_;
    sim::World world_;
    std::vector<std::unique_ptr<ai::MeleeAI>> ais_;
    std::unique_ptr<MeleeResearchDriver> research_;
    std::vector<AiResearchPlan> ai_research_;
    std::unique_ptr<CastPolicy> cast_policy_;
    std::size_t autocast_primed_ = 0;
    std::vector<std::size_t> slot_primed_;
    std::vector<std::size_t> others_primed_;
    const data::Catalog* cat_ = nullptr;
    PlayerCatalogs player_catalogs_;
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
    std::int32_t command_owner(std::int32_t player, const TimedOrder& t) const;
    bool run_rule(std::int32_t player, const ClientAction& a);
    bool run_as_owners(std::int32_t player, const ClientAction& a);
    void feed(ReplayPhase phase);
    void record_ai_writes(int player, const std::function<void()>& body);

    CommandSender sender_;
    ActionRunner runner_;
    Localizer localizer_;
    LogRecorder* recorder_ = nullptr;
    ReplayFeed feed_;
    std::function<void()> watcher_;
    int nested_ = 0;
    PlayerRules player_rules_;
    std::int32_t issuer_ = -1;
    std::uint64_t not_admitted_ = 0;
    std::uint64_t executed_ = 0;
    std::uint64_t refused_ = 0;
    std::uint64_t sent_ = 0;
};

}
