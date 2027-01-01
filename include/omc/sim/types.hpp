#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "omc/core/fixed.hpp"
#include "omc/sim/cmd_error.hpp"
#include "omc/sim/effect_context.hpp"
#include "omc/sim/effect_extras.hpp"
#include "omc/sim/nav.hpp"
#include "omc/sim/unit_parts.hpp"
#include "omc/sim/unit_script_state.hpp"

namespace omc::sim {

constexpr uint32_t kNoAbility = 0xFFFFFFFF;

enum class OrderType {
    Idle,
    Move,
    AttackMove,
    Attack,
    HoldPosition,
    Gather,
    Cast,
    Patrol,
    Unload,
    Load,
    Repair,
    Deferred,
};

enum class BuildVerb : uint8_t { Committed, Warp, Morph };

enum class EffectKind {
    Damage,
    Heal,
    Buff,
    ModifyEnergy,
    DrainEnergy,
    ApplyBehavior,
    Teleport,
    CreatePersistent,
    CreateUnit,
    Morph,
    RemoveBehavior,
    Set,
    EnumArea,
    Switch,
    IssueOrder,
    CreateHealer,
    WeaponDamage,
    Reveal,
    Force,
    PhaseShift,
    Inject,
    ModifyVitals,
    DestroyPersistent,
    CancelOrder,
    TransferBehavior,
    UseCalldown,
    WeaponCooldown,
    LaunchMissile,
    RedirectPassengers,
    EnumTransport,
    ModifyPlayer,
    RandomPointInCircle,
    ModifyTurret,
    AddTrackedUnit,
    EnumMagazine,
    ReleaseMagazine,
    ModifyUnitFlags,
};

inline constexpr std::uint16_t kCastBehaviorKind = 0xCA5;
inline constexpr std::uint16_t kCastBehaviorKindControl = 0xCA7;

using EffectRef = int32_t;
inline constexpr EffectRef kNoEffect = -1;
inline constexpr std::int16_t kIssueOrderStop = 100;
inline constexpr std::uint8_t kTargetSortDefault = 0;
inline constexpr std::uint8_t kTargetSortLifeFractionLow = 1;

inline constexpr std::uint8_t kAcquireSortDefault = 0;
inline constexpr std::uint8_t kAcquireSortByAngle = 1;
inline constexpr std::uint8_t kAcquireSortByDistanceFromTarget = 2;

inline constexpr std::uint32_t kFilterShielded = 1u << 8;
inline constexpr std::uint8_t kDamageKindSpell = 1, kDamageKindMelee = 2, kDamageKindRanged = 4, kDamageKindSplash = 8;
inline constexpr std::uint8_t kExcludeTarget = 1, kExcludeSource = 2, kExcludeCaster = 4;
inline int race_code_of(const std::string& race) {
    if (race == "Terr") return 0;
    if (race == "Prot") return 1;
    if (race == "Zerg") return 2;
    if (race == "Neut") return 3;
    return -1;
}
struct AbilityDef {
    EffectKind kind = EffectKind::Damage;
    Fixed amount;
    Fixed duration;
    Fixed range;
    Fixed place_radius{};
    bool reveal_detect = false;
    Fixed energy_fraction{};
    Fixed energy_change{}, energy_change_frac{};
    Fixed move_speed_mult = Fixed::from_int(1);
    Fixed attack_speed_mult = Fixed::from_int(1);
    bool beh_root = false;
    bool beh_stun = false;
    bool beh_suppress_attack = false;
    bool beh_invulnerable = false;
    bool beh_uncommandable = false, beh_untargetable = false;
    bool beh_suppress_cloak = false, beh_benign = false, beh_passive = false, beh_summoned = false, beh_stasis = false;
    bool beh_disable_abils = false;
    bool beh_disable_production = false, beh_disable_spawner = false;
    bool beh_disable_research = false;
    bool beh_disable_morph = false, beh_disable_transport = false;
    std::vector<std::uint32_t> beh_disabled_abils{};
    Fixed beh_weapon_range{};
    Fixed beh_speed_cap{Fixed::from_int(-1)};
    std::vector<std::uint32_t> beh_disabled_weapons{};
    Fixed beh_decel_mult{Fixed::from_int(1)};
    Fixed beh_accel_mult{Fixed::from_int(1)};
    Fixed beh_speed_bonus{}, beh_accel_bonus{}, beh_decel_bonus{};
    std::uint32_t beh_wpn_bonus_attr = 0;
    Fixed beh_wpn_bonus_amount{};
    bool beh_suppress_collision = false;
    bool beh_suppress_passenger = false;
    Fixed beh_life_armor{}, beh_shield_armor{};
    bool beh_lift = false;
    Fixed lift_height{}, lift_up{}, lift_down{};
    bool fx_hold = false;
    bool beh_control_transfer = false;
    Fixed beh_dmg_per_tick{};
    Fixed beh_rate_mult{Fixed::from_int(1)};
    Fixed beh_dmg_period{};
    Fixed radius{};
    Fixed period{};
    int32_t period_count = 0;
    std::uint8_t persist_affiliation = 0;
    bool persist_excludes_structure = false;
    std::uint8_t persist_rocks = 0;
    int32_t spawn_proto = -1;
    int32_t spawn_count = 0;
    int32_t inject_stack_max = 0;
    Fixed inject_stack_delay{};
    Fixed spawn_range{};
    bool spawn_snap_resource = false;
    Fixed spawn_delay{};
    bool spawn_snap_unit_only = false;
    bool spawn_neutral = false;
    bool spawn_blocks_ground = false;
    std::uint32_t spawn_unit_tag = 0;
    std::uint32_t fx_tag = 0;
    std::vector<std::pair<std::uint32_t, Fixed>> fx_spawn_tags{};
    int32_t mineral_cost = 0, gas_cost = 0;
    Fixed morph_heal_life_frac{}, morph_heal_shield_frac{};
    std::uint32_t behavior_tag = 0;
    std::uint32_t phase_cancel_tag = 0;
    EffectRef root = kNoEffect;
    Fixed prep_time{};
    Fixed cast_intro{}, cast_outro{}, cast_finish{};
    Fixed face_arc{Fixed::from_int(-1)};
    bool transient = false;
    bool transient_preferred = false;
    bool defer_cooldown = false;
    Fixed range_slop{Fixed::from_int(1)};
    std::uint8_t uninterruptible = 0;
    EffectRef cancel_effect_prep = kNoEffect;
    Fixed cooldown{};
    std::uint32_t abil_tag = 0, cooldown_tag = 0;
    std::uint32_t redirect_tag = 0;
    std::uint8_t redirect_order = 0xFF;
    Fixed passenger_life_cost{};
    bool beh_no_life_regen = false, beh_no_shield_regen = false, beh_no_energy_regen = false;
};

enum : std::uint8_t {
    kAffilSelf = 1,
    kAffilPlayer = 2,
    kAffilAlly = 4,
    kAffilEnemy = 8,
    kAffilNeutral = 16,
};
inline constexpr std::uint8_t kAffilNotOwn = kAffilAlly | kAffilEnemy | kAffilNeutral;
inline constexpr std::uint8_t kAffilAll = kAffilSelf | kAffilPlayer | kAffilNotOwn;

struct VitalGate {
    enum Which { Life, Energy, Shields } vital = Life;
    enum Cmp { LT, LE, GT, GE, EQ, NE } cmp = LT;
    Fixed value;
    bool fraction = false, on_caster = false;
};

struct ValidatorOp {
    enum Kind : std::uint8_t { And, Or, Vital, Filters, UnitType, NoBehavior, OrderQueue, CompareRange, BehaviorCount, PlayerRequirement,
                               Compare, Mover, ConstFalse, Pathable, EnumArea, OrderCount, BehaviorState, CliffLevel,
                               LocVision, LocPlacement, LocType, LocPower, Speed, OrderTargetRange, WeaponFiring,
                               InWeaponRange, UnitTracked, NoMarker } kind = And;
    bool on_source = false;
    Fixed area_radius;
    std::int32_t area_count = 1;
    std::uint8_t area_cmp = 5;
    bool area_extend = false, loc_source = false, exc_worker = false, exc_constructing = false;
    bool negate = false;
    bool on_caster = false;
    std::vector<std::uint16_t> kids;
    VitalGate vital;
    std::uint32_t req_attr = 0, exc_attr = 0;
    std::uint8_t req_plane = 0, exc_plane = 0;
    std::uint8_t exc_rel = 0;
    bool exc_invulnerable = false;
    std::string unit_type;
    std::uint32_t behavior = 0;
    std::uint16_t order_mask = 0;
    bool find = true;
    std::uint8_t cmp = 0;
    Fixed range;
    bool loc_a_target = false, loc_b_target = false;
    std::string requirement;
    std::int32_t count_value = 0;
    std::uint8_t field = 0;
    Fixed value;
    std::uint32_t abil_tag = 0;
    bool want_fly = false;
    std::uint32_t frame_tag = 0;
    bool exc_dead = false, exc_stunned = false, exc_hidden = false, exc_warping = false;
    bool req_cloaked = false, req_buried = false, req_visible = false, req_constructing = false;
    bool conjoined = false;
    std::uint8_t loc_which = 0, other_which = 0xFF;
    bool player_target = false;
    std::uint8_t order_target_which = 0;
    std::uint16_t point_kid = 0xFFFF, unit_kid = 0xFFFF;
    bool marker_count = false;
    std::uint32_t marker_link = 0;
    std::int8_t owner_need = -1;
};

enum class HealVital : uint8_t { Life, Shields };

struct EffectNode : EffectExtras {
    EffectKind kind = EffectKind::Damage;
    Fixed amount, duration, energy_fraction, radius, period;
    Fixed heal_drain_factor;
    HealVital heal_vital = HealVital::Life;
    Fixed shield_bonus;
    Fixed armor_reduction{Fixed::from_int(1)};
    std::uint8_t damage_kind = kDamageKindSpell;
    bool damage_hidden = false;
    Fixed move_speed_mult{Fixed::from_int(1)}, attack_speed_mult{Fixed::from_int(1)};
    bool beh_root = false, beh_stun = false;
    bool beh_suppress_attack = false, beh_invulnerable = false;
    bool beh_uncommandable = false, beh_untargetable = false;
    bool beh_suppress_cloak = false, beh_benign = false, beh_passive = false, beh_summoned = false, beh_stasis = false;
    bool beh_reveal = false;
    bool beh_no_draw = false;
    bool reveal_detect = false, reveal_follow = false;
    bool beh_disable_abils = false;
    bool beh_disable_production = false, beh_disable_spawner = false;
    bool beh_disable_research = false;
    bool beh_disable_morph = false, beh_disable_transport = false;
    std::vector<std::uint32_t> beh_disabled_abils;
    Fixed beh_weapon_range;
    std::uint32_t redirect_tag = 0;
    std::uint8_t redirect_order = 0xFF;
    Fixed beh_speed_cap{Fixed::from_int(-1)};
    std::vector<std::uint32_t> beh_disabled_weapons;
    Fixed beh_decel_mult{Fixed::from_int(1)};
    Fixed beh_accel_mult{Fixed::from_int(1)};
    Fixed beh_speed_bonus{}, beh_accel_bonus{}, beh_decel_bonus{};
    std::uint32_t beh_wpn_bonus_attr = 0;
    Fixed beh_wpn_bonus_amount{};
    bool beh_suppress_collision = false;
    bool beh_suppress_passenger = false;
    Fixed beh_life_armor{}, beh_shield_armor{};
    std::int32_t beh_max_stack = 1, beh_apply_count = 1;
    std::int32_t beh_max_stack_caster = 0;
    bool beh_refresh_stack = false;
    bool beh_lift = false;
    Fixed lift_height{}, lift_up{}, lift_down{};
    bool fx_hold = false;
    bool beh_control_transfer = false;
    Fixed beh_dmg_per_tick, beh_dmg_period;
    Fixed beh_rate_mult{Fixed::from_int(1)};
    Fixed beh_resp_amount{};
    Fixed beh_resp_fraction{Fixed::from_int(1)};
    std::uint8_t beh_resp_kinds = 15;
    Fixed beh_resp_min{}, beh_resp_clamp_min{}, beh_resp_clamp_max{};
    bool persist_allies = false;
    std::uint8_t persist_affiliation = 0;
    bool persist_excludes_structure = false;
    std::uint8_t persist_rocks = 0;
    bool persist_follow_source = false;
    bool persist_channeled = false, persist_of_weapon = false, weapon_hold = false, reaches_shielded = false;
    Fixed persist_initial_delay{};
    Fixed area_ring_r[3] = {Fixed(), Fixed(), Fixed()};
    Fixed area_ring_frac[3] = {Fixed(), Fixed(), Fixed()};
    std::uint8_t area_ring_count = 0;
    std::uint8_t area_affiliation = 0;
    bool area_same_cliff = false;
    std::int32_t track_max = 0;
    bool track_replace_oldest = false;
    bool mag_on_caster = false;
    bool damage_kill = false;
    std::uint8_t death_code = 0;
    std::string calldown_unit;
    std::int32_t calldown_count = 1;
    std::string wpn_cd_weapon;
    Fixed wpn_cd_fraction = Fixed::from_int(1);
    int32_t period_count = 0, spawn_proto = -1, spawn_count = 0;
    int32_t inject_stack_max = 0;
    Fixed inject_stack_delay{};
    Fixed spawn_range{};
    bool spawn_snap_resource = false;
    Fixed spawn_delay{};
    bool spawn_snap_unit_only = false;
    bool spawn_neutral = false;
    bool spawn_blocks_ground = false;
    std::uint32_t spawn_unit_tag = 0;
    int32_t mineral_cost = 0, gas_cost = 0;
    Fixed morph_heal_life_frac, morph_heal_shield_frac;
    std::uint32_t wpn_bonus_attr = 0;
    Fixed wpn_bonus_amount;
    std::uint32_t behavior_tag = 0;
    bool beh_on_caster = false;
    std::uint32_t phase_cancel_tag = 0;
    std::int32_t remove_count = 0;
    std::uint32_t persist_src = 0, destroy_src = 0;
    std::int32_t destroy_count = 0;
    bool destroy_at_source = false, destroy_own_only = false;
    std::uint8_t cancel_kind = 0;
    bool issue_queued = false;
    bool issue_preempt = false;
    bool cancel_active = true, cancel_queued = false;
    bool transfer_from_caster = false, transfer_to_caster = false, transfer_copy = false;
    std::uint32_t transfer_from_frame = 0;
    std::uint32_t frame_tag = 0;
    bool frame_saved = false;
    EffectRef issue_effect = kNoEffect;
    std::uint32_t issue_frame = 0;
    Fixed issue_range;
    std::uint32_t ctx_frame = 0;
    bool ctx_frame_caster = false;
    std::string issue_morph{};
    std::string issue_autocast{};
    bool issue_autocast_on = false;
    bool issue_on_source = false;
    Fixed missile_flight{};
    int32_t res_minerals = 0, res_gas = 0;
    Fixed circle_radius{};
    bool circle_edge = false;
    EffectRef missile_interrupt = kNoEffect;
    EffectRef missile_launch = kNoEffect;
    EffectRef missile_launch_fx = kNoEffect;
    bool missile_carry_source = false;
    bool issue_keep_target = false;
    bool issue_frame_point = false;
    bool area_at_holder = false;
    bool beh_self_caster = false;
    bool beh_update_disabled = false;
    bool beh_no_detect = false;
    Fixed beh_ranged_range;
    std::vector<ValidatorOp> beh_disable_ops;
    std::vector<std::uint16_t> beh_disable_roots;
    Fixed vit_life, vit_life_frac, vit_shields, vit_shields_frac, vit_energy, vit_energy_frac;
    std::uint32_t cd_abil_tag = 0;
    std::uint8_t cd_op = 0;
    Fixed cd_time;
    Fixed missile_speed;
    Fixed missile_accel{};
    Fixed missile_launch_z, missile_impact_z;
    std::uint8_t missile_launch_loc = 0, missile_impact_loc = 2;
    Fixed persist_expire_delay;
    std::vector<EffectRef> children;
    EffectRef initial = kNoEffect, periodic = kNoEffect, expire = kNoEffect, impact = kNoEffect;
    EffectRef resp_handled = kNoEffect;
    EffectRef death_resp = kNoEffect;
    EffectRef refresh = kNoEffect;
    std::uint16_t death_resp_off = 0;
    bool beh_off_constructing = false;
    bool beh_innate_full = false;
    bool beh_checks_lost = false;
    bool beh_cloak = false;
    std::vector<std::uint16_t> periodic_validator_roots;
    bool beh_permanent = false;
    std::vector<ValidatorOp> beh_remove_ops;
    std::vector<std::uint16_t> beh_remove_roots;
    EffectRef final_effect = kNoEffect;
    std::uint8_t search_affiliation = kAffilNotOwn;
    std::int32_t search_max_count = 0;
    bool search_exclude_structure = false;
    bool search_exclude_target = false;
    std::vector<VitalGate> gates;
    std::vector<ValidatorOp> validators;
    std::vector<std::uint16_t> validator_roots;
    struct SearchSort {
        std::uint8_t kind = 0;
        bool descending = false;
        std::uint16_t root = 0;
    };
    std::vector<SearchSort> search_sorts;
    std::vector<ValidatorOp> sort_ops;
    std::vector<ValidatorOp> switch_ops;
    std::vector<std::uint16_t> switch_case_roots;
    std::int16_t issue_order = -1;
    bool teleport_to_source = false;
    bool teleport_to_cast_point = false;
    Fixed teleport_range{};
    Fixed teleport_place_range{};
    bool teleport_clear_orders = false;
    Fixed teleport_delay{};
    Fixed dmg_frac_cur_life, dmg_frac_cur_shields, dmg_frac_cur_energy;
    bool area_at_source = false;
    bool kill_source = false;
    std::uint32_t search_req_attr = 0, search_exc_attr = 0;
    std::uint8_t search_req_plane = 0, search_exc_plane = 0;
    std::uint8_t search_visible = 0;
    bool persist_follow_target = false;
    Fixed salvage_mineral_frac, salvage_gas_frac;
    Fixed beh_food, beh_life_max;
    bool spawn_exact = false;
    Fixed spawn_off_x{}, spawn_off_y{};
    bool missile_never_instant = false;
    bool missile_drop = false;
    std::uint32_t missile_tag = 0;
    std::uint32_t fx_tag = 0;
    std::uint32_t fx_beh_tag = 0;
    std::vector<std::pair<std::uint32_t, Fixed>> fx_spawn_tags{};
    bool beh_no_life_regen = false, beh_no_shield_regen = false, beh_no_energy_regen = false;
    Fixed beh_scan_bonus{};
    bool beh_resp_fatal = false;
    std::int32_t beh_resp_chance = kAlways, beh_queue_count = 0, beh_queue_size = 0;
    bool turret_clear = false;
    bool persist_wait_first = false;
    bool persist_caster_point = false;
    Fixed missile_start_speed{};
    Fixed missile_pre{};
    std::vector<EffectRef> periodic_seq{};
    std::vector<Fixed> period_seq{};
    std::vector<std::pair<Fixed, Fixed>> persist_offsets{};
    std::vector<std::uint32_t> search_include_frames{};
    bool spawn_transient = false;
    bool adds_marker = false;
    std::int32_t marker_ticks = 0;
    std::uint32_t marker_link = 0;
    bool marks_ticks = false;
    bool dmg_weapon_amount = false;
    std::uint8_t mod_owner = 0;
    bool mod_mimic = false;
    std::int32_t copy_orders = 0;
    bool spawn_owner_target = false;
    bool spawn_face_source = false;
    bool spawn_select_caster = false, spawn_select_groups = false;
    bool kill_holder = false;
    Fixed radius_bonus{};
    bool persist_marks = false;
};

struct CastCost {
    Fixed energy{}, life{}, cooldown{};
    int32_t charge = -1;
    int32_t charge_use = 0;
    bool wait = false;
};

struct CastChargeSpec {
    std::string link;
    int32_t start = 0, max = 0;
    int start_ticks = 0, use_ticks = 0;
};

constexpr uint32_t kHashSectionHeader = 1;
constexpr uint32_t kHashSectionEffects = 2;
constexpr uint32_t kHashSectionScript = 3;
constexpr uint32_t kHashSectionCarriers = 4;
constexpr uint32_t kHashSectionResearch = 5;
constexpr uint32_t kHashSectionUnit = 6;
constexpr uint32_t kHashSectionPlayers = 7;
constexpr uint32_t kHashSectionProduction = 8;
constexpr uint32_t kHashSectionPersistents = 9;
constexpr uint32_t kHashSectionShots = 10;
constexpr uint32_t kHashSectionPendingWork = 11;
constexpr uint32_t kHashSectionCreep = 12;

struct HashMark {
    uint32_t section = 0;
    uint32_t unit = 0;
    uint64_t hash = 0;
};

struct Chase {
    uint32_t target = kNoTarget, shunned = kNoTarget;
    Fixed from_x{}, from_y{}, seen_x{}, seen_y{};
    int32_t since = 0, until = 0;
    bool walled = false;
};

struct Order {
    OrderType type = OrderType::Idle;
    Fixed tx{}, ty{};
    uint32_t target = kNoTarget;
    uint32_t ability = kNoAbility;
    Fixed px{}, py{};
    bool exact_arrival = false;
    bool on_point = false;
    bool lone = false;
    bool contact = false;
    bool walk_in = false;
    bool evict = false;
    bool pay_due = false;
    bool approach_braked = false, insists = false, called = false;
    CastCost pay{};
    std::uint8_t phase = 0;
    Fixed phase_left{};
};

struct BehaviorInstance : BehaviorExtras {
    uint16_t kind = 0;
    uint32_t src = 0;
    uint32_t present_src = 0;
    uint32_t caster = 0xFFFFFFFFu;
    Fixed timer;
    int born = -1;
    int stamped = -1;
    bool permanent = false;
    Fixed speed_mult = Fixed::from_int(1);
    Fixed atk_speed_mult = Fixed::from_int(1);
    bool root = false;
    bool stun = false;
    bool suppress_attack = false;
    bool invulnerable = false;
    bool uncommandable = false;
    bool untargetable = false;
    bool suppress_cloak = false, benign = false, passive = false, summoned = false, stasis = false;
    bool disable_abils = false;
    bool reveal = false;
    bool no_draw = false;
    bool disable_production = false, disable_spawner = false;
    bool disable_research = false;
    bool disable_morph = false, disable_transport = false;
    std::vector<std::uint32_t> disabled_abils;
    Fixed weapon_range;
    Fixed speed_cap{Fixed::from_int(-1)};
    std::vector<std::uint32_t> disabled_weapons;
    Fixed decel_mult{Fixed::from_int(1)};
    Fixed accel_mult{Fixed::from_int(1)};
    Fixed speed_bonus{}, accel_bonus{}, decel_bonus{};
    bool suppress_collision = false;
    bool suppress_passenger = false;
    bool remove_when_firing = false;
    Fixed life_armor_bonus{}, shield_armor_bonus{};
    std::int32_t max_stack = 1;
    std::int32_t max_stack_caster = 0;
    bool refresh_stack = false;
    bool lift = false;
    Fixed dmg_per_tick;
    Fixed resp_amount;
    Fixed resp_fraction{Fixed::from_int(1)};
    std::uint8_t resp_kinds = 15;
    Fixed resp_min, resp_clamp_min, resp_clamp_max;
    Fixed dmg_period;
    Fixed dmg_timer;
    std::uint32_t wpn_bonus_attr = 0;
    Fixed wpn_bonus_amount;
    int32_t ctrl_orig_owner = -2;
    std::uint32_t ctrl_caster = kNoTarget;
    EffectRef fx_periodic = kNoEffect, fx_final = kNoEffect;
    EffectRef fx_resp_handled = kNoEffect;
    EffectRef fx_expire = kNoEffect;
    bool stripped = false;
    Fixed fx_px, fx_py;
    bool fx_has_point = false;
    std::vector<ValidatorOp> rv_ops;
    std::vector<std::uint16_t> rv_roots;
    std::vector<ValidatorOp> dis_ops;
    std::vector<std::uint16_t> dis_roots;
    bool update_disabled = false;
    bool disabled = false;
    bool no_detect = false;
    Fixed ranged_range;
    std::uint32_t fx_frame_tag = 0;
    std::uint32_t fx_marker = 0;
    Fixed fx_period{}, fx_timer{};
    std::uint32_t fx_caster = kNoTarget;
    int32_t fx_origin = -1;
    Fixed food, life_max;
    bool no_life_regen = false, no_shield_regen = false, no_energy_regen = false;
    Fixed scan_bonus{};
    bool resp_fatal = false, resp_missed = false;
    std::int32_t resp_chance = kAlways, queue_count = 0, queue_size = 0;
    EffectFrame rv_frames[2];
    bool innate = false;
    bool innate_full = false;
    Fixed innate_atk_speed{Fixed::from_int(1)};
    Fixed innate_food{}, innate_life{};
    Fixed rate_mult{Fixed::from_int(1)};
    bool cloak = false;
    EffectRef fx_death = kNoEffect;
    std::uint16_t death_off = 0;
    bool off_constructing = false;
    bool checks_lost = false, switched_off = false, cargo_given = false;
};

bool innate_switched_off(const BehaviorInstance& b);
bool innate_stats_old();

inline bool behavior_live(const BehaviorInstance& b) {
    return (b.permanent || b.timer.raw() > 0) && !(b.innate_full && b.disabled) && !b.switched_off;
}

struct PersistentInstance {
    Fixed x, y;
    Fixed radius;
    Fixed period;
    Fixed timer;
    Fixed amount;
    int32_t count = 0;
    int32_t owner = -1;
    bool allies = false;
    std::uint8_t affiliation = 0;
    bool excludes_structure = false;
    std::uint8_t rocks = 0;
    std::uint32_t follow = 0xFFFFFFFFu;
    BehaviorInstance on_hit;
    EffectRef periodic = kNoEffect;
    std::vector<std::pair<Fixed, Fixed>> offsets;
    bool offsets_repeat = false;
    bool keeps_frames = false;
    Fixed face_x = Fixed::from_int(1), face_y;
    int32_t applied = 0;
    EffectRef expire = kNoEffect, final_effect = kNoEffect;
    std::uint32_t src = 0;
    std::uint64_t present_id = 0;
    std::uint32_t present_tag = 0;
    EffectRef initial_deferred = kNoEffect;
    Fixed expire_delay; std::pair<Fixed, Fixed> initial_shift{}, expire_shift{};
    bool expire_done = false;
    std::uint32_t source = kNoTarget, target = kNoTarget;
    std::uint32_t missile = 0;
    bool channeled = false, of_weapon = false, weapon_hold = false;
    std::vector<ValidatorOp> pval;
    std::vector<std::uint16_t> pval_roots;
    EffectFrame frames[2];
    std::vector<EffectRef> periodic_seq{};
    std::vector<Fixed> period_seq{};
    std::uint32_t marker = 0;
    Fixed radius_bonus{};
    int32_t first_index = -1;
    bool silent_end = false;
};

struct PendingEffect {
    EffectRef interrupt = kNoEffect;
    EffectRef impact = kNoEffect;
    EffectContext ctx;
    Fixed remaining;
    bool home = false;
    std::uint32_t missile_tag = 0;
    Fixed lx, ly, flight;
    std::uint32_t id = 0;
    int born = 0;
    bool hold = false;
    std::uint32_t carry = kNoTarget;
};

struct HealerInstance {
    std::uint32_t caster = kNoTarget;
    std::uint32_t target = kNoTarget;
    Fixed heal_rate;
    Fixed drain_factor;
    Fixed range;
    HealVital vital = HealVital::Life;
};

enum class StatKind { Armor, WeaponDamage, WeaponRange, LifeMax };

struct StatModInstance {
    uint32_t target = kNoTarget;
    StatKind stat = StatKind::Armor;
    Fixed delta;
    Fixed timer;
};

struct KnockImpulse {
    uint32_t target = kNoTarget;
    Fixed dx, dy;
    Fixed speed;
    Fixed remaining;
};

struct ForceFieldInstance {
    Fixed x, y, radius, timer, duration;
    std::vector<std::pair<int, int>> cells;
    std::uint32_t unit_tag = 0;
};

struct PresentationEvent {
    std::uint64_t seq = 0;
    std::uint64_t instance = 0;
    std::uint32_t fx_tag = 0;
    bool stop = false;
    bool abil = false;
    std::uint32_t source = 0xFFFFFFFFu, target = 0xFFFFFFFFu;
    Fixed src_x, src_y;
    Fixed tx, ty;
    std::int32_t player = -1;
};

inline uint32_t type_identity(const std::string& s) {
    uint32_t h = 2166136261u;
    for (char c : s) {
        h ^= uint8_t(c);
        h *= 16777619u;
    }
    return h;
}

struct MorphStep {
    Fixed at;
    int32_t proto = -1;
    bool type = true;
    bool vitals = false;
};

struct MorphExtras {
    Fixed delay_min{}, delay_max{};
    std::vector<BehaviorInstance> behaviors_on{};
    std::vector<uint32_t> behaviors_off{};
};

struct Unit {
    uint32_t id = 0;
    int32_t player = 0;
    int32_t type_id = 0;
    std::string catalog_id;
    std::string wpn_id, wpn2_id;
    std::string burrow_catalog_id;
    struct Mark {
        std::uint32_t cast = 0;
        std::int64_t until = 0;
        std::uint32_t link = 0;
    };
    std::vector<Mark> markers;
    bool commandable = true;
    Fixed x, y;
    Fixed hp, hp_max, shields, armor;
    Fixed life_paid;
    Fixed shields_max, shields_added;
    Fixed shield_regen_rate, shield_regen_delay;
    Fixed shield_since_hit, shield_last_total;
    Fixed shield_armor;
    Fixed armor_level;
    Fixed wpn_damage, wpn_period, wpn_range;
    Fixed wpn_min_range;
    Fixed wpn_damage_point;
    Fixed wpn_fire_arc{};
    Fixed wpn_armor_reduction{Fixed::from_int(1)};
    Fixed wpn_projectile_speed;
    struct WeaponMover { Fixed range_lte, speed, accel, max_speed, pre; };
    WeaponMover wpn_movers[2];
    std::uint8_t wpn_mover_count = 0;
    WeaponMover wpn2_movers[2];
    std::uint8_t wpn2_mover_count = 0;
    Fixed wpn_backswing;
    Fixed wpn_random_delay_min{}, wpn_random_delay_max{};
    int32_t wpn_hits = 1;
    Fixed backswing_timer{};
    uint32_t wpn_bonus_attr = 0;
    Fixed wpn_bonus_amount;
    EffectRef wpn_effect = kNoEffect;
    EffectRef wpn_side_fx = kNoEffect, wpn2_side_fx = kNoEffect;
    std::int16_t wpn_strikes = -1, wpn2_strikes = -1;
    Fixed wpn_delay{}, wpn2_delay{};
    bool wpn_whole_tree = false, wpn2_whole_tree = false;
    Fixed speed, radius;
    Fixed sep_radius;
    Fixed inner_radius;
    uint32_t collide_flags = 0;
    int32_t push_priority = 10;
    int32_t allied_push_priority = 0;
    Fixed sight;
    Fixed death_reveal_radius{Fixed::from_int(2)};
    Fixed minimap_radius{Fixed::from_double(0.5)};
    Fixed vision_height;
    Fixed fly_height;
    int32_t vision_player = -1;
    Fixed speed_mult_creep = Fixed::from_int(1);
    bool can_jump = false;
    Fixed jump_range;
    Fixed jump_dh_min, jump_dh_max;
    bool walks_cliffs = false;
    bool glides = false;
    bool crushes_ff = false;
    int32_t creep_radius = 0;
    bool has_toggle_creep = false;
    bool creep_gen_on = false;
    int32_t toggle_creep_radius = 0;
    int32_t toggle_creep_period = 1;
    int32_t toggle_creep_delay = 0;
    int32_t toggle_creep_wait = 0;
    std::vector<ValidatorOp> toggle_creep_ops;
    std::vector<std::uint16_t> toggle_creep_roots;
    int32_t creep_source_idx = -1;
    int32_t creep_grow_period = 0;
    int32_t creep_cell_interval_x64 = 0;
    int32_t creep_birth_radius = 1;
    bool creep_starts_grown = false;
    std::vector<std::pair<int16_t, int16_t>> footprint_offsets;
    Fixed footprint_cut;
    Fixed footprint_inset;
    std::vector<uint32_t> footprint_cuts4;
    bool requires_creep = false, dead_print_done = false;
    std::vector<std::pair<int16_t, int16_t>> creep_check_offsets;
    std::vector<std::pair<int16_t, int16_t>> near_resources_offsets;
    std::vector<std::pair<int16_t, int16_t>> near_resources_check_offsets;
    std::vector<std::pair<int16_t, int16_t>> nobuild_offsets;
    std::vector<std::pair<int16_t, int16_t>> nospawn_offsets;
    bool mover_requires_creep = false;
    bool mover_avoids_nospawn = false;
    bool train_morphs_self = false;
    std::uint8_t fog_visibility = 0;
    bool requires_vespene = false;
    Fixed atk_speed_mult = Fixed::from_int(1);
    Fixed damage_reduction;
    Fixed aura_dmg_reduction, aura_radius;
    Fixed aura_reduction;
    Fixed dmg_fraction = Fixed::from_int(1);
    bool deals_no_damage = false;
    Fixed dmg_clamp_max;
    Fixed dmg_minimum;
    Fixed barrier;
    Fixed barrier_max;
    Fixed barrier_cd;
    Fixed barrier_cd_max;
    Fixed barrier_dur;
    Fixed barrier_t;
    uint32_t barrier_beh_tag = 0;
    Fixed cooldown;
    Fixed cd_carry{};
    bool split_fire = false;
    Fixed wpn2_cooldown{};
    std::uint32_t wpn_switched = 0;
    FreeShot free_shot{};
    uint32_t target = kNoTarget;
    bool alive = true;
    std::vector<Order> orders;

