#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/sim/world.hpp"

namespace omc::sim {

struct RuleAccess {
    static constexpr std::uint32_t kWeaponsWritten = 1u << 31;
    static void set_weapon_fit(World& w, WeaponFit fit, std::unordered_map<std::string, std::vector<std::uint32_t>> switches);
    static void set_cast_energy_fold(World& w, CastCooldownFold fold);
    static void set_cast_variant(World& w, CastVariantOf of);
    static std::int32_t cast_variant(World& w, const Unit& u, std::int32_t ability);
    static void hide_variant(World& w, std::int32_t ability);
    static Fixed cast_energy(const World& w, const Unit& u, std::int32_t ability, Fixed base);
    static std::uint32_t upgrade_level(const World& w, std::int32_t player);
    static std::uint32_t upgrade_place(const World& w, std::int32_t player, std::size_t at);
    static std::size_t upgrades_below(const World& w, std::int32_t player, std::uint32_t level);
    static void drop_upgrade(World& w, std::int32_t player, std::size_t at);
    static void set_upgrade_change(World& w, UpgradeChange change);
    static void add_upgrade_level(World& w, std::int32_t player, const std::string& id);
    static bool take_upgrade_level(World& w, std::int32_t player, const std::string& id);
    static bool weapon_switches_active(const World& w, const Unit& u, std::uint32_t& active);
    static void fit_switched_weapons(World& w, Unit& u);
    static void set_behavior_switches(World& w, BehaviorSwitches table);
    static void set_cargo_behavior(World& w, CargoBehaviorOf of);
    static Fixed fire_range(const World& w, const Unit& u, bool second);
    static Fixed shot_reach(const World& w, const Unit& u, bool second);
    static bool in_fire_range(const World& w, const Unit& u, const Unit& o);
    static bool choice_in_reach(const World& w, const Unit& u, const Unit& o, Fixed reach);
    static bool may_walk(const World& w, const Unit& u);
    static bool beyond_leash(const World& w, const Unit& u, const Unit& o);
    static bool shunned(const World& w, const Unit& u, const Unit& o);
    static void note_chase(World& w, Unit& u, std::uint32_t picked);
    static bool answers_shot(const World& w, const Unit& t, std::uint32_t attacker);
    static bool own_checks(const World& w, const Unit& u, const BehaviorInstance& b);
    static void turn_behavior(Unit& u, BehaviorInstance& b, bool off);
    static void switch_behaviors(World& w, Unit& u);
    static void step_cargo_behaviors(World& w);
    static void roll_responses(World& w, Unit& t, std::uint8_t kind);
    static std::int32_t queue_bonus(const World& w, const Unit& u, std::int32_t BehaviorInstance::*part);
    static Fixed response_fraction(const World& w, const Unit& t, std::uint8_t kind, bool fatal);
    static void step_free_shot(World& w, Unit& u, Fixed dt);
    static void keep_addon_link(World& w, Unit& u, std::uint32_t host, std::int32_t kind);
    static void keep_own_addon(World& w, std::uint32_t id, std::uint32_t body);
    static bool shield_given(const Unit& u);
    static bool unharmed(const World& w, const Unit& u);
    static bool player_unharmed(const World& w, std::int32_t player);
    static void set_player_unharmed(World& w, std::int32_t player, bool on);
    static bool weapon_kept_off(const World& w, const Unit& u, const Unit& o);
    static std::uint32_t weapon_channel_target(const World& w, std::uint32_t id);
    static std::uint32_t hold_weapon_channel(World& w, const Unit& u, std::uint32_t wanted);
    static bool end_channel(World& w, std::uint32_t id, bool weapon_hold);
    static void fire_split_from_hold(World& w, std::uint32_t passenger, std::uint32_t transport, Fixed dt);
};

}
