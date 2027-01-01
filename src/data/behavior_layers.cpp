#include "omc/data/behavior_layers.hpp"
#include "omc/core/xml.hpp"
#include "omc/data/behavior_records.hpp"
#include "omc/data/catalog.hpp"

#include <cstdlib>
#include <map>

namespace omc::data {

void fold_modification_layers(const Catalog& cat, const std::string& behavior_id, Catalog::BehaviorBuff& bb) {
    static const bool kOld = std::getenv("OMC_BEHAVIOR_LAYERS_OLD") != nullptr;
    if (kOld) return;

    std::map<std::string, double> numbers;
    std::map<std::string, bool> state, modify, abil_class;
    auto number = [&](const std::string& name, const std::string& text) {
        if (!text.empty()) numbers[name] = std::strtod(text.c_str(), nullptr);
    };
    auto flag = [](std::map<std::string, bool>& flags, const core::XmlNode& g) {
        const std::string index = g.attr_or("index", ""), value = g.attr_or("value", "");
        if (!index.empty() && !value.empty()) flags[index] = value == "1";
    };
    for (const core::XmlNode& n : cat.resolved("CBehavior", behavior_id)) {
        if (n.name != "Modification") continue;
        for (const auto& [name, text] : n.attrs) number(name, text);
        for (const core::XmlNode& g : n.children) {
            if (g.name == "StateFlags") flag(state, g);
            else if (g.name == "ModifyFlags") flag(modify, g);
            else if (g.name == "AbilClassDisableArray") flag(abil_class, g);
            else if (!g.attr("index")) number(g.name, g.attr_or("value", ""));
        }
    }

    auto take = [&](const char* name, double& field) {
        if (const auto it = numbers.find(name); it != numbers.end()) field = it->second;
    };
    take("MoveSpeedMultiplier", bb.move_speed_mult);
    take("AccelerationMultiplier", bb.accel_mult);
    take("DecelerationMultiplier", bb.decel_mult);
    take("AttackSpeedMultiplier", bb.attack_speed_mult);
    take("WeaponRange", bb.weapon_range_bonus);
    take("RangedWeaponRange", bb.ranged_weapon_range_bonus);
    take("WeaponScanBonus", bb.weapon_scan_bonus);
    if (const auto it = numbers.find("DetectArc"); it != numbers.end()) bb.no_detect = it->second == 0.0;

    auto off = [](const std::map<std::string, bool>& flags, const char* name) {
        const auto it = flags.find(name);
        return it != flags.end() && !it->second;
    };
    auto on = [](const std::map<std::string, bool>& flags, const char* name) {
        const auto it = flags.find(name);
        return it != flags.end() && it->second;
    };
    const std::pair<const char*, bool*> states[] = {
        {"Stun", &bb.stun},
        {"Invulnerable", &bb.invulnerable},
        {"Uncommandable", &bb.uncommandable},
        {"Untargetable", &bb.untargetable},
        {"SuppressCloak", &bb.suppress_cloak},
        {"Cloak", &bb.cloak},
        {"SuppressCollision", &bb.suppress_collision},
        {"SuppressPassenger", &bb.suppress_passenger},
        {"Benign", &bb.benign},
        {"Summoned", &bb.summoned},
        {"Passive", &bb.passive},
        {"Stasis", &bb.stasis},
        {"SuppressLifeRegen", &bb.no_life_regen},
        {"SuppressShieldsRegen", &bb.no_shield_regen},
        {"SuppressEnergyRegen", &bb.no_energy_regen},
        {"NoDraw", &bb.no_draw},
    };
    for (const auto& [name, field] : states)
        if (off(state, name)) *field = false;
    if (off(modify, "DisableAbils")) bb.disable_abils = false;
    if (off(modify, "Reveal")) bb.reveal = false;

    bb.suppress_attack = bb.suppress_attack && (on(state, "SuppressAttack") || on(abil_class, "CAbilAttack"));
    bb.disable_production = bb.disable_production && (on(abil_class, "CAbilTrain") || on(abil_class, "CAbilQueue") ||
                                                      on(abil_class, "CAbilWarpTrain"));
    bb.disable_research = bb.disable_research && on(abil_class, "CAbilResearch");
    bb.disable_morph = bb.disable_morph && (on(abil_class, "CAbilMorph") || on(abil_class, "CAbilMorphPlacement"));
    bb.disable_transport = bb.disable_transport && on(abil_class, "CAbilTransport");
    bb.root = on(modify, "SuppressMoving") || on(abil_class, "CAbilMove") || bb.move_speed_mult == 0.0;
}

}