    Fixed supply_provides;
    Fixed supply_uses;
    int32_t resource_left = 0;
    int32_t miners_max = 0;
    int32_t yield_amount = 0;
    Fixed harvest_time;
    int32_t carrying = 0;
    uint32_t carry_source = kNoTarget;
    int32_t carry_amount = 5;
    bool carry_override = false;
    bool saturation_exempt = false;
    Fixed mine_time_mult;
    bool is_gas = false;
    bool resource_raw = false;
    bool gathers_gas = false;
    std::uint32_t resource_kind = 0;
    std::uint32_t resource_buff = 0;
    std::uint32_t gathers_kind = 0;
    std::uint32_t carry_kind = 0;
    std::uint32_t extract_from = kNoTarget;
    bool in_gas_structure = false;
    BuildVerb build_verb = BuildVerb::Committed;
    bool build_range_to_centre = false;
    bool is_worker = false;
    Fixed mine_time;
    Fixed acquire_radius;
    Fixed mine_cd;
    Fixed return_delay;
    Fixed return_cd;
    int gather_stall_ticks = 0;
    bool wall_replanned = false;
    int block_ticks = 0;
    uint32_t gather_target = kNoTarget;
    uint32_t home_depot = kNoTarget;

    int32_t train_slots = 0;
    int32_t queue_size = 0;
    int32_t queue_bonus_reactor = 0;
    int32_t reactor_slots = 2;
    int32_t addon = 0;
    bool addon_slot_host = false;
    Fixed addon_dx = Fixed::from_ratio(5, 2), addon_dy = Fixed::from_ratio(-1, 2);
    uint32_t addon_body = 0xFFFFFFFFu;
    uint32_t addon_host = 0xFFFFFFFFu;
    int32_t addon_body_kind = 0;
    int32_t addon_building = 0;
    Fixed addon_build_left;

