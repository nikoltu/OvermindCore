#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "omc/sim/damage_tap.hpp"
#include "omc/sim/death_reveal.hpp"
#include "omc/core/fixed.hpp"
#include "omc/sim/path_ahead.hpp"
#include "omc/sim/scan_sweep.hpp"
#include "omc/sim/spatial_grid.hpp"
#include "omc/sim/dead_footprint.hpp"
#include "omc/sim/types.hpp"

namespace omc::sim {

struct MoveScratch {
    std::vector<Fixed> sep_budget, sep_allowance, sep_x0, sep_y0;
    SpatialGrid sep_grid;
    std::vector<uint32_t> sep_all;
    std::vector<uint32_t> sep_cands, sep_ids;
    PathFinder::Kept path;
    PathsAhead ahead;
    long long nav_plans = 0, nav_plan_failures = 0;
    std::vector<Fixed> sep_ax, sep_ay;
    std::vector<Fixed> sep_in_x, sep_in_y;
    std::vector<std::uint8_t> sep_held;
    std::vector<uint32_t> sep_list;
    std::vector<Fixed> sep_px, sep_py, sep_pr;
    Fixed crowd_max_radius;
    int crowd_max_tick = -1;
    std::vector<uint32_t> dropoffs;
    int dropoffs_tick = -1;
    size_t dropoffs_n = 0;
};

struct HitEvent {
    std::uint32_t attacker = 0, target = 0;
    std::uint8_t slot = 0;
    Fixed x, y;
    Fixed amount;
    bool on_shields = false;
};

struct TapOrder {
    std::uint32_t id = 0;
    Order order;
};

struct TapDeath {
    std::uint32_t victim = 0, killer = 0;
    std::int32_t player = -1;
};

struct TapCreated {
    enum class By : std::uint8_t { Unknown, Spawner, Effect, Train };
    std::uint32_t creator = 0, unit = 0;
    By by = By::Unknown;
    EffectRef node = kNoEffect;
};

struct TapShot {
    std::uint32_t shooter = 0, holder = 0, target = 0;
};

struct TapCast {
    std::uint32_t id = 0, ability = 0, target = 0;
};

struct TapStage {
    std::uint32_t id = 0, ability = kNoAbility, target = kNoTarget;
    std::int32_t command = -1, stage = 0;
    std::string from = {}, to = {}, name = {};
};

struct LaunchEvent {
    std::uint32_t attacker = 0, target = 0;
    std::uint8_t slot = 0;
};

struct ResourceEmptyEvent {
    std::int32_t player = -1;
    std::uint32_t node = 0;
    Fixed x, y;
    bool is_gas = false;
};

struct SelectionHandoff {
    uint32_t from, to;
    bool groups;
    std::int32_t lost_by = -1;
};

struct DelayedPresentation {
    Fixed left;
    PresentationEvent e;
};

class EventLog {
public:
    std::vector<HitEvent> hit_log;
    bool event_tap = false;
    std::vector<TapOrder> tap_orders;
    std::vector<HitEvent> tap_hits;
    std::vector<TapDamage> tap_damages;
    std::vector<TapCast> tap_casts;
    std::vector<TapDeath> tap_deaths;
    std::vector<TapStage> tap_stages;
    bool shot_tap = false;
    std::vector<TapShot> tap_shots;
    std::vector<TapCreated> tap_creations;
    std::vector<ResourceEmptyEvent> resource_empty_log;
    std::vector<LaunchEvent> launch_log;
    bool presentation_log = false;
    std::vector<PresentationEvent> presentation_events;
    std::uint64_t presentation_seq = 0;
    std::vector<DelayedPresentation> presentation_delayed;
    std::vector<SelectionHandoff> selection_handoffs;
    bool track_creations = false;
    std::vector<uint32_t> created;
    bool track_landings = false;
    std::vector<uint32_t> landed;

