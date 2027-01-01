#pragma once

#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "omc/app/morph_plan.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/production.hpp"
#include "omc/sim/build.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

struct CameraRig;
struct MatchContext;

struct OrderRules {
    struct RootWalk {
        std::string abil;
        sim::Fixed x, y;
    };
    struct DefenderApproach {
        sim::Fixed x, y, range;
        sim::Fixed ox, oy;
    };
    struct MorphAutocast {
        std::string abil;
        std::string requirement;
        std::vector<std::uint32_t> not_behaviors;
        bool automatic = false;
    };
    struct InnateLink {
        std::string id;
        std::vector<bool> on_creep;
    };
    struct GateTech {
        std::uint64_t epoch = 0;
        int player = -1;
        std::uint32_t caster = sim::kNoTarget;
        data::TechState st;
        std::vector<std::uint32_t> ammo;
        std::unordered_map<std::string, std::vector<InnateLink>> innate;
    };
    struct TrainEv {
        bool finish = false;
        std::uint32_t producer = 0;
        std::uint32_t egg = 0;
        std::string produced;
    };
    struct TrainTap : sim::TrainSink {
        std::vector<TrainEv>* out = nullptr;
        void on_train_finish(int, std::uint32_t p, std::uint32_t e, const std::string& u) override {
            if (out) out->push_back({true, p, e, u});
        }
        void on_train_cancel(int, std::uint32_t p, std::uint32_t e, const std::string& u) override {
            if (out) out->push_back({false, p, e, u});
        }
    };
    struct HumanBuildConfig {
        sim::Unit worker_proto;
        sim::Unit supply_proto;
        sim::Unit producer_proto;
        int worker_cost = 50;
        int supply_cost = 100;
        int producer_cost = 150;
        int producer_gas = 0;
        int army_cost = 50;
        sim::Fixed worker_build_time = sim::Fixed::from_int(12);
        sim::Fixed supply_build_time = sim::Fixed::from_int(21);
        sim::Fixed producer_build_time = sim::Fixed::from_int(46);
    };
    struct QueuedBuild {
        std::uint32_t worker;
        sim::Fixed x, y;
        sim::Unit proto;
        int cost;
        int gas;
        sim::Fixed time;
        bool is_producer;
    };
    struct Saved {
        std::unordered_map<std::uint32_t, std::string> morph_abil;
        std::unordered_map<std::uint32_t, std::pair<std::int32_t, std::int32_t>> morph_paid;
        std::map<std::uint32_t, RootWalk> root_walks;
        std::map<std::uint32_t, DefenderApproach> defender_approach;
        std::unordered_map<std::uint32_t, bool> autocast_was_morphing;
        std::unordered_map<std::string, bool> autocast_off;
        std::vector<char> build_seen;
        bool build_baselined = false;
    };

    Saved kept;
    std::int32_t morph_as_player = -1;
    std::unordered_map<std::string, std::vector<MorphAutocast>> autocast_cache;
    std::unordered_map<std::string, double> auto_build_time;
    std::vector<QueuedBuild> build_queue;
    HumanBuildConfig build;
    sim::BuildVerb build_verb = sim::BuildVerb::Committed;
    std::uint32_t producer = sim::kNoTarget;
    bool producer_pending = false;
    data::Production production;
    TrainTap train_tap;
    std::vector<TrainEv> train_events;
    GateTech gate_tech;
    mutable std::unordered_map<std::uint32_t, std::string> behavior_tags;

    bool train_gate_strict = false;
    bool hall_needs_builder = false;
    bool group_self_cast = false;
    bool best_unit_pick = false;
    bool morph_upgrade_fold = false;
    bool morph_lock_order = false;
    bool morph_swap_at_data = false;
    bool morph_start_delay = morph_start_delay_default();
    bool morph_behaviors_sim = std::getenv("OMC_MORPH_BEHAVIOR_SIM_OLD") == nullptr;
    bool upgrade_on_create = false;
    bool abil_upgrade_fold = false;
    bool defender_range = false;
    bool timed_burrow = false;
    bool timed_depot = std::getenv("OMC_DEPOT_MORPH_INSTANT_OLD") == nullptr;