    bool has_rally = false;
    Fixed rally_x, rally_y;
    std::vector<Order> rally_path;
    bool dual_rally = false, has_worker_rally = false, rally_exempt = false;
    Fixed worker_rally_x, worker_rally_y;
    std::vector<Order> worker_rally_path;
    uint32_t rally_abil_tag = 0;

    bool hold_fire = false;
    Fixed channel_lock;
    uint32_t channel_target = 0xFFFFFFFF;
    bool fire_while_moving = false;
    bool fire_slowing = false;

    Fixed chrono_timer;
    Fixed chrono_mult{Fixed::from_ratio(3, 2)};

    Fixed life_regen;
    Fixed life_regen_delay, life_since_hit, life_last_hp;
    Fixed time_life;
    Fixed time_life_max;
    Fixed burrow_regen;
    bool burns_down = false;
    std::uint32_t burn_src = 0;
    Fixed burn_timer;
    Fixed burn_period = Fixed::parse("0.3332");
    Fixed burn_amount = Fixed::from_int(1);
    bool flees_when_attacked = false;
    bool idle_hold = false;
    uint32_t flee_from = kNoTarget;
    Fixed phase_timer;
    uint32_t phase_shade = kNoTarget;
    uint32_t phase_caster_tag = 0;
    uint32_t phase_cancel_tag = 0;

