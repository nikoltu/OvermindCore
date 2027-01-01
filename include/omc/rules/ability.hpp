#pragma once

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/data/actor_catalog.hpp"
#include "omc/data/upgrades.hpp"
#include "omc/sim/ability_system.hpp"
#include "omc/sim/dead_footprint.hpp"
#include "omc/sim/mule.hpp"
#include "omc/sim/scan_sweep.hpp"
#include "omc/sim/sensor_tower.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::sim {
class World;
}

namespace omc::app {

double weapon_upgrade_bonus(const data::Catalog& cat, const data::UpgradeCatalog& up,
                            const std::string& weapon_id,
                            const std::vector<std::string>& researched);

std::vector<std::string> army_weapon_upgrade_ids(const data::Catalog& cat, const data::UpgradeCatalog& up,
                                                 const std::string& army_unit);

std::vector<std::string> army_armor_upgrade_ids(const data::UpgradeCatalog& up,
                                                const std::string& army_unit);

std::vector<std::string> army_shield_upgrade_ids(const data::UpgradeCatalog& up,
                                                 const std::string& army_unit);

double armor_upgrade_bonus(const data::UpgradeCatalog& up, const std::string& unit_name,
                           const std::vector<std::string>& researched);

void apply_unit_upgrades(const data::Catalog& cat, const data::UpgradeCatalog& up,
                         const std::string& unit_name, const std::vector<std::string>& researched,
                         sim::Unit& u,
                         const std::vector<std::string>* held = nullptr);

std::string form_unit_id(const data::Catalog& cat, const sim::Unit& u);
const std::string& burrow_form_id(const data::Catalog& cat, const sim::Unit& u);

struct DeathValidatorCache {
    struct Entry {
        std::vector<sim::ValidatorOp> ops;
        int root = -1;
    };
    std::unordered_map<std::string, Entry> compiled;
    std::set<std::string> addon_behaviors;
    bool addon_behaviors_resolved = false;
};

struct DeathCustomizeLook {
    bool illusion = false;
    int variation = -1;
    DeathValidatorCache* cache = nullptr;
};

int death_validator_passes(const data::Catalog& cat, const sim::World& w, std::uint32_t unit, const std::string& vid,
                           DeathValidatorCache& cache);

std::string death_customize(const data::Catalog& cat, const std::vector<data::ActorRule>& rules, const sim::World& w,
                            std::uint32_t unit, const std::map<std::string, int>* status,
                            const DeathCustomizeLook& look = {});

sim::Unit make_unit_upgraded(const data::Catalog& cat, const data::UpgradeCatalog& up,
                             const std::string& unit_id, int player,
                             const std::vector<std::string>& researched);

struct UpgradeRevert {
    std::uint32_t unit_id;
    sim::Fixed wpn_damage, wpn2_damage, armor, speed, shield_armor, hp_max, hp, energy_max, energy,
        wpn_range, wpn2_range, wpn_period, wpn2_period, wpn_bonus_amount,
        shields_max, shields, acquire_range, speed_mult_creep, burrow_speed;
    std::uint32_t wpn_bonus_attr;
    sim::Fixed accel{};
    sim::Unit::BurrowWeapon burrowed_wpn{}, toggle_wpn{};
    sim::Fixed life_regen{}, life_regen_delay{}, unload_period{}, cloak_drain{};
    bool cloak_free = false;
    sim::Unit::WeaponArea area{}, wpn2_area{};
    std::shared_ptr<const sim::Unit> armed{};
    std::array<sim::Fixed, 5> rest{};
    std::array<std::int32_t, 2> cargo{};
};

bool upgrade_fields_old();
bool spell_damage_fields_old();
bool spell_energy_fields_old();
sim::Fixed fold_effect_upgrade(const data::UpgradeCatalog& up, const std::vector<std::string>& researched,
                               const std::string& entry, std::uint8_t field, std::uint8_t index, sim::Fixed base);
std::unordered_map<std::uint32_t, std::string> upgrade_field_entries(const data::UpgradeCatalog& up);
sim::Fixed fold_energy_cost(const data::UpgradeCatalog& up, const std::vector<std::string>& researched,
                            const std::string& abil, sim::Fixed base);

struct FoldSpan {
    std::vector<std::string> before, all;
};
FoldSpan fold_span(const std::vector<std::string>& researched, const std::vector<std::string>* held);
double fold_period(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::vector<std::string>& researched,
                   const std::vector<std::string>& held, const std::string& weapon);
bool write_touches(const data::UpgradeCatalog& up, const std::vector<std::string>& list, const char* catalog, const std::string& entry,
                   const char* field);
bool set_written_period(const data::Catalog& cat, const data::UpgradeCatalog& up, const FoldSpan& span, const std::vector<std::string>& researched,
                        const std::string& weapon, sim::Fixed& period);

void fold_burrowed_weapon(const data::Catalog& cat, const data::UpgradeCatalog& up,
                          const std::vector<std::string>& researched, sim::Unit& u, const std::vector<std::string>* held = nullptr);
void fold_toggled_weapon(const data::Catalog& cat, const data::UpgradeCatalog& up,
                         const std::vector<std::string>& researched, sim::Unit& u, const std::vector<std::string>* held = nullptr);

std::size_t apply_upgrade_to_live(sim::World& w, const data::Catalog& cat,
                                  const data::UpgradeCatalog& up, const std::string& upgrade_id,
                                  int player, std::vector<UpgradeRevert>* revert = nullptr, bool units = true);
std::size_t fold_lagging_upgrades(sim::World& w, const data::Catalog& cat, const data::UpgradeCatalog& up);
bool fold_unit_lagging(const sim::World& w, const data::Catalog& cat, const data::UpgradeCatalog& up, sim::Unit& u);

void revert_live_upgrade(sim::World& w, std::vector<UpgradeRevert>& revert, std::size_t count);

struct AbilityBuild {
    sim::AbilityDef def;
    sim::Fixed energy_cost;
    sim::Fixed life_cost;
    sim::Fixed cooldown;
    sim::Fixed nearest;
    sim::Fixed cast_intro_time;
    sim::Fixed cast_finish_time;
    sim::Fixed cast_outro_time;
    std::uint32_t req_attr_mask = 0;
    std::uint32_t exc_attr_mask = 0;
    bool require_energy = false;
    bool require_energy_pool = false;
    bool requires_ground = false;
    bool requires_air = false;
    std::vector<std::uint32_t> frame_refs;
    bool requires_spawner_target = false;
    std::vector<sim::VitalGate> vital_gates;
    std::vector<sim::VitalGate> autocast_caster_gates;
    std::vector<std::uint32_t> autocast_not_behaviors;
    std::string spawn_unit;
    sim::Fixed spawn_life;
    sim::Fixed spawn_dmg_fraction{sim::Fixed::from_int(1)};
    bool spawn_no_damage = false;
    std::vector<std::string> spawn_behaviors;
    bool spawn_requires_creep = false;
    std::vector<sim::EffectNode> tree;
    int32_t tree_root = -1;
    bool from_effect_tree = false;
    bool target_rel_authored = false;
    std::uint8_t target_exc_rel = 0;
    bool full_tree = false;
    bool generic_root = false, campaign_part = false;
    std::vector<std::string> unbuilt;
    std::vector<std::string> tolerated;
    std::vector<std::pair<int32_t, std::string>> tree_spawns;
    std::vector<int32_t> tree_salvage;
};

struct AbilityGaps {
    std::vector<std::string> unbuilt, tolerated, validators;
};
AbilityGaps ability_gaps(const data::Catalog& cat, const std::string& abil_id);
std::vector<std::string> effect_tree_gaps(const data::Catalog& cat, const std::string& abil_id);

int32_t build_effect(const data::Catalog& cat, const std::string& effect_id, AbilityBuild& b);

int32_t register_ability(sim::World& world, const AbilityBuild& b);

std::vector<std::string> innate_behavior_gaps(const data::Catalog& cat, const std::string& beh);
sim::EffectRef behavior_effect(const data::Catalog& cat, sim::World& world, const std::string& beh);
sim::EffectRef effect_by_id(const data::Catalog& cat, sim::World& world, const std::string& effect_id,
                            std::vector<std::string>* gaps_out = nullptr);
std::vector<std::string> weapon_side_gaps(const data::Catalog& cat, const std::string& weapon);
std::unordered_map<std::string, sim::EffectRef> build_weapon_side_effects(const data::Catalog& cat, sim::World& world);
std::unordered_map<std::string, std::vector<sim::Fixed>> build_weapon_strikes(const data::Catalog& cat);
std::unordered_map<std::string, sim::Fixed> build_weapon_delays(const data::Catalog& cat);
std::unordered_map<std::string, sim::DeadFootprint> build_dead_footprints(const data::Catalog& cat);
std::unordered_map<std::string, std::vector<sim::EffectRef>> build_innate_behaviors(const data::Catalog& cat,
                                                                                   sim::World& world);

std::optional<AbilityBuild> make_ability(const data::Catalog& cat, const std::string& abil_id);
std::optional<AbilityBuild> make_ability_flat(const data::Catalog& cat, const std::string& abil_id);
std::optional<AbilityBuild> make_ability_ai(const data::Catalog& cat, const std::string& abil_id);
void parse_ability_autocast_validators(const data::Catalog& cat, const std::string& abil_id, AbilityBuild& b);
void compile_autocast_validators(const data::Catalog& cat, const std::string& abil_id, std::vector<sim::ValidatorOp>& ops,
                                 std::vector<std::uint16_t>& roots, std::vector<std::string>* uncompiled = nullptr);
std::uint32_t rare_attr_bit(const std::string& name);

struct AutoCastFilter {
    bool visible = false, exc_constructing = false, exc_invulnerable = false, req_destructible = false;
    std::uint32_t req_attr = 0, exc_attr = 0;
    std::uint8_t req_plane = 0, exc_plane = 0;
};
AutoCastFilter parse_autocast_filter(const data::Catalog& cat, const std::string& abil_id);
bool weapon_reaches_shielded(const data::Catalog& cat, const std::string& weapon);
AutoCastFilter parse_target_filter(const data::Catalog& cat, const std::string& abil_id);
bool autocast_reaches_allies(const data::Catalog& cat, const std::string& abil_id);

sim::Fixed ability_energy_cost(const data::Catalog& cat, const std::string& abil_id);
sim::Fixed ability_life_cost(const data::Catalog& cat, const std::string& abil_id);
sim::Fixed ability_cooldown_sec(const data::Catalog& cat, const std::string& abil_id);
std::uint32_t ability_clock(const data::Catalog& cat, const std::string& abil_id);

enum class AbilTargetMode { Instant, Unit, Point, UnitOrPoint };
AbilTargetMode ability_target_mode(const data::Catalog& cat, const std::string& abil_id);
std::uint8_t ability_target_excluded_rel(const data::Catalog& cat, const std::string& abil_id, bool& authored);

std::pair<int, int> morph_cost_delta(const data::Catalog& cat, const std::string& source_unit,
                                     const std::string& target_unit);
std::pair<int, int> morph_charge(const data::Catalog& cat, const std::string& source_unit, const std::string& morph_abil);

int add_sensor_tower(const data::Catalog& cat, sim::SensorTowerSystem& towers, std::int32_t owner,
                     sim::Fixed x, sim::Fixed y, const std::string& unit_id);

bool is_resource_drop_off(const data::Catalog& cat, const std::string& unit_id,
                          const std::string& resource);

inline std::uint32_t behavior_id_hash(const std::string& id) {
    std::uint32_t h = 2166136261u;
    for (unsigned char c : id) {
        h ^= c;
        h *= 16777619u;
    }
    return h;
}

std::uint32_t nearest_drop_off(const data::Catalog& cat, const sim::World& world,
                               std::uint32_t worker);

bool order_return_cargo(const data::Catalog& cat, sim::World& world, std::uint32_t worker);

sim::EffectRef route_primary_weapon_through_executor(sim::World& world, std::uint32_t unit);

}
