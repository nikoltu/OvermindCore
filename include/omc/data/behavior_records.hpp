#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace omc::data {

struct BehaviorBuff {
    double duration = 0;
    bool duration_authored = false;
    double move_speed_mult = 1.0;
    double rate_mult = 1.0;
    double attack_speed_mult = 1.0;
    bool root = false;
    bool stun = false;
    double dmg_per_tick = 0;
    double dmg_period = 0;
    bool control_transfer = false;
    bool suppress_attack = false;
    bool invulnerable = false;
    bool uncommandable = false;
    bool untargetable = false;
    bool suppress_cloak = false, benign = false, passive = false, summoned = false, stasis = false;
    bool cloak = false;
    bool disable_abils = false;
    bool disable_production = false, disable_spawner = false;
    bool disable_research = false;
    bool disable_morph = false, disable_transport = false;
    double weapon_range_bonus = 0.0;
    double ranged_weapon_range_bonus = 0.0;
    bool no_detect = false;
    double move_speed_max = -1.0;
    double decel_mult = 1.0;
    double accel_mult = 1.0;
    double move_speed_bonus = 0.0, accel_bonus = 0.0, decel_bonus = 0.0;
    std::vector<std::pair<std::string, double>> damage_attr_bonus;
    bool suppress_collision = false;
    bool suppress_passenger = false;
    std::vector<std::string> disabled_weapons;
    std::vector<std::string> disabled_abils;
    double life_armor_bonus = 0.0, shield_armor_bonus = 0.0;
    int max_stack = 1;
    int max_stack_caster = 0;
    bool refresh_stack = false;
    std::string initial_effect, periodic_effect, expire_effect, final_effect;
    double food = 0.0, life_max_bonus = 0.0;
    bool no_life_regen = false, no_shield_regen = false, no_energy_regen = false;
    bool reveal = false;
    bool no_draw = false;
    double weapon_scan_bonus = 0.0;
};

struct DamageResponse {
    double fraction = 1.0;
    double clamp_max = 0.0;
    double modify_limit = 0.0;
    double cooldown = 0.0;
    double clamp_min = 0.0;
    double minimum = 0.0;
    double modify_amount = 0.0, chance = 1.0;
    bool modify_minimum_damage = false;
    bool excludes_spell = false;
    std::uint8_t kinds = 15;
    bool present = false;
    std::string handled;
    bool fatal = false;
};

struct DeathResponse {
    bool present = false;
    std::string effect;
    double chance = 1.0;
    std::vector<std::string> off_types;
};

struct SpawnBehavior {
    std::string unit;
    int max_count = 0;
    double period = 0;
    double release_period = 0;
    int hard_cap = 0;
    std::vector<std::pair<double, double>> offsets;
    std::pair<double, double> center{0, 0};
};

struct UnitPower {
    double radius = 0;
    int level = 0;
    int boosted_level = 0;
    int boost_min_level = 0;
    double enabler_radius = 0;
    int enabler_level = 0;
};

struct OffCreepDecay {
    double period = 0, amount = 0;
};

}