    Fixed windup_timer;
    Fixed windup_total;
    uint32_t windup_target = kNoTarget;
    Fixed windup_dmg;
    uint32_t windup_battr = 0;
    Fixed windup_bamt;
    std::uint8_t windup_slot = 0;
    Fixed wpn_range_slop{Fixed::from_int(-1)}, wpn2_range_slop{Fixed::from_int(-1)};
    std::uint32_t wpn_tag = 0, wpn2_tag = 0;
    bool wpn_melee = false, wpn2_melee = false;
    bool death_finals_fired = false;
    Fixed windup_bs;
    Fixed windup_reach;
    Fixed windup_ps;
    Fixed windup_ar{Fixed::from_int(1)};
    int windup_hits = 1;

    Fixed crush_damage;
    Fixed crush_radius;

    Fixed buff_timer;
    Fixed buff_damage;

    Fixed morph_timer;
    Fixed morph_total;
    Fixed lift_lock{}, lift_rise_delay{}, lift_rise{}, lift_t{};
    Fixed lift_h{}, lift_up{}, lift_down{}, lift_ramp{};
    Fixed lift_hold_t{};
    bool lift_held = false;
    bool lift_raised = false;
    uint32_t morph_finish_beh = 0;
    int32_t morph_proto = -1;
    bool morph_keep_orders = false;
    Fixed burrow_timer{}, burrow_flag_in{}, burrow_total{};
    bool burrow_to = false;
    Fixed depot_timer{}, depot_flag_in{};
    bool depot_to = false;
    bool depot_queued = false, depot_queued_to = false;
    Fixed depot_queued_flag{}, depot_queued_total{};

