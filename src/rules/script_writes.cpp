#include "omc/rules/script_writes.hpp"

#include <algorithm>
#include <cstdlib>
#include <iterator>
#include <vector>

#include "omc/core/env_once.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/upgrades.hpp"
#include "omc/rules/ability.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

namespace {

template <std::size_t N>
bool one_of(const std::string& s, const char* const (&names)[N]) {
    return std::find(std::begin(names), std::end(names), s) != std::end(names);
}

bool starts(const std::string& s, const char* with) { return s.rfind(with, 0) == 0; }

bool ends(const std::string& s, const std::string& with) {
    return s.size() >= with.size() && s.compare(s.size() - with.size(), with.size(), with) == 0;
}

bool weapon_hit_acts(const data::Catalog& cat, const std::string& effect, const std::string& path) {
    for (const std::string& w : cat.ids("CWeapon")) {
        const auto hit = cat.weapon_damage_effect_id(w);
        if (!hit || *hit != effect) continue;
        if (path == "Amount") return true;
        for (const auto& [name, amount] : cat.weapon_attribute_bonus(w))
            if (path == "AttributeBonus[" + name + "]") return true;
    }
    return false;
}

bool spell_damage_acts(const data::Catalog& cat, const std::string& effect, const std::string& path) {
    const data::Catalog::Entry* e = spell_damage_fields_old() ? nullptr : cat.find("CEffect", effect);
    return e && e->tag == "CEffectDamage" && (path == "Amount" || (starts(path, "AttributeBonus[") && ends(path, "]")));
}

bool ability_acts(const std::string& tag, const std::string& path) {
    static constexpr const char* kAny[] = {"AutoCastRange", "Range[0]", "Cost[0].Cooldown.TimeUse", "Cost.Cooldown.TimeUse"};
    static constexpr const char* kCrew[] = {"MaxBuilders", "PowerBuildCostFactor", "PowerBuildBonusRate"};
    if (one_of(path, kAny)) return true;
    if (starts(tag, "CAbilEffect") && !spell_energy_fields_old() && (path == "Cost[0].Vital[Energy]" || path == "Cost.Vital[Energy]")) return true;
    if (tag == "CAbilTransport") return path == "TotalCargoSpace" || path == "MaxCargoCount" || path == "UnloadPeriod";
    if (tag == "CAbilBehavior") return path == "Cost[0].Vital[Energy]" || path == "Cost.Vital[Energy]" || path == "BehaviorArray[0]";
    if (tag == "CAbilBuildInProgress") return one_of(path, kCrew);
    if (tag == "CAbilHarvest") return path == "ResourceAmountBonus[Vespene]";
    if (!starts(path, "InfoArray[")) return false;
    if (tag == "CAbilTrain") return ends(path, "].Time") || ends(path, "].Effect") || ends(path, "].Location");
    return starts(tag, "CAbilMorph") && path.find("].DurationArray[") != std::string::npos;
}

}

bool script_write_acts(const data::Catalog& cat, const std::string& catalog, const std::string& entry, const std::string& path) {
    static constexpr const char* kUnit[] = {"LifeMax",       "LifeArmor",       "LifeArmorLevel",  "LifeRegenRate",       "LifeRegenDelay",
                                            "ShieldsMax",    "ShieldArmor",     "ShieldRegenRate", "ShieldRegenDelay",    "EnergyMax",
                                            "EnergyStart",   "EnergyRegenRate", "Speed",           "SpeedMultiplierCreep", "Acceleration",
                                            "Sight"};
    static constexpr const char* kWeapon[] = {"Range", "MinimumRange", "MinScanRange", "Period", "RateMultiplier"};
    static constexpr const char* kEffect[] = {"PeriodCount", "DrainVitalCostFactor", "RechargeVitalRate", "TimeFactor"};
    static constexpr const char* kIncome[] = {"Resources[Minerals]", "Resources[Vespene]"};
    static constexpr const char* kBehavior[] = {"Modification.MoveSpeedMultiplier", "Modification.AccelerationMultiplier"};
    if (catalog == "Unit") return one_of(path, kUnit);
    if (catalog == "Weapon") return one_of(path, kWeapon);
    if (catalog == "Behavior") return one_of(path, kBehavior);
    if (catalog == "Effect")
        return one_of(path, kEffect) || (!OMC_ENV_ONCE("OMC_INCOME_FIELD_OLD") && one_of(path, kIncome)) || (starts(path, "AreaArray[") && ends(path, "].Radius")) || starts(path, "PeriodicOffsetArray[") ||
               weapon_hit_acts(cat, entry, path) || spell_damage_acts(cat, entry, path);
    const data::Catalog::Entry* e = catalog == "Abil" ? cat.find("CAbil", entry) : nullptr;
    return e && ability_acts(e->tag, path);
}

std::uint64_t unit_write_key(const sim::World& world, const sim::Unit& u, const std::string& field) {
    if (u.player < 0) return 0;
    const std::vector<std::string>& list = world.researched(u.player);
    if (list.empty()) return 0;
    const std::string reference = "Unit," + u.catalog_id + "," + field;
    for (std::size_t k = sim::RuleAccess::upgrades_below(world, u.player, u.upgrades_folded); k-- > 0;)
        if (data::is_script_write(list[k]) && data::script_write_reference(list[k]) == reference)
            return (std::uint64_t(u.player + 1) << 32) + sim::RuleAccess::upgrade_place(world, u.player, k);
    return 0;
}

void write_player_field(sim::World& world, const data::Catalog& cat, std::int32_t player, const std::string& catalog,
                        const std::string& entry, const std::string& path, const std::string& value) {
    static const data::UpgradeCatalog writes;
    const std::string reference = catalog + "," + entry + "," + path;
    const std::vector<std::string>& list = world.researched(player);
    for (auto it = list.rbegin(); it != list.rend() && data::is_script_write(*it); ++it) {
        if (data::script_write_reference(*it) != reference) continue;
        if (data::script_write_value(*it) == value) return;
        break;
    }
    static const bool kEveryOld = std::getenv("OMC_CATALOG_WRITES_EVERY_OLD") != nullptr;
    const std::string id = data::script_write_id(sim::RuleAccess::upgrade_level(world, player), reference, value);
    world.grant_upgrade(player, id, behavior_id_hash(entry));
    const std::vector<std::string>& now = world.researched(player);
    for (std::size_t k = now.size() - 1; !kEveryOld && k-- > 0;)
        if (data::is_script_write(now[k]) && data::script_write_reference(now[k]) == reference) sim::RuleAccess::drop_upgrade(world, player, k);
    apply_upgrade_to_live(world, cat, writes, id, player, nullptr, false);
}

}