    template <class T>
    static std::vector<T> take(std::vector<T>& list) {
        std::vector<T> out;
        out.swap(list);
        return out;
    }
    std::size_t tap_orders_of(uint32_t id) const {
        return std::size_t(std::count_if(tap_orders.begin(), tap_orders.end(), [id](const TapOrder& t) { return t.id == id; }));
    }
    void tap_cast(uint32_t id, uint32_t ability, uint32_t target) {
        if (event_tap && tap_casts.size() < 4096) tap_casts.push_back({id, ability, target});
    }
    void tap_death(uint32_t victim, uint32_t killer, int32_t player) {
        if (!event_tap || tap_deaths.size() >= 4096) return;
        tap_deaths.push_back({victim, killer, player});
    }
    void tap_created(uint32_t creator, uint32_t unit, TapCreated::By by, EffectRef node = kNoEffect) {
        if (event_tap && creator != kNoTarget && tap_creations.size() < 4096) tap_creations.push_back({creator, unit, by, node});
    }
};

enum UpgradeField : std::uint8_t {
    kFieldAreaRadius = 0,
    kFieldPeriodCount = 1,
    kFieldHealDrain = 2,
    kFieldHealRate = 3,
    kFieldOffsetX = 4,
    kFieldOffsetY = 5,
    kFieldOffsetCount = 6,
    kFieldAutocastRange = 7,
    kFieldDamage = 8,
    kFieldDamageBonus = 9,
    kFieldIncome = 10,
};

using UpgradeChange = std::function<void(const std::vector<std::string>& had, const std::vector<std::string>& left, Unit& u)>;
using CastVariantOf = std::function<int32_t(const Unit& caster, int32_t ability)>;

using EffectFieldFold = std::function<Fixed(int32_t, std::uint32_t, std::uint8_t, std::uint8_t, Fixed)>;

using OrderMorph = std::function<bool(uint32_t unit, const std::string& morph_abil)>;

using OrderAutocast = std::function<void(uint32_t unit, const std::string& abil, bool on)>;

struct TrainRow {
    std::string charge, cooldown;
    int32_t charge_start = 0, charge_max = 0, charge_use = 0;
    int charge_start_ticks = 0, charge_ticks = 0;
    int cooldown_start_ticks = 0, cooldown_ticks = 0;
    int32_t minerals = 0, gas = 0;
    EffectRef effect = kNoEffect;
    bool at_rally = false;
};

using TrainRowOf = std::function<TrainRow(uint32_t producer, const std::string& unit_id, bool install)>;

struct UnitCharge {
    std::uint32_t ability = 0;
    CastChargeSpec spec;
    bool per_unit = true;
};

struct Restock {
    uint32_t unit = kNoTarget;
    std::uint32_t ability = 0;
    Fixed timer, total;
    EffectRef effect = kNoEffect;
    int32_t minerals = 0, gas = 0;
    std::string charge{};
    int32_t charge_use = 0;
};

using RestockOrder = std::function<bool(uint32_t unit, const std::string& ability, bool automatic)>;

struct DeathUnload {
    bool authored = false;
    EffectRef effect = kNoEffect;
};

using DeathUnloadOf = std::function<DeathUnload(const std::string& transport_type)>;

using TrainGate = std::function<bool(uint32_t producer, const std::string& unit_id, bool at_site)>;

using RequirementGate = std::function<bool(int32_t player, const std::string& req_id)>;

using AddonBodyFactory = std::function<bool(const Unit& host, int32_t kind, Unit& body)>;

using UnitRefold = std::function<void(Unit& u)>;
using WeaponFit = std::function<bool(const std::vector<std::string>& applied, Unit& u, std::uint32_t active)>;

struct WorkerResearch {
    int32_t crew = 1;
    Fixed crew_rate{};
    Fixed repair_time{Fixed::from_int(1)};
    int32_t gas_bonus = 0;
};

using WorkerResearchOf = std::function<WorkerResearch(const Unit& u)>;

using AutocastFirst = std::function<bool(uint32_t unit)>;

using CastCooldownFold = std::function<Fixed(const Unit& caster, int32_t ability, Fixed base)>;

struct WorldRules {
    bool wall_corner = std::getenv("OMC_WALL_CORNER_OLD") == nullptr;
    bool wall_fit = std::getenv("OMC_WALL_FIT_RADIUS_OLD") == nullptr;
    bool wall_gap_slack = std::getenv("OMC_WALL_GAP_SLACK_OLD") == nullptr;
    bool wall_contour = std::getenv("OMC_WALL_CONTOUR_OLD") == nullptr;
    bool wall_fit_tol = std::getenv("OMC_WALL_FIT_TOL_OLD") == nullptr;
    int crowd_chain_wait = std::getenv("OMC_CROWD_CHAIN_OLD") == nullptr ? 4 : 0;
    bool defeat_rule_authored = false;
    bool larva_egg_morph = false;
    Fixed inject_release{};
    bool gas_arrive_old = std::getenv("OMC_GAS_ARRIVE_OLD") != nullptr;
    bool sep_respects_nav = false;
    bool pull_with_radius = false;
    bool acquire_skips_neutral = false;
    bool raise_evicts = false;
    bool exit_open_spot = false;
    bool spawn_open_spot = false;
    bool return_dock_footprint = false;
    bool gather_bounce = false;
    bool cargo_idle_without_dropoff = false;
    bool unstick_bodies = false;
    bool disc_slide = false;
    bool rest_push_collide = false;
    bool sep_push_rules = false;
    bool level_guard = false;
    bool closed_step_replan = false;
    bool path_lookahead = false;
    bool wall_minor_slide = false;
    bool gather_even = false;
    bool builder_orphan_cancel = false;
    AddonBodyFactory addon_body_factory;
    std::function<int32_t(const std::string&)> addon_kind_of;
    UnitRefold unit_refold;
    WeaponFit weapon_fit;
    std::unordered_map<std::string, std::vector<std::uint32_t>> weapon_switches;
    WorkerResearchOf worker_research;
    CastCooldownFold cast_cd_fold, cast_energy_fold;
    CastVariantOf cast_variant;
    UpgradeChange upgrade_change;
    AutocastFirst autocast_first;
    AutocastFirst autocast_holds;
    bool morph_keep_behaviors = false;
    bool weapon_executor = false;
    bool turret_aim = false;
    bool scan_phase = false;
    bool accelerating_movers = false;
    bool exact_build_progress = false;
    bool gather_dock_footprint = false;
    bool gas_worker_inside = false;
    bool gas_harvest_ordered = false;
    bool cargo_hidden = false;
    bool cliff_leap = false;
    bool morph_vital_fraction = false;
    bool path_nearest_fallback = false;
    bool stall_unreachable = false;
    bool stall_path_progress = false;
    bool stall_engaged_hold = false;
    bool smart_structure_contact = false;
    bool smart_lowered_open = false;
    bool smart_board = !std::getenv("OMC_SMART_BOARD_OLD");
    bool research_queue = false;
    bool research_dies_with_host = false;
    bool death_reveal_enabled = false;
    EffectFieldFold effect_fold;
    std::unordered_set<std::uint32_t> effect_fold_tags;
    bool building_burndown_enabled = false;
    bool flee_response_enabled = false;
    bool multi_hit_armor = false;
    bool target_priority = false;
    OrderMorph order_morph;
    OrderAutocast order_autocast;
    bool separation = false;
    bool fog_acquire = false;
    bool target_sort = false;
    bool attack_windup = false;
    bool projectile_travel = false;
    bool point_defense_enabled = false;
    bool reserve_supply = false;
    bool train_affordability = false;
    std::unordered_map<std::string, std::vector<std::string>> tech_reqs;
    std::unordered_set<std::string> techlab_gated;
    bool turn_limit = false;
    bool acceleration = false;
    TrainGate train_gate;
    TrainRowOf train_row;
    RestockOrder restock;
    std::vector<UnitCharge> unit_charges;
    DeathUnloadOf death_unload;
    BehaviorSwitches behavior_switches;
    CargoBehaviorOf cargo_behavior;
    RequirementGate requirement_gate;
    std::unordered_set<std::string> unit_disallowed;
    uint32_t cooldown_paused_mask = 0;
    uint32_t unharmed_mask = 0;
    uint32_t workers_last_mask = 0;
    uint32_t charge_paused_mask = 0;
    uint32_t restrictions_off_mask = 0;
    bool leash = false;
    Fixed leash_radius{}, leash_reset{};
    Fixed help_radius{}, help_period{};
    Fixed attack_reveal_time{};
    bool arc_movement = false;
    bool backswing = false;
    bool fwm = false;
};

struct PendingStrike {
    std::uint32_t attacker, target;
    Fixed dmg, bamt, ar, wait;
    std::uint32_t battr;
    std::uint8_t slot;
    int hits = 1;
};

struct PendingHit {
    std::uint32_t attacker, target;
    Fixed px, py;
    Fixed speed;
    Fixed dmg;
    std::uint32_t battr;
    Fixed bamt;
    Fixed life;
    Fixed ar{Fixed::from_int(1)};
    int hits = 1;
    std::uint8_t slot = 0;
    Fixed launch_x, launch_y;
    Fixed accel, vmax;
    int born = 0;
    Fixed pre;
};

struct TurretAim {
    std::uint32_t unit = kNoTarget;
    std::uint32_t target = kNoTarget;
    EffectRef complete = kNoEffect;
    EffectContext ctx;
    bool done = false;
    std::uint64_t seq = 0;
};

struct CombatState {
    std::uint8_t hit_kind = kDamageKindSpell;
    std::uint8_t firing_death = 0;
    std::int32_t damage_owner = -1;
    std::uint32_t reaches_shielded = kNoTarget;
    DamageSource damage_source;
    std::unordered_map<std::string, EffectRef> weapon_side_fx;
    std::vector<EffectRef> whole_weapon_trees;
    std::vector<std::vector<Fixed>> strike_tables;
    std::unordered_map<std::string, std::int16_t> strike_index;
    std::unordered_map<std::string, Fixed> weapon_delay;
    std::vector<PendingStrike> pending_strikes;
    std::vector<PendingHit> pending_hits;
    std::vector<PendingEffect> pending_effects;
    std::uint32_t next_missile_id = 0;
    std::vector<TurretAim> turret_aims;
    std::uint64_t turret_aim_seq = 0;
    EffectRef weapon_effect = kNoEffect;
    std::vector<KnockImpulse> knockbacks;
    std::vector<ForceFieldInstance> force_fields;
};

struct BehaviorUpgradeMod {
    Fixed move_speed_mult{Fixed::from_int(-1)};
    Fixed accel_mult{Fixed::from_int(-1)};
};

struct ChargePool {
    int32_t player = -1;
    std::string link;
    int32_t count = 0, max = 0;
    int next_tick = -1;
    bool cooldown = false;
    int use_ticks = 0;
    uint32_t unit = kNoTarget;
};

struct SpawnerType { int32_t proto; int32_t cap; Fixed period; int32_t hard_cap; };

struct PendingSpawn { int32_t proto; int32_t count; Fixed x, y; int32_t owner;
                      uint32_t parent = kNoTarget; bool injected = false;
                      Fixed range{};
                      uint32_t phase_link = kNoTarget; Fixed move_x{}, move_y{};
                      uint32_t gather_node = kNoTarget, depot = kNoTarget;
                      bool exact_point = false; EffectRef fx = kNoEffect; uint32_t fx_source = kNoTarget;
                      Fixed cast_x{}, cast_y{}; bool has_cast_point = false; EffectFrame frame0{}, frame1{};
                      Fixed delay{}; bool face_source = false; Fixed facing{};
                      uint32_t select_from = kNoTarget; bool select_groups = false;
                      uint32_t creator = kNoTarget; EffectRef node = kNoEffect; };

struct BehaviorFx {
    EffectRef ref;
    std::uint32_t holder, caster;
    int32_t origin;
    Fixed px{}, py{};
    bool has_point = false;
    std::uint32_t frame_tag = 0;
    bool holder_dead = false;
    EffectFrame f0{}, f1{};
    std::uint32_t marker = 0;
};

struct EffectState {
    std::vector<PersistentInstance> persistents;
    bool apply_persistent_now = false;
    int persist_step_depth = 0;
    std::vector<std::pair<PersistentInstance, bool>> persist_overflow;
    std::vector<HealerInstance> healers;
    std::vector<StatModInstance> stat_mods;
    std::vector<BehaviorFx> behavior_fx;
    std::unordered_map<std::string, std::vector<EffectRef>> innate_behaviors;
    std::map<std::uint32_t, EffectRef> carry_behaviors;
    std::map<std::pair<int32_t, std::uint32_t>, BehaviorUpgradeMod> behavior_upgrade_mods;
    std::uint32_t marker_seq = 0;
    std::vector<uint32_t> power_sources;
    std::vector<ChargePool> charge_pools;
    std::vector<CastChargeSpec> cast_charges;
    std::unordered_map<std::string, std::vector<uint32_t>> charge_index, cast_charge_index;
    std::vector<PendingSpawn> pending_spawns;
    std::vector<PendingSpawn> delayed_spawns;
    std::vector<std::vector<std::pair<Fixed, Fixed>>> spawn_offsets;
    std::unordered_map<std::string, SpawnerType> spawner_type_reg;
    std::unordered_map<std::string, std::pair<int32_t, int32_t>> attack_spawn_reg;
};

struct LostResearch {
    int32_t player = 0;
    std::string id;
    uint32_t producer = kNoTarget;
};

struct InterceptorArm {
    int32_t proto_idx = -1;
    int32_t count = 0;
    int32_t count_max = 0;
    Fixed leash;
    Fixed build_time;
    std::vector<Fixed> ext_angles{};
    int32_t queue_size = 0;
    int32_t minerals = 0;
    int32_t gas = 0;
    bool auto_build = false;
    bool auto_build_on = false;
    bool show_status = false;
    Fixed launch_range{};
    Fixed launch_scan{};
    std::vector<Fixed> launch_periods{};
    std::vector<Fixed> launch_periods_up{};
    std::string launch_up;
    int32_t launch_count = 0;
    std::vector<std::string> limit_ups{};
    std::vector<int32_t> limit_counts{};
};

struct Carrier {
    uint32_t carrier = kNoTarget;
    int32_t count = 0;
    int32_t count_max = 0;
    Fixed leash;
    Fixed build_time;
    Fixed build_timer;
    int32_t proto_idx = -1;
    std::vector<uint32_t> wing;
    int32_t queue_size = 0;
    int32_t queued = 0;
    int32_t minerals = 0;
    int32_t gas = 0;
    bool auto_build = false;
    bool show_status = false;
    bool refill_only = false;
    bool switched_from = false;
    int32_t switched_tick = -1;
    int32_t count_start = 0;
    std::vector<Fixed> ext_angles{};
    std::vector<Fixed> launch_periods{};
    std::vector<Fixed> launch_periods_up{};
    std::string launch_up;
    int32_t launch_count = 0;
    int32_t launch_idx = 0;
    Fixed launch_timer;
};

struct NovaArm {
    Fixed speed, radius, damage, shield_bonus, duration;
    Fixed cooldown;
};

struct Nova {
    Fixed x, y, tx, ty;
    Fixed speed, radius, damage, shield_bonus;
    Fixed remaining, duration;
    int32_t owner = -1;
    uint32_t caster = kNoTarget;
    bool active = false;
};

struct Pending {
    uint32_t producer;
    Unit proto;
    Fixed timer;
    Fixed total;
    bool has_pos = false;
    Fixed px{}, py{};
    int32_t count = 1;
    int32_t mineral_cost = 0, gas_cost = 0;
    uint32_t consumed_larva = kNoTarget;
    uint32_t rally_from = kNoTarget;
    uint32_t egg = kNoTarget;
    EffectRef effect = kNoEffect;
    bool at_rally = false;
    std::string charge{};
    int32_t charge_use = 0;
};

struct WorkerBuild {
    uint32_t builder;
    Fixed x, y;
    Unit proto;
    Fixed build_time;
    Fixed arrive;
    BuildVerb verb = BuildVerb::Committed;
    int32_t mineral_cost = 0, gas_cost = 0;
    std::vector<Order> before;
    bool forgotten = false;
};

struct PendingResearch {
    int32_t player = 0;
    std::string id;
    Fixed timer;
    Fixed total;
    uint32_t producer = kNoTarget;
    int32_t minerals = 0, gas = 0;
};

struct ProductionState {
    std::vector<Pending> pending;
    std::vector<Restock> restocks;
    std::vector<std::pair<uint32_t, uint32_t>> wreck_survivors;
    std::map<uint32_t, std::pair<uint32_t, int32_t>> carrier_killers;
    std::vector<WorkerBuild> worker_builds;
    std::vector<uint32_t> pending_addon_bodies;
    std::vector<int32_t> prod_rank, prod_done;
    std::unordered_map<uint32_t, Unit> morph_founder;
    std::unordered_map<uint32_t, Unit> morph_origin;
    std::unordered_map<int32_t, std::vector<std::string>> researched;
    std::set<std::uint32_t> written_tags;
    std::unordered_map<int32_t, std::vector<std::uint32_t>> researched_place;
    std::vector<PendingResearch> research_pending;
    std::vector<std::pair<int32_t, std::string>> research_done;
    std::vector<LostResearch> research_lost;
    std::deque<Carrier> carriers;
    std::unordered_map<std::string, InterceptorArm> interceptor_arm_reg;
    std::unordered_map<std::string, NovaArm> nova_launch_reg;
    std::vector<Nova> novas;
};

struct ScriptRevealer {
    int32_t player = -1;
    bool enabled = true;
    bool removed = false;
    int w = 0, h = 0;
    std::vector<std::uint8_t> cells;
};

struct Watchtower {
    uint32_t tower_id;
    Fixed capture_r2;
    int32_t owner = -1;
    bool same_cliff = false;
    bool skip_uncommandable = false;
};

struct Destructible {
    uint32_t id;
    std::vector<std::pair<int, int>> cells;
    bool cleared = false;
};

struct Conjoined {
    std::vector<uint32_t> members;
    bool collapsed = false;
    int32_t debris_proto = -1;
};

struct MapObjects {
    std::unordered_map<std::string, DeadFootprint> dead_footprints;
    std::vector<DeadPrint> dead_prints;
    std::vector<Watchtower> watchtowers;
    std::vector<Destructible> destructibles;
    std::vector<std::uint16_t> nav_claims;
    std::vector<Conjoined> conjoined;
    std::vector<ScriptRevealer> script_revealers;
    ScanSweep scan_sweep;
    DeathReveal death_reveal;
};

}