    Fixed salvage_timer;
    Fixed salvage_total;
    int32_t salvage_minerals = 0;
    int32_t salvage_gas = 0;

    int32_t spawner_proto = -1;
    int32_t spawner_cap = 0;
    int32_t spawner_hard_cap = 0;
    Fixed spawner_period;
    Fixed spawner_timer;
    uint32_t spawn_parent = kNoTarget;
    int32_t spawn_slot = -1;

    Fixed inject_timer;
    int32_t inject_proto = -1;
    int32_t inject_count = 0;
    int32_t inject_stack = 0;
    int32_t inject_stack_count = 0;
    Fixed inject_stack_period;
    bool larva_injected = false;

    Fixed warp_cd;

    int32_t cargo_space = 0, cargo_count = 0;
    Fixed load_range{};
    std::vector<std::pair<Fixed, Fixed>> board_ring;
    int32_t cargo_size = 0;
    Fixed unload_period, unload_initial_delay;
    int32_t max_cargo_size = 0;
    Fixed unload_timer;
    int32_t unload_ring = -1;
    bool cargo_death = false;
    int32_t cargo_at_death = 0;
    uint32_t transport_id = kNoTarget, cargo_ride = kNoTarget;
    bool player_hold = false;
    Fixed repair_time{};
    int32_t cost_minerals = 0, cost_gas = 0;
    Fixed repair_life{};
    int32_t repair_paid_m = 0, repair_paid_g = 0;
    bool attack_relay = false;
    Fixed relay_range_bonus;

