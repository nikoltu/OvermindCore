#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "omc/sim/creep.hpp"
#include "omc/sim/death_reveal.hpp"
#include "omc/sim/fixed.hpp"
#include "omc/sim/nav.hpp"
#include "omc/sim/range_sq.hpp"
#include "omc/sim/rng.hpp"
#include "omc/sim/scan_sweep.hpp"
#include "omc/sim/spatial_grid.hpp"
#include "omc/sim/terrain_map.hpp"
#include "omc/sim/weapon.hpp"

namespace omc::sim {

constexpr uint32_t kNoTarget = 0xFFFFFFFF;

enum class CmdError : uint16_t {
    None = 0,
    NotEnoughMinerals,
    NotEnoughVespene,
    NotEnoughFood,
    TechRequirementsNotMet,
    CantBuildLocationBlocked,
    CantBuildTooCloseToResources,
    CantBuildTooFarFromCreepSource,
    CantBuildTooFarFromBuildPowerSource,
    CantBuildOnThat,
    MustBuildRefineryFirst,
    CantBuildTooCloseToCreepSource,
    TargetIsTooClose,
    NotEnoughEnergy,
    Cooldown,
};

inline const char* cmd_error_key(CmdError e) {
    switch (e) {
        case CmdError::NotEnoughMinerals: return "e_cmdNotEnoughMinerals";
        case CmdError::NotEnoughVespene: return "e_cmdNotEnoughVespene";
        case CmdError::NotEnoughFood: return "e_cmdNotEnoughFood";
        case CmdError::TechRequirementsNotMet: return "e_cmdBuildTechRequirementsNotMet";
        case CmdError::CantBuildLocationBlocked: return "e_cmdCantBuildLocationBlocked";
        case CmdError::CantBuildTooCloseToResources: return "e_cmdCantBuildTooCloseToResources";
        case CmdError::CantBuildTooFarFromCreepSource: return "e_cmdCantBuildTooFarFromCreepSource";
        case CmdError::CantBuildTooFarFromBuildPowerSource: return "e_cmdCantBuildTooFarFromBuildPowerSource";
        case CmdError::CantBuildOnThat: return "e_cmdCantBuildOnThat";
        case CmdError::MustBuildRefineryFirst: return "e_cmdMustBuildRefineryFirst";
        case CmdError::CantBuildTooCloseToCreepSource: return "e_cmdCantBuildTooCloseToCreepSource";
        case CmdError::NotEnoughEnergy: return "e_cmdNotEnoughEnergy";
        case CmdError::Cooldown: return "e_cmdCooldown";
        case CmdError::TargetIsTooClose:
        case CmdError::None: break;
    }
    return "";
}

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

inline constexpr std::uint8_t kDamageKindSpell = 1, kDamageKindMelee = 2, kDamageKindRanged = 4, kDamageKindSplash = 8;
inline constexpr const char* kDeathKindNames[] = {"Normal",     "Blast",      "Disintegrate", "Fire",    "Eviscerate",
                                                  "Silentkill", "Squish",     "Electrocute",  "Eat",     "Remove",
                                                  "Timeout",    "Salvage"};
inline std::uint8_t death_code_of(const std::string& name) {
    for (std::uint8_t i = 0; i < sizeof(kDeathKindNames) / sizeof(kDeathKindNames[0]); ++i)
        if (name == kDeathKindNames[i]) return i;
    return 0;
}
inline int race_code_of(const std::string& race) {
    if (race == "Terr") return 0;
    if (race == "Prot") return 1;
    if (race == "Zerg") return 2;
    if (race == "Neut") return 3;
    return -1;
}
inline const char* death_name_of(std::uint8_t code) {
    return code < sizeof(kDeathKindNames) / sizeof(kDeathKindNames[0]) ? kDeathKindNames[code] : "Normal";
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
    bool beh_suppress_cloak = false, beh_benign = false, beh_passive = false, beh_summoned = false;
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
    std::uint32_t abil_tag = 0;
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
    bool fraction = false;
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
};

enum class HealVital : uint8_t { Life, Shields };

struct EffectNode {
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
    bool beh_suppress_cloak = false, beh_benign = false, beh_passive = false, beh_summoned = false;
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
    bool persist_follow_source = false;
    bool persist_channeled = false;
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
    std::uint16_t death_resp_off = 0;
    bool beh_off_constructing = false;
    bool beh_innate_full = false;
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
    bool dmg_weapon_amount = false;
    std::uint8_t mod_owner = 0;
    bool mod_mimic = false;
    std::int32_t copy_orders = 0;
    bool spawn_owner_target = false;
    bool spawn_face_source = false;
    bool spawn_select_caster = false, spawn_select_groups = false;
    bool kill_holder = false;
};

struct EffectFrame {
    std::uint32_t tag = 0;
    std::uint32_t unit = kNoTarget;
    Fixed x, y;
    std::uint32_t caster = kNoTarget;
};

struct EffectContext {
    uint32_t source = kNoTarget;
    uint32_t target = kNoTarget;
    uint32_t holder = kNoTarget;
    EffectFrame frames[2];
    Fixed sx, sy;
    Fixed tx, ty;
    int32_t origin = -1;
    Fixed range;
    bool has_weapon = false;
    Fixed wpn_amount;
    std::uint32_t wpn_bonus_attr = 0;
    Fixed wpn_bonus_amount;
    Fixed wpn_armor_reduction{Fixed::from_int(1)};
    int32_t recall_index = -1;
    Fixed cast_x, cast_y;
    bool has_cast_point = false;
    std::uint32_t missile = 0;
    std::uint32_t marker = 0;
    bool virtual_unit = false;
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
    bool approach_braked = false;
    CastCost pay{};
    std::uint8_t phase = 0;
    Fixed phase_left{};
};

struct BehaviorInstance {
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
    bool suppress_cloak = false, benign = false, passive = false, summoned = false;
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
    Fixed fx_period{}, fx_timer{};
    std::uint32_t fx_caster = kNoTarget;
    int32_t fx_origin = -1;
    Fixed food, life_max;
    bool no_life_regen = false, no_shield_regen = false, no_energy_regen = false;
    Fixed scan_bonus{};
    bool resp_fatal = false;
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
};

bool innate_switched_off(const BehaviorInstance& b);
bool innate_stats_old();

inline bool behavior_live(const BehaviorInstance& b) {
    return (b.permanent || b.timer.raw() > 0) && !(b.innate_full && b.disabled);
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
    std::uint32_t follow = 0xFFFFFFFFu;
    BehaviorInstance on_hit;
    EffectRef periodic = kNoEffect;
    std::vector<std::pair<Fixed, Fixed>> offsets;
    Fixed face_x = Fixed::from_int(1), face_y;
    int32_t applied = 0;
    EffectRef expire = kNoEffect, final_effect = kNoEffect;
    std::uint32_t src = 0;
    std::uint64_t present_id = 0;
    std::uint32_t present_tag = 0;
    EffectRef initial_deferred = kNoEffect;
    Fixed expire_delay;
    bool expire_done = false;
    std::uint32_t source = kNoTarget, target = kNoTarget;
    std::uint32_t missile = 0;
    bool channeled = false;
    std::vector<ValidatorOp> pval;
    std::vector<std::uint16_t> pval_roots;
    EffectFrame frames[2];
    std::vector<EffectRef> periodic_seq{};
    std::vector<Fixed> period_seq{};
    std::uint32_t marker = 0;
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
    std::vector<std::uint32_t> markers;
    bool commandable = true;
    Fixed x, y;
    Fixed hp, hp_max, shields, armor;
    Fixed life_paid;
    Fixed shields_max;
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
    std::vector<uint32_t> footprint_cuts4;
    bool requires_creep = false;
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
    bool dual_rally = false, has_worker_rally = false, rally_exempt = false;
    Fixed worker_rally_x, worker_rally_y;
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

    int32_t cargo_space = 0;
    Fixed load_range{};
    int32_t cargo_size = 0;
    Fixed unload_period, unload_initial_delay;
    int32_t max_cargo_size = 0;
    Fixed unload_timer;
    int32_t unload_ring = -1;
    bool cargo_death = false;
    int32_t cargo_at_death = 0;
    uint32_t transport_id = kNoTarget;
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
    bool morph_pair = false;
    bool morph_staged = false;
    std::vector<MorphStep> morph_steps;
    Fixed morph_delay{};
    bool morph_delay_loops = false;
    std::vector<uint32_t> morph_beh_off{};
    uint32_t upgrades_folded = 0;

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
    bool unselectable = false;
    bool invulnerable_flag = false;
    bool magazine_ammo = false;
    Fixed detect_range;
    Fixed cloak_drain;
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
    bool burrowed = false;
    bool can_burrow_move = false;
    Order last_target_order{};
    bool has_last_target = false;
    bool last_target_pending = false;
    Fixed burrow_speed{};
    bool can_burrow_attack = false;
    struct BurrowWeapon {
        Fixed damage, period, range, min_range, damage_point, projectile_speed, backswing, bonus_amount, acquire;
        Fixed fire_arc{};
        Fixed random_delay_min{}, random_delay_max{};
        int32_t hits = 1;
        uint32_t target_filter = 3, bonus_attr = 0;
        int splash_line_count = 0;
        Fixed splash_line_first, splash_line_step, splash_line_radius;
        bool splash_line_from_source = false;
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
        std::swap(splash_line_count, other.splash_line_count);
        std::swap(splash_line_first, other.splash_line_first);
        std::swap(splash_line_step, other.splash_line_step);
        std::swap(splash_line_radius, other.splash_line_radius);
        std::swap(splash_line_from_source, other.splash_line_from_source);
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

    static constexpr int kMaxBounce = 4;
    int bounce_count = 0;
    Fixed bounce_range;
    Fixed bounce_amount[kMaxBounce] = {};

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
    bool fly_hdg_set = false;
    bool moved_this_tick = false;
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

struct OrderSink {
    virtual ~OrderSink() = default;
    virtual void on_order(int tick, uint32_t id, const Order& o, bool queued) = 0;
    virtual void on_order_from(int tick, uint32_t id, const Order& o, bool queued, bool, bool) {
        on_order(tick, id, o, queued);
    }
    virtual void on_stop(int tick, uint32_t id) = 0;
    virtual void on_command(int tick, uint32_t id, const Command& c) = 0;
    virtual void on_morph(int, uint32_t, const std::string&) {}
};

class World {
public:
    struct ShotView {
        std::uint32_t attacker = 0, target = 0;
        Fixed x, y;
        std::uint8_t slot = 0;
        Fixed progress;
        Fixed launch_x, launch_y, speed;
    };
    std::vector<ShotView> shots_in_flight() const;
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
    void set_event_tap(bool on) { event_tap_ = on; }
    bool event_tap() const { return event_tap_; }
    std::vector<TapOrder> take_tap_orders() {
        std::vector<TapOrder> out;
        out.swap(tap_orders_);
        return out;
    }
    std::vector<HitEvent> take_tap_hits() {
        std::vector<HitEvent> out;
        out.swap(tap_hits_);
        return out;
    }
    std::vector<HitEvent> take_hit_events() {
        std::vector<HitEvent> out;
        out.swap(hit_log_);
        return out;
    }
    struct LaunchEvent {
        std::uint32_t attacker = 0, target = 0;
        std::uint8_t slot = 0;
    };
    std::vector<LaunchEvent> take_launch_events() {
        std::vector<LaunchEvent> out;
        out.swap(launch_log_);
        return out;
    }
    struct ResourceEmptyEvent {
        std::int32_t player = -1;
        std::uint32_t node = 0;
        Fixed x, y;
        bool is_gas = false;
    };
    std::vector<ResourceEmptyEvent> take_resource_empty_events() {
        std::vector<ResourceEmptyEvent> out;
        out.swap(resource_empty_log_);
        return out;
    }
    static constexpr int kTicksPerSecond = 16;
    static Fixed dt() { return Fixed::from_ratio(1, kTicksPerSecond); }

    explicit World(uint64_t seed = 1) : rng_(seed), seed_(seed) {}
    uint64_t seed() const { return seed_; }

    uint32_t add_unit(Unit u) {
        u.id = uint32_t(units_.size());
        if (u.facing_random) {
            static const bool kSharedRngOld = std::getenv("OMC_FACING_RNG_SHARED_OLD") != nullptr;
            Rng own(seed_ ^ ((uint64_t(u.id) + 1) * 0x9E3779B97F4A7C15ull));
            Rng& pick = kSharedRngOld ? rng_ : own;
            u.facing = Fixed::from_raw(int32_t(pick.below(uint32_t(trig_detail::kTwoPi))) - trig_detail::kPi);
            u.facing_random = false;
        }
        if (unit_refold_) unit_refold_(u);
        if (!shield_delay_any_drop() && u.shield_since_hit.raw() == 0) u.shield_since_hit = u.shield_regen_delay;
        if (u.time_life.raw() > 0 && u.time_life_max.raw() <= 0) u.time_life_max = u.time_life;
        if (u.prevent_defeat) defeat_rule_authored_ = true;
        last_progress_tick_ = tick_;
        u.air_onset_tick = tick_;
        if (track_creations_ && u.drop_off_ground) created_.push_back(u.id);
        if (weapon_executor_ && u.wpn_effect == kNoEffect &&
            (u.wpn_damage.raw() > 0 || u.wpn2_damage.raw() > 0))
            u.wpn_effect = ensure_weapon_effect();
        if (!attack_spawn_reg_.empty() && u.attack_spawn_proto < 0) {
            auto it = attack_spawn_reg_.find(u.catalog_id);
            if (it != attack_spawn_reg_.end()) {
                u.attack_spawn_proto = it->second.first;
                u.attack_spawn_count = it->second.second;
            }
        }
        if (!interceptor_arm_reg_.empty()) {
            auto it = interceptor_arm_reg_.find(u.catalog_id);
            if (it != interceptor_arm_reg_.end()) {
                const InterceptorArm& a = it->second;
                Carrier c;
                c.carrier = u.id;
                c.count = a.count;
                c.count_max = a.count_max;
                c.leash = a.leash;
                c.build_time = a.build_time;
                c.build_timer = a.build_time;
                c.proto_idx = a.proto_idx;
                c.queue_size = a.queue_size;
                c.minerals = a.minerals;
                c.gas = a.gas;
                c.auto_build = a.auto_build && a.auto_build_on;
                c.show_status = a.show_status;
                c.launch_periods = a.launch_periods;
                c.launch_periods_up = a.launch_periods_up;
                c.launch_up = a.launch_up;
                c.launch_count = a.launch_count;
                static const bool kLaunchRangeOld = std::getenv("OMC_CARRIER_RANGE_OLD") != nullptr;
                if (!kLaunchRangeOld && u.wpn_range.raw() <= 0 && a.launch_range.raw() > 0) u.wpn_range = a.launch_range;
                c.ext_angles = a.ext_angles;
                carriers_.push_back(std::move(c));
            }
        }
        scan_ids_.push_back(u.id);
        units_.push_back(u);
        if (!innate_behaviors_.empty()) apply_innate_behaviors(units_.back());
        if (!weapon_side_fx_.empty() || !strike_index_.empty() || !weapon_delay_.empty()) assign_weapon_side_fx(units_.back());
        if (u.creep_radius > 0) {
            const int period = u.creep_grow_period > 0 ? u.creep_grow_period : 1;
            auto mit = creep_masks_.find(u.catalog_id);
            const int start = (tick_ == 0 && u.creep_starts_grown) ? INT32_MAX : u.creep_birth_radius;
            static const bool kCreepGrowthOld = std::getenv("OMC_CREEP_GROWTH_OLD") != nullptr;
            const int interval_x64 = kCreepGrowthOld ? 0 : u.creep_cell_interval_x64;
            units_.back().creep_source_idx =
                (mit != creep_masks_.end() && !mit->second.empty())
                    ? creep_.add_source(u.x, u.y, u.creep_radius, period, mit->second, start, interval_x64)
                    : creep_.add_source(u.x, u.y, u.creep_radius, period, {}, start);
        }
        grid_add(units_.back());
        return u.id;
    }

    void set_order_sink(OrderSink* s) { order_sink_ = s; }
    void set_train_sink(TrainSink* s) { train_sink_ = s; }
    OrderSink* order_sink() const { return order_sink_; }

    static bool is_movement_order(OrderType t) {
        return t == OrderType::Move || t == OrderType::AttackMove || t == OrderType::Attack ||
               t == OrderType::HoldPosition || t == OrderType::Patrol;
    }

    bool attack_suppressed(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.suppress_attack && !innate_switched_off(b)) return true;
        return false;
    }
    bool validator_passes(const std::vector<ValidatorOp>& ops, std::uint16_t i, const EffectContext& ctx,
                          bool no_unit_passes = true) const;
    bool validator_passes_ext(const std::vector<ValidatorOp>& ops, const ValidatorOp& v, const EffectContext& ctx,
                              bool no_unit_passes) const;
    bool point_visible_to(int32_t player, Fixed x, Fixed y) const;
    using EffectFieldFold = std::function<Fixed(int32_t, std::uint32_t, std::uint8_t, std::uint8_t, Fixed)>;
    void set_effect_field_fold(EffectFieldFold fold, std::unordered_set<std::uint32_t> tags) {
        effect_fold_ = std::move(fold);
        effect_fold_tags_ = std::move(tags);
    }
    Fixed effect_field(int32_t player, std::uint32_t tag, std::uint8_t field, std::uint8_t index, Fixed base) const {
        if (!effect_fold_ || player < 0 || tag == 0 || effect_fold_tags_.find(tag) == effect_fold_tags_.end()) return base;
        return effect_fold_(player, tag, field, index, base);
    }
    bool revealed_by_behavior(int32_t player, const Unit& target) const;
    void update_toggled_creep();
    bool validators_pass(const std::vector<ValidatorOp>& ops, std::uint16_t root, std::uint32_t source, std::uint32_t target) const {
        EffectContext c;
        c.source = source;
        c.target = target;
        if (source < units_.size()) {
            c.origin = units_[source].player;
            c.sx = units_[source].x;
            c.sy = units_[source].y;
        }
        if (target < units_.size()) {
            c.tx = units_[target].x;
            c.ty = units_[target].y;
        }
        return validator_passes(ops, root, c);
    }
    static Fixed behavior_armor(const Unit& u, bool shield) {
        Fixed a;
        for (const BehaviorInstance& b : u.behaviors)
            if (!(b.innate_full && b.disabled)) a = a + (shield ? b.shield_armor_bonus : b.life_armor_bonus);
        return a;
    }
    bool abils_disabled(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.disable_abils && behavior_live(b)) return true;
        return false;
    }
    static bool not_drawn(const Unit& u) {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.no_draw && !b.disabled && behavior_live(b)) return true;
        return false;
    }
    static bool aboard_unseeing(const Unit& u) {
        static const bool kOld = std::getenv("OMC_CARGO_SIGHT_OLD") != nullptr;
        return u.loaded && !kOld;
    }
    static bool out_of_area(const Unit& u) {
        static const bool kOld = std::getenv("OMC_AREA_LOADED_OLD") != nullptr;
        return u.loaded && !kOld;
    }
    static bool boarding_suppressed(const Unit& u) {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.suppress_passenger && behavior_live(b)) return true;
        return false;
    }
    static bool collision_suppressed(const Unit& u) {
        if (u.in_gas_structure) return true;
        if (u.loaded && default_cargo_hidden()) return true;
        for (const BehaviorInstance& b : u.behaviors)
            if (b.suppress_collision && behavior_live(b)) return true;
        return false;
    }
    static Fixed behavior_decel_mult(const Unit& u) {
        Fixed m = Fixed::from_int(1);
        for (const BehaviorInstance& b : u.behaviors)
            if (behavior_live(b)) m = m * b.decel_mult;
        return m;
    }
    static Fixed behavior_speed_bonus(const Unit& u, int which) {
        Fixed s;
        for (const BehaviorInstance& b : u.behaviors)
            if (!b.disabled && behavior_live(b))
                s = s + (which == 0 ? b.speed_bonus : which == 1 ? b.accel_bonus : b.decel_bonus);
        return s;
    }
    static Fixed behavior_accel_mult(const Unit& u) {
        Fixed m = Fixed::from_int(1);
        for (const BehaviorInstance& b : u.behaviors)
            if (behavior_live(b)) m = m * b.accel_mult;
        return m;
    }
    struct BehaviorUpgradeMod {
        Fixed move_speed_mult{Fixed::from_int(-1)};
        Fixed accel_mult{Fixed::from_int(-1)};
    };
    void put_behavior_upgrade_mod(int32_t player, std::uint32_t beh_tag, const BehaviorUpgradeMod& m) {
        behavior_upgrade_mods_[{player, beh_tag}] = m;
    }
    const BehaviorUpgradeMod* behavior_upgrade_mod(int32_t player, std::uint32_t beh_tag) const {
        auto it = behavior_upgrade_mods_.find({player, beh_tag});
        return it == behavior_upgrade_mods_.end() ? nullptr : &it->second;
    }
    static bool weapon_disabled(const Unit& u, std::uint32_t slot_tag) {
        if (slot_tag == 0) return false;
        for (const BehaviorInstance& b : u.behaviors) {
            if (b.disabled_weapons.empty() || !behavior_live(b)) continue;
            for (std::uint32_t t : b.disabled_weapons)
                if (t == slot_tag) return true;
        }
        return false;
    }
    static Fixed behavior_speed_cap(const Unit& u) {
        Fixed best = Fixed::from_int(-1);
        for (const BehaviorInstance& b : u.behaviors) {
            if (b.speed_cap.raw() < 0 || !behavior_live(b)) continue;
            if (best.raw() < 0 || b.speed_cap < best) best = b.speed_cap;
        }
        return best;
    }
    Fixed weapon_range_bonus(const Unit& u) const {
        Fixed a;
        for (const BehaviorInstance& b : u.behaviors)
            if (behavior_live(b)) a = a + b.weapon_range;
        return a;
    }
    Fixed ranged_range_bonus(const Unit& u) const {
        Fixed a;
        for (const BehaviorInstance& b : u.behaviors)
            if (behavior_live(b) && !b.disabled) a = a + b.ranged_range;
        return a;
    }
    static bool detection_suppressed(const Unit& u) {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.no_detect && behavior_live(b)) return true;
        return false;
    }
    bool research_disabled(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.disable_research && behavior_live(b)) return true;
        return false;
    }
    bool production_disabled(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.disable_production && behavior_live(b)) return true;
        return false;
    }
    bool spawner_disabled(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.disable_spawner && behavior_live(b)) return true;
        return false;
    }
    bool morph_disabled(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.disable_morph && behavior_live(b)) return true;
        return false;
    }
    bool transport_disabled(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.disable_transport && behavior_live(b)) return true;
        return false;
    }
    bool abil_link_disabled(const Unit& u, std::uint32_t abil_tag) const {
        if (abil_tag == 0) return false;
        for (const BehaviorInstance& b : u.behaviors) {
            if (b.disabled_abils.empty() || !behavior_live(b)) continue;
            for (std::uint32_t t : b.disabled_abils)
                if (t == abil_tag) return true;
        }
        return false;
    }
    bool uncommandable(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.uncommandable && !innate_switched_off(b)) return true;
        return false;
    }
    static bool hidden_target_old() {
        static const bool kOld = [] {
            const char* e = std::getenv("OMC_HIDDEN_TARGET_OLD");
            return e && *e && *e != '0';
        }();
        return kOld;
    }
    bool untargetable(const Unit& u) const {
        if (u.in_gas_structure) return true;
        if (u.hidden && !hidden_target_old()) return true;
        for (const BehaviorInstance& b : u.behaviors)
            if (b.untargetable && !innate_switched_off(b)) return true;
        return false;
    }
    bool summoned(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.summoned && behavior_live(b)) return true;
        return false;
    }
    bool benign(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.benign && behavior_live(b)) return true;
        return false;
    }
    bool passive(const Unit& u) const {
        for (const BehaviorInstance& b : u.behaviors)
            if (b.passive && behavior_live(b)) return true;
        return false;
    }
    bool is_invulnerable(const Unit& u) const {
        if (u.invulnerable_flag) return true;
        for (const BehaviorInstance& b : u.behaviors)
            if (b.invulnerable && !innate_switched_off(b)) return true;
        return false;
    }

    bool commandable(uint32_t id) const { return id < units_.size() && units_[id].commandable; }
    bool revealed_to(int32_t player, uint32_t id) const {
        return id < units_.size() && detected_by(player, units_[id]);
    }
    bool hidden_from(int32_t player, const Unit& target) const {
        static const bool kHiddenOld = std::getenv("OMC_UNDETECTED_TARGET_OLD") != nullptr;
        if (kHiddenOld || player < 0 || are_allied(player, target.player)) return false;
        return (target.burrowed || target.cloaked_effective()) && !detected_by(player, target);
    }

    bool creep_placement_ok(const Unit& proto, Fixed x, Fixed y) const {
        if (!proto.requires_creep) {
            if (proto.creep_check_offsets.empty()) return true;
            int fx = 0, fy = 0;
            creep_.grid().to_cell(x, y, fx, fy);
            for (const std::pair<int16_t, int16_t>& c : proto.creep_check_offsets)
                if (creep_.grid().is_creep_cell(fx + c.first, fy + c.second)) return false;
            return true;
        }
        if (proto.creep_check_offsets.empty()) return creep_.is_creep(x, y);
        int ox = 0, oy = 0;
        creep_.grid().to_cell(x, y, ox, oy);
        for (const std::pair<int16_t, int16_t>& c : proto.creep_check_offsets)
            if (!creep_.grid().is_creep_cell(ox + c.first, oy + c.second)) return false;
        return true;
    }

    bool resource_halo_ok(const Unit& proto, Fixed x, Fixed y) const {
        if (proto.near_resources_check_offsets.empty()) return true;
        const int ox = x.floor(), oy = y.floor();
        for (const Unit& n : units_) {
            if (!n.alive || n.near_resources_offsets.empty()) continue;
            const int nx = n.x.floor(), ny = n.y.floor();
            for (const std::pair<int16_t, int16_t>& c : proto.near_resources_check_offsets) {
                const int cx = ox + c.first - nx, cy = oy + c.second - ny;
                for (const std::pair<int16_t, int16_t>& h : n.near_resources_offsets)
                    if (h.first == cx && h.second == cy) return false;
            }
        }
        return true;
    }

    static bool harvesting(const Unit& u) {
        return u.is_worker && !u.orders.empty() && u.orders.front().type == OrderType::Gather;
    }

    CmdError last_error() const { return last_error_; }
    int32_t last_error_player() const { return last_error_player_; }
    void clear_last_error() { last_error_ = CmdError::None; last_error_player_ = -1; }
    void report_error(int32_t player, CmdError e) { refuse(player, e); }

    bool splash_hits(const Unit& attacker, const Unit::WeaponArea& area, const Unit& victim) const {
        std::uint8_t rel = 0;
        if (victim.id == attacker.id) rel = 1;
        else if (victim.player == attacker.player) rel = 2;
        else if (victim.player < 0) rel = 16;
        else if (are_allied(victim.player, attacker.player)) rel = 4;
        else rel = 8;
        if ((area.splash_affiliation & rel) == 0) return false;
        if ((area.splash_planes & (victim.flying ? 2 : 1)) == 0) return false;
        if (area.splash_excludes_structure && (victim.attributes & kAttrStructure)) return false;
        return true;
    }

    bool splash_hits(const Unit& attacker, const Unit& victim) const {
        std::uint8_t rel = 0;
        if (victim.id == attacker.id) rel = 1;
        else if (victim.player == attacker.player) rel = 2;
        else if (victim.player < 0) rel = 16;
        else if (are_allied(victim.player, attacker.player)) rel = 4;
        else rel = 8;
        if ((attacker.splash_affiliation & rel) == 0) return false;
        if ((attacker.splash_planes & (victim.flying ? 2 : 1)) == 0) return false;
        if (attacker.splash_excludes_structure && (victim.attributes & kAttrStructure)) return false;
        return true;
    }

    bool issue(uint32_t id, const Order& o, bool queued = false, bool player_order = true, bool trigger_order = false) {
        if (id >= units_.size()) return false;
        const bool rise = player_order && !in_step_ && rising(id);
        const bool park = rise || (queued && player_order && !in_step_ && orders_parked(id));
        if (player_order && units_[id].lift_lock.raw() > 0 && !park &&
            !(queued && o.type == OrderType::Deferred && can_wait_to_land(id)))
            return false;
        if (player_order && units_[id].burrow_timer.raw() > 0) return false;
        if (!in_step_ && !units_[id].commandable && !units_[id].flying &&
            is_movement_order(o.type))
            return false;
        if (!in_step_ && !trigger_order && uncommandable(units_[id])) return false;
        if (!in_step_ && o.type == OrderType::Cast && abils_disabled(units_[id])) return false;
        if (!in_step_ && player_order && o.type == OrderType::Attack && o.target < units_.size() && units_[o.target].alive &&
            attack_too_close(units_[id], units_[o.target])) {
            refuse(units_[id].player, CmdError::TargetIsTooClose);
            return false;
        }
        if (order_sink_ && !in_step_) order_sink_->on_order_from(tick_, id, o, queued, player_order, trigger_order);
        if (event_tap_ && !in_step_ && tap_orders_.size() < 4096) tap_orders_.push_back({id, o});
        if (!in_step_ && player_order && is_building_now(id)) {
            if (o.type == OrderType::Idle) {
                detach_builder(id);
                units_[id].orders.clear();
                units_[id].after_build.clear();
                return true;
            }
            if (!queued) units_[id].after_build.clear();
            units_[id].after_build.push_back(o);
            return true;
        }
        if (park) {
            if (!queued) {
                drop_parked(units_[id]);
                units_[id].orders.clear();
            }
            units_[id].after_build.push_back(o);
            units_[id].ever_ordered = true;
            return true;
        }
        detach_builder(id);
        Unit& u = units_[id];
        if (!queued && player_order && o.type == OrderType::Move && u.windup_timer.raw() > 0) {
            const Fixed elapsed = u.windup_total - u.windup_timer;
            if (u.windup_total.raw() <= 0 || elapsed < Fixed::from_double(0.0893)) cancel_windup(u);
        }
        if (!queued && player_order && o.type == OrderType::Move)
            u.backswing_timer = Fixed();
        static const bool kTransientOld = std::getenv("OMC_CAST_TRANSIENT_OLD") != nullptr;
        if (!kTransientOld && o.type == OrderType::Cast && o.ability < abilities_.size() &&
            (abilities_[o.ability].transient || (!queued && abilities_[o.ability].transient_preferred)) &&
            !u.orders.empty() && u.cast_prep.raw() <= 0) {
            const Order& cur = u.orders.front();
            if (!(cur.type == OrderType::Cast && cur.phase != 0)) {
                u.orders.insert(u.orders.begin(), o);
                if (player_order) u.ever_ordered = true;
                return true;
            }
        }
        const bool prep_protected =
            !queued && player_order &&
            ((u.cast_prep.raw() > 0 && cast_prep_uninterruptible(u)) || cast_phase_uninterruptible(u));
        if (!queued && player_order && u.cast_prep.raw() > 0 && !cast_prep_uninterruptible(u))
            cancel_cast_prep(u);
        if (!queued && !prep_protected && ((player_order && !in_step_) || order_held(id))) drop_parked(u);
        if (!queued && !prep_protected) u.orders.clear();
        if (!queued && !prep_protected && o.type == OrderType::HoldPosition && !hold_glide_old())
            u.stop_slide = u.cur_speed.raw() > 0;
        u.orders.push_back(o);
        if (player_order) u.ever_ordered = true;
        if (player_order && !in_step_ && !leash_order_old()) u.guard_set = false;
        return true;
    }
    void stop(uint32_t id) {
        if (id >= units_.size()) return;
        if (!in_step_ && !units_[id].commandable && !units_[id].flying) return;
        if (!in_step_ && uncommandable(units_[id])) return;
        if (order_sink_ && !in_step_) order_sink_->on_stop(tick_, id);
        if (!in_step_ && is_building_now(id)) return;
        static const bool kPrepStopOld = std::getenv("OMC_PREP_STOP_OLD") != nullptr;
        if (!kPrepStopOld && !in_step_ && (cast_prep_uninterruptible(units_[id]) || cast_phase_uninterruptible(units_[id]))) return;
        detach_builder(id);
        cancel_windup(units_[id]);
        units_[id].stop_slide = units_[id].cur_speed.raw() > 0;
        if (!kPrepStopOld && !in_step_ && units_[id].cast_prep.raw() > 0) cancel_cast_prep(units_[id]);
        if (!in_step_) cancel_glide(units_[id]);
        if (!in_step_ || order_held(id)) drop_parked(units_[id]);
        units_[id].orders.clear();
        if (!in_step_ && !leash_order_old()) {
            units_[id].guard_set = false;
            units_[id].guarding = false;
        }
    }

    static bool glide_guard_old() {
        static const bool kOld = std::getenv("OMC_GLIDE_GUARD_OLD") != nullptr;
        return kOld;
    }
    static bool hold_glide_old() {
        static const bool kOld = std::getenv("OMC_HOLD_GLIDE_OLD") != nullptr;
        return kOld;
    }
    static bool queue_behind_land_old();
    static bool land_rise_old();
    static bool land_stop_old();
    static bool rise_orders_old();
    bool rising(uint32_t id) const;
    bool order_held(uint32_t id) const;
    bool orders_parked(uint32_t id) const;
    void hold_orders(uint32_t id, bool on);
    void resume_orders(uint32_t id, std::vector<Order> rest);
    bool can_wait_to_land(uint32_t id) const;
    bool is_building_now(uint32_t id) const {
        if (id >= units_.size()) return false;
        const uint32_t bld = units_[id].construct_target;
        return bld != kNoTarget && bld < units_.size() && units_[bld].alive && units_[bld].constructing &&
               units_[bld].builder == id;
    }

    static bool leash_order_old() {
        static const bool kOld = std::getenv("OMC_LEASH_ORDER_OLD") != nullptr;
        return kOld;
    }

    bool cast_prep_uninterruptible(const Unit& u) const {
        if (u.cast_prep.raw() <= 0) return false;
        const int32_t slot = u.cast_prep_ability;
        if (slot < 0 || std::size_t(slot) >= abilities_.size()) return false;
        return (abilities_[std::size_t(slot)].uninterruptible & 1u) != 0;
    }
    bool cast_phase_uninterruptible(const Unit& u) const {
        if (u.orders.empty()) return false;
        const Order& f = u.orders.front();
        if (f.type != OrderType::Cast || f.phase == 0 || f.ability >= abilities_.size()) return false;
        const std::uint8_t bit = f.phase == 3 ? 8u : 2u;
        return (abilities_[f.ability].uninterruptible & bit) != 0;
    }
    bool is_channelling(uint32_t id) const;
    bool cancel_channel(uint32_t id);
    bool cancel_cast(uint32_t id) {
        if (id >= units_.size()) return false;
        Unit& u = units_[id];
        if (u.cast_prep.raw() <= 0) return false;
        const int32_t slot = u.cast_prep_ability;
        cancel_cast_prep(u);
        if (!u.orders.empty() && u.orders.front().type == OrderType::Cast && int32_t(u.orders.front().ability) == slot)
            u.orders.erase(u.orders.begin());
        return true;
    }
    void cancel_cast_prep(Unit& u) {
        if (u.cast_prep.raw() <= 0) return;
        const int32_t slot = u.cast_prep_ability;
        u.cast_prep = Fixed();
        u.cast_prep_ability = -1;
        if (slot < 0 || std::size_t(slot) >= abilities_.size()) return;
        const EffectRef cancel = abilities_[std::size_t(slot)].cancel_effect_prep;
        if (cancel < 0) return;
        EffectContext ctx;
        ctx.source = ctx.target = u.id;
        ctx.origin = u.player;
        ctx.sx = ctx.tx = u.x;
        ctx.sy = ctx.ty = u.y;
        const Fixed before = ability_cooldown_left(u.id, slot);
        execute_effect(cancel, ctx);
        const Fixed after = ability_cooldown_left(u.id, slot);
        if (!prep_loss_old() && after > before) {
            auto& cds = u.ability_cd;
            for (std::size_t i = 0; i < cds.size();) {
                if (cds[i].first == slot) cds.erase(cds.begin() + long(i));
                else ++i;
            }
            arm_ability_cooldown(u.id, slot, after - before);
        }
    }
    static bool prep_loss_old() {
        static const bool kOld = std::getenv("OMC_PREP_LOSS_OLD") != nullptr;
        return kOld;
    }
    static void cancel_windup(Unit& u) {
        if (u.windup_timer.raw() <= 0) return;
        u.windup_timer = Fixed();
        u.windup_target = kNoTarget;
        u.windup_ps = Fixed();
        u.windup_reach = Fixed();
        u.windup_total = Fixed();
        u.cooldown = Fixed();
        u.backswing_timer = Fixed();
    }

    void detach_builder(uint32_t id) {
        if (id >= units_.size()) return;
        const uint32_t bld = units_[id].construct_target;
        if (bld == kNoTarget) return;
        units_[id].construct_target = kNoTarget;
        if (bld < units_.size() && units_[bld].builder == id) units_[bld].builder = kNoTarget;
    }

    bool rally_disabled(uint32_t id) const {
        return id < units_.size() && abil_link_disabled(units_[id], units_[id].rally_abil_tag);
    }
    void set_rally(uint32_t id, Fixed x, Fixed y) {
        if (id >= units_.size()) return;
        if (abil_link_disabled(units_[id], units_[id].rally_abil_tag)) return;
        if (reporting()) {
            Command c;
            c.kind = CommandKind::RallySet;
            c.x = x;
            c.y = y;
            report_command(id, c);
        }
        if (units_[id].dual_rally) {
            for (const Unit& o : units_) {
                if (!o.alive || o.resource_left <= 0) continue;
                const Fixed dx = o.x - x, dy = o.y - y;
                if (dx * dx + dy * dy <= o.radius * o.radius) {
                    units_[id].has_worker_rally = true;
                    units_[id].worker_rally_x = o.x;
                    units_[id].worker_rally_y = o.y;
                    return;
                }
            }
        }
        units_[id].has_rally = true;
        units_[id].rally_x = x;
        units_[id].rally_y = y;
    }
    void clear_rally(uint32_t id) {
        if (id >= units_.size()) return;
        if (reporting()) {
            Command c;
            c.kind = CommandKind::RallyClear;
            report_command(id, c);
        }
        units_[id].has_rally = false;
        units_[id].has_worker_rally = false;
    }

    Order smart_order(uint32_t actor, uint32_t target, Fixed tx, Fixed ty) const;

    void issue_smart(uint32_t actor, uint32_t target, Fixed tx, Fixed ty,
                     bool queued = false) {
        issue(actor, smart_order(actor, target, tx, ty), queued);
    }

    bool teleport_unit(uint32_t id, Fixed tx, Fixed ty);

    void apply_spell_damage(uint32_t target, Fixed dmg, uint32_t caster,
                            Fixed armor_reduction = Fixed::from_int(1),
                            bool reveals_attacker = true,
                            std::uint8_t damage_kind = kDamageKindSpell,
                            std::uint8_t death_code = 0);

    void apply_weapon_hit(std::uint32_t target, Fixed base, std::uint32_t bonus_attr,
                          Fixed bonus_amount, std::uint32_t attacker,
                          Fixed armor_reduction = Fixed::from_int(1),
                          bool reveals_attacker = true);

    void record_flee_trigger(Unit& target, std::uint32_t attacker, Fixed vitals_before,
                             bool reveals_attacker = true);

    void apply_weapon_fire(std::uint32_t attacker, std::uint32_t target, Fixed w_dmg,
                           std::uint32_t w_battr, Fixed w_bamt, int hits = 1,
                           Fixed w_ar = Fixed::from_int(1), std::uint8_t w_slot = 0);
    void apply_weapon_fire_core(std::uint32_t attacker, std::uint32_t target, Fixed w_dmg,
                          std::uint32_t w_battr, Fixed w_bamt, int hits, Fixed w_ar, std::uint8_t w_slot);
    void step_windup(Fixed dt);
    Fixed reload_after_shot(const Unit& u, Fixed period, Fixed rd_min, Fixed rd_max);
    void step_landing(Fixed dt);
    void step_projectiles(Fixed dt);
    void step_effect_missiles(Fixed dt);
    void carry_missile_to(uint32_t id, Fixed x, Fixed y);
    bool weapon_tree_ready(const Unit& u, uint32_t target, std::uint8_t slot) const;
    void step_point_defense(Fixed dt);
    void queue_projectile(std::uint32_t attacker, Fixed px, Fixed py, std::uint32_t target, Fixed speed,
                          Fixed dmg, std::uint32_t battr, Fixed bamt, Fixed ar = Fixed::from_int(1),
                          int hits = 1, std::uint8_t slot = 0);

    Fixed heal_unit(uint32_t id, Fixed amount);

    Unit& unit(uint32_t id) { return units_[id]; }

    void step();
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) step();
    }

    void begin_research(int32_t player, const std::string& id, Fixed delay, uint32_t producer = kNoTarget,
                        int32_t minerals = 0, int32_t gas = 0);
    void grant_upgrade(int32_t player, const std::string& id);
    const std::vector<std::string>& researched(int32_t player) const;
    bool has_upgrade(int32_t player, const std::string& id) const;
    static constexpr int32_t kChargeCooldownSlot = -1001;
    static constexpr uint16_t kChargeBehaviorKind = 0xC0DE;
    bool is_charging(uint32_t id) const {
        if (id >= units_.size()) return false;
        for (const BehaviorInstance& b : units_[id].behaviors)
            if (b.kind == kChargeBehaviorKind && b.timer.raw() > 0) return true;
        return false;
    }
    bool research_pending(int32_t player, const std::string& id) const;
    int research_in_progress() const { return int(research_pending_.size()); }
    std::vector<std::pair<int32_t, std::string>> take_completed_research();

    void note_combat(int32_t p) {
        if (p >= 0) player(p).last_combat_tick = tick_;
    }
    Player& player(int32_t p);
    const Player& player(int32_t p) const;

    int32_t add_ability(AbilityDef def);
    size_t ability_count() const { return abilities_.size(); }
    EffectRef add_effect(EffectNode n) {
        effects_.push_back(std::move(n));
        return EffectRef(effects_.size()) - 1;
    }
    std::size_t effect_count() const { return effects_.size(); }
    const EffectNode& effect_node(EffectRef r) const { return effects_[std::size_t(r)]; }
    void set_weapon_executor(bool on) {
        weapon_executor_ = on;
        if (!on) return;
        for (Unit& u : units_)
            if (u.wpn_effect == kNoEffect &&
                (u.wpn_damage.raw() > 0 || u.wpn2_damage.raw() > 0))
                u.wpn_effect = ensure_weapon_effect();
    }
    bool weapon_executor() const { return weapon_executor_; }
    int32_t add_ability_with_root(AbilityDef def, EffectRef root) {
        def.root = root;
        abilities_.push_back(def);
        return int32_t(abilities_.size()) - 1;
    }

    bool cast(uint32_t caster, int32_t ability, uint32_t target, bool queued = false, const CastCost* pay = nullptr) {
        if (ability >= 0 && ability_cooldown_left(caster, ability).raw() > 0) return false;
        Order o;
        o.type = OrderType::Cast;
        o.ability = uint32_t(ability);
        o.target = target;
        if (target < units_.size() && units_[target].alive) {
            o.tx = units_[target].x;
            o.ty = units_[target].y;
        } else if (caster < units_.size()) {
            o.tx = units_[caster].x;
            o.ty = units_[caster].y;
        }
        if (pay) {
            o.pay = *pay;
            o.pay_due = true;
        }
        return issue(caster, o, queued);
    }

    bool cast(uint32_t caster, int32_t ability, Fixed tx, Fixed ty, bool queued = false, const CastCost* pay = nullptr) {
        if (ability >= 0 && ability_cooldown_left(caster, ability).raw() > 0) return false;
        Order o;
        o.type = OrderType::Cast;
        o.ability = uint32_t(ability);
        o.target = kNoTarget;
        o.tx = tx;
        o.ty = ty;
        if (pay) {
            o.pay = *pay;
            o.pay_due = true;
        }
        return issue(caster, o, queued);
    }

    int32_t cast_charge_spec(const std::string& link, int32_t start, int32_t max, int start_ticks, int use_ticks) {
        for (std::size_t i = 0; i < cast_charges_.size(); ++i) {
            const CastChargeSpec& c = cast_charges_[i];
            if (c.link == link && c.start == start && c.max == max && c.start_ticks == start_ticks &&
                c.use_ticks == use_ticks)
                return int32_t(i);
        }
        cast_charges_.push_back(CastChargeSpec{link, start, max, start_ticks, use_ticks});
        return int32_t(cast_charges_.size()) - 1;
    }
    bool cast_cost_payable(const Unit& u, const Order& o) const;
    bool pay_cast_cost(Unit& u, Order& o);
    bool effect_would_pass(EffectRef ref, const EffectContext& ctx, int depth) const;

    int32_t add_veterancy(VeterancyDef def);
    Fixed supply_used(int32_t p) const;
    Fixed supply_max(int32_t p) const;
    bool supply_room(int32_t p, Fixed uses, int32_t n = 1) const {
        if (uses.raw() <= 0) return true;
        const Fixed cap = supply_max(p);
        return cap.raw() <= 0 || supply_used(p) + uses * Fixed::from_int(n) <= cap;
    }
    void set_supply_ceiling(int32_t p, Fixed ceiling) {
        if (p < 0) return;
        if (supply_ceiling_.size() <= std::size_t(p)) supply_ceiling_.resize(std::size_t(p) + 1, Fixed::from_int(200));
        supply_ceiling_[std::size_t(p)] = ceiling;
    }

    static bool is_neutral(int32_t p) { return p < 0; }
    int32_t team_of(int32_t p) const;
    bool are_allied(int32_t a, int32_t b) const;
    enum class Stance : int8_t { Default = 0, Ally = 1, Passive = 2, Enemy = 3 };
    void set_stance(int32_t a, int32_t b, Stance st) {
        if (a < 0 || b < 0 || a >= 16 || b >= 16) return;
        stance_[std::size_t(a) * 16 + std::size_t(b)] = st;
        stance_any_ = true;
    }
    Stance stance(int32_t a, int32_t b) const {
        if (!stance_any_ || a < 0 || b < 0 || a >= 16 || b >= 16) return Stance::Default;
        return stance_[std::size_t(a) * 16 + std::size_t(b)];
    }
    bool passive_toward(int32_t self, int32_t other) const { return stance(self, other) == Stance::Passive; }

    bool queue_train(uint32_t producer, const Unit& proto, int32_t mineral_cost,
                     int32_t gas_cost, Fixed build_time, int32_t count = 1);
    bool queue_train_at(uint32_t producer, const Unit& proto, int32_t mineral_cost,
                        int32_t gas_cost, Fixed build_time, Fixed x, Fixed y, int32_t count = 1);
    size_t pending_count() const { return pending_.size(); }
    size_t pending_count(int32_t player) const {
        size_t n = 0;
        for (const Pending& p : pending_)
            if (p.producer < units_.size() && units_[p.producer].player == player) ++n;
        return n;
    }
    bool pending_progress(uint32_t producer, Fixed& frac) const {
        for (int i = int(pending_.size()) - 1; i >= 0; --i) {
            const Pending& p = pending_[size_t(i)];
            if (p.producer != producer) continue;
            if (p.total.raw() <= 0) return false;
            Fixed f = Fixed::from_int(1) - p.timer / p.total;
            if (f.raw() < 0) f = Fixed();
            if (f > Fixed::from_int(1)) f = Fixed::from_int(1);
            frac = f;
            return true;
        }
        return false;
    }
    void pending_research_by_type(int32_t player, std::unordered_map<std::string, int>& out) const {
        for (const PendingResearch& p : research_pending_)
            if (p.player == player && !p.id.empty()) ++out[p.id];
    }
    void pending_by_type(int32_t player, std::unordered_map<std::string, int>& out) const {
        for (const Pending& p : pending_) {
            if (p.producer >= units_.size() || units_[p.producer].player != player) continue;
            if (p.proto.catalog_id.empty()) continue;
            out[p.proto.catalog_id] += p.count > 1 ? p.count : 1;
        }
    }
    void pending_at_producer(uint32_t producer, std::unordered_map<std::string, int>& queued) const {
        for (const Pending& p : pending_)
            if (p.producer == producer && !p.proto.catalog_id.empty()) queued[p.proto.catalog_id] += p.count > 1 ? p.count : 1;
    }
    void pending_at_producer(uint32_t producer, std::unordered_map<std::string, int>& queued,
                             std::unordered_map<std::string, int>& held) const {
        pending_at_producer(producer, queued);
        for (const Unit& u : units_)
            if (u.alive && u.magazine_ammo && u.loaded && u.transport_id == producer && !u.catalog_id.empty())
                ++held[u.catalog_id];
    }
    bool research_progress(int32_t player, Fixed& frac, std::string& id) const {
        for (const PendingResearch& p : research_pending_) {
            if (p.player != player) continue;
            if (p.total.raw() <= 0) return false;
            Fixed f = Fixed::from_int(1) - p.timer / p.total;
            if (f.raw() < 0) f = Fixed();
            if (f > Fixed::from_int(1)) f = Fixed::from_int(1);
            frac = f;
            id = p.id;
            return true;
        }
        return false;
    }

    struct ResearchSlotView {
        std::string id;
        float progress = 0.0f;
    };
    std::vector<ResearchSlotView> research_at(uint32_t producer) const {
        std::vector<ResearchSlotView> out;
        if (producer == kNoTarget) return out;
        for (const PendingResearch& p : research_pending_) {
            if (p.producer != producer) continue;
            ResearchSlotView v;
            v.id = p.id;
            if (p.total.raw() > 0) {
                const double f = 1.0 - p.timer.to_double() / p.total.to_double();
                v.progress = float(f < 0.0 ? 0.0 : (f > 1.0 ? 1.0 : f));
            }
            out.push_back(std::move(v));
        }
        return out;
    }

    size_t pending_for(uint32_t producer) const {
        size_t n = 0;
        for (const Pending& p : pending_)
            if (p.producer == producer) ++n;
        return n;
    }
    int32_t queue_count(uint32_t producer) const {
        int32_t n = 0;
        for (const Pending& p : pending_)
            if (p.producer == producer && queue_entry(p)) ++n;
        return n + hangar_queued(producer);
    }
    template <class P> static bool queue_entry(const P& p) { return p.consumed_larva == kNoTarget && p.egg == kNoTarget; }
    int pending_of_type(int32_t player, const std::string& catalog_id) const {
        int n = 0;
        for (const Pending& p : pending_)
            if (p.producer < units_.size() && units_[p.producer].player == player && p.proto.catalog_id == catalog_id)
                n += p.count > 1 ? p.count : 1;
        return n;
    }
    bool cancel_train(uint32_t producer);
    bool cancel_train_slot(uint32_t producer, int slot);
    bool egg_pending(uint32_t egg) const {
        if (egg == kNoTarget) return false;
        for (const Pending& p : pending_)
            if (p.egg == egg) return true;
        return false;
    }
    bool cancel_egg(uint32_t egg);
    int queued_count(uint32_t producer) const;
    struct QueueSlotView {
        std::string catalog_id;
        float progress = 0.0f;
    };
    std::vector<QueueSlotView> queue_view(uint32_t producer) const {
        std::vector<QueueSlotView> out;
        for (const Pending& pd : pending_) {
            if (pd.producer != producer) continue;
            QueueSlotView v;
            v.catalog_id = pd.proto.catalog_id;
            if (pd.total.raw() > 0) {
                const double f = 1.0 - pd.timer.to_double() / pd.total.to_double();
                v.progress = float(f < 0.0 ? 0.0 : (f > 1.0 ? 1.0 : f));
            }
            out.push_back(std::move(v));
        }
        hangar_view(producer, out);
        return out;
    }

    bool cancel_construction(uint32_t building, int32_t mineral_cost, int32_t gas_cost,
                             Fixed refund = Fixed::from_ratio(3, 4));
    bool cancel_worker_build(uint32_t builder, int32_t mineral_cost, int32_t gas_cost);

    void set_tech_requirement(std::string unit_id, std::vector<std::string> prereqs);
    using OrderMorph = std::function<bool(uint32_t unit, const std::string& morph_abil)>;
    void set_order_morph(OrderMorph f) { order_morph_ = std::move(f); }
    using OrderAutocast = std::function<void(uint32_t unit, const std::string& abil, bool on)>;
    void set_order_autocast(OrderAutocast f) { order_autocast_ = std::move(f); }
    uint32_t intern_deferred(const std::string& cmd) {
        for (std::size_t i = 0; i < deferred_cmds_.size(); ++i)
            if (deferred_cmds_[i] == cmd) return uint32_t(i);
        deferred_cmds_.push_back(cmd);
        return uint32_t(deferred_cmds_.size() - 1);
    }
    static std::string deferred_text(const std::string& cmd, Fixed x, Fixed y) {
        if (x.raw() == 0 && y.raw() == 0) return cmd;
        return cmd + "@" + std::to_string(x.raw()) + "," + std::to_string(y.raw());
    }
    std::vector<std::pair<uint32_t, std::string>> take_deferred() {
        std::vector<std::pair<uint32_t, std::string>> out;
        for (const auto& [id, o] : deferred_fired_)
            if (o.ability < deferred_cmds_.size()) out.emplace_back(id, deferred_text(deferred_cmds_[o.ability], o.tx, o.ty));
        deferred_fired_.clear();
        return out;
    }
    int order_morph_failures() const { return order_morph_failures_; }
    using TrainGate = std::function<bool(uint32_t producer, const std::string& unit_id, bool at_site)>;
    void set_train_gate(TrainGate gate) { train_gate_ = std::move(gate); }
    using RequirementGate = std::function<bool(int32_t player, const std::string& req_id)>;
    void set_requirement_gate(RequirementGate gate) { requirement_gate_ = std::move(gate); }
    bool tech_requirements_met(int32_t player, const std::string& unit_id) const;
    void set_unit_allowed(int32_t player, const std::string& unit_id, bool allowed) {
        const std::string key = std::to_string(player) + "|" + unit_id;
        if (allowed) unit_disallowed_.erase(key);
        else unit_disallowed_.insert(key);
    }
    bool unit_allowed(int32_t player, const std::string& unit_id) const {
        if (unit_disallowed_.empty() || restrictions_off(player)) return true;
        return unit_disallowed_.count(std::to_string(player) + "|" + unit_id) == 0;
    }
    void set_restrictions_enabled(int32_t player, bool enabled) {
        if (player < 0 || player > 31) return;
        if (enabled) restrictions_off_mask_ &= ~(1u << player);
        else restrictions_off_mask_ |= (1u << player);
    }
    bool restrictions_off(int32_t player) const { return player >= 0 && player < 32 && (restrictions_off_mask_ >> player & 1u); }
    bool cooldowns_paused(int32_t player) const { return player >= 0 && player < 32 && (cooldown_paused_mask_ >> player & 1u); }
    bool charges_paused(int32_t player) const { return player >= 0 && player < 32 && (charge_paused_mask_ >> player & 1u); }
    void set_charges_paused(int32_t player, bool paused) {
        if (player < 0 || player > 31) return;
        if (paused) charge_paused_mask_ |= (1u << player);
        else charge_paused_mask_ &= ~(1u << player);
    }
    void set_cooldowns_paused(int32_t player, bool paused) {
        if (player < 0 || player > 31) return;
        if (paused) cooldown_paused_mask_ |= (1u << player);
        else cooldown_paused_mask_ &= ~(1u << player);
    }

    static constexpr int32_t kAddonNone = 0, kAddonTechLab = 1, kAddonReactor = 2;
    using AddonBodyFactory = std::function<bool(const Unit& host, int32_t kind, Unit& body)>;
    void set_addon_body_factory(AddonBodyFactory f) { addon_body_factory_ = std::move(f); }
    using UnitRefold = std::function<void(Unit& u)>;
    void set_unit_refold(UnitRefold f) { unit_refold_ = std::move(f); }
    const UnitRefold& unit_refold() const { return unit_refold_; }
    void set_innate_behaviors(std::unordered_map<std::string, std::vector<EffectRef>> m) { innate_behaviors_ = std::move(m); }
    const std::unordered_map<std::string, std::vector<EffectRef>>& innate_behaviors() const { return innate_behaviors_; }
    void apply_innate_behaviors(Unit& u);
    BehaviorInstance innate_instance(Unit& u, const EffectNode& n);
    BehaviorInstance behavior_from_node(const EffectNode& n, const EffectContext& ctx) const;
    int cliff_level_at(Fixed x, Fixed y) const;
    void set_weapon_side_fx(std::unordered_map<std::string, EffectRef> m) { weapon_side_fx_ = std::move(m); }
    void mark_whole_weapon_tree(EffectRef r) { whole_weapon_trees_.push_back(r); }
    bool whole_weapon_tree(EffectRef r) const {
        return r >= 0 && std::find(whole_weapon_trees_.begin(), whole_weapon_trees_.end(), r) != whole_weapon_trees_.end();
    }
    void assign_weapon_side_fx(Unit& u) {
        const auto a = weapon_side_fx_.find(u.wpn_id);
        u.wpn_side_fx = a == weapon_side_fx_.end() ? kNoEffect : a->second;
        const auto b = weapon_side_fx_.find(u.wpn2_id);
        u.wpn2_side_fx = b == weapon_side_fx_.end() ? kNoEffect : b->second;
        u.wpn_whole_tree = whole_weapon_tree(u.wpn_side_fx);
        u.wpn2_whole_tree = whole_weapon_tree(u.wpn2_side_fx);
        if (!u.burrowed_wpn.id.empty()) {
            const auto bw = weapon_side_fx_.find(u.burrowed_wpn.id);
            EffectRef bfx = bw == weapon_side_fx_.end() ? kNoEffect : bw->second;
            bool bwhole = whole_weapon_tree(bfx);
            if (u.burrowed_wpn_on) {
                std::swap(u.wpn_side_fx, bfx);
                std::swap(u.wpn_whole_tree, bwhole);
            }
            u.burrowed_wpn.side_fx = bfx;
            u.burrowed_wpn.whole_tree = bwhole;
        }
        const auto c = strike_index_.find(u.wpn_id);
        u.wpn_strikes = c == strike_index_.end() ? std::int16_t(-1) : c->second;
        const auto d = strike_index_.find(u.wpn2_id);
        u.wpn2_strikes = d == strike_index_.end() ? std::int16_t(-1) : d->second;
        const auto e = weapon_delay_.find(u.wpn_id);
        u.wpn_delay = e == weapon_delay_.end() ? Fixed() : e->second;
        const auto f = weapon_delay_.find(u.wpn2_id);
        u.wpn2_delay = f == weapon_delay_.end() ? Fixed() : f->second;
    }
    void set_weapon_delays(const std::unordered_map<std::string, Fixed>& m) { weapon_delay_ = m; }
    void set_weapon_strikes(const std::unordered_map<std::string, std::vector<Fixed>>& m) {
        strike_tables_.clear();
        strike_index_.clear();
        std::vector<std::string> keys;
        for (const auto& kv : m) keys.push_back(kv.first);
        std::sort(keys.begin(), keys.end());
        for (const std::string& k : keys) {
            strike_index_.emplace(k, std::int16_t(strike_tables_.size()));
            strike_tables_.push_back(m.at(k));
        }
    }
    void step_strikes(Fixed dt);
    bool innate_enabled(const Unit& u, const BehaviorInstance& b) const;
    void refresh_innate_disabled(Unit& u) const;
    void refresh_morph_behaviors(Unit& u) const;
    static void hold_innate_attack_speed(BehaviorInstance& b);
    static void hold_innate_stats(BehaviorInstance& b);
    static void sync_innate_stats(Unit& u);
    static Fixed held_life(const Unit& u, bool innate_only);
    static Fixed innate_attack_speed(const Unit& u);
    void set_morph_keep_behaviors(bool on) { morph_keep_behaviors_ = on; }
    using AutocastFirst = std::function<bool(uint32_t unit)>;
    void set_autocast_first(AutocastFirst f) { autocast_first_ = std::move(f); }
    using CastCooldownFold = std::function<Fixed(const Unit& caster, int32_t ability, Fixed base)>;
    void set_cast_cooldown_fold(CastCooldownFold f) { cast_cd_fold_ = std::move(f); }
    Fixed cast_cooldown(const Unit& caster, int32_t ability, Fixed base) const {
        return cast_cd_fold_ && base.raw() > 0 ? cast_cd_fold_(caster, ability, base) : base;
    }
    void attach_addon(uint32_t building, int32_t kind) {
        if (building >= units_.size()) return;
        units_[building].addon = kind;
        units_[building].train_slots =
            (kind == kAddonReactor) ? std::max<int32_t>(1, units_[building].reactor_slots) : 1;
        if (addon_body_factory_ && kind != kAddonNone && units_[building].addon_body == kNoTarget) {
            if (in_step_) pending_addon_bodies_.push_back(building);
            else spawn_addon_body(building);
        }
    }
    static void addon_slot(const Unit& host, Fixed x, Fixed y, Fixed& ax, Fixed& ay) {
        ax = x + host.addon_dx;
        ay = y + host.addon_dy;
    }
    void spawn_addon_body(uint32_t building) {
        if (building >= units_.size() || !addon_body_factory_) return;
        const Unit host = units_[building];
        if (!host.alive || host.addon == kAddonNone || host.addon_body != kNoTarget) return;
        Unit body;
        if (!addon_body_factory_(host, host.addon, body)) return;
        body.player = host.player;
        addon_slot(host, host.x, host.y, body.x, body.y);
        body.alive = true;
        body.constructing = false;
        body.speed = Fixed();
        body.addon_host = building;
        body.addon_body_kind = host.addon;
        const uint32_t id = add_unit(body);
        units_[building].addon_body = id;
        evict_from_site(units_[id], building);
    }
    int32_t queue_depth(uint32_t building) const {
        if (building >= units_.size()) return 0;
        const Unit& u = units_[building];
        if (u.queue_size <= 0) return u.train_slots;
        return u.queue_size + (u.addon == kAddonReactor ? u.queue_bonus_reactor : 0);
    }
    int32_t addon_of(uint32_t building) const {
        return building < units_.size() ? units_[building].addon : kAddonNone;
    }
    bool build_addon(uint32_t building, int32_t kind, Fixed build_time) {
        if (building >= units_.size()) return false;
        Unit& b = units_[building];
        if (!b.alive || b.constructing) return false;
        if (b.land_early) {
            refuse(b.player, CmdError::TechRequirementsNotMet);
            return false;
        }
        if (b.addon != kAddonNone || b.addon_building != 0) return false;
        if (kind != kAddonTechLab && kind != kAddonReactor) return false;
        if (addon_body_factory_) {
            Unit probe;
            if (addon_body_factory_(b, kind, probe)) {
                if (!unit_allowed(b.player, probe.catalog_id)) {
                    refuse(b.player, CmdError::TechRequirementsNotMet);
                    return false;
                }
                Fixed ax, ay;
                addon_slot(b, b.x, b.y, ax, ay);
                if (site_blocked(probe, ax, ay, building)) {
                    refuse(b.player, CmdError::CantBuildLocationBlocked);
                    return false;
                }
            }
        }
        if (reporting()) {
            Command cmd;
            cmd.kind = CommandKind::Addon;
            cmd.addon_kind = kind;
            cmd.build_time = build_time;
            report_command(building, cmd);
        }
        if (build_time.raw() <= 0) { attach_addon(building, kind); return true; }
        b.addon_building = kind;
        b.addon_build_left = build_time;
        static const bool kEarlyOld = std::getenv("OMC_ADDON_BODY_EARLY_OLD") != nullptr;
        if (!kEarlyOld) spawn_addon_site(building, kind, build_time);
        return true;
    }
    void spawn_addon_site(uint32_t building, int32_t kind, Fixed build_time) {
        if (building >= units_.size() || !addon_body_factory_) return;
        const Unit host = units_[building];
        if (!host.alive || host.addon_body != kNoTarget) return;
        Unit body;
        if (!addon_body_factory_(host, kind, body)) return;
        body.player = host.player;
        addon_slot(host, host.x, host.y, body.x, body.y);
        body.alive = true;
        body.speed = Fixed();
        body.addon_host = building;
        body.addon_body_kind = kind;
        Fixed start_hp = Fixed::from_raw(body.hp_max.raw() / 10);
        if (start_hp.raw() <= 0) start_hp = Fixed::from_int(1);
        body.constructing = true;
        body.build_time = build_time;
        body.build_progress = Fixed();
        body.build_elapsed = Fixed();
        body.build_hp0 = start_hp;
        body.hp = start_hp;
        const uint32_t id = add_unit(body);
        units_[building].addon_body = id;
        evict_from_site(units_[id], building);
    }
    void require_attached_techlab(std::string unit_id) { techlab_gated_.insert(std::move(unit_id)); }

    bool issue_worker_build(uint32_t builder, Fixed x, Fixed y, const Unit& proto,
                            int32_t mineral_cost, int32_t gas_cost, Fixed build_time,
                            Fixed arrive = Fixed::from_int(2),
                            BuildVerb verb = BuildVerb::Committed);
    size_t worker_build_count() const { return worker_builds_.size(); }

    template <class F>
    void for_each_pending_build(F&& f) const {
        for (const auto& wb : worker_builds_) f(wb.proto, wb.x, wb.y);
    }
    bool worker_committed(uint32_t id) const {
        if (id < units_.size() && units_[id].construct_target != kNoTarget) return true;
        for (const WorkerBuild& wb : worker_builds_)
            if (wb.builder == id) return true;
        return false;
    }

    bool assign_builder(uint32_t worker, uint32_t building);
    bool is_halted(uint32_t id) const {
        return id < units_.size() && units_[id].constructing && units_[id].needs_builder &&
               units_[id].builder == kNoTarget;
    }

    bool cast_chrono(uint32_t producer, uint32_t caster, Fixed energy_cost, Fixed duration) {
        if (producer >= units_.size() || caster >= units_.size()) return false;
        Unit& c = units_[caster];
        if (c.energy < energy_cost) return false;
        c.energy = c.energy - energy_cost;
        units_[producer].chrono_timer = duration;
        return true;
    }

    bool spend_build_charge(uint32_t id) {
        if (id >= units_.size()) return false;
        Unit& u = units_[id];
        if (!u.alive || u.build_charges <= 0 || u.build_cd.raw() > 0) return false;
        --u.build_charges;
        u.build_cd = u.build_cd_use;
        return true;
    }
    bool build_charge_ready(uint32_t id) const {
        return id < units_.size() && units_[id].build_charges > 0 && units_[id].build_cd.raw() <= 0;
    }
    uint32_t found_charged_build(uint32_t caster, const Unit& proto, Fixed x, Fixed y, Fixed build_time) {
        if (caster >= units_.size()) return kNoTarget;
        const bool uncharged = units_[caster].build_charges < 0;
        if (!uncharged && !build_charge_ready(caster)) return kNoTarget;
        const Unit& c = units_[caster];
        const Fixed dx = x - c.x, dy = y - c.y, reach = c.radius + c.build_range;
        if ((!uncharged || c.build_range.raw() > 0) && dx * dx + dy * dy > reach * reach) return kNoTarget;
        const int32_t owner = c.player;
        if (!uncharged) spend_build_charge(caster);
        Unit u = proto;
        u.player = owner;
        u.x = x;
        u.y = y;
        u.speed = Fixed();
        const uint32_t id = add_unit(u);
        Fixed start_hp = Fixed::from_raw(u.hp_max.raw() / 10);
        if (start_hp.raw() <= 0) start_hp = Fixed::from_int(1);
        start_construction(id, build_time.raw() > 0 ? build_time : Fixed::from_int(1), start_hp);
        return id;
    }

    void start_construction(uint32_t id, Fixed build_time, Fixed start_hp) {
        if (id >= units_.size() || build_time.raw() <= 0) return;
        Unit& u = units_[id];
        u.constructing = true;
        u.build_time = build_time;
        u.build_progress = Fixed();
        u.build_elapsed = Fixed();
        u.build_hp0 = start_hp;
        u.hp = start_hp;
        u.build_hp_acc = Fixed();
        u.build_sh_acc = Fixed();
        if (u.shields_max.raw() > 0 && u.hp_max.raw() > 0) {
            u.build_sh0 = Fixed::from_raw(int32_t(int64_t(u.shields_max.raw()) * start_hp.raw() / u.hp_max.raw()));
            u.shields = u.build_sh0;
            u.build_sh_grows = true;
        }
        register_footprint_block(id);
    }
    bool lift_off(uint32_t id, Fixed lock = Fixed(), Fixed rise_delay = Fixed(), Fixed rise = Fixed()) {
        if (id >= units_.size()) return false;
        Unit& u = units_[id];
        if (!u.alive || u.flying) return false;
        if (u.land_early) {
            refuse(u.player, CmdError::TechRequirementsNotMet);
            return false;
        }
        u.flying = true;
        u.lift_lock = lock;
        u.lift_rise_delay = rise_delay;
        u.lift_rise = rise;
        u.lift_t = Fixed();
        u.orders.clear();
        if (u.addon_body != kNoTarget) {
            if (u.addon_body < units_.size()) units_[u.addon_body].addon_host = kNoTarget;
            u.addon_body = kNoTarget;
            u.addon = kAddonNone;
            u.train_slots = 1;
        }
        return true;
    }
    uint32_t free_addon_at_slot(uint32_t id, Fixed x, Fixed y) const {
        if (!addon_body_factory_ || id >= units_.size() || units_[id].addon_body != kNoTarget) return kNoTarget;
        Fixed ax, ay;
        addon_slot(units_[id], x, y, ax, ay);
        const Fixed tol = Fixed::from_ratio(1, 4);
        for (const Unit& o : units_) {
            if (!o.alive || o.addon_body_kind == 0 || o.addon_host != kNoTarget || o.player != units_[id].player) continue;
            if (o.x < ax - tol || o.x > ax + tol || o.y < ay - tol || o.y > ay + tol) continue;
            Unit probe;
            if (!addon_body_factory_(units_[id], o.addon_body_kind, probe)) continue;
            return o.id;
        }
        return kNoTarget;
    }
    bool can_land(uint32_t id, Fixed x, Fixed y) const {
        if (id >= units_.size()) return false;
        const Unit& u = units_[id];
        if (!u.alive || !u.flying) return false;
        if (!creep_placement_ok(u, x, y)) return false;
        return !site_blocked(u, x, y, id);
    }
    bool morph_site_ok(const Unit& proto, Fixed x, Fixed y, uint32_t body) const {
        return creep_placement_ok(proto, x, y) && !site_blocked(proto, x, y, body);
    }
    bool order_land(uint32_t id, Fixed x, Fixed y) {
        if (!can_land(id, x, y)) return false;
        if (units_[id].lift_lock.raw() > 0) return wait_to_land(id, x, y);
        issue(id, Order{OrderType::Move, x, y});
        Unit& u = units_[id];
        u.land_pending = true;
        u.land_x = x;
        u.land_y = y;
        u.land_timer = Fixed::from_int(-1);
        if (u.land_addon != 0) {
            player(u.player).minerals += u.land_addon_minerals;
            player(u.player).gas += u.land_addon_gas;
        }
        u.land_addon = 0;
        return true;
    }
    bool addon_slot_clear(uint32_t id, Fixed x, Fixed y, int32_t kind) const {
        if (id >= units_.size() || !addon_body_factory_) return true;
        Unit probe;
        if (!addon_body_factory_(units_[id], kind, probe)) return true;
        Fixed ax, ay;
        addon_slot(units_[id], x, y, ax, ay);
        return !site_blocked(probe, ax, ay, id);
    }
    bool order_land_addon(uint32_t id, Fixed x, Fixed y, int32_t kind, Fixed build_time, int32_t minerals,
                          int32_t gas) {
        if (kind != kAddonTechLab && kind != kAddonReactor) return false;
        if (!addon_slot_clear(id, x, y, kind)) return false;
        if (id >= units_.size()) return false;
        Player& pl = player(units_[id].player);
        if (pl.minerals < minerals || pl.gas < gas) return false;
        if (!order_land(id, x, y)) return false;
        pl.minerals -= minerals;
        pl.gas -= gas;
        Unit& u = units_[id];
        u.land_addon = kind;
        u.land_addon_time = build_time;
        u.land_addon_minerals = minerals;
        u.land_addon_gas = gas;
        return true;
    }
    bool relocate_for_addon(uint32_t id, int32_t kind, Fixed build_time, int32_t minerals, int32_t gas, Fixed lock,
                            Fixed rise_delay, Fixed rise, Fixed tx, Fixed ty) {
        if (id >= units_.size() || kind == kAddonNone) return false;
        Unit& h = units_[id];
        if (!h.alive || h.flying || h.constructing || h.addon != kAddonNone || h.addon_building != 0) return false;
        Player& pl = player(h.player);
        if (pl.minerals < minerals || pl.gas < gas) return false;
        if (tx.raw() < 0 || ty.raw() < 0 || (tx == h.x && ty == h.y)) return false;
        if (!creep_placement_ok(h, tx, ty) || site_blocked(h, tx, ty, id) || !addon_slot_clear(id, tx, ty, kind)) return false;
        const Fixed bx = tx, by = ty;
        if (!lift_off(id, lock, rise_delay, rise)) return false;
        pl.minerals -= minerals;
        pl.gas -= gas;
        Unit& u = units_[id];
        u.relocate_addon = kind;
        u.relocate_x = bx;
        u.relocate_y = by;
        u.relocate_time = build_time;
        u.relocate_minerals = minerals;
        u.relocate_gas = gas;
        return true;
    }
    void step_relocate_addon(Unit& u) {
        if (u.relocate_addon == 0 || !u.alive || !u.flying || u.lift_lock.raw() > 0) return;
        const int32_t kind = u.relocate_addon;
        u.relocate_addon = 0;
        Player& pl = player(u.player);
        pl.minerals += u.relocate_minerals;
        pl.gas += u.relocate_gas;
        order_land_addon(u.id, u.relocate_x, u.relocate_y, kind, u.relocate_time, u.relocate_minerals, u.relocate_gas);
    }
    void set_track_creations(bool on) { track_creations_ = on; }
    std::vector<uint32_t> take_created() {
        std::vector<uint32_t> out;
        out.swap(created_);
        return out;
    }
    void set_track_landings(bool on) { track_landings_ = on; }
    std::vector<uint32_t> take_landed() {
        std::vector<uint32_t> out;
        out.swap(landed_);
        return out;
    }
    bool land(uint32_t id, Fixed x, Fixed y, bool finish = true) {
        if (!can_land(id, x, y)) return false;
        Unit& u = units_[id];
        u.x = x;
        u.y = y;
        grid_touch(u);
        u.flying = false;
        register_footprint_block(id);
        evict_from_site(units_[id], kNoTarget);
        if (finish) finish_land(id);
        return true;
    }
    void finish_land(uint32_t id) {
        const uint32_t take = free_addon_at_slot(id, units_[id].x, units_[id].y);
        if (track_landings_) landed_.push_back(id);
        if (take != kNoTarget) {
            Unit body;
            const int32_t kind = units_[take].addon_body_kind;
            if (addon_body_factory_(units_[id], kind, body)) {
                units_[take].catalog_id = body.catalog_id;
                units_[take].addon_host = id;
                units_[id].addon_body = take;
                attach_addon(id, kind);
            }
        }
    }
    bool lower(uint32_t id) {
        if (id >= units_.size()) return false;
        Unit& u = units_[id];
        if (!u.alive || u.lowered) return false;
        u.lowered = true;
        for (Destructible& d : destructibles_) {
            if (d.id != id || d.cleared) continue;
            for (const auto& c : d.cells) release_nav_cell(c.first, c.second);
            d.cleared = true;
        }
        return true;
    }
    bool raise(uint32_t id) {
        if (id >= units_.size()) return false;
        Unit& u = units_[id];
        if (!u.alive || !u.lowered) return false;
        if (!raise_evicts_)
            for (const Unit& o : units_) {
                if (!o.alive || o.id == id || o.flying) continue;
                const Fixed dx = o.x - u.x, dy = o.y - u.y;
                const Fixed rr = u.radius + o.radius;
                if (dx * dx + dy * dy < rr * rr) return false;
            }
        u.lowered = false;
        register_footprint_block(id);
        if (raise_evicts_) evict_from_site(units_[id], kNoTarget);
        return true;
    }
    bool is_constructing(uint32_t id) const {
        return id < units_.size() && units_[id].constructing;
    }
    Fixed build_progress(uint32_t id) const {
        return id < units_.size() ? units_[id].build_progress : Fixed();
    }

    bool add_behavior(uint32_t id, const BehaviorInstance& b);
    bool add_script_behavior(uint32_t id, EffectRef r);
    int remove_script_behavior(uint32_t id, EffectRef r);
    int remove_linked_behavior(uint32_t id, std::uint32_t tag, int32_t count);

    bool spend_energy(uint32_t id, Fixed amount) {
        if (id >= units_.size()) return false;
        Unit& u = units_[id];
        if (u.energy < amount) return false;
        u.energy = u.energy - amount;
        return true;
    }
    bool spend_life(uint32_t id, Fixed amount) {
        if (id >= units_.size()) return false;
        Unit& u = units_[id];
        if (u.hp <= amount) return false;
        u.hp = u.hp - amount;
        u.life_paid = u.life_paid + amount;
        return true;
    }
    Fixed energy(uint32_t id) const {
        return id < units_.size() ? units_[id].energy : Fixed();
    }

    Fixed ability_cooldown_left(uint32_t caster, int32_t slot) const {
        if (caster >= units_.size()) return Fixed();
        for (const auto& e : units_[caster].ability_cd)
            if (e.first == slot) return e.second;
        for (const auto& d : units_[caster].defer_cd)
            if (d.slot == slot) return d.duration;
        return Fixed();
    }
    static bool defer_cooldown_old() {
        static const bool kOld = std::getenv("OMC_DEFER_COOLDOWN_OLD") != nullptr;
        return kOld;
    }
    void arm_cast_cooldown(Unit& u, uint32_t abil_ix, Fixed dur) {
        if (dur.raw() <= 0) return;
        if (!defer_cooldown_old() && abil_ix < abilities_.size() && abilities_[abil_ix].defer_cooldown) {
            for (const auto& d : u.defer_cd)
                if (d.slot == int32_t(abil_ix)) return;
            Unit::DeferredCooldown d;
            d.slot = int32_t(abil_ix);
            d.duration = dur;
            d.wait = 2;
            u.defer_cd.push_back(d);
            return;
        }
        arm_ability_cooldown(u.id, int32_t(abil_ix), dur);
    }
    void release_deferred_cooldowns(Unit& u);
    void arm_ability_cooldown(uint32_t caster, int32_t slot, Fixed dur) {
        if (caster >= units_.size() || dur.raw() <= 0) return;
        auto& cds = units_[caster].ability_cd;
        for (auto& e : cds)
            if (e.first == slot) { e.second = dur; return; }
        auto pos = cds.begin();
        while (pos != cds.end() && pos->first < slot) ++pos;
        cds.insert(pos, {slot, dur});
    }

    bool begin_salvage(uint32_t structure, Fixed delay, int32_t refund_minerals, int32_t refund_gas) {
        if (structure >= units_.size()) return false;
        Unit& u = units_[structure];
        if (!u.alive || u.player < 0 || u.salvage_timer.raw() > 0) return false;
        if (refund_minerals < 0) refund_minerals = 0;
        if (refund_gas < 0) refund_gas = 0;
        if (delay.raw() <= 0) {
            Player& p = player(u.player);
            p.minerals += refund_minerals;
            p.gas += refund_gas;
            u.alive = false;
            return true;
        }
        u.salvage_timer = delay;
        u.salvage_total = delay;
        u.salvage_minerals = refund_minerals;
        u.salvage_gas = refund_gas;
        return true;
    }

    bool set_cloak(uint32_t id, bool engage) {
        if (id >= units_.size()) return false;
        Unit& u = units_[id];
        if (engage && u.energy.raw() <= 0) return false;
        u.cloaked = engage;
        return u.cloaked;
    }

    bool set_weapon_toggle(uint32_t id, bool engage, bool needs_energy = true) {
        if (id >= units_.size()) return false;
        Unit& u = units_[id];
        if (!u.has_toggle_wpn) return false;
        if (engage == u.toggle_wpn_on) return u.toggle_wpn_on;
        if (engage && needs_energy && u.energy.raw() <= 0) return false;
        u.swap_weapon_block(u.toggle_wpn);
        u.toggle_wpn_on = engage;
        return u.toggle_wpn_on;
    }

    bool set_creep_generation(uint32_t id, bool engage) {
        if (id >= units_.size()) return false;
        Unit& u = units_[id];
        if (!u.has_toggle_creep) return false;
        if (engage == u.creep_gen_on) return u.creep_gen_on;
        if (engage) {
            u.toggle_creep_wait = u.toggle_creep_delay;
        } else if (u.creep_source_idx >= 0) {
            creep_.kill_source(u.creep_source_idx);
            u.creep_source_idx = -1;
        }
        u.creep_gen_on = engage;
        return u.creep_gen_on;
    }

    int32_t add_persistent(PersistentInstance p);
    size_t persistent_count() const { return persistents_.size(); }
    const std::vector<PersistentInstance>& persistents() const { return persistents_; }
    const std::vector<ForceFieldInstance>& force_fields() const { return force_fields_; }
    static constexpr std::size_t kPresentationLogCap = 2048;
    void set_presentation_log(bool on) {
        presentation_log_ = on;
        if (!on) {
            presentation_events_.clear();
            presentation_delayed_.clear();
        }
    }
    bool presentation_log() const { return presentation_log_; }
    const std::vector<PresentationEvent>& presentation_events() const { return presentation_events_; }

    bool start_heal(std::uint32_t caster, std::uint32_t target, Fixed heal_rate, Fixed drain_factor,
                    Fixed range, HealVital vital = HealVital::Life);
    bool stop_heal(std::uint32_t caster);
    bool is_healing(std::uint32_t caster) const;
    size_t healer_count() const { return healers_.size(); }
    const std::vector<HealerInstance>& healers() const { return healers_; }
    const std::vector<PendingEffect>& pending_effects() const { return pending_effects_; }

    int32_t add_force_field(Fixed x, Fixed y, Fixed radius, Fixed duration, std::uint32_t unit_tag = 0) {
        ForceFieldInstance ff;
        ff.unit_tag = unit_tag;
        ff.x = x;
        ff.y = y;
        ff.radius = radius;
        ff.timer = duration.raw() > 0 ? duration : Fixed::from_raw(1);
        ff.duration = ff.timer;
        if (nav_.configured() && radius.raw() > 0) {
            int cx0, cy0, cx1, cy1;
            nav_.to_cell(x - radius, y - radius, cx0, cy0);
            nav_.to_cell(x + radius, y + radius, cx1, cy1);
            const Fixed r2 = radius * radius;
            for (int cy = cy0; cy <= cy1; ++cy)
                for (int cx = cx0; cx <= cx1; ++cx) {
                    Fixed wx, wy;
                    nav_.cell_center(cx, cy, wx, wy);
                    const Fixed dx = wx - x, dy = wy - y;
                    if (dx * dx + dy * dy <= r2 && claim_nav_cell(cx, cy, true)) {
                        nav_.mark_ff(cx, cy, true);
                        ff.cells.emplace_back(cx, cy);
                    }
                }
        }
        displace_from_force_field(ff);
        force_fields_.push_back(std::move(ff));
        return int32_t(force_fields_.size()) - 1;
    }
    size_t force_field_count() const { return force_fields_.size(); }
    void displace_from_force_field(const ForceFieldInstance& ff);

    void apply_stat_mod(uint32_t target, StatKind stat, Fixed delta, Fixed duration) {
        if (target >= units_.size()) return;
        apply_stat_delta(units_[target], stat, delta);
        StatModInstance m;
        m.target = target;
        m.stat = stat;
        m.delta = delta;
        m.timer = duration.raw() > 0 ? duration : Fixed::from_raw(1);
        stat_mods_.push_back(m);
    }
    size_t stat_mod_count() const { return stat_mods_.size(); }

    void apply_knockback_to(uint32_t target, Fixed tx, Fixed ty, Fixed distance, Fixed duration) {
        if (target >= units_.size()) return;
        add_knockback(target, tx - units_[target].x, ty - units_[target].y, distance, duration);
    }
    size_t knockback_count() const { return knockbacks_.size(); }

    int32_t add_spawn_proto(Unit proto) {
        spawn_protos_.push_back(proto);
        return int32_t(spawn_protos_.size()) - 1;
    }

    uint32_t nearest_mineral_node(Fixed x, Fixed y) const {
        uint32_t node = kNoTarget;
        Fixed best;
        for (uint32_t i = 0; i < units_.size(); ++i) {
            const Unit& n = units_[i];
            if (!n.alive || n.resource_left <= 0 || n.is_gas) continue;
            const Fixed dx = n.x - x, dy = n.y - y;
            const Fixed d2 = dx * dx + dy * dy;
            if (node == kNoTarget || d2 < best) { best = d2; node = i; }
        }
        return node;
    }

    void begin_morph(uint32_t id, int32_t proto, Fixed time, uint32_t finish_behavior = 0,
                     std::vector<MorphStep> steps = {}) {
        begin_morph(id, proto, time, finish_behavior, std::move(steps), MorphExtras{});
    }
    void begin_morph(uint32_t id, int32_t proto, Fixed time, uint32_t finish_behavior,
                     std::vector<MorphStep> steps, MorphExtras extras) {
        if (id >= units_.size() || proto < 0 || proto >= int32_t(spawn_protos_.size())) return;
        if (morph_disabled(units_[id]) || units_[id].land_early) return;
        for (const MorphStep& s : steps)
            if (s.proto < 0 || s.proto >= int32_t(spawn_protos_.size())) return;
        if (reporting()) order_sink_->on_morph(tick_, id, spawn_protos_[std::size_t(proto)].catalog_id);
        std::stable_sort(steps.begin(), steps.end(), [](const MorphStep& a, const MorphStep& b) { return a.at < b.at; });
        Unit& u = units_[id];
        u.morph_proto = proto;
        u.morph_timer = time;
        u.morph_total = time;
        u.morph_finish_beh = finish_behavior;
        u.morph_staged = !steps.empty();
        u.morph_steps = std::move(steps);
        u.morph_delay = Fixed();
        u.morph_delay_loops = false;
        if (extras.delay_max > extras.delay_min) {
            const Fixed u01 = Fixed::from_ratio(int(rng_.below(4096)), 4096);
            u.morph_delay = extras.delay_min + (extras.delay_max - extras.delay_min) * u01;
            static const bool kDelayLoopsOld = std::getenv("OMC_MORPH_DELAY_LOOPS_OLD") != nullptr;
            if (!kDelayLoopsOld && u.morph_delay.raw() >= 0) {
                const int whole = (u.morph_delay * Fixed::from_int(kTicksPerSecond)).floor();
                u.morph_delay = Fixed::from_ratio(whole + 1, kTicksPerSecond);
                u.morph_delay_loops = true;
            }
        } else if (extras.delay_min.raw() > 0) {
            u.morph_delay = extras.delay_min;
        }
        if (u.morph_delay.raw() < 0) u.morph_delay = Fixed();
        for (BehaviorInstance& b : extras.behaviors_on) {
            bool have = false;
            for (const BehaviorInstance& o : u.behaviors)
                if (o.permanent && o.src == b.src) have = true;
            if (have) continue;
            b.permanent = true;
            u.behaviors.push_back(std::move(b));
        }
        u.morph_beh_off = std::move(extras.behaviors_off);
        morph_origin_.erase(id);
    }
    void drop_morph_behaviors(Unit& u) {
        if (u.morph_beh_off.empty()) return;
        const std::vector<uint32_t> off = std::move(u.morph_beh_off);
        u.morph_beh_off.clear();
        if (morph_keep_behaviors_ && !behavior_end_old())
            for (BehaviorInstance& b : u.behaviors)
                if (b.permanent && std::find(off.begin(), off.end(), b.src) != off.end()) end_behavior(u, b);
        u.behaviors.erase(std::remove_if(u.behaviors.begin(), u.behaviors.end(),
                                         [&](const BehaviorInstance& b) {
                                             return b.permanent && std::find(off.begin(), off.end(), b.src) != off.end();
                                         }),
                          u.behaviors.end());
    }
    bool is_morph_delayed(uint32_t id) const { return id < units_.size() && units_[id].morph_proto >= 0 && units_[id].morph_delay.raw() > 0; }
    const Unit* morph_origin(uint32_t id) const {
        if (id >= units_.size() || units_[id].morph_proto < 0) return nullptr;
        auto it = morph_origin_.find(id);
        return it != morph_origin_.end() ? &it->second : nullptr;
    }
    const std::string& morph_shown_id(uint32_t id) const {
        static const std::string kNone;
        if (id >= units_.size()) return kNone;
        if (const Unit* o = morph_origin(id)) return o->catalog_id;
        return units_[id].catalog_id;
    }
    bool begin_burrow(uint32_t id, bool down, Fixed flag_at, Fixed total);
    bool begin_burrow(uint32_t id, bool down, Fixed flag_at, Fixed total, Fixed delay_min, Fixed delay_max);
    bool is_burrowing(uint32_t id) const { return id < units_.size() && units_[id].burrow_timer.raw() > 0; }
    bool begin_depot_morph(uint32_t id, bool down, Fixed flag_at, Fixed total);
    bool is_depot_morphing(uint32_t id) const { return id < units_.size() && units_[id].depot_timer.raw() > 0; }
    bool depot_shown_lowered(const Unit& u) const { return u.depot_timer.raw() > 0 ? u.depot_to : u.lowered; }
    bool cancel_depot_morph(uint32_t id);
    bool queue_depot_morph(uint32_t id, bool down, Fixed flag_at, Fixed total);
    bool cancel_morph(uint32_t id);
    std::string morph_target_id(uint32_t id) const {
        if (id >= units_.size()) return std::string();
        const int32_t p = units_[id].morph_proto;
        return (p >= 0 && p < int32_t(spawn_protos_.size())) ? spawn_protos_[size_t(p)].catalog_id : std::string();
    }
    bool is_morphing(uint32_t id) const {
        return id < units_.size() && units_[id].morph_proto >= 0;
    }

    void set_zone(uint32_t id, Fixed cx, Fixed cy, Fixed radius) {
        if (id >= units_.size()) return;
        units_[id].zone_x = cx;
        units_[id].zone_y = cy;
        units_[id].zone_radius = radius;
    }
    void clear_zone(uint32_t id) {
        if (id < units_.size()) units_[id].zone_radius = Fixed();
    }
    bool has_zone(uint32_t id) const {
        return id < units_.size() && units_[id].zone_radius.raw() > 0;
    }

    bool merge_units(uint32_t keep, uint32_t absorb, int32_t proto, Fixed time) {
        if (keep >= units_.size() || absorb >= units_.size() || keep == absorb) return false;
        if (proto < 0 || proto >= int32_t(spawn_protos_.size())) return false;
        Unit& a = units_[keep];
        Unit& b = units_[absorb];
        if (!a.alive || !b.alive || a.player != b.player) return false;
        b.alive = false;
        a.morph_proto = proto;
        a.morph_timer = time;
        return true;
    }

    bool phase_cancel(uint32_t adept) {
        if (adept >= units_.size()) return false;
        Unit& a = units_[adept];
        if (a.phase_timer.raw() <= 0) return false;
        if (a.phase_shade < units_.size()) units_[a.phase_shade].alive = false;
        end_phase(a);
        return true;
    }
    void end_phase(Unit& a) {
        a.phase_timer = Fixed();
        a.phase_shade = kNoTarget;
        if (a.phase_caster_tag != 0) {
            const uint32_t tag = a.phase_caster_tag;
            if (!behavior_end_old())
                for (BehaviorInstance& b : a.behaviors)
                    if (b.src == tag) end_behavior(a, b);
            a.behaviors.erase(std::remove_if(a.behaviors.begin(), a.behaviors.end(),
                                             [tag](const BehaviorInstance& b) { return b.src == tag; }),
                              a.behaviors.end());
        }
        a.phase_caster_tag = a.phase_cancel_tag = 0;
    }
    bool is_phasing(uint32_t id) const { return id < units_.size() && units_[id].phase_timer.raw() > 0; }

    void register_spawner_type(const std::string& catalog_id, int32_t proto, int32_t cap, Fixed period, int32_t hard_cap = 0) {
        spawner_type_reg_[catalog_id] = SpawnerType{proto, cap, period, hard_cap};
    }
    void set_inject_release(Fixed period) { inject_release_ = period; }
    Fixed inject_release() const { return inject_release_; }
    void begin_spawner(uint32_t id, int32_t proto, int32_t cap, Fixed period, int32_t hard_cap = 0) {
        if (id >= units_.size() || proto < 0 || proto >= int32_t(spawn_protos_.size())) return;
        units_[id].spawner_proto = proto;
        units_[id].spawner_cap = cap;
        units_[id].spawner_hard_cap = hard_cap;
        units_[id].spawner_period = period;
        units_[id].spawner_timer = period;
        for (int32_t i = 0; i < cap; ++i)
            pending_spawns_.push_back(
                {proto, 1, units_[id].x, units_[id].y, units_[id].player, id, false});
    }
    void set_spawn_offsets(int32_t proto, std::vector<std::pair<Fixed, Fixed>> offsets) {
        if (proto < 0) return;
        if (int32_t(spawn_offsets_.size()) <= proto) spawn_offsets_.resize(std::size_t(proto) + 1);
        spawn_offsets_[std::size_t(proto)] = std::move(offsets);
    }

    void set_larva_egg_proto(int32_t proto) {
        egg_proto_ = (proto >= 0 && proto < int32_t(spawn_protos_.size())) ? proto : -1;
        larva_egg_morph_ = egg_proto_ >= 0;
    }
    int spawner_brood(uint32_t id) const {
        int n = 0;
        for (const Unit& u : units_)
            if (u.alive && u.spawn_parent == id && !u.larva_injected) ++n;
        return n;
    }
    void brood_counts(uint32_t id, int& natural, int& total) const {
        natural = total = 0;
        for (const Unit& u : units_)
            if (u.alive && u.spawn_parent == id) {
                ++total;
                if (!u.larva_injected) ++natural;
            }
    }
    int larva_total(uint32_t id) const {
        int n = 0;
        for (const Unit& u : units_)
            if (u.alive && u.spawn_parent == id) ++n;
        return n;
    }

    bool inject_pending(uint32_t id) const {
        return id < units_.size() && units_[id].inject_proto >= 0;
    }

    bool train_larva(uint32_t larva, const Unit& proto, Fixed build_time,
                     int32_t mineral_cost, int32_t gas_cost) {
        if (larva >= units_.size()) return false;
        Unit& lv = units_[larva];
        if (!lv.alive || lv.spawn_parent == kNoTarget) return false;
        const uint32_t hall = lv.spawn_parent;
        if (hall >= units_.size()) return false;
        Player& pl = player(lv.player);
        if (pl.minerals < mineral_cost || pl.gas < gas_cost) return false;
        const Fixed hx = lv.x, hy = lv.y;
        static const bool kLarvaCheckOld = std::getenv("OMC_LARVA_CHECK_OLD") != nullptr;
        lv.alive = false;
        const bool was_internal = in_step_;
        in_step_ = true;
        const bool queued = queue_train_at(hall, proto, mineral_cost, gas_cost, build_time, hx, hy);
        in_step_ = was_internal;
        if (!queued && !kLarvaCheckOld) {
            lv.alive = true;
            return false;
        }
        if (reporting()) {
            Command cmd;
            cmd.kind = CommandKind::TrainLarva;
            cmd.proto = proto;
            cmd.build_time = build_time;
            cmd.mineral_cost = mineral_cost;
            cmd.gas_cost = gas_cost;
            report_command(larva, cmd);
        }
        return queued;
    }

    bool warp_train(uint32_t gate, const Unit& proto, Fixed tx, Fixed ty, Fixed forming_time,
                    Fixed cooldown, int32_t mineral_cost, int32_t gas_cost) {
        if (gate >= units_.size()) return false;
        Unit& g = units_[gate];
        if (!g.alive || g.warp_cd.raw() > 0 || proto.hp_max.raw() <= 0) return false;
        const int32_t owner = g.player;
        if (!unit_allowed(owner, proto.catalog_id)) {
            refuse(owner, CmdError::TechRequirementsNotMet);
            return false;
        }
        if (!powered_at(tx, ty, owner)) return false;
        Player& pl = player(owner);
        if (pl.minerals < mineral_cost || pl.gas < gas_cost) return false;
        if (!supply_room(owner, proto.supply_uses)) {
            refuse(owner, CmdError::NotEnoughFood);
            return false;
        }
        pl.minerals -= mineral_cost;
        pl.gas -= gas_cost;
        g.warp_cd = cooldown;
        Unit u = proto;
        u.player = owner;
        u.x = tx;
        u.y = ty;
        const uint32_t id = add_unit(u);
        start_construction(id, forming_time, units_[id].hp_max);
        units_[id].warp_forming = true;
        return true;
    }
    bool warp_ready(uint32_t gate) const {
        return gate < units_.size() && units_[gate].alive && units_[gate].warp_cd.raw() <= 0;
    }

    bool field_covers(const Unit& s, Fixed x, Fixed y, int32_t player) const {
        if (!s.alive || s.constructing || s.power_radius.raw() <= 0 || !are_allied(s.player, player))
            return false;
        const Fixed dx = x - s.x, dy = y - s.y;
        if (dx * dx + dy * dy > sq(s.power_radius)) return false;
        if (!s.power_reaches_higher && nav_.configured()) {
            int sx = 0, sy = 0, tx = 0, ty = 0;
            nav_.to_cell(s.x, s.y, sx, sy);
            nav_.to_cell(x, y, tx, ty);
            if (nav_.level_cell(tx, ty) > nav_.level_cell(sx, sy)) return false;
        }
        return true;
    }

    bool powered_at(Fixed x, Fixed y, int32_t player) const {
        for (const Unit& s : units_)
            if (field_covers(s, x, y, player)) return true;
        return false;
    }

    int enabler_level_at(Fixed x, Fixed y, int32_t player) const {
        int lvl = 0;
        for (const Unit& s : units_) {
            if (!s.alive || s.constructing || s.enabler_radius.raw() <= 0 || s.enabler_level <= lvl ||
                !are_allied(s.player, player))
                continue;
            const Fixed dx = x - s.x, dy = y - s.y;
            if (dx * dx + dy * dy <= sq(s.enabler_radius)) lvl = s.enabler_level;
        }
        return lvl;
    }

    int field_level(const Unit& s) const {
        const int base = s.power_level > 0 ? s.power_level : 1;
        if (s.power_boost_min <= 0 || s.power_boost_level <= base) return base;
        return enabler_level_at(s.x, s.y, s.player) >= s.power_boost_min ? s.power_boost_level : base;
    }

    int power_level_at(Fixed x, Fixed y, int32_t player) const {
        int lvl = 0;
        for (const Unit& s : units_)
            if (field_covers(s, x, y, player)) lvl = std::max(lvl, field_level(s));
        return lvl;
    }

    int cargo_used(uint32_t transport) const {
        int n = 0;
        for (const Unit& u : units_)
            if (u.alive && u.loaded && holds(transport, u)) n += u.cargo_size;
        return n;
    }
    bool holds(uint32_t transport, const Unit& u) const {
        if (u.transport_id == transport) return true;
        if (transport >= units_.size() || u.transport_id >= units_.size()) return false;
        const Unit& t = units_[transport];
        const Unit& c = units_[u.transport_id];
        return t.player_hold && c.player_hold && c.alive && t.alive && t.player == c.player;
    }
    bool load_unit(uint32_t transport, uint32_t unit) {
        if (transport >= units_.size() || unit >= units_.size() || transport == unit) return false;
        Unit& t = units_[transport];
        Unit& u = units_[unit];
        if (!t.alive || !u.alive || t.cargo_space <= 0 || u.loaded || u.cargo_size <= 0) return false;
        if (t.max_cargo_size > 0 && u.cargo_size > t.max_cargo_size) return false;
        if (boarding_suppressed(u)) return false;
        if (t.load_require_race >= 0 && u.race_index != t.load_require_race) return false;
        if (!t.load_require_types.empty()) {
            bool ok = false;
            for (const std::string& id : t.load_require_types)
                if (id == u.catalog_id) { ok = true; break; }
            if (!ok) return false;
        }
        for (const std::string& id : t.load_exclude_types)
            if (id == u.catalog_id) return false;
        for (std::uint32_t beh : t.load_block_behaviors)
            for (const BehaviorInstance& b : u.behaviors)
                if (b.src == beh && (b.permanent || b.timer.raw() > 0)) return false;
        if (cargo_used(transport) + u.cargo_size > t.cargo_space) return false;
        u.loaded = true;
        u.transport_id = transport;
        return true;
    }
    int unload_all_at(uint32_t transport, Fixed atx, Fixed aty) {
        if (transport >= units_.size() || !units_[transport].alive) return 0;
        if (transport_disabled(units_[transport])) return 0;
        static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1};
        static const int DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
        int n = 0;
        for (Unit& u : units_) {
            if (!u.alive || !u.loaded || !holds(transport, u)) continue;
            u.loaded = false;
            u.transport_id = kNoTarget;
            u.x = atx + Fixed::from_int(DX[n & 7]);
            u.y = aty + Fixed::from_int(DY[n & 7]);
            grid_touch(u);
            ++n;
        }
        return n;
    }
    std::vector<uint32_t> passengers(uint32_t transport) const {
        std::vector<uint32_t> out;
        if (transport >= units_.size() || !units_[transport].alive) return out;
        for (const Unit& u : units_)
            if (u.alive && u.loaded && holds(transport, u)) out.push_back(u.id);
        return out;
    }
    uint32_t unload_one(uint32_t transport, int slot) {
        if (transport < units_.size() && transport_disabled(units_[transport])) return kNoTarget;
        const std::vector<uint32_t> hold = passengers(transport);
        if (slot < 0 || std::size_t(slot) >= hold.size()) return kNoTarget;
        static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1};
        static const int DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
        Unit& p = units_[hold[std::size_t(slot)]];
        p.loaded = false;
        p.transport_id = kNoTarget;
        p.x = units_[transport].x + Fixed::from_int(DX[slot & 7]);
        p.y = units_[transport].y + Fixed::from_int(DY[slot & 7]);
        return p.id;
    }
    uint32_t unload_next(uint32_t transport, int ring) {
        if (transport >= units_.size() || !units_[transport].alive) return kNoTarget;
        static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1};
        static const int DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
        for (Unit& u : units_) {
            if (!u.alive || !u.loaded || !holds(transport, u)) continue;
            u.loaded = false;
            u.transport_id = kNoTarget;
            const bool under = ring == 0;
            u.x = units_[transport].x + (under ? Fixed() : Fixed::from_int(DX[ring & 7]));
            u.y = units_[transport].y + (under ? Fixed() : Fixed::from_int(DY[ring & 7]));
            grid_touch(u);
            return u.id;
        }
        return kNoTarget;
    }
    int unload_all(uint32_t transport) {
        if (transport >= units_.size()) return 0;
        if (units_[transport].alive && units_[transport].speed.raw() <= 0 &&
            !transport_disabled(units_[transport])) {
            int n = 0;
            for (Unit& u : units_) {
                if (!u.alive || !u.loaded || !holds(transport, u)) continue;
                u.loaded = false;
                u.transport_id = kNoTarget;
                train_exit_point(units_[transport], u.radius, u.x, u.y);
                ++n;
            }
            return n;
        }
        return unload_all_at(transport, units_[transport].x, units_[transport].y);
    }

    uint64_t state_hash() const;
    std::vector<HashMark> state_hash_sections() const;
    uint64_t state_hash_marked(std::vector<HashMark>* marks) const;
    static bool state_hash_wide_old();
    uint64_t state_hash_state(uint64_t h) const;

    const std::vector<Unit>& units() const { return units_; }
    struct SelectionHandoff {
        uint32_t from, to;
        bool groups;
    };
    std::vector<SelectionHandoff> take_selection_handoffs() { return std::exchange(selection_handoffs_, {}); }
    int tick() const { return tick_; }
    static constexpr int kScanPeriod = 6;
    void set_scan_phase(bool on) { scan_phase_ = on; }
    bool scan_phase() const { return scan_phase_; }
    bool scan_due(uint32_t id, int tick) const {
        return !scan_phase_ || (tick + int(id % uint32_t(kScanPeriod))) % kScanPeriod == 0;
    }

    int32_t charge_pool_count(int32_t player, const std::string& link, int32_t start, int32_t max, int start_ticks,
                              int use_ticks) const {
        ChargePool p = find_charge_pool(player, link) ? *find_charge_pool(player, link)
                                                      : fresh_charge_pool(player, link, start, max, start_ticks, use_ticks);
        advance_charge_pool(p, tick_);
        return p.count;
    }
    bool charge_pool_take(int32_t player, const std::string& link, int32_t start, int32_t max, int start_ticks,
                          int use_ticks, int32_t n) {
        ChargePool* p = find_charge_pool_mut(player, link);
        if (!p) {
            charge_pools_.push_back(fresh_charge_pool(player, link, start, max, start_ticks, use_ticks));
            p = &charge_pools_.back();
        }
        advance_charge_pool(*p, tick_);
        if (p->count < n) return false;
        const bool was_full = p->next_tick < 0;
        p->count -= n;
        if (was_full && p->count < p->max && p->use_ticks > 0) p->next_tick = tick_ + p->use_ticks;
        return true;
    }
    int alive_count(int player) const;
    int defeat_holders(int player) const;
    bool defeat_rule_authored() const { return defeat_rule_authored_; }

    CreepSystem& creep() { return creep_; }
    const CreepSystem& creep() const { return creep_; }
    void register_creep_mask(std::string catalog_id, std::vector<std::pair<int32_t, int32_t>> mask) {
        creep_masks_[std::move(catalog_id)] = std::move(mask);
    }

    void register_attack_spawn(std::string catalog_id, int32_t proto_idx, int32_t count) {
        attack_spawn_reg_[std::move(catalog_id)] = {proto_idx, count};
    }

    void register_interceptor_arm(std::string catalog_id, int32_t proto_idx, int32_t count,
                                  int32_t count_max, Fixed leash, Fixed build_time, Fixed launch_range = Fixed()) {
        InterceptorArm a;
        a.proto_idx = proto_idx;
        a.count = count;
        a.count_max = count_max;
        a.leash = leash;
        a.build_time = build_time;
        a.launch_range = launch_range;
        interceptor_arm_reg_[std::move(catalog_id)] = a;
    }
    void register_interceptor_launch(const std::string& catalog_id, std::vector<Fixed> periods, int32_t count,
                                     std::string up_id, std::vector<Fixed> up_periods) {
        auto it = interceptor_arm_reg_.find(catalog_id);
        if (it == interceptor_arm_reg_.end()) return;
        it->second.launch_periods = std::move(periods);
        it->second.launch_count = count;
        it->second.launch_up = std::move(up_id);
        it->second.launch_periods_up = std::move(up_periods);
    }
    void register_interceptor_external(const std::string& catalog_id, std::vector<Fixed> angles) {
        auto it = interceptor_arm_reg_.find(catalog_id);
        if (it != interceptor_arm_reg_.end()) it->second.ext_angles = std::move(angles);
    }
    void register_interceptor_hangar(const std::string& catalog_id, int32_t queue_size, int32_t minerals,
                                     int32_t gas, bool auto_build, bool auto_build_on, bool show_status) {
        auto it = interceptor_arm_reg_.find(catalog_id);
        if (it == interceptor_arm_reg_.end()) return;
        it->second.queue_size = queue_size;
        it->second.minerals = minerals;
        it->second.gas = gas;
        it->second.auto_build = auto_build;
        it->second.auto_build_on = auto_build_on;
        it->second.show_status = show_status;
    }
    bool hangar_enqueue(uint32_t carrier);
    bool hangar_cancel_slot(uint32_t carrier, int slot);
    int32_t hangar_queued(uint32_t carrier) const;
    int32_t hangar_stock(uint32_t carrier) const;
    bool hangar_auto_build(uint32_t carrier) const;
    bool set_hangar_auto_build(uint32_t carrier, bool on);
    void hangar_view(uint32_t carrier, std::vector<QueueSlotView>& out) const;
    void step_interceptors(Fixed dt);
    bool attack_target_refused(const Unit& u, const Unit& o) const {
        if (power_disabled(u)) return true;
        if (u.wpn_damage.raw() <= 0 && u.wpn2_damage.raw() <= 0 && !hosts_interceptors(u.id))
            return true;
        const uint32_t plane_bit = o.flying ? 2u : 1u;
        const bool w1 = !weapon_disabled(u, u.wpn_tag) && (u.wpn_damage.raw() > 0 || hosts_interceptors(u.id)) &&
                        (u.wpn_target_filter & plane_bit) != 0;
        const bool w2 = !weapon_disabled(u, u.wpn2_tag) && u.wpn2_damage.raw() > 0 && (u.wpn2_target_filter & plane_bit) != 0;
        if (!w1 && !w2) return true;
        if (o.attributes & kAttrStructure) {
            const bool w1_ok = w1 && !u.wpn_target_no_structure;
            const bool w2_ok = w2 && !u.wpn2_target_no_structure;
            if (!w1_ok && !w2_ok) return true;
        }
        return false;
    }
    bool hosts_interceptors(uint32_t id) const {
        for (const auto& c : carriers_)
            if (c.carrier == id) return true;
        return false;
    }
    int interceptors_deployed(uint32_t carrier) const {
        for (const Carrier& c : carriers_)
            if (c.carrier == carrier) {
                int n = 0;
                for (uint32_t id : c.wing)
                    if (id < units_.size() && units_[id].alive && !units_[id].loaded) ++n;
                return n;
            }
        return 0;
    }
    std::size_t carrier_count() const { return carriers_.size(); }

    void register_nova_launch(std::string catalog_id, Fixed speed, Fixed radius, Fixed damage,
                              Fixed shield_bonus, Fixed duration, Fixed cooldown = Fixed()) {
        nova_launch_reg_[std::move(catalog_id)] =
            NovaArm{speed, radius, damage, shield_bonus, duration, cooldown};
    }
    bool launch_nova(uint32_t caster, Fixed tx, Fixed ty);
    static constexpr int32_t nova_cooldown_slot() { return kNovaCooldownSlot; }
    void step_nova(Fixed dt);
    struct NovaBody {
        float x = 0.0f, y = 0.0f, tx = 0.0f, ty = 0.0f, age = 0.0f;
        int32_t owner = -1;
        uint32_t caster = kNoTarget;
    };
    std::vector<NovaBody> nova_bodies() const;
    int novas_active() const {
        int k = 0;
        for (const Nova& n : novas_)
            if (n.active) ++k;
        return k;
    }

    void set_gather_dock_footprint(bool on) { gather_dock_footprint_ = on; }
    void set_separation_respects_nav(bool on) { sep_respects_nav_ = on; }
    void set_pull_with_radius(bool on) { pull_with_radius_ = on; }
    void set_acquire_skips_neutral(bool on) { acquire_skips_neutral_ = on; }
    void set_raise_evicts(bool on) { raise_evicts_ = on; }
    void set_exit_open_spot(bool on) { exit_open_spot_ = on; }
    void set_spawn_open_spot(bool on) { spawn_open_spot_ = on; }
    void set_return_dock_footprint(bool on) { return_dock_footprint_ = on; }
    void set_gather_bounce(bool on) { gather_bounce_ = on; }
    void set_cargo_idle_without_dropoff(bool on) { cargo_idle_without_dropoff_ = on; }
    void set_unstick_bodies(bool on) { unstick_bodies_ = on; }
    void set_disc_slide(bool on) { disc_slide_ = on; }
    void set_rest_push_collide(bool on) { rest_push_collide_ = on; }
    void set_sep_push_rules(bool on) { sep_push_rules_ = on; }
    void set_level_guard(bool on) { level_guard_ = on; }
    void set_level_heights(std::vector<Fixed> h) { level_heights_ = std::move(h); }
    const std::vector<Fixed>& level_heights() const { return level_heights_; }
    void set_closed_step_replan(bool on) { closed_step_replan_ = on; }
    void set_path_lookahead(bool on) { path_lookahead_ = on; }
    void set_wall_minor_slide(bool on) { wall_minor_slide_ = on; }
    void set_gather_even(bool on) { gather_even_ = on; }
    void set_builder_orphan_cancel(bool on) { builder_orphan_cancel_ = on; }
    bool separation_respects_nav() const { return sep_respects_nav_; }
    static bool default_gas_worker_inside();
    void set_research_queue(bool on) { research_queue_ = on; }
    bool research_queue() const { return research_queue_; }
    void set_research_dies_with_host(bool on) { research_dies_with_host_ = on; }
    bool research_dies_with_host() const { return research_dies_with_host_; }
    struct LostResearch {
        int32_t player = 0;
        std::string id;
        uint32_t producer = kNoTarget;
    };
    std::vector<LostResearch> take_lost_research() {
        std::vector<LostResearch> out;
        out.swap(research_lost_);
        return out;
    }
    void set_gas_worker_inside(bool on) { gas_worker_inside_ = on; }
    bool gas_worker_inside() const { return gas_worker_inside_; }
    static bool default_gas_harvest_ordered();
    static bool default_cargo_hidden();
    static bool default_cliff_leap();
    static bool default_morph_vital_fraction();
    static bool default_path_nearest_fallback();
    void set_path_nearest_fallback(bool on) { path_nearest_fallback_ = on; }
    void set_stall_unreachable(bool on) { stall_unreachable_ = on; }
    void set_stall_path_progress(bool on) { stall_path_progress_ = on; }
    void set_stall_engaged_hold(bool on) { stall_engaged_hold_ = on; }
    void set_smart_structure_contact(bool on) { smart_structure_contact_ = on; }
    void set_smart_lowered_open(bool on) { smart_lowered_open_ = on; }
    Fixed footprint_gap(const Unit& t, Fixed x, Fixed y) const;
    bool min_range_by_footprint(const Unit& t) const;
    bool attack_too_close(const Unit& u, const Unit& t) const;
    void set_morph_vital_fraction(bool on) { morph_vital_fraction_ = on; }
    void set_cliff_leap(bool on) { cliff_leap_ = on; }
    bool cliff_leap() const { return cliff_leap_; }
    void set_cargo_hidden(bool on) { cargo_hidden_ = on; }
    bool cargo_hidden() const { return cargo_hidden_; }
    void set_gas_harvest_ordered(bool on) { gas_harvest_ordered_ = on; }
    bool gas_harvest_ordered() const { return gas_harvest_ordered_; }
    bool gas_node_harvestable(const Unit& n, int32_t player) const {
        return n.alive && n.is_gas && !n.resource_raw && n.resource_left > 0 && (n.player < 0 || n.player == player);
    }
    void set_exact_build_progress(bool on) { exact_build_progress_ = on; }
    void set_accelerating_movers(bool on) { accelerating_movers_ = on; }
    void set_turret_aim(bool on) { turret_aim_ = on; }
    std::uint32_t turret_aim_target(std::uint32_t unit) const {
        for (const TurretAim& a : turret_aims_)
            if (a.unit == unit) return a.target;
        return kNoTarget;
    }
    void set_death_reveal(bool on) { death_reveal_enabled_ = on; }
    bool death_reveal_enabled() const { return death_reveal_enabled_; }

    void enable_building_burndown(bool on = true) { building_burndown_enabled_ = on; }
    bool building_burndown_enabled() const { return building_burndown_enabled_; }

    void enable_multi_hit_armor(bool on = true) { multi_hit_armor_ = on; }
    bool multi_hit_armor() const { return multi_hit_armor_; }

    void enable_target_priority(bool on = true) { target_priority_ = on; }
    bool target_priority() const { return target_priority_; }

    void enable_flee_response(bool on = true) { flee_response_enabled_ = on; }
    bool flee_response_enabled() const { return flee_response_enabled_; }
    const DeathReveal& death_reveal() const { return death_reveal_; }
    bool death_revealed(int32_t player, Fixed x, Fixed y) const { return death_reveal_.covers(player, x, y); }

    const ScanSweep& scan_sweep() const { return scan_sweep_; }

    struct ScriptRevealer {
        int32_t player = -1;
        bool enabled = true;
        bool removed = false;
        int w = 0, h = 0;
        std::vector<std::uint8_t> cells;
    };
    int add_script_revealer(int32_t player, int w, int h, std::vector<std::uint8_t> cells) {
        ScriptRevealer r;
        r.player = player;
        r.w = w;
        r.h = h;
        r.cells = std::move(cells);
        script_revealers_.push_back(std::move(r));
        return int(script_revealers_.size()) - 1;
    }
    void set_script_revealer(int id, bool enabled) {
        if (id >= 0 && std::size_t(id) < script_revealers_.size()) script_revealers_[std::size_t(id)].enabled = enabled;
    }
    void remove_script_revealer(int id) {
        if (id < 0 || std::size_t(id) >= script_revealers_.size()) return;
        script_revealers_[std::size_t(id)].removed = true;
        script_revealers_[std::size_t(id)].cells.clear();
    }
    const std::vector<ScriptRevealer>& script_revealers() const { return script_revealers_; }
    bool script_revealed(int32_t player, Fixed x, Fixed y) const {
        if (script_revealers_.empty()) return false;
        const int cx = x.floor(), cy = y.floor();
        for (const ScriptRevealer& r : script_revealers_) {
            if (!r.enabled || r.removed || !are_allied(r.player, player)) continue;
            if (cx < 0 || cy < 0 || cx >= r.w || cy >= r.h) continue;
            if (r.cells[std::size_t(cy) * std::size_t(r.w) + std::size_t(cx)]) return true;
        }
        return false;
    }
    int drop_scan(Fixed x, Fixed y, Fixed radius, Fixed duration, int32_t player = -1, bool detect = false,
                  std::uint32_t follow = kNoTarget) {
        return scan_sweep_.drop(x, y, radius, duration, player, detect, follow);
    }
    void follow_scans();
    bool scan_reveals(int32_t player, Fixed x, Fixed y, bool need_detect) const {
        for (const ScanSweep::Scan& s : scan_sweep_.all()) {
            if (s.player < 0 || player < 0 || !are_allied(s.player, player)) continue;
            if (need_detect && !s.detect) continue;
            const Fixed dx = x - s.x, dy = y - s.y;
            if (dx * dx + dy * dy <= sq(s.radius)) return true;
        }
        return false;
    }

    NavGrid& nav() { return nav_; }
    const NavGrid& nav() const { return nav_; }
    const std::vector<std::uint16_t>& nav_claims() const { return nav_claims_; }

    TerrainMap& placement() { return placement_; }
    const TerrainMap& placement() const { return placement_; }
    bool can_place_past_hidden(const TerrainMap& t, int fx, int fy, int fw, int fh, bool ignore_buildable) const;
    bool repair_target_ok(uint32_t worker, uint32_t target) const;

    void set_separation(bool on) { separation_ = on; }
    bool separation() const { return separation_; }

    void set_fog_acquire(bool on) { fog_acquire_ = on; }
    void set_spatial_grid(bool on) { grid_on_ = on; }
    bool spatial_grid() const { return grid_on_; }
    void set_spatial_grid_audit(bool on) { grid_audit_ = on; }
    uint64_t spatial_grid_queries() const { return grid_queries_; }
    uint64_t spatial_grid_stale() const { return grid_stale_; }
    bool fog_acquire() const { return fog_acquire_; }
    void set_target_sort(bool on) { target_sort_ = on; }
    bool target_sort() const { return target_sort_; }

    void set_attack_windup(bool on) { attack_windup_ = on; }
    bool attack_windup() const { return attack_windup_; }
    void set_projectile_travel(bool on) { projectile_travel_ = on; }
    bool projectile_travel() const { return projectile_travel_; }
    void enable_point_defense(bool on = true) { point_defense_enabled_ = on; }
    bool point_defense_enabled() const { return point_defense_enabled_; }
    void set_train_affordability(bool on) { train_affordability_ = on; }
    bool train_affordability() const { return train_affordability_; }
    void set_reserve_supply(bool on) { reserve_supply_ = on; }
    bool reserve_supply() const { return reserve_supply_; }
    void set_turn_limit(bool on) { turn_limit_ = on; }
    bool turn_limit() const { return turn_limit_; }
    void set_acceleration(bool on) { acceleration_ = on; }
    bool acceleration() const { return acceleration_; }
    long long nav_plans() const { return nav_plans_; }
    long long nav_plan_failures() const { return nav_plan_failures_; }
    void set_arc_movement(bool on) { arc_movement_ = on; }
    bool arc_movement() const { return arc_movement_; }

    void set_leash(bool on, Fixed radius = Fixed(), Fixed reset = Fixed()) {
        leash_ = on;
        leash_radius_ = radius;
        leash_reset_ = reset;
    }
    Fixed leash_radius() const { return leash_radius_; }
    Fixed leash_reset_radius() const { return leash_reset_; }
    void set_call_for_help(Fixed radius, Fixed period) {
        help_radius_ = radius;
        help_period_ = period;
    }
    Fixed call_for_help_radius() const { return help_radius_; }
    Fixed call_for_help_period() const { return help_period_; }
    void set_attack_reveal(Fixed seconds) { attack_reveal_time_ = seconds; }
    Fixed attack_reveal_time() const { return attack_reveal_time_; }
    int last_progress_tick() const { return last_progress_tick_; }
    void note_progress() { last_progress_tick_ = tick_; }
    bool leash() const { return leash_; }
    void set_backswing(bool on) { backswing_ = on; }
    bool backswing() const { return backswing_; }
    void set_fire_while_moving(bool on) { fwm_ = on; }
    bool fire_while_moving_enabled() const { return fwm_; }
    bool visible_to(int32_t player, const Unit& target) const;

    void register_watchtower(uint32_t tower_id, Fixed capture_radius, bool same_cliff = false,
                             bool skip_uncommandable = false) {
        watchtowers_.push_back(
            Watchtower{tower_id, sq(capture_radius), -1, same_cliff, skip_uncommandable});
    }
    void configure_watchtowers(Fixed capture_radius, bool same_cliff, bool skip_uncommandable) {
        for (Watchtower& wt : watchtowers_) {
            wt.capture_r2 = sq(capture_radius);
            wt.same_cliff = same_cliff;
            wt.skip_uncommandable = skip_uncommandable;
        }
    }
    void update_watchtowers();

    std::uint16_t* nav_claim_slot(int x, int y) {
        if (!nav_.in_bounds(x, y)) return nullptr;
        const std::size_t n = std::size_t(nav_.width()) * std::size_t(nav_.height());
        if (nav_claims_.size() != n) nav_claims_.assign(n, 0);
        return &nav_claims_[std::size_t(y) * std::size_t(nav_.width()) + std::size_t(x)];
    }
    bool claim_nav_cell(int x, int y, bool over_ff = false) {
        if (!nav_.in_bounds(x, y)) return false;
        std::uint16_t* c = nav_claim_slot(x, y);
        if (*c == 0) {
            if (nav_.is_blocked_cell(x, y)) return false;
            nav_.set_blocked(x, y, true);
        } else if (over_ff && !(nav_.has_ff() && nav_.is_ff_cell(x, y))) {
            return false;
        } else if (!over_ff && nav_.has_ff() && nav_.is_ff_cell(x, y)) {
            nav_.mark_ff(x, y, false);
        }
        ++*c;
        return true;
    }
    bool release_nav_cell(int x, int y) {
        if (!nav_.in_bounds(x, y)) return false;
        std::uint16_t* c = nav_claim_slot(x, y);
        if (*c > 1) {
            --*c;
            return false;
        }
        *c = 0;
        nav_.set_blocked(x, y, false);
        if (nav_.has_cuts()) nav_.set_corner_cut(x, y, 0, Fixed());
        return true;
    }
    bool wall_corner_old() const { return !wall_corner_; }
    bool wall_fit_radius_old() const { return !wall_fit_; }
    bool wall_gap_slack_old() const { return !wall_gap_slack_; }
    void set_wall_rules(bool corner, bool fit) {
        wall_corner_ = corner;
        wall_fit_ = fit;
    }
    void set_wall_gap_slack(bool on) { wall_gap_slack_ = on; }
    void set_wall_fit_tol(bool on) { wall_fit_tol_ = on; }
    void arm_spawner(uint32_t id) {
        if (id < units_.size()) arm_spawner_on_completion(units_[id]);
    }
    void set_crowd_chain_wait(int ticks) { crowd_chain_wait_ = ticks < 0 ? 0 : ticks; }
    int crowd_chain_wait() const { return crowd_chain_wait_; }
    Fixed wall_gap_slack() const { return wall_gap_slack_ ? kNavGapSlack : Fixed(); }
    Fixed wall_fit_radius(const Unit& u) const {
        if (!wall_fit_ || u.inner_radius.raw() <= 0 || u.inner_radius >= u.radius) return u.radius;
        return u.inner_radius;
    }
    bool wall_corner_ = std::getenv("OMC_WALL_CORNER_OLD") == nullptr;
    bool wall_fit_ = std::getenv("OMC_WALL_FIT_RADIUS_OLD") == nullptr;
    bool wall_gap_slack_ = std::getenv("OMC_WALL_GAP_SLACK_OLD") == nullptr;
    bool wall_contour_ = std::getenv("OMC_WALL_CONTOUR_OLD") == nullptr;
    bool wall_fit_tol_ = std::getenv("OMC_WALL_FIT_TOL_OLD") == nullptr;
    int crowd_chain_wait_ = std::getenv("OMC_CROWD_CHAIN_OLD") == nullptr ? 4 : 0;
    void mark_footprint_corners(const std::vector<std::pair<int, int>>& cells, Fixed cut) {
        if (cells.empty()) return;
        int x0 = cells[0].first, x1 = x0, y0 = cells[0].second, y1 = y0;
        for (const auto& [x, y] : cells) {
            x0 = std::min(x0, x);
            x1 = std::max(x1, x);
            y0 = std::min(y0, y);
            y1 = std::max(y1, y);
        }
        if (cells.size() != std::size_t((x1 - x0 + 1) * (y1 - y0 + 1))) return;
        for (int k = 0; k < 4; ++k) {
            const int x = (k & 1) ? x1 : x0, y = (k & 2) ? y1 : y0;
            uint8_t corners = uint8_t(1u << k);
            if (x0 == x1) corners |= uint8_t(1u << (k ^ 1));
            if (y0 == y1) corners |= uint8_t(1u << (k ^ 2));
            if (x0 == x1 && y0 == y1) corners = 15;
            nav_.set_corner_cut(x, y, corners, cut);
        }
        if (cut <= Fixed::from_int(1)) return;
        const int w = x1 - x0 + 1, h = y1 - y0 + 1;
        for (int k = 0; k < 4; ++k) {
            const int sx = (k & 1) ? -1 : 1, sy = (k & 2) ? -1 : 1;
            const int cx0 = (k & 1) ? x1 : x0, cy0 = (k & 2) ? y1 : y0;
            for (int j = 0; j < h; ++j)
                for (int i = 0; i < w; ++i) {
                    if (i + j == 0) continue;
                    const Fixed c = cut - Fixed::from_int(i + j);
                    if (c.raw() <= 0) continue;
                    if (i * 2 >= w || j * 2 >= h) continue;
                    nav_.set_corner_cut(cx0 + sx * i, cy0 + sy * j, uint8_t(1u << k), c);
                }
        }
    }
    void register_destructible(uint32_t unit_id, int cx0, int cy0, int cx1, int cy1) {
        Destructible d;
        d.id = unit_id;
        for (int y = cy0; y <= cy1; ++y)
            for (int x = cx0; x <= cx1; ++x)
                if (claim_nav_cell(x, y)) d.cells.emplace_back(x, y);
        destructibles_.push_back(std::move(d));
    }
    void register_destructible_cells(uint32_t unit_id, const std::vector<std::pair<int, int>>& cells) {
        Destructible d;
        d.id = unit_id;
        for (const auto& [x, y] : cells)
            if (claim_nav_cell(x, y)) d.cells.emplace_back(x, y);
        destructibles_.push_back(std::move(d));
    }
    void register_footprint_block(uint32_t id) {
        if (id >= units_.size() || !nav_.configured()) return;
        const Unit& u = units_[id];
        if (!u.footprint_offsets.empty()) {
            int ocx, ocy;
            nav_.to_cell(u.x, u.y, ocx, ocy);
            std::vector<std::pair<int, int>> cells;
            cells.reserve(u.footprint_offsets.size());
            for (const auto& [dx, dy] : u.footprint_offsets)
                cells.emplace_back(ocx + int(dx), ocy + int(dy));
            register_destructible_cells(id, cells);
            if (u.footprint_cut.raw() > 0 && !wall_corner_old()) {
                mark_footprint_corners(destructibles_.back().cells, u.footprint_cut);
            } else if (!wall_corner_old() && wall_contour_ && u.footprint_cuts4.size() == u.footprint_offsets.size()) {
                const std::vector<std::pair<int, int>>& mine = destructibles_.back().cells;
                for (std::size_t i = 0; i < cells.size(); ++i) {
                    if (!u.footprint_cuts4[i] || std::find(mine.begin(), mine.end(), cells[i]) == mine.end()) continue;
                    Fixed c4[4];
                    for (int k = 0; k < 4; ++k) c4[k] = Fixed::from_raw(int32_t((u.footprint_cuts4[i] >> (8 * k)) & 255u) << 8);
                    nav_.set_corner_cuts4(cells[i].first, cells[i].second, c4);
                }
            }
        } else if (u.radius.raw() > 0) {
            int cx0, cy0, cx1, cy1;
            nav_.to_cell(u.x - u.radius, u.y - u.radius, cx0, cy0);
            nav_.to_cell(u.x + u.radius, u.y + u.radius, cx1, cy1);
            register_destructible(id, cx0, cy0, cx1, cy1);
        }
    }
    void update_destructibles();

    void register_conjoined_group(std::vector<uint32_t> members, int32_t debris_proto = -1) {
        if (members.size() >= 2) conjoined_.push_back(Conjoined{std::move(members), false, debris_proto});
    }
    void update_conjoined();

    std::size_t set_conjoined_debris_proto(int32_t proto) {
        for (Conjoined& g : conjoined_) g.debris_proto = proto;
        return conjoined_.size();
    }
    std::size_t conjoined_count() const { return conjoined_.size(); }

    void return_dead_carry();

    void release_dead_creep_sources();
    struct CreepHold {
        int32_t idx = -1;
        int32_t radius = 0;
        bool toggled = false;
        std::string type;
    };
    static CreepHold creep_hold(const Unit& u);
    void creep_follow_type(Unit& u, const CreepHold& was);

    int winner() const;

    int refresh_defeats();
    int32_t alliance_key(int32_t p) const {
        const int32_t t = team_of(p);
        return t >= 0 ? t : -(p + 2);
    }
    int32_t winning_team() const;