    static std::int32_t addon_kind_of(const data::Catalog& cat, const std::string& unit_id);
    const std::string& behavior_id_of_tag(const MatchContext& ctx, std::uint32_t tag) const;
    data::TechState tech_state_of(const MatchContext& ctx, int player, std::uint32_t producer = sim::kNoTarget) const;
    const data::TechState& gate_tech_state(const MatchContext& ctx, std::uint64_t epoch, std::uint32_t caster);
    static std::vector<InnateLink> innate_links(const MatchContext& ctx, const std::string& unit_id);
    void add_producer_tech(const MatchContext& ctx, data::TechState& st, std::uint32_t producer,
                           GateTech* gate = nullptr) const;
    void find_producer(const MatchContext& ctx, std::uint32_t depot);
    std::string card_unit_id(const MatchContext& ctx, const sim::Unit& u) const;
    std::string cocoon_unit(const MatchContext& ctx, const sim::Unit& u) const;
    std::string train_ability_listed(const MatchContext& ctx, std::uint32_t producer, const std::string& unit_id,
                                     bool at_site) const;
    sim::BuildVerb build_verb_for(const MatchContext& ctx, std::uint32_t builder) const;
    static bool ability_off(const MatchContext& ctx, std::uint32_t id, const std::string& ability);
    static bool unpowered_offer_blocked(const MatchContext& ctx, std::uint32_t id, const std::string& ability);
    static double folded_train_time(const MatchContext& ctx, std::int32_t player, const std::string& ability, const std::string& command,
                                    double base);
    static sim::Unit research_body(const MatchContext& ctx, const std::string& unit_id, std::int32_t player);
    static std::string land_addon_unit(const MatchContext& ctx, std::uint32_t id);
    static bool land_site(const MatchContext& ctx, const CameraRig& camera, std::uint32_t id, sim::Fixed& x,
                          sim::Fixed& y);
    static bool root_site(const MatchContext& ctx, const CameraRig& camera, std::int32_t player, const std::string& abil, std::uint32_t id,
                          sim::Fixed& x, sim::Fixed& y);

    sim::Fixed player_energy_cost(const MatchContext& ctx, std::int32_t player, const std::string& abil) const;
    sim::Fixed unit_energy_cost(const MatchContext& ctx, const sim::Unit& unit, const std::string& abil) const;
    double player_abil_field(const MatchContext& ctx, std::int32_t player, const std::string& abil,
                             const std::string& field, double base) const;
    std::optional<data::Catalog::MorphSpec> player_morph_spec(const MatchContext& ctx, std::int32_t player,
                                                              const std::string& abil) const;
    static bool morph_start_blocked(const MatchContext& ctx, std::uint32_t id, const std::string& morph_abil);
    static bool effect_cancel_live(const MatchContext& ctx, std::uint32_t id);
    bool morph_blocks_queue(const MatchContext& ctx, std::uint32_t id) const;
    static int load_all_into(const MatchContext& ctx, std::uint32_t tid, double radius, std::int32_t player,
                             bool trigger, bool queued);
    std::string cocoon_of(const MatchContext& ctx, const sim::Unit& u) const;
    static void burrow_last_target(const MatchContext& ctx, std::uint32_t id, bool down, const std::string& abil);
    bool start_burrow(const MatchContext& ctx, std::uint32_t id, bool down);
    bool start_depot(const MatchContext& ctx, std::uint32_t id, bool down);
    bool start_morph(const MatchContext& ctx, std::uint32_t caster, const std::string& morph_abil);
    bool morph_command_allowed(const MatchContext& ctx, std::uint32_t body, const std::string& morph_abil) const;
    void start_automatic_builds(const MatchContext& ctx);
    int run_morph_autocast(const MatchContext& ctx);
    bool next_ready_approach(const MatchContext& ctx, std::uint32_t& id, DefenderApproach& ready);
    bool next_ready_walk(const MatchContext& ctx, std::uint32_t& id, RootWalk& ready);
};

}