    Fixed power_radius;
    int8_t power_level = 0;
    int8_t power_boost_level = 0;
    int8_t power_boost_min = 0;
    int8_t enabler_level = 0;
    Fixed enabler_radius;
    bool power_reaches_higher = true;
    bool needs_power = false;
    bool powered = false;
    bool power_managed = false;
    Fixed morph_heal_life_frac, morph_heal_shield_frac;
    bool morph_pair = false, morph_staged = false;
    std::vector<MorphStep> morph_steps;
    Fixed morph_delay{};
    bool morph_delay_loops = false, upgrades_named = false, upgrades_owed = false;
    std::vector<uint32_t> morph_beh_off{};
    uint32_t upgrades_folded = 0;
    std::vector<std::string> upgrades_held;

    Fixed zone_x, zone_y, zone_radius;

    bool constructing = false;
    bool armor_disabled_constructing = false;
    bool turn_before_move = false;
    bool town_alert = false;
    std::int8_t load_require_race = -1;
    std::vector<std::string> load_require_types;
    std::vector<std::string> load_exclude_types;
    std::vector<std::uint32_t> load_block_behaviors;
    std::int8_t race_index = -1;
    int32_t build_charges = -1;
    bool charge_augment = false;
    Fixed charge_range;
    Fixed charge_min;
    Fixed charge_speed_mult;
    Fixed charge_duration;
    Fixed charge_cd;
    std::string charge_requirement;
    Fixed offcreep_amount;
    Fixed offcreep_period;
    Fixed offcreep_timer;
    Fixed death_off_creep = Fixed::from_int(-1);
    Fixed wander_range{};
    Fixed wander_delay{};
    Fixed wander_timer{};
    Fixed wander_ox{}, wander_oy{};
    bool wander_leash = false;
    bool wander_home_set = false;
    bool hall_trained = false;
    Fixed build_cd;
    Fixed build_cd_use;
    Fixed build_range;
    Fixed build_time;
    Fixed build_progress;
    Fixed build_elapsed;
    Fixed build_hp0;
    Fixed build_sh0;
    Fixed build_hp_acc, build_sh_acc;
    bool build_sh_grows = false;
    bool warp_forming = false;
    bool needs_builder = false;
    uint32_t builder = kNoTarget;
    uint32_t construct_target = kNoTarget;
    Fixed fidget_min, fidget_max;
    Fixed fidget_timer;
    Fixed fidget_x, fidget_y;
    uint32_t fidget_site = kNoTarget;
    bool fidget_going = false;
    std::vector<Order> after_build;
    bool orders_held = false;
    bool facing_random = false;

    Fixed energy, energy_max, energy_regen;

    std::vector<BehaviorInstance> behaviors;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> tracked_units;

    bool cloaked = false;
    bool detector = false;
    bool prevent_defeat = false;
    bool destructible = false;
    bool unselectable = false, no_aim = false;
    bool invulnerable_flag = false, magazine_ammo = false;
    Fixed detect_range;
    Fixed cloak_drain;
    bool cloak_free = false;
    bool can_cloak() const { return cloak_free || cloak_drain.raw() > 0; }
    Fixed cloak_field_radius;
    bool field_cloaked = false;
    bool cloak_field_self = true;
    bool cloak_suppressed() const {
        for (const BehaviorInstance& b : behaviors)
            if (b.suppress_cloak && behavior_live(b)) return true;
        return false;
    }
    bool behavior_cloaked() const {
        for (const BehaviorInstance& b : behaviors)
            if (b.cloak && behavior_live(b)) return true;
        return false;
    }
    bool cloaked_effective() const { return (cloaked || field_cloaked || behavior_cloaked()) && !cloak_suppressed(); }