private:
    std::uint8_t hit_kind_ = kDamageKindSpell;
    std::uint8_t firing_death_ = 0;
    std::vector<HitEvent> hit_log_;
    bool event_tap_ = false;
    std::vector<TapOrder> tap_orders_;
    std::vector<HitEvent> tap_hits_;
    std::vector<ResourceEmptyEvent> resource_empty_log_;
    std::vector<LaunchEvent> launch_log_;
    struct ChargePool {
        int32_t player = -1;
        std::string link;
        int32_t count = 0, max = 0;
        int next_tick = -1;
        int use_ticks = 0;
    };
    std::vector<ChargePool> charge_pools_;
    std::vector<CastChargeSpec> cast_charges_;
    const ChargePool* find_charge_pool(int32_t player, const std::string& link) const {
        for (const ChargePool& p : charge_pools_)
            if (p.player == player && p.link == link) return &p;
        return nullptr;
    }
    ChargePool* find_charge_pool_mut(int32_t player, const std::string& link) {
        for (ChargePool& p : charge_pools_)
            if (p.player == player && p.link == link) return &p;
        return nullptr;
    }
    static ChargePool fresh_charge_pool(int32_t player, const std::string& link, int32_t start, int32_t max,
                                        int start_ticks, int use_ticks) {
        ChargePool p;
        p.player = player;
        p.link = link;
        p.max = max;
        p.count = start < max ? start : max;
        p.use_ticks = use_ticks;
        p.next_tick = (p.count < max && use_ticks > 0) ? start_ticks : -1;
        return p;
    }
    static void advance_charge_pool(ChargePool& p, int now) {
        while (p.next_tick >= 0 && p.next_tick <= now) {
            ++p.count;
            p.next_tick = (p.count < p.max && p.use_ticks > 0) ? p.next_tick + p.use_ticks : -1;
        }
    }
    bool defeat_rule_authored_ = false;
    void emit_death_reveal(const Unit& victim, uint32_t killer);

    struct Watchtower {
        uint32_t tower_id;
        Fixed capture_r2;
        int32_t owner = -1;
        bool same_cliff = false;
        bool skip_uncommandable = false;
    };
    std::vector<Watchtower> watchtowers_;

    struct Destructible {
        uint32_t id;
        std::vector<std::pair<int, int>> cells;
        bool cleared = false;
    };
    std::vector<Destructible> destructibles_;
    std::vector<std::uint16_t> nav_claims_;

    struct Conjoined {
        std::vector<uint32_t> members;
        bool collapsed = false;
        int32_t debris_proto = -1;
    };
    std::vector<Conjoined> conjoined_;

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
        std::vector<Fixed> launch_periods{};
        std::vector<Fixed> launch_periods_up{};
        std::string launch_up;
        int32_t launch_count = 0;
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
        std::vector<Fixed> ext_angles{};
        std::vector<Fixed> launch_periods{};
        std::vector<Fixed> launch_periods_up{};
        std::string launch_up;
        int32_t launch_count = 0;
        int32_t launch_idx = 0;
        Fixed launch_timer;
    };
    void step_hangar(Carrier& c, Fixed dt);
    void step_escorts(Carrier& c);
    void step_staggered_launch(Carrier& c, const Unit& host, uint32_t target, Fixed dt);
    std::unordered_map<std::string, InterceptorArm> interceptor_arm_reg_;
    struct SpawnerType { int32_t proto; int32_t cap; Fixed period; int32_t hard_cap; };
    std::unordered_map<std::string, SpawnerType> spawner_type_reg_;
    void arm_spawner_on_completion(Unit& u) {
        if (u.spawner_proto >= 0 || u.catalog_id.empty()) return;
        auto it = spawner_type_reg_.find(u.catalog_id);
        if (it == spawner_type_reg_.end()) return;
        const SpawnerType& t = it->second;
        if (t.proto < 0 || t.proto >= int32_t(spawn_protos_.size())) return;
        u.spawner_proto = t.proto;
        u.spawner_cap = t.cap;
        u.spawner_hard_cap = t.hard_cap;
        u.spawner_period = t.period;
        u.spawner_timer = Fixed();
    }
    std::deque<Carrier> carriers_;

    struct NovaArm {
        Fixed speed, radius, damage, shield_bonus, duration;
        Fixed cooldown;
    };
    static constexpr int32_t kNovaCooldownSlot = -1000;
    struct Nova {
        Fixed x, y, tx, ty;
        Fixed speed, radius, damage, shield_bonus;
        Fixed remaining, duration;
        int32_t owner = -1;
        uint32_t caster = kNoTarget;
        bool active = false;
    };
    std::unordered_map<std::string, NovaArm> nova_launch_reg_;
    std::vector<Nova> novas_;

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
    };

    struct WorkerBuild {
        uint32_t builder;
        Fixed x, y;
        Unit proto;
        Fixed build_time;
        Fixed arrive;
        BuildVerb verb = BuildVerb::Committed;
        int32_t mineral_cost = 0, gas_cost = 0;
    };
 public:
    Fixed site_half_extent(const Unit& proto) const;
    bool site_blocked(const Unit& proto, Fixed x, Fixed y, uint32_t skip) const;
    bool site_reserved(const Unit& proto, Fixed x, Fixed y, int32_t player, uint32_t skip_builder) const;
    void evict_from_site(const Unit& structure, uint32_t builder);
    void train_exit_point(const Unit& producer, Fixed unit_radius, Fixed& ox, Fixed& oy) const;
    bool body_overlaps_blocked(Fixed cx, Fixed cy, Fixed r) const;
    bool nearest_open_spot(Fixed& x, Fixed& y, Fixed r, bool avoid_nospawn = false) const;
    bool ground_nospawn_at(Fixed x, Fixed y) const;
 private:

    std::vector<Unit> units_;
    std::vector<uint32_t> scan_ids_;
    size_t scan_count() const { return in_step_ ? scan_ids_.size() : units_.size(); }
    uint32_t scan_id(size_t k) const { return in_step_ ? scan_ids_[k] : uint32_t(k); }
    static bool spatial_grid_default();
    bool grid_on_ = spatial_grid_default();
    bool grid_live_ = false;
    bool grid_audit_ = false;
    mutable uint64_t grid_queries_ = 0;
    mutable uint64_t grid_stale_ = 0;
    SpatialGrid grid_;
    Fixed grid_max_radius_, grid_max_sight_, grid_max_detect_;
    mutable std::vector<uint32_t> grid_cands_;
    void grid_build();
    void grid_bounds(const Unit& u) {
        if (u.radius > grid_max_radius_) grid_max_radius_ = u.radius;
        if (u.sight > grid_max_sight_) grid_max_sight_ = u.sight;
        if (u.detect_range > grid_max_detect_) grid_max_detect_ = u.detect_range;
    }
    void grid_touch(const Unit& u) {
        if (!grid_live_ || !grid_.contains(u.id)) return;
        grid_.move(u.id, u.x, u.y);
        grid_bounds(u);
    }
    void grid_add(const Unit& u) {
        if (!grid_live_) return;
        grid_.insert(u.id, u.x, u.y);
        grid_bounds(u);
    }
    void grid_audit() const;
    std::vector<Player> players_;
    Player no_bank_;
    std::vector<Fixed> supply_ceiling_;
    std::vector<Pending> pending_;
    std::vector<WorkerBuild> worker_builds_;
    std::unordered_map<uint32_t, Unit> morph_founder_;
    std::unordered_map<uint32_t, Unit> morph_origin_;
    void morph_become(Unit& u, int32_t proto, bool vitals);
    void morph_vitals(Unit& u, int32_t proto);
    void morph_finish(Unit& u);
    std::vector<PersistentInstance> persistents_;
    std::vector<HealerInstance> healers_;
    std::vector<StatModInstance> stat_mods_;
    std::vector<KnockImpulse> knockbacks_;
    std::vector<ForceFieldInstance> force_fields_;
    bool presentation_log_ = false;
    std::vector<PresentationEvent> presentation_events_;
    std::uint64_t presentation_seq_ = 0;
    struct DelayedPresentation {
        Fixed left;
        PresentationEvent e;
    };
    std::vector<DelayedPresentation> presentation_delayed_;
    std::uint64_t log_presentation(std::uint32_t tag, bool stop, std::uint64_t instance, std::uint32_t source,
                                   std::uint32_t target, Fixed sx, Fixed sy, Fixed tx, Fixed ty, std::int32_t player);
    std::uint64_t log_effect_edge(std::uint32_t tag, bool stop, std::uint64_t instance, const EffectContext& ctx);
    void log_cast_start(const Unit& u, const AbilityDef& ab, const EffectContext& ctx);

    struct PendingResearch {
        int32_t player = 0;
        std::string id;
        Fixed timer;
        Fixed total;
        uint32_t producer = kNoTarget;
        int32_t minerals = 0, gas = 0;
    };
    std::unordered_map<int32_t, std::vector<std::string>> researched_;
    std::vector<PendingResearch> research_pending_;
    std::vector<std::pair<int32_t, std::string>> research_done_;
    void step_research(Fixed dt);
    void add_knockback(uint32_t target, Fixed vx, Fixed vy, Fixed distance, Fixed duration) {
        if (distance.raw() <= 0 || duration.raw() <= 0) return;
        const Fixed len = isqrt(vx * vx + vy * vy);
        KnockImpulse im;
        im.target = target;
        if (len.raw() <= 0) { im.dx = Fixed::from_int(1); im.dy = Fixed(); }
        else { im.dx = vx / len; im.dy = vy / len; }
        im.remaining = distance;
        im.speed = distance / duration;
        knockbacks_.push_back(im);
    }
    static void apply_stat_delta(Unit& u, StatKind stat, Fixed d) {
        switch (stat) {
            case StatKind::Armor: u.armor = u.armor + d; break;
            case StatKind::WeaponDamage: u.wpn_damage = u.wpn_damage + d; break;
            case StatKind::WeaponRange: u.wpn_range = u.wpn_range + d; break;
            case StatKind::LifeMax:
                u.hp_max = u.hp_max + d;
                if (u.hp > u.hp_max) u.hp = u.hp_max;
                break;
        }
    }
    static Fixed chrono_dt(const Unit& u, Fixed dt) {
        return u.chrono_timer.raw() > 0 ? dt * u.chrono_mult : dt;
    }
    std::vector<Unit> spawn_protos_;
    int32_t egg_proto_ = -1;
    bool larva_egg_morph_ = false;
    struct PendingSpawn { int32_t proto; int32_t count; Fixed x, y; int32_t owner;
                          uint32_t parent = kNoTarget; bool injected = false;
                          Fixed range{};
                          uint32_t phase_link = kNoTarget; Fixed move_x{}, move_y{};
                          uint32_t gather_node = kNoTarget, depot = kNoTarget;
                          bool exact_point = false; EffectRef fx = kNoEffect; uint32_t fx_source = kNoTarget;
                          Fixed cast_x{}, cast_y{}; bool has_cast_point = false; EffectFrame frame0{}, frame1{};
                          Fixed delay{}; bool face_source = false; Fixed facing{};
                          uint32_t select_from = kNoTarget; bool select_groups = false; };
    std::vector<PendingSpawn> pending_spawns_;
    std::vector<PendingSpawn> delayed_spawns_;
    Fixed inject_release_{};
    bool gas_arrive_old_ = std::getenv("OMC_GAS_ARRIVE_OLD") != nullptr;
    std::vector<SelectionHandoff> selection_handoffs_;
    std::vector<Fixed> sep_budget_, sep_allowance_, sep_x0_, sep_y0_;
    SpatialGrid sep_grid_;
    std::vector<uint32_t> sep_all_;
    std::vector<uint32_t> sep_cands_, sep_ids_;
    std::vector<Fixed> sep_ax_, sep_ay_;
    static bool sep_drifted(const Unit& m, Fixed qx, Fixed qy);
    void sep_grid_fill(const std::vector<uint32_t>& ids, const std::vector<Fixed>& px, const std::vector<Fixed>& py,
                       Fixed& max_r);
    void sep_grid_near(const Unit& m, Fixed half, Fixed& qx, Fixed& qy, bool after, uint32_t last);
    std::vector<Fixed> sep_in_x_, sep_in_y_;
    bool sep_respects_nav_ = false;
    bool pull_with_radius_ = false;
    bool acquire_skips_neutral_ = false;
    std::array<Stance, 256> stance_{};
    bool stance_any_ = false;
    bool raise_evicts_ = false;
    bool exit_open_spot_ = false;
    bool spawn_open_spot_ = false;
    bool return_dock_footprint_ = false;
    bool gather_bounce_ = false;
    bool cargo_idle_without_dropoff_ = false;
    bool unstick_bodies_ = false;
    bool disc_slide_ = false;
    bool rest_push_collide_ = false;
    bool sep_push_rules_ = false;
    bool level_guard_ = false;
    bool closed_step_replan_ = false;
    bool path_lookahead_ = false;
    bool wall_minor_slide_ = false;
    bool gather_even_ = false;
    bool builder_orphan_cancel_ = false;
    std::vector<std::uint8_t> sep_held_;
    Fixed crowd_max_radius_;
    int crowd_max_tick_ = -1;
    std::vector<uint32_t> dropoffs_;
    int dropoffs_tick_ = -1;
    size_t dropoffs_n_ = 0;
    std::vector<uint32_t> power_sources_;
    std::vector<int32_t> prod_rank_, prod_done_;
    struct BehaviorFx {
        EffectRef ref;
        std::uint32_t holder, caster;
        int32_t origin;
        Fixed px{}, py{};
        bool has_point = false;
        std::uint32_t frame_tag = 0;
        bool holder_dead = false;
        EffectFrame f0{}, f1{};
    };
    std::vector<BehaviorFx> behavior_fx_;
    static bool shield_delay_any_drop() {
        static const bool k = std::getenv("OMC_SHIELD_DELAY_ANY_DROP_OLD") != nullptr;
        return k;
    }
    static void note_shield_hit(Unit& u, Fixed vitals_before) {
        if (!shield_delay_any_drop() && u.shields_max.raw() > 0 && u.hp + u.shields < vitals_before) u.shield_since_hit = Fixed();
    }
    Fixed response_clamp(const Unit& u, Fixed eff, std::uint8_t kind) const {
        for (const BehaviorInstance& b : u.behaviors) {
            if (b.resp_clamp_min.raw() <= 0 && b.resp_clamp_max.raw() <= 0) continue;
            if (!(b.resp_kinds & kind) || !(b.permanent || b.timer.raw() > 0) || (b.innate && !innate_enabled(u, b))) continue;
            if (eff < b.resp_min) continue;
            if (b.resp_clamp_max.raw() > 0 && eff > b.resp_clamp_max) eff = b.resp_clamp_max;
            if (eff < b.resp_clamp_min) eff = b.resp_clamp_min;
            return eff;
        }
        return eff;
    }
    void on_unit_damaged(const Unit& u, Fixed vitals_before) {
        if (u.hp + u.shields >= vitals_before) return;
        const Fixed lost = vitals_before - (u.hp + u.shields);
        for (const BehaviorInstance& b : u.behaviors)
            if (b.fx_resp_handled != kNoEffect && (b.permanent || b.timer.raw() > 0) && (!b.resp_fatal || u.hp.raw() <= 0) &&
                (b.resp_min.raw() <= 0 || lost >= b.resp_min || u.hp.raw() <= 0) && (!b.innate || innate_enabled(u, b)))
                behavior_fx_.push_back({b.fx_resp_handled, u.id, b.fx_caster, b.fx_origin, b.fx_px, b.fx_py, b.fx_has_point});
    }
    static bool behavior_end_old();
    static void set_down(Unit& u);
    struct LiftPose {
        Fixed h, up, down, ramp, hold_t;
        bool held = false;
    };
    static LiftPose lift_pose(const Unit& u) { return {u.lift_h, u.lift_up, u.lift_down, u.lift_ramp, u.lift_hold_t, u.lift_held}; }
    static bool carry_lift(Unit& to, const LiftPose& p);
    static bool other_lift(const Unit& u, const BehaviorInstance* but);
    static void lift_expired(Unit& u, const BehaviorInstance& b);
    static bool boost_end_old();
    static void end_boost(Unit& u, BehaviorInstance& b);
    void end_behavior(Unit& u, BehaviorInstance& b, bool moved = false);
    void start_moved_behavior(const Unit& from, Unit& to, BehaviorInstance& b);
    static void behavior_stats_end(Unit& u, BehaviorInstance& b) {
        if (b.food.raw() == 0 && b.life_max.raw() == 0) return;
        u.supply_provides = u.supply_provides - b.food;
        u.hp_max = u.hp_max - b.life_max;
        if (u.hp > u.hp_max) u.hp = u.hp_max;
        b.food = Fixed();
        b.life_max = Fixed();
    }
    void queue_behavior_final(const Unit& u, const BehaviorInstance& b) {
        if (b.fx_final != kNoEffect)
            behavior_fx_.push_back(
                {b.fx_final, u.id, b.fx_caster, b.fx_origin, b.fx_px, b.fx_py, b.fx_has_point, b.fx_frame_tag, !u.alive, b.rv_frames[0], b.rv_frames[1]});
    }
    CmdError last_error_ = CmdError::None;
    int32_t last_error_player_ = -1;
    void refuse(int32_t player, CmdError e) { last_error_ = e; last_error_player_ = player; }
    bool cancel_pending_at(std::size_t idx);
    AddonBodyFactory addon_body_factory_;
    UnitRefold unit_refold_;
    std::unordered_map<std::string, std::vector<EffectRef>> innate_behaviors_;
    std::unordered_map<std::string, EffectRef> weapon_side_fx_;
    std::vector<EffectRef> whole_weapon_trees_;
    std::uint32_t marker_seq_ = 0;
    std::vector<std::vector<Fixed>> strike_tables_;
    std::unordered_map<std::string, std::int16_t> strike_index_;
    std::unordered_map<std::string, Fixed> weapon_delay_;
    struct PendingStrike {
        std::uint32_t attacker, target;
        Fixed dmg, bamt, ar, wait;
        std::uint32_t battr;
        std::uint8_t slot;
        int hits = 1;
    };
    std::vector<PendingStrike> pending_strikes_;
    CastCooldownFold cast_cd_fold_;
    AutocastFirst autocast_first_;
    bool morph_keep_behaviors_ = false;
    std::vector<uint32_t> pending_addon_bodies_;
    std::vector<std::vector<std::pair<Fixed, Fixed>>> spawn_offsets_;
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
    std::vector<PendingHit> pending_hits_;
    std::vector<PendingEffect> pending_effects_;
    std::uint32_t next_missile_id_ = 0;
    bool missile_flying(std::uint32_t id) const;
    struct TurretAim {
        std::uint32_t unit = kNoTarget;
        std::uint32_t target = kNoTarget;
        EffectRef complete = kNoEffect;
        EffectContext ctx;
        bool done = false;
        std::uint64_t seq = 0;
    };
    std::vector<TurretAim> turret_aims_;
    std::uint64_t turret_aim_seq_ = 0;
    void step_turret_aims();
    bool turret_aim_pending(std::uint32_t unit) const;
    static bool regen_off(const Unit& u, bool BehaviorInstance::*flag);
    std::vector<VeterancyDef> vet_defs_;
    std::deque<AbilityDef> abilities_;
    std::vector<EffectNode> effects_;
    bool weapon_executor_ = false;
    EffectRef weapon_effect_ = kNoEffect;
    EffectRef ensure_weapon_effect() {
        if (weapon_effect_ == kNoEffect) {
            EffectNode n;
            n.kind = EffectKind::WeaponDamage;
            weapon_effect_ = add_effect(std::move(n));
        }
        return weapon_effect_;
    }
    CreepSystem creep_;
    std::unordered_map<std::string, std::vector<std::pair<int32_t, int32_t>>> creep_masks_;
    std::unordered_map<std::string, std::pair<int32_t, int32_t>> attack_spawn_reg_;
    DeathReveal death_reveal_;
    bool turret_aim_ = false;
    bool scan_phase_ = false;
    bool accelerating_movers_ = false;
    bool exact_build_progress_ = false;
    bool gather_dock_footprint_ = false;
    bool gas_worker_inside_ = default_gas_worker_inside();
    bool gas_harvest_ordered_ = default_gas_harvest_ordered();
    bool cargo_hidden_ = default_cargo_hidden();
    bool cliff_leap_ = default_cliff_leap();
    bool morph_vital_fraction_ = default_morph_vital_fraction();
    bool path_nearest_fallback_ = default_path_nearest_fallback();
    bool stall_unreachable_ = false;
    bool stall_path_progress_ = false;
    bool stall_engaged_hold_ = false;
    bool smart_structure_contact_ = false;
    bool smart_lowered_open_ = false;
    bool research_queue_ = false;
    bool research_dies_with_host_ = false;
    std::vector<LostResearch> research_lost_;
    bool death_reveal_enabled_ = false;
    ScanSweep scan_sweep_;
    EffectFieldFold effect_fold_;
    std::unordered_set<std::uint32_t> effect_fold_tags_;
    std::vector<ScriptRevealer> script_revealers_;
    bool building_burndown_enabled_ = false;
    bool flee_response_enabled_ = false;
    bool multi_hit_armor_ = false;
    bool target_priority_ = false;
    NavGrid nav_;
    std::vector<Fixed> level_heights_;
    TerrainMap placement_;
    Rng rng_;
    OrderMorph order_morph_;
    OrderAutocast order_autocast_;
    bool track_creations_ = false;
    std::vector<uint32_t> created_;
    bool track_landings_ = false;
    std::vector<uint32_t> landed_;
    std::vector<std::string> deferred_cmds_;
    std::vector<std::pair<uint32_t, Order>> deferred_fired_;
    int order_morph_failures_ = 0;
    uint64_t seed_ = 1;
    int tick_ = 0;
    OrderSink* order_sink_ = nullptr;
    TrainSink* train_sink_ = nullptr;
    bool in_step_ = false;
    bool reporting() const { return order_sink_ != nullptr && !in_step_; }
    void report_command(uint32_t id, const Command& c) {
        if (reporting()) order_sink_->on_command(tick_, id, c);
    }
    long long nav_plans_ = 0;
    long long nav_plan_failures_ = 0;
    bool separation_ = false;
    bool fog_acquire_ = false;
    bool target_sort_ = false;
    bool attack_windup_ = false;
    bool projectile_travel_ = false;
    bool point_defense_enabled_ = false;
    bool reserve_supply_ = false;
    bool train_affordability_ = false;
    std::unordered_map<std::string, std::vector<std::string>> tech_reqs_;
    std::unordered_set<std::string> techlab_gated_;
    bool turn_limit_ = false;
    bool acceleration_ = false;
    std::map<std::pair<int32_t, std::uint32_t>, BehaviorUpgradeMod> behavior_upgrade_mods_;
    TrainGate train_gate_;
    RequirementGate requirement_gate_;
    std::unordered_set<std::string> unit_disallowed_;
    uint32_t cooldown_paused_mask_ = 0;
    uint32_t charge_paused_mask_ = 0;
    uint32_t restrictions_off_mask_ = 0;
    bool leash_ = false;
    Fixed leash_radius_{}, leash_reset_{};
    Fixed help_radius_{}, help_period_{};
    Fixed attack_reveal_time_{};
    int last_progress_tick_ = 0;
    bool arc_movement_ = false;
    bool backswing_ = false;
    bool fwm_ = false;

    uint32_t acquire_target(const Unit& u, Fixed max_range = Fixed()) const;
    bool search_sees(std::uint8_t mode, int32_t player, const Unit& u) const {
        if (mode == 0 || player < 0) return true;
        bool vis = are_allied(u.player, player) ||
                   (!((u.burrowed || u.cloaked_effective()) && !detected_by(player, u)) && visible_to(player, u));
        return mode == 1 ? vis : !vis;
    }
    bool detected_by(int32_t player, const Unit& target) const {
        if (scan_reveals(player, target.x, target.y, true)) return true;
        if (revealed_by_behavior(player, target)) return true;
        auto detects = [&](const Unit& d) {
            if (!d.alive || d.detect_range.raw() <= 0 || !are_allied(d.player, player) || detection_suppressed(d)) return false;
            if (power_disabled(d) || aboard_unseeing(d)) return false;
            const Fixed dx = d.x - target.x, dy = d.y - target.y;
            return dx * dx + dy * dy <= sq(d.detect_range);
        };
        if (grid_live_) {
            if (grid_audit_) grid_audit();
            const Fixed half = grid_max_detect_ + Fixed::from_int(1);
            return grid_.any_in(target.x - half, target.y - half, target.x + half, target.y + half,
                                [&](uint32_t id) { return detects(units_[id]); });
        }
        for (const Unit& d : units_)
            if (detects(d)) return true;
        return false;
    }
    Fixed move_step(Unit& u, Fixed dt, Fixed brake_dist = Fixed::from_raw(-1));
    Fixed top_speed(const Unit& u) const;
    static bool harvest_brake(bool drop);
    bool move_unit_toward(Unit& u, Fixed gx, Fixed gy, Fixed step);
    bool move_unit_toward_impl(Unit& u, Fixed gx, Fixed gy, Fixed step);
    void glide_idle(Unit& u, Fixed step);
    void step_builder_fidget(Fixed dt);
    void release_after_build();
    void refund_land_addon(Unit& u);
    void cancel_glide(Unit& u);
    void cancel_relocation(Unit& u);
    void drop_parked(Unit& u);
    void prune_grounded(const Unit& u, std::vector<Order>& q) const;
    bool wait_to_land(uint32_t id, Fixed x, Fixed y);
    void step_land_wait(Unit& u);
    bool advance_turn(Unit& u, Fixed tx, Fixed ty, Fixed fire_arc_deg = Fixed());
    bool advance_turret(Unit& u, Fixed tx, Fixed ty, Fixed fire_arc_deg);
    void apply_separation();
    void step_gather(Unit& u, Fixed dt);
    std::uint32_t free_patch_near(const Unit& u, const Unit& m) const;
    void unstick_bodies();
    void step_cast(Unit& u, Fixed dt);
    static bool unit_timers_old();
    void step_unit_timers(Unit& u, Fixed dt);
    void hold_cast_after(uint32_t id, uint32_t abil_ix, const AbilityDef& ab, std::uint8_t from);
    void execute_effect(EffectRef ref, const EffectContext& ctx, int depth = 0);
    static constexpr int kMaxEffectDepth = 32;
    static bool is_point_self(EffectKind k) {
        return k == EffectKind::Teleport || k == EffectKind::CreatePersistent ||
               k == EffectKind::CreateUnit || k == EffectKind::Morph ||
               k == EffectKind::Reveal ||
               k == EffectKind::EnumArea ||
               k == EffectKind::PhaseShift ||
               k == EffectKind::DestroyPersistent ||
               k == EffectKind::UseCalldown ||
               k == EffectKind::IssueOrder;
    }
    bool root_is_point_cast(EffectRef root, int depth = 0) const {
        if (depth > kMaxEffectDepth || root < 0 || root >= EffectRef(effects_.size())) return false;
        const EffectNode& n = effects_[root];
        if (is_point_self(n.kind)) return true;
        if (n.kind == EffectKind::LaunchMissile)
            return n.missile_impact_loc == 1 || n.missile_impact_loc == 3;
        if (n.kind == EffectKind::Set && !n.children.empty())
            return root_is_point_cast(n.children[0], depth + 1);
        return false;
    }
    bool root_has_point_part(EffectRef root, int depth = 0) const {
        if (depth > kMaxEffectDepth || root < 0 || root >= EffectRef(effects_.size())) return false;
        const EffectNode& n = effects_[root];
        if (n.kind != EffectKind::Set) return root_is_point_cast(root, depth);
        for (const EffectRef c : n.children)
            if (root_has_point_part(c, depth + 1)) return true;
        return false;
    }
    void step_production(Fixed dt);
    void step_worker_builds();
    void step_construction(Unit& u, Fixed dt);
    static constexpr std::size_t kAllPersistents = std::size_t(-1);
    void step_persistents(Fixed dt, std::size_t only = kAllPersistents);
    bool apply_persistent_now_ = false;
    int persist_step_depth_ = 0;
    std::vector<std::pair<PersistentInstance, bool>> persist_overflow_;
    void step_healers(Fixed dt);
    void step_charge();
    void step_bunker_fire(Fixed dt);
    void fire_from_hold(uint32_t passenger, uint32_t transport);
    void step_auras();
    void step_power();
    void step_cloak_field();
    static Fixed behavior_speed_mult(const Unit& u);
    static Fixed behavior_weapon_bonus(const Unit& u, std::uint32_t target_attrs);
    static bool behavior_stunned(const Unit& u);
    static bool behavior_rooted(const Unit& u);
    void award_kill_xp(Unit& killer, int64_t victim_xp);
    static Fixed dist2(const Unit& a, const Unit& b);
};

}