    bool loaded = false;
    bool hidden = false;
    bool script_paused = false;
    std::uint16_t script_states = 0;
    Fixed whole_life, lowered_life, whole_shields, lowered_shields;
    std::vector<std::pair<std::uint8_t, Fixed>> script_values;
    bool script_state(ScriptState s) const { return (script_states & s) != 0; }
    bool no_target() const { return no_aim || script_state(kScriptUntargetable); }
    bool no_select() const { return unselectable || script_state(kScriptUnselectable); }
    Fixed supply_counted() const { return script_state(kScriptNoSupply) ? Fixed() : supply_uses; }
    bool burrowed = false;
    bool can_burrow_move = false;
    Order last_target_order{};
    bool has_last_target = false;
    bool last_target_pending = false;
    Fixed burrow_speed{};
    bool can_burrow_attack = false;
    static constexpr int kMaxBounce = 4;
    struct WeaponArea {
        Fixed splash_inner, splash_mid, splash_outer;
        Fixed no_splash_radius;
        Fixed splash_inner_frac = Fixed::from_int(1);
        Fixed splash_mid_frac = Fixed::from_ratio(1, 2);
        Fixed splash_outer_frac = Fixed::from_ratio(1, 4);
        std::uint8_t splash_affiliation = 8 | 16;
        std::uint8_t splash_planes = 1 | 2;
        bool splash_excludes_structure = false;
        bool splash_offset_by_radius = false;
        bool splash_same_cliff = false;
        int splash_line_count = 0;
        Fixed splash_line_first, splash_line_step, splash_line_radius;
        bool splash_line_from_source = false;
        Fixed arc_radius[2];
        Fixed arc_cos[2];
        Fixed arc_frac[2];
        int bounce_count = 0;
        Fixed bounce_range;
        Fixed bounce_amount[kMaxBounce] = {};
    };
    struct BurrowWeapon {
        Fixed damage, period, range, min_range, damage_point, projectile_speed, backswing, bonus_amount, acquire;
        Fixed fire_arc{};
        Fixed random_delay_min{}, random_delay_max{};
        int32_t hits = 1;
        uint32_t target_filter = 3, bonus_attr = 0;
        WeaponArea area;
        std::string id;
        EffectRef side_fx = kNoEffect;
        bool whole_tree = false;
    };
    bool has_burrowed_wpn = false;
    bool burrowed_wpn_on = false;
    BurrowWeapon burrowed_wpn;
    void swap_weapon_block(BurrowWeapon& other) {
        std::swap(wpn_damage, other.damage);
        std::swap(wpn_period, other.period);
        std::swap(wpn_range, other.range);
        std::swap(wpn_min_range, other.min_range);
        std::swap(wpn_damage_point, other.damage_point);
        std::swap(wpn_fire_arc, other.fire_arc);
        std::swap(wpn_random_delay_min, other.random_delay_min);
        std::swap(wpn_random_delay_max, other.random_delay_max);
        std::swap(wpn_projectile_speed, other.projectile_speed);
        std::swap(wpn_backswing, other.backswing);
        std::swap(wpn_bonus_amount, other.bonus_amount);
        std::swap(acquire_range, other.acquire);
        std::swap(wpn_hits, other.hits);
        std::swap(wpn_target_filter, other.target_filter);
        std::swap(wpn_bonus_attr, other.bonus_attr);
        const WeaponArea mine = first_area();
        set_first_area(other.area);
        other.area = mine;
    }

    bool has_toggle_wpn = false;
    bool toggle_wpn_on = false;
    Fixed toggle_wpn_drain;
    BurrowWeapon toggle_wpn;

    void swap_burrow_weapon() { swap_weapon_block(burrowed_wpn); }

    int32_t attack_spawn_proto = -1;
    int32_t attack_spawn_count = 0;

    bool flying = false;
    bool drop_off_ground = true;
    bool drop_off_air = false;
    Fixed speed_air;
    bool lowered = false;
    Fixed land_time;
    Fixed land_desc_delay{}, land_desc{};
    bool land_pending = false;
    bool land_wait = false;
    bool land_early = false;
    int32_t idle_seen = -2;
    Fixed land_x, land_y;
    Fixed land_timer;
    int32_t land_addon = 0;
    int32_t relocate_addon = 0;
    Fixed relocate_x, relocate_y, relocate_time;
    int32_t relocate_minerals = 0, relocate_gas = 0;
    Fixed land_addon_time;
    int32_t land_addon_minerals = 0, land_addon_gas = 0;
    uint32_t attributes = 0;
    uint32_t wpn_target_filter = 3;
    uint8_t target_sort = 0;
    uint8_t acquire_sort = kAcquireSortDefault;
    bool wpn_acquire_no_structure = false;
    bool wpn2_acquire_no_structure = false;
    bool wpn_target_no_structure = false;
    bool wpn2_target_no_structure = false;
    Fixed wpn_teleport_reset = Fixed::from_int(-1);
    Fixed wpn2_teleport_reset = Fixed::from_int(-1);
    int32_t target_priority = 0;

    Fixed wpn2_damage, wpn2_period, wpn2_range;
    std::uint8_t wpn_kind = 4, wpn2_kind = 4;
    std::uint8_t wpn_death = 0, wpn2_death = 0;
    std::uint8_t death_code = 0;
    Fixed wpn2_min_range;
    Fixed wpn2_close_range;
    uint32_t wpn2_target_filter = 3;
    uint32_t wpn2_bonus_attr = 0;
    Fixed wpn2_bonus_amount;
    Fixed wpn2_damage_point;
    Fixed wpn2_fire_arc{};
    Fixed wpn2_backswing;
    Fixed wpn2_random_delay_min{}, wpn2_random_delay_max{};
    int32_t wpn2_hits = 1;
    Fixed wpn2_armor_reduction{Fixed::from_int(1)};
    Fixed wpn2_projectile_speed;

    Fixed splash_inner, splash_mid, splash_outer;
    Fixed no_splash_radius;
    Fixed splash_inner_frac = Fixed::from_int(1);
    Fixed splash_mid_frac = Fixed::from_ratio(1, 2);
    Fixed splash_outer_frac = Fixed::from_ratio(1, 4);
    std::uint8_t splash_affiliation = 8 | 16;
    std::uint8_t splash_planes = 1 | 2;
    bool splash_excludes_structure = false;
    bool splash_offset_by_radius = false;
    bool splash_same_cliff = false;

    int splash_line_count = 0;
    Fixed splash_line_first, splash_line_step, splash_line_radius;
    bool splash_line_from_source = false;

    Fixed arc_radius[2];
    Fixed arc_cos[2];
    Fixed arc_frac[2];

    int bounce_count = 0;
    Fixed bounce_range;
    Fixed bounce_amount[kMaxBounce] = {};

    WeaponArea wpn2_area;
    WeaponArea first_area() const {
        WeaponArea a;
        a.splash_inner = splash_inner;
        a.splash_mid = splash_mid;
        a.splash_outer = splash_outer;
        a.no_splash_radius = no_splash_radius;
        a.splash_inner_frac = splash_inner_frac;
        a.splash_mid_frac = splash_mid_frac;
        a.splash_outer_frac = splash_outer_frac;
        a.splash_affiliation = splash_affiliation;
        a.splash_planes = splash_planes;
        a.splash_excludes_structure = splash_excludes_structure;
        a.splash_offset_by_radius = splash_offset_by_radius;
        a.splash_same_cliff = splash_same_cliff;
        a.splash_line_count = splash_line_count;
        a.splash_line_first = splash_line_first;
        a.splash_line_step = splash_line_step;
        a.splash_line_radius = splash_line_radius;
        a.splash_line_from_source = splash_line_from_source;
        for (int k = 0; k < 2; ++k) {
            a.arc_radius[k] = arc_radius[k];
            a.arc_cos[k] = arc_cos[k];
            a.arc_frac[k] = arc_frac[k];
        }
        a.bounce_count = bounce_count;
        a.bounce_range = bounce_range;
        for (int k = 0; k < kMaxBounce; ++k) a.bounce_amount[k] = bounce_amount[k];
        return a;
    }
    void set_first_area(const WeaponArea& a) {
        splash_inner = a.splash_inner;
        splash_mid = a.splash_mid;
        splash_outer = a.splash_outer;
        no_splash_radius = a.no_splash_radius;
        splash_inner_frac = a.splash_inner_frac;
        splash_mid_frac = a.splash_mid_frac;
        splash_outer_frac = a.splash_outer_frac;
        splash_affiliation = a.splash_affiliation;
        splash_planes = a.splash_planes;
        splash_excludes_structure = a.splash_excludes_structure;
        splash_offset_by_radius = a.splash_offset_by_radius;
        splash_same_cliff = a.splash_same_cliff;
        splash_line_count = a.splash_line_count;
        splash_line_first = a.splash_line_first;
        splash_line_step = a.splash_line_step;
        splash_line_radius = a.splash_line_radius;
        splash_line_from_source = a.splash_line_from_source;
        for (int k = 0; k < 2; ++k) {
            arc_radius[k] = a.arc_radius[k];
            arc_cos[k] = a.arc_cos[k];
            arc_frac[k] = a.arc_frac[k];
        }
        bounce_count = a.bounce_count;
        bounce_range = a.bounce_range;
        for (int k = 0; k < kMaxBounce; ++k) bounce_amount[k] = a.bounce_amount[k];
    }

    Fixed point_defense_radius;
    int point_defense_max = 0;

    Fixed acquire_range;

    Fixed turn_rate;
    Fixed stationary_turn_rate;
    Fixed turret_rate;
    Fixed turret_facing;
    Fixed turret_start;
    bool turret_set = false;
    Fixed accel, decel;
    Fixed lateral_accel;
    Fixed cur_speed;
    bool moving_now = false;
    bool stop_slide = false;
    bool from_rest = false;
    Fixed fly_hdg;
    bool fly_hdg_set = false, moved_this_tick = false;
    std::int32_t crawl_lag = 0, crawl_due = 0;
    Fixed stall_gx, stall_gy, stall_dist;
    std::uint16_t stall_ticks = 0;
    Fixed lone_best;
    std::uint16_t lone_ticks = 0;
    Fixed chain_best;
    std::uint16_t chain_ticks = 0;
    Fixed leg_best;
    std::uint16_t leg_ticks = 0;
    bool path_partial = false;
    Fixed move_target_x, move_target_y;
    Fixed loco_moved = Fixed();
    Fixed prev_moved = Fixed();
    Fixed loco_x0 = Fixed(), loco_y0 = Fixed();
    bool arrived = false;
    Fixed arrive_x = Fixed(), arrive_y = Fixed();
    bool pushed_this_tick = false;
    std::uint8_t push_release = 0;
    Fixed push_dir_x, push_dir_y;
    bool has_anchor = false;
    Fixed anchor_x, anchor_y;
    std::uint8_t air_expand = 0;
    std::int32_t air_onset_tick = 0;
    bool ever_ordered = false;
    std::uint32_t cast_count = 0;
    Fixed cast_prep;
    int32_t cast_prep_ability = -1;
    Fixed facing;
    int32_t mimic_player = -1;
    std::int8_t race_code = -1;
    Fixed guard_x{}, guard_y{};
    bool guarding = false;
    bool guard_set = false;
    Chase chase;
    int32_t reveal_to = -1;
    Fixed reveal_timer{};
    Fixed help_cd{};

    int32_t vet_index = -1;
    int64_t xp = 0;
    int32_t level = 0;
    int64_t kill_xp = 0;
    int32_t kills = 0;
    bool heroic = false;
    bool hero_ui = false;

    std::vector<std::pair<int32_t, Fixed>> ability_cd;
    struct DeferredCooldown {
        int32_t slot = -1;
        Fixed duration{};
        int32_t wait = 0;
    };
    std::vector<DeferredCooldown> defer_cd;

    std::vector<std::uint32_t> abils_off;
    std::uint32_t orders_off = 0;

    std::vector<Waypoint> path;
    size_t path_next = 0;
    int32_t path_gx = INT32_MIN;
    int32_t path_gy = INT32_MIN;
    uint32_t path_rev = 0;
};

inline bool power_disabled(const Unit& u) {
    return u.needs_power && u.power_managed && !u.powered;
}

inline bool vital_gate_passes(const VitalGate& g, const Unit& t) {
    Fixed cur, max;
    switch (g.vital) {
        case VitalGate::Life: cur = t.hp; max = t.hp_max; break;
        case VitalGate::Energy: cur = t.energy; max = t.energy_max; break;
        case VitalGate::Shields: cur = t.shields; max = t.shields_max; break;
    }
    const Fixed lhs = g.fraction ? (max.raw() > 0 ? cur / max : Fixed()) : cur;
    switch (g.cmp) {
        case VitalGate::LT: return lhs < g.value;
        case VitalGate::LE: return lhs <= g.value;
        case VitalGate::GT: return lhs > g.value;
        case VitalGate::GE: return lhs >= g.value;
        case VitalGate::EQ: return lhs == g.value;
        case VitalGate::NE: return !(lhs == g.value);
    }
    return true;
}

struct Player {
    int last_combat_tick = 0;
    int32_t minerals = 50;
    int32_t gas = 0;
    int32_t minerals_collected = 0, gas_collected = 0;
    int32_t team = -1;
    bool defeated = false;
};

struct VeterancyDef {
    std::vector<int64_t> xp_threshold;
    std::vector<Fixed> cum_life;
    std::vector<Fixed> cum_damage;
    Fixed xp_fraction = Fixed::from_int(1);
    int max_level() const { return int(xp_threshold.size()) - 1; }
};

enum class CommandKind : uint8_t {
    Train = 0,
    TrainAt = 1,
    TrainLarva = 2,
    WorkerBuild = 3,
    Addon = 4,
    RallySet = 5,
    RallyClear = 6,
    Research = 7,
};

constexpr int32_t kWorkerRallyRow = 2;

struct Command {
    CommandKind kind = CommandKind::Train;
    Unit proto;
    Fixed x, y;
    Fixed build_time;
    Fixed arrive;
    int32_t mineral_cost = 0;
    int32_t gas_cost = 0;
    int32_t count = 1;
    int32_t addon_kind = 0;
    BuildVerb verb = BuildVerb::Committed;
    std::string research_id;
    int32_t player = 0;
    uint32_t producer = kNoTarget;
};

struct TrainSink {
    virtual ~TrainSink() = default;
    virtual void on_train_finish(int tick, uint32_t producer, uint32_t egg,
                                 const std::string& produced) = 0;
    virtual void on_train_cancel(int tick, uint32_t producer, uint32_t egg,
                                 const std::string& produced) = 0;
};

struct StatSink {
    enum class Step : uint8_t { Start, Finish, Cancel };
    virtual ~StatSink() = default;
    virtual void on_income(int32_t player, int32_t minerals, int32_t gas) = 0;
    virtual void on_kill(uint32_t victim, uint32_t killer) = 0;
    virtual void on_salvage(uint32_t id) = 0;
    virtual void on_train(Step step, uint32_t key, const Unit& proto, int32_t count) = 0;
    virtual void on_research(Step step, int32_t player, const std::string& id) = 0;
};

struct OrderSink {
    virtual ~OrderSink() = default;
    virtual void on_order(int tick, uint32_t id, const Order& o, bool queued) = 0;
    virtual void on_order_from(int tick, uint32_t id, const Order& o, bool queued, bool, bool) {
        on_order(tick, id, o, queued);
    }
    virtual void on_stop(int tick, uint32_t id) = 0;
    virtual void on_command(int tick, uint32_t id, const Command& c) = 0;
    virtual void on_queued_command(int tick, uint32_t id, const Command& c) { on_command(tick, id, c); }
    virtual void on_morph(int, uint32_t, const std::string&) {}
};

}
