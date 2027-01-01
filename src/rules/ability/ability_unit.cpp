#include "ability_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <map>
#include <utility>

#include "omc/rules/spawn.hpp"
#include "omc/rules/weapon_switch.hpp"
#include "omc/core/env_once.hpp"
#include "omc/core/xml.hpp"
#include "omc/data/behavior_layers.hpp"
#include "omc/data/economy.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/weapon.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

double weapon_upgrade_bonus(const data::Catalog& cat, const data::UpgradeCatalog& up,
                            const std::string& weapon_id,
                            const std::vector<std::string>& researched) {
    const auto eff = cat.weapon_damage_effect_id(weapon_id);
    if (!eff) return 0.0;
    double bonus = 0.0;
    for (const std::string& upg : researched) {
        if (!up.contains(upg)) continue;
        for (const data::UpgradeEffect& e : up.resolve(upg))
            if (e.catalog == "Effect" && e.entry == *eff && e.field == "Amount")
                bonus += e.delta();
    }
    return bonus;
}

std::vector<std::string> army_weapon_upgrade_ids(const data::Catalog& cat, const data::UpgradeCatalog& up,
                                                 const std::string& army_unit) {
    std::vector<std::string> out;
    if (army_unit.empty()) return out;
    std::string eff;
    for (const std::string& w : cat.array_links("CUnit", army_unit, "WeaponArray"))
        if (!w.empty() && cat.weapon_damage(w))
            if (auto d = cat.weapon_damage_effect_id(w)) {
                eff = *d;
                break;
            }
    if (eff.empty()) return out;
    for (const std::string& id : up.ids()) {
        if (id.empty() || !std::isdigit(static_cast<unsigned char>(id.back())))
            continue;
        for (const data::UpgradeEffect& e : up.resolve(id))
            if (e.catalog == "Effect" && e.entry == eff && e.field == "Amount") {
                out.push_back(id);
                break;
            }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const std::string& a, const std::string& b) { return a.back() < b.back(); });
    return out;
}

std::vector<std::string> army_armor_upgrade_ids(const data::UpgradeCatalog& up,
                                                const std::string& army_unit) {
    std::vector<std::string> out;
    if (army_unit.empty()) return out;
    for (const std::string& id : up.ids()) {
        if (id.empty() || !std::isdigit(static_cast<unsigned char>(id.back())))
            continue;
        for (const data::UpgradeEffect& e : up.resolve(id))
            if (e.catalog == "Unit" && e.entry == army_unit && e.field == "LifeArmor") {
                out.push_back(id);
                break;
            }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const std::string& a, const std::string& b) { return a.back() < b.back(); });
    return out;
}

std::vector<std::string> army_shield_upgrade_ids(const data::UpgradeCatalog& up,
                                                 const std::string& army_unit) {
    std::vector<std::string> out;
    if (army_unit.empty()) return out;
    for (const std::string& id : up.ids()) {
        if (id.empty() || !std::isdigit(static_cast<unsigned char>(id.back())))
            continue;
        for (const data::UpgradeEffect& e : up.resolve(id))
            if (e.catalog == "Unit" && e.entry == army_unit && e.field == "ShieldArmor") {
                out.push_back(id);
                break;
            }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const std::string& a, const std::string& b) { return a.back() < b.back(); });
    return out;
}

double armor_upgrade_bonus(const data::UpgradeCatalog& up, const std::string& unit_name,
                           const std::vector<std::string>& researched) {
    double bonus = 0.0;
    for (const std::string& upg : researched) {
        if (!up.contains(upg)) continue;
        for (const data::UpgradeEffect& e : up.resolve(upg))
            if (e.catalog == "Unit" && e.entry == unit_name && e.field == "LifeArmor")
                bonus += e.delta();
    }
    return bonus;
}

static double fold_field(const data::UpgradeCatalog& up, const std::vector<std::string>& researched,
                         const char* catalog, const std::string& entry, const char* field, double base) {
    return data::fold_upgrade_field(up, researched, catalog, entry, field, base);
}

bool spell_damage_fields_old() { return OMC_ENV_ONCE("OMC_SPELL_DAMAGE_FIELDS_OLD") != nullptr; }
bool spell_energy_fields_old() { return OMC_ENV_ONCE("OMC_SPELL_ENERGY_FIELDS_OLD") != nullptr; }
bool upgrade_fields_old() { return OMC_ENV_ONCE("OMC_UPGRADE_FIELDS_OLD") != nullptr; }

namespace {

template <class F>
void each_write(const data::UpgradeCatalog& up, const std::vector<std::string>& researched, const char* catalog,
                const std::string& entry, const char* field, F&& fn) {
    for (const std::string& id : researched) {
        if (!up.contains(id)) continue;
        for (const data::UpgradeEffect& e : up.resolve(id))
            if (e.catalog == catalog && e.entry == entry && e.field == field) fn(e);
    }
}

std::size_t offset_slot(const data::UpgradeEffect& e) {
    char* end = nullptr;
    const unsigned long k = std::strtoul(e.field_index.c_str(), &end, 10);
    return e.field_index.empty() || *end != '\0' || k > 254 ? 255 : std::size_t(k);
}

double apply_offset(const data::UpgradeEffect& e, int axis, double base) {
    data::UpgradeEffect part = e;
    const std::size_t comma = e.value.find(',');
    if (axis == 0) part.value = e.value.substr(0, comma);
    else if (comma == std::string::npos) return base;
    else part.value = e.value.substr(comma + 1);
    return part.apply(base);
}

void fold_splash_line(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& weapon,
                      const std::vector<std::string>& researched, int& count, Fixed& first, Fixed& step, bool from_source) {
    if (count < 2) return;
    const std::string eff = cat.weapon_effect_id(weapon);
    std::vector<std::pair<double, double>> at;
    for (const std::string& off : cat.array_links("CEffect", eff, "PeriodicOffsetArray")) {
        if (off.empty()) continue;
        const std::size_t comma = off.find(',');
        at.emplace_back(std::strtod(off.c_str(), nullptr),
                        comma == std::string::npos ? 0.0 : std::strtod(off.c_str() + comma + 1, nullptr));
    }
    if (at.size() > std::size_t(count) || at.size() < 2) return;
    if (at.size() != std::size_t(count) && OMC_ENV_ONCE("OMC_OFFSET_PAIR_OLD")) return;
    bool touched = false;
    each_write(up, researched, "Effect", eff, "PeriodicOffsetArray", [&](const data::UpgradeEffect& e) {
        const std::size_t k = offset_slot(e);
        if (k >= 255) return;
        if (k >= at.size()) at.resize(k + 1);
        at[k] = {apply_offset(e, 0, at[k].first), apply_offset(e, 1, at[k].second)};
        touched = true;
    });
    if (!touched) return;
    double lo = 0.0, hi = 0.0;
    for (std::size_t i = 0; i < at.size(); ++i) {
        const double v = at[i].first != 0.0 ? at[i].first : at[i].second;
        lo = i == 0 ? v : std::min(lo, v);
        hi = i == 0 ? v : std::max(hi, v);
    }
    const double gap = (hi - lo) / double(at.size() - 1);
    count = int(at.size());
    first = Fixed::from_double(from_source ? std::min(std::fabs(lo), std::fabs(hi)) : lo);
    step = Fixed::from_double(from_source ? std::fabs(gap) : gap);
}

void fold_cloak(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& unit_name,
                const std::vector<std::string>& researched, sim::Unit& u) {
    for (const std::string& ab : cat.array_links("CUnit", unit_name, "AbilArray")) {
        const std::vector<std::string> own = ab.empty() ? std::vector<std::string>() : cat.array_links("CAbil", ab, "BehaviorArray");
        if (own.empty() || !cat.cloak_drain(own.front())) continue;
        each_write(up, researched, "Abil", ab, "BehaviorArray", [&](const data::UpgradeEffect& e) {
            if (e.op != data::UpgradeEffect::Op::Set || e.field_index != "0" || !cat.find("CBehavior", e.value)) return;
            const auto drain = cat.cloak_drain(e.value);
            u.cloak_drain = drain ? Fixed::from_double(*drain) : Fixed();
            u.cloak_free = !drain;
        });
    }
}

void fold_unit_fields(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& unit_name,
                      const std::vector<std::string>& weapons, const std::vector<std::string>& researched, sim::Unit& u,
                      const std::vector<std::string>& held) {
    const auto fold = [&](const char* catalog, const std::string& entry, const char* name, Fixed& v) {
        v = Fixed::from_double(data::fold_upgrade_field(up, researched, catalog, entry, name, v.to_double()));
    };
    fold("Unit", unit_name, "LifeRegenRate", u.life_regen);
    fold("Unit", unit_name, "LifeRegenDelay", u.life_regen_delay);
    if (const std::string ab = cat.transport_ability(unit_name); !ab.empty()) fold("Abil", ab, "UnloadPeriod", u.unload_period);
    fold_cloak(cat, up, unit_name, researched, u);
    if (!weapons.empty())
        fold_splash_line(cat, up, weapons[0], held, u.splash_line_count, u.splash_line_first, u.splash_line_step,
                         u.splash_line_from_source);
    if (weapons.size() >= 2)
        fold_splash_line(cat, up, weapons[1], held, u.wpn2_area.splash_line_count, u.wpn2_area.splash_line_first,
                         u.wpn2_area.splash_line_step, u.wpn2_area.splash_line_from_source);
}

}

Fixed fold_effect_upgrade(const data::UpgradeCatalog& up, const std::vector<std::string>& researched,
                          const std::string& entry, std::uint8_t field, std::uint8_t index, Fixed base) {
    if (field > sim::kFieldPeriodCount && upgrade_fields_old()) return base;
    const double b = base.to_double();
    double v = b;
    const auto whole = [&](const char* catalog, const std::string& name) {
        v = data::fold_upgrade_whole_field(up, researched, catalog, entry, name, b);
    };
    switch (field) {
        case sim::kFieldAreaRadius: whole("Effect", "AreaArray[" + std::to_string(int(index)) + "].Radius"); break;
        case sim::kFieldPeriodCount: whole("Effect", "PeriodCount"); break;
        case sim::kFieldHealDrain: whole("Effect", "DrainVitalCostFactor"); break;
        case sim::kFieldHealRate: whole("Effect", "RechargeVitalRate"); break;
        case sim::kFieldAutocastRange: whole("Abil", "AutoCastRange"); break;
        case sim::kFieldIncome:
            if (!OMC_ENV_ONCE("OMC_INCOME_FIELD_OLD")) whole("Effect", index == 0 ? "Resources[Minerals]" : "Resources[Vespene]");
            break;
        case sim::kFieldDamage:
            if (!spell_damage_fields_old()) whole("Effect", "Amount");
            break;
        case sim::kFieldDamageBonus:
            if (spell_damage_fields_old()) break;
            each_write(up, researched, "Effect", entry, "AttributeBonus", [&](const data::UpgradeEffect& e) {
                if (filter_attr_bit(e.field_index) == std::uint32_t(1) << index) v = e.apply(v);
            });
            break;
        case sim::kFieldOffsetX:
        case sim::kFieldOffsetY:
            each_write(up, researched, "Effect", entry, "PeriodicOffsetArray", [&](const data::UpgradeEffect& e) {
                if (offset_slot(e) == index) v = apply_offset(e, field == sim::kFieldOffsetY ? 1 : 0, v);
            });
            break;
        case sim::kFieldOffsetCount:
            each_write(up, researched, "Effect", entry, "PeriodicOffsetArray", [&](const data::UpgradeEffect& e) {
                if (const std::size_t k = offset_slot(e); k < 255) v = std::max(v, double(k + 1));
            });
            break;
        default: break;
    }
    return v == b ? base : Fixed::from_double(v);
}

std::unordered_map<std::uint32_t, std::string> upgrade_field_entries(const data::UpgradeCatalog& up) {
    std::unordered_map<std::uint32_t, std::string> out;
    for (const std::string& id : up.ids())
        for (const data::UpgradeEffect& e : up.resolve(id)) {
            const bool range = e.catalog == "Abil" && e.field == "AutoCastRange" && !upgrade_fields_old();
            if (!e.entry.empty() && (e.catalog == "Effect" || range)) out[behavior_id_hash(e.entry)] = e.entry;
        }
    return out;
}

Fixed fold_energy_cost(const data::UpgradeCatalog& up, const std::vector<std::string>& researched,
                       const std::string& abil, Fixed base) {
    if (upgrade_fields_old()) return base;
    const double b = base.to_double();
    double v = data::fold_upgrade_whole_field(up, researched, "Abil", abil, "Cost[0].Vital[Energy]", b);
    v = data::fold_upgrade_whole_field(up, researched, "Abil", abil, "Cost.Vital[Energy]", v);
    return v == b ? base : Fixed::from_double(v);
}

FoldSpan fold_span(const std::vector<std::string>& researched, const std::vector<std::string>* held) {
    if (!held || held->size() <= researched.size() || std::none_of(held->begin(), held->end(), data::is_script_write)) return {{}, researched};
    return {{held->begin(), held->end() - std::ptrdiff_t(researched.size())}, *held};
}

static bool rest_fields_old() { return OMC_ENV_ONCE("OMC_UPGRADE_REST_FIELDS_OLD") != nullptr; }

static double fold_written(const data::UpgradeCatalog& up, const std::vector<std::string>& list, const char* catalog,
                           const std::string& entry, const char* field, double base) {
    for (const std::string& id : list)
        if (up.contains(id) && (data::is_script_write(id) || !rest_fields_old()))
            for (const data::UpgradeEffect& e : up.resolve(id))
                if (e.catalog == catalog && e.entry == entry && e.field == field) base = e.apply(base);
    return base;
}

double fold_period(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::vector<std::string>& researched,
                   const std::vector<std::string>& held, const std::string& weapon) {
    const FoldSpan span = held.size() <= researched.size() || (rest_fields_old() && std::none_of(held.begin(), held.end(), data::is_script_write))
                              ? FoldSpan{{}, researched}
                              : FoldSpan{{held.begin(), held.end() - std::ptrdiff_t(researched.size())}, held};
    const double seed = cat.scalar_num("CWeapon", weapon, "Period").value_or(0.8332);
    const double was = fold_written(up, span.before, "Weapon", weapon, "Period", seed);
    const double now = fold_written(up, span.all, "Weapon", weapon, "Period", seed);
    return was > 0.0 && now > 0.0 ? now / was : 1.0;
}

bool write_touches(const data::UpgradeCatalog& up, const std::vector<std::string>& list, const char* catalog, const std::string& entry,
                   const char* field) {
    return std::any_of(list.begin(), list.end(), [&](const std::string& id) {
        if (!data::is_script_write(id)) return false;
        const data::UpgradeEffect& e = up.resolve(id).front();
        return e.catalog == catalog && e.entry == entry && e.field == field;
    });
}

bool set_written_period(const data::Catalog& cat, const data::UpgradeCatalog& up, const FoldSpan& span, const std::vector<std::string>& researched,
                        const std::string& weapon, Fixed& period) {
    if (!write_touches(up, researched, "Weapon", weapon, "Period") && !write_touches(up, researched, "Weapon", weapon, "RateMultiplier")) return false;
    const double whole = fold_written(up, span.all, "Weapon", weapon, "Period", cat.scalar_num("CWeapon", weapon, "Period").value_or(0.8332));
    double rate = cat.scalar_num("CWeapon", weapon, "RateMultiplier").value_or(1.0);
    for (const std::string& id : span.all) {
        if (!up.contains(id)) continue;
        const data::UpgradeEffect* last = nullptr;
        for (const data::UpgradeEffect& e : up.resolve(id))
            if (e.catalog == "Weapon" && e.field == "RateMultiplier" && e.entry == weapon) last = &e;
        if (last) rate = last->apply(rate);
    }
    if (whole <= 0.0 || rate <= 0.0) return false;
    period = Fixed::from_double(whole) / Fixed::from_double(rate);
    return true;
}

static double sight_bonus(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& unit, const std::vector<std::string>& list) {
    std::map<std::string, double> of;
    for (const core::XmlNode& n : cat.resolved("CUnit", unit))
        if (n.name == "SightBonus") of[n.attr_or("index", "")] = std::strtod(n.attr_or("value", "0").c_str(), nullptr);
    double most = 0.0;
    for (const auto& [index, base] : of) most = std::max(most, base);
    const double had = most;
    each_write(up, list, "Unit", unit, "SightBonus", [&](const data::UpgradeEffect& e) {
        double& v = of[e.field_index];
        v = e.apply(v);
    });
    most = 0.0;
    for (const auto& [index, now] : of) most = std::max(most, now);
    return most - had;
}

static void widen_sight(const data::Catalog& cat, const std::vector<std::string>& weapons, Fixed more, sim::Unit& u) {
    const auto seen = [&] { return std::max(u.sight - Fixed::from_double(3.5), u.wpn_range); };
    const Fixed was = seen();
    u.sight = u.sight + more;
    if (!weapons.empty() && cat.scalar_num("CWeapon", weapons[0], "MinScanRange").value_or(0.0) <= 0.0) u.acquire_range = u.acquire_range + seen() - was;
}

static void fold_written_fields(const data::UpgradeCatalog& up, const std::string& unit_name, const std::vector<std::string>& weapons,
                                const std::vector<std::string>& researched, sim::Unit& u) {
    if (rest_fields_old() && std::none_of(researched.begin(), researched.end(), data::is_script_write)) return;
    const auto fold = [&](const char* catalog, const std::string& entry, const char* field, Fixed& v) {
        const double was = v.to_double(), now = fold_written(up, researched, catalog, entry, field, was);
        if (now != was) v = Fixed::from_double(now);
    };
    fold("Unit", unit_name, "Sight", u.sight);
    if (u.shields_max.raw() > 0) {
        fold("Unit", unit_name, "ShieldRegenRate", u.shield_regen_rate);
        fold("Unit", unit_name, "ShieldRegenDelay", u.shield_regen_delay);
    }
    if (!weapons.empty()) fold("Weapon", weapons[0], "MinimumRange", u.wpn_min_range);
    if (weapons.size() >= 2) fold("Weapon", weapons[1], "MinimumRange", u.wpn2_min_range);
}

static void fold_unit_upgrades(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& unit_name,
                               const std::vector<std::string>& researched, sim::Unit& u,
                               const std::vector<std::string>& held);

void apply_unit_upgrades(const data::Catalog& cat, const data::UpgradeCatalog& up,
                         const std::string& unit_name, const std::vector<std::string>& researched,
                         sim::Unit& u, const std::vector<std::string>* held) {
    if (researched.empty()) return;
    const bool swapped = u.burrowed_wpn_on && !OMC_ENV_ONCE("OMC_BURROW_UPGRADE_OLD");
    if (swapped) u.swap_burrow_weapon();
    fold_unit_upgrades(cat, up, unit_name, researched, u, held && !OMC_ENV_ONCE("OMC_OFFSET_PAIR_OLD") ? *held : researched);
    if (swapped) u.swap_burrow_weapon();
    fold_burrowed_weapon(cat, up, researched, u, held);
    fold_toggled_weapon(cat, up, researched, u, held);
}

static void fold_unit_upgrades(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& unit_name,
                               const std::vector<std::string>& researched, sim::Unit& u,
                               const std::vector<std::string>& held) {
    const std::vector<std::string> weapons = carried_weapons(cat, unit_name, u);
    const FoldSpan span = fold_span(researched, &held);

    auto fold_weapon = [&](const std::string& w, Fixed& dst) {
        auto eff = cat.weapon_damage_effect_id(w);
        if (!eff) return;
        const int h = cat.weapon_hit_count(w).value_or(1);
        const double per_hit = dst.to_double() / (h > 0 ? h : 1);
        dst = Fixed::from_double(fold_field(up, researched, "Effect", *eff, "Amount", per_hit) *
                                 (h > 0 ? h : 1));
    };
    if (!weapons.empty()) fold_weapon(weapons[0], u.wpn_damage);
    if (weapons.size() >= 2) fold_weapon(weapons[1], u.wpn2_damage);

    const auto fold_bonus = [&](const std::string& w, std::uint32_t& bits, Fixed& amount) {
        if (span.before.empty()) return fold_live_attribute_bonus(cat, up, w, researched, bits, amount);
        std::uint32_t was_bits = 0, now_bits = 0;
        Fixed was, now;
        weapon_attribute_bonus(cat, w, was_bits, was, &up, &span.before);
        weapon_attribute_bonus(cat, w, now_bits, now, &up, &span.all);
        const auto eff = cat.weapon_damage_effect_id(w);
        if (was_bits == now_bits && was == now && !(eff && write_touches(up, researched, "Effect", *eff, "AttributeBonus"))) return;
        bits = now_bits;
        amount = now;
    };
    if (!weapons.empty()) fold_bonus(weapons[0], u.wpn_bonus_attr, u.wpn_bonus_amount);
    if (weapons.size() >= 2) fold_bonus(weapons[1], u.wpn2_bonus_attr, u.wpn2_bonus_amount);

    u.armor = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "LifeArmor",
                                            u.armor.to_double()));
    u.armor_level = Fixed::from_double(fold_field(up, researched, "Unit", unit_name,
                                                  "LifeArmorLevel", u.armor_level.to_double()));

    u.speed        = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "Speed",
                                                   u.speed.to_double()));
    if (!OMC_ENV_ONCE("OMC_UPGRADE_NO_ACCEL_FOLD"))
        u.accel = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "Acceleration",
                                                u.accel.to_double()));
    u.shield_armor = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "ShieldArmor",
                                                   u.shield_armor.to_double()));
    const double base_life_max = u.hp_max.to_double();
    const double new_life_max = fold_field(up, researched, "Unit", unit_name, "LifeMax", base_life_max);
    if (new_life_max != base_life_max) {
        const bool living = u.hp.raw() > 0;
        u.hp_max = Fixed::from_double(new_life_max);
        u.hp = u.hp + Fixed::from_double(new_life_max - base_life_max);
        if (living && u.hp.raw() <= 0 && u.hp_max.raw() > 0) u.hp = std::min(u.hp_max, Fixed::from_int(1));
    }
    u.energy_max = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "EnergyMax",
                                                 u.energy_max.to_double()));
    u.energy     = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "EnergyStart",
                                                 u.energy.to_double()));
    u.energy_regen = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "EnergyRegenRate",
                                                   u.energy_regen.to_double()));
    if (u.energy > u.energy_max) u.energy = u.energy_max;
    const double base_shields_max = u.shields_max.to_double();
    const double new_shields_max = fold_field(up, researched, "Unit", unit_name, "ShieldsMax", base_shields_max);
    if (new_shields_max != base_shields_max) {
        u.shields_max = Fixed::from_double(new_shields_max);
        u.shields = std::max(Fixed(), u.shields + Fixed::from_double(new_shields_max - base_shields_max));
    }
    u.speed_mult_creep = Fixed::from_double(fold_field(up, researched, "Unit", unit_name, "SpeedMultiplierCreep",
                                                       u.speed_mult_creep.to_double()));
    if (!weapons.empty())
        u.wpn_range = Fixed::from_double(fold_field(up, researched, "Weapon", weapons[0], "Range",
                                                    u.wpn_range.to_double()));
    if (weapons.size() >= 2)
        u.wpn2_range = Fixed::from_double(fold_field(up, researched, "Weapon", weapons[1], "Range",
                                                     u.wpn2_range.to_double()));
    if (const std::string bv = cat.burrowed_variant(unit_name); !bv.empty()) {
        u.burrow_speed = Fixed::from_double(fold_field(up, researched, "Unit", bv, "Speed", u.burrow_speed.to_double()));
        u.can_burrow_move = u.burrow_speed.raw() > 0;
    }
    if (!weapons.empty())
        u.acquire_range = Fixed::from_double(fold_field(up, researched, "Weapon", weapons[0], "MinScanRange",
                                                        u.acquire_range.to_double()));
    if (u.cargo_space > 0 && !std::getenv("OMC_ABIL_UPGRADE_FOLD_OLD"))
        for (const std::string& ab : cat.array_links("CUnit", unit_name, "AbilArray")) {
            const data::Catalog::Entry* ae = ab.empty() ? nullptr : cat.find("CAbil", ab);
            if (!ae || ae->tag != "CAbilTransport") continue;
            u.cargo_space = int(std::lround(fold_field(up, researched, "Abil", ab, "TotalCargoSpace", double(u.cargo_space))));
            if (u.cargo_count > 0) u.cargo_count = int(std::lround(fold_field(up, researched, "Abil", ab, "MaxCargoCount", double(u.cargo_count))));
            break;
        }
    fold_written_fields(up, unit_name, weapons, researched, u);
    if (!OMC_ENV_ONCE("OMC_SIGHT_BONUS_OLD") && u.sight.raw() > 0)
        if (const double more = sight_bonus(cat, up, unit_name, span.all) - sight_bonus(cat, up, unit_name, span.before); more != 0.0)
            widen_sight(cat, weapons, Fixed::from_double(more), u);
    if (!weapons.empty()) {
        sim::Unit::WeaponArea first = u.first_area();
        widen_weapon_area(cat, up, weapons[0], held, first);
        u.set_first_area(first);
    }
    if (weapons.size() >= 2) widen_weapon_area(cat, up, weapons[1], held, u.wpn2_area);
    if (!upgrade_fields_old()) fold_unit_fields(cat, up, unit_name, weapons, researched, u, held);
    static const bool rate_last_wins = std::getenv("OMC_RATE_LAST_WINS") != nullptr;
    double rate[2] = {0.0, 0.0};
    if (rate_last_wins) {
        for (const std::string& upg : researched) {
            if (!up.contains(upg)) continue;
            for (const data::UpgradeEffect& e : up.resolve(upg)) {
                if (e.catalog != "Weapon" || e.field != "RateMultiplier") continue;
                int idx = -1;
                if (!weapons.empty() && weapons[0] == e.entry) idx = 0;
                else if (weapons.size() >= 2 && weapons[1] == e.entry) idx = 1;
                if (idx >= 0) rate[idx] = e.delta();
            }
        }
    } else {
        for (std::size_t i = 0; i < 2 && i < weapons.size(); ++i) {
            const double seed = cat.scalar_num("CWeapon", weapons[i], "RateMultiplier").value_or(1.0);
            if (seed <= 0.0) continue;
            const auto rate_after = [&](const std::vector<std::string>& list) {
                double v = seed;
                for (const std::string& upg : list) {
                    if (!up.contains(upg)) continue;
                    const data::UpgradeEffect* last = nullptr;
                    for (const data::UpgradeEffect& e : up.resolve(upg))
                        if (e.catalog == "Weapon" && e.field == "RateMultiplier" && e.entry == weapons[i]) last = &e;
                    if (last) v = last->apply(v);
                }
                return v;
            };
            const double was = rate_after(span.before);
            rate[i] = was > 0.0 ? rate_after(span.all) / was : 1.0;
        }
    }
    for (std::size_t i = 0; i < 2 && i < weapons.size(); ++i) {
        Fixed& period = i == 0 ? u.wpn_period : u.wpn2_period;
        if (!rate_last_wins && set_written_period(cat, up, span, researched, weapons[i], period)) {
            rate[i] = 1.0;
            continue;
        }
        if (const double slower = fold_period(cat, up, researched, held, weapons[i]); slower != 1.0) period = Fixed::from_double(period.to_double() * slower);
    }
    for (double& r : rate)
        if (rate_last_wins) r = r != 0.0 ? 1.0 + r : 1.0;
    if (rate[0] != 1.0 && rate[0] > 0.0 && u.wpn_period.raw() > 0)
        u.wpn_period = u.wpn_period / Fixed::from_double(rate[0]);
    if (rate[1] != 1.0 && rate[1] > 0.0 && u.wpn2_period.raw() > 0)
        u.wpn2_period = u.wpn2_period / Fixed::from_double(rate[1]);
}

static UpgradeRevert snapshot_revert(std::uint32_t id, const sim::Unit& u) {
    UpgradeRevert r{id, u.wpn_damage, u.wpn2_damage, u.armor, u.speed, u.shield_armor,
                         u.hp_max, u.hp, u.energy_max, u.energy, u.wpn_range, u.wpn2_range,
                         u.wpn_period, u.wpn2_period, u.wpn_bonus_amount, u.shields_max, u.shields,
                         u.acquire_range, u.speed_mult_creep, u.burrow_speed, u.wpn_bonus_attr, u.accel, u.burrowed_wpn, u.toggle_wpn};
    r.life_regen = u.life_regen;
    r.life_regen_delay = u.life_regen_delay;
    r.unload_period = u.unload_period;
    r.cloak_drain = u.cloak_drain;
    r.cloak_free = u.cloak_free;
    r.area = u.first_area();
    r.wpn2_area = u.wpn2_area;
    r.rest = {u.sight, u.shield_regen_rate, u.shield_regen_delay, u.wpn_min_range, u.wpn2_min_range};
    r.cargo = {u.cargo_space, u.cargo_count};
    return r;
}
static bool line_differs(const sim::Unit::WeaponArea& a, const sim::Unit::WeaponArea& b) {
    return a.splash_line_count != b.splash_line_count || a.splash_line_first != b.splash_line_first ||
           a.splash_line_step != b.splash_line_step || a.splash_inner != b.splash_inner || a.splash_mid != b.splash_mid ||
           a.splash_outer != b.splash_outer || a.splash_line_radius != b.splash_line_radius || a.arc_radius[0] != b.arc_radius[0] ||
           a.arc_radius[1] != b.arc_radius[1];
}
static bool block_differs(const sim::Unit::BurrowWeapon& a, const sim::Unit::BurrowWeapon& b) {
    return a.damage != b.damage || a.period != b.period || a.range != b.range || a.acquire != b.acquire ||
           a.bonus_attr != b.bonus_attr || a.bonus_amount != b.bonus_amount || line_differs(a.area, b.area);
}
static bool revert_differs(const UpgradeRevert& r, const sim::Unit& u) {
    return r.wpn_damage != u.wpn_damage || r.wpn2_damage != u.wpn2_damage || r.armor != u.armor ||
           r.speed != u.speed || r.shield_armor != u.shield_armor || r.hp_max != u.hp_max ||
           r.hp != u.hp || r.energy_max != u.energy_max || r.energy != u.energy ||
           r.wpn_range != u.wpn_range || r.wpn2_range != u.wpn2_range ||
           r.wpn_period != u.wpn_period || r.wpn2_period != u.wpn2_period ||
           r.wpn_bonus_amount != u.wpn_bonus_amount || r.wpn_bonus_attr != u.wpn_bonus_attr ||
           r.shields_max != u.shields_max || r.shields != u.shields || r.acquire_range != u.acquire_range ||
           r.speed_mult_creep != u.speed_mult_creep || r.burrow_speed != u.burrow_speed ||
           r.accel != u.accel || block_differs(r.burrowed_wpn, u.burrowed_wpn) ||
           block_differs(r.toggle_wpn, u.toggle_wpn) || r.life_regen != u.life_regen ||
           r.life_regen_delay != u.life_regen_delay || r.unload_period != u.unload_period ||
           r.cloak_drain != u.cloak_drain || r.cloak_free != u.cloak_free ||
           line_differs(r.area, u.first_area()) || line_differs(r.wpn2_area, u.wpn2_area) ||
           r.cargo != std::array<std::int32_t, 2>{u.cargo_space, u.cargo_count} ||
           r.rest != std::array<Fixed, 5>{u.sight, u.shield_regen_rate, u.shield_regen_delay, u.wpn_min_range, u.wpn2_min_range};
}

static bool owner_writes_old() { return OMC_ENV_ONCE("OMC_OWNER_WRITES_OLD") != nullptr; }

static std::vector<std::string> untaken_upgrades(const data::UpgradeCatalog& up, const std::vector<std::string>& list,
                                                 std::vector<std::string>& held, std::vector<std::string> before = {}) {
    std::vector<std::string> out;
    const auto more_held = [&](const std::string& id) {
        before.push_back(id);
        return std::count(held.begin(), held.end(), id) >= std::count(before.begin(), before.end(), id);
    };
    const auto last_write = [&](const std::string& reference) {
        for (std::size_t k = held.size(); k-- > 0;)
            if (data::is_script_write(held[k]) && data::script_write_reference(held[k]) == reference) return k;
        return held.size();
    };
    for (const std::string& id : list) {
        const auto taken = std::find(held.begin(), held.end(), id);
        if (data::is_script_write(id)) {
            const std::string reference = data::script_write_reference(id);
            for (std::size_t k; (k = last_write(reference)) < held.size();) held.erase(held.begin() + std::ptrdiff_t(k));
        } else if (more_held(id) && taken != held.end()) {
            if (!up.contains(id)) continue;
            const std::size_t at = std::size_t(taken - held.begin());
            std::vector<std::pair<std::string, std::string>> lost;
            for (const data::UpgradeEffect& e : up.resolve(id)) {
                const std::size_t k = last_write(e.reference);
                if (k >= held.size() || k < at || !e.is_numeric()) continue;
                if (std::none_of(lost.begin(), lost.end(), [&](const auto& l) { return l.first == e.reference; }))
                    lost.emplace_back(e.reference, data::script_write_value(held[k]));
            }
            if (lost.empty()) continue;
            held.erase(taken);
            held.push_back(id);
            for (const auto& [reference, value] : lost) {
                data::UpgradeEffect start;
                start.value = value;
                double v = start.numeric_value();
                for (std::size_t k = last_write(reference) + 1; k < held.size(); ++k)
                    if (up.contains(held[k]))
                        for (const data::UpgradeEffect& e : up.resolve(held[k]))
                            if (e.reference == reference) v = e.apply(v);
                char text[48];
                std::snprintf(text, sizeof text, "%.12g", v);
                out.push_back(data::script_write_id(0, reference, text));
            }
            continue;
        }
        held.push_back(id);
        out.push_back(id);
    }
    return out;
}

std::size_t apply_upgrade_to_live(sim::World& w, const data::Catalog& cat,
                                  const data::UpgradeCatalog& up, const std::string& upgrade_id,
                                  int player, std::vector<UpgradeRevert>* revert, bool units) {
    if (!up.contains(upgrade_id)) return 0;
    const std::vector<std::string> just{upgrade_id};
    std::size_t pushed = 0;
    const std::vector<std::string>& list = w.researched(player);
    const auto at = std::find(list.begin(), list.end(), upgrade_id);
    const std::uint32_t idx = at == list.end() ? 0xFFFFFFFFu : sim::RuleAccess::upgrade_place(w, player, std::size_t(at - list.begin()));
    std::vector<std::string> held(list.begin(), at == list.end() ? at : at + 1);
    if (at == list.end()) held.push_back(upgrade_id);
    for (std::uint32_t id = 0; units && id < w.units().size(); ++id) {
        sim::Unit& u = w.unit(id);
        if (!u.alive || u.player != player || u.catalog_id.empty()) continue;
        std::vector<std::string> fresh = just;
        std::vector<std::string> whole;
        if (u.upgrades_named && !owner_writes_old()) {
            whole = u.upgrades_held;
            fresh = untaken_upgrades(up, just, u.upgrades_held);
            whole.insert(whole.end(), fresh.begin(), fresh.end());
            if (fresh.empty()) {
                if (u.upgrades_folded == idx) u.upgrades_folded = idx + 1;
                continue;
            }
        } else if (u.upgrades_named) {
            if (std::find(u.upgrades_held.begin(), u.upgrades_held.end(), upgrade_id) != u.upgrades_held.end()) {
                if (u.upgrades_folded == idx) u.upgrades_folded = idx + 1;
                continue;
            }
            u.upgrades_held.push_back(upgrade_id);
        }
        const UpgradeRevert pre = snapshot_revert(id, u);
        apply_unit_upgrades(cat, up, u.catalog_id, fresh, u, whole.empty() ? &held : &whole);
        if (u.upgrades_folded == idx) u.upgrades_folded = idx + 1;
        const std::shared_ptr<const sim::Unit> armed = switch_weapons(cat, up, held, u, &w);
        if (armed) w.assign_weapon_side_fx(u);
        if (revert && (armed || revert_differs(pre, u))) {
            revert->push_back(pre);
            revert->back().armed = armed;
            ++pushed;
        }
    }
    static const bool no_beh = std::getenv("OMC_UPGRADE_NO_BEHAVIOR_FOLD") != nullptr;
    if (!no_beh) {
        std::vector<std::pair<std::string, std::string>> done;
        for (const data::UpgradeEffect& e : up.resolve(upgrade_id)) {
            if (e.catalog != "Behavior" || e.entry.empty()) continue;
            const bool spd = e.field == "Modification.MoveSpeedMultiplier";
            const bool acc = e.field == "Modification.AccelerationMultiplier";
            if (!spd && !acc) continue;
            if (std::find(done.begin(), done.end(), std::make_pair(e.entry, e.field)) != done.end()) continue;
            done.emplace_back(e.entry, e.field);
            const auto bb = cat.behavior_buff(e.entry);
            if (!bb) continue;
            const std::uint32_t tag = behavior_id_hash(e.entry);
            sim::World::BehaviorUpgradeMod m;
            if (const sim::World::BehaviorUpgradeMod* cur = w.behavior_upgrade_mod(player, tag)) m = *cur;
            Fixed& slot = spd ? m.move_speed_mult : m.accel_mult;
            const double seed = slot.raw() >= 0 ? slot.to_double() : (spd ? bb->move_speed_mult : bb->accel_mult);
            slot = Fixed::from_double(fold_field(up, just, "Behavior", e.entry, e.field.c_str(), seed));
            w.put_behavior_upgrade_mod(player, tag, m);
        }
    }
    return pushed;
}

bool fold_unit_lagging(const sim::World& w, const data::Catalog& cat, const data::UpgradeCatalog& up, sim::Unit& u) {
    if (!u.alive || u.player < 0 || u.catalog_id.empty()) return false;
    const std::vector<std::string>& list = w.researched(u.player);
    const std::uint32_t level = sim::RuleAccess::upgrade_level(w, u.player);
    if (u.upgrades_owed) {
        std::vector<std::string>& held = u.upgrades_held;
        const std::vector<std::string> done(list.begin(), list.begin() + std::ptrdiff_t(sim::RuleAccess::upgrades_below(w, u.player, u.upgrades_folded)));
        const auto missing = [](const std::vector<std::string>& from, const std::vector<std::string>& in) {
            std::vector<std::string> out;
            std::vector<std::string> spare = in;
            for (const std::string& id : from) {
                const auto at = std::find(spare.begin(), spare.end(), id);
                if (at == spare.end()) out.push_back(id);
                else spare.erase(at);
            }
            return out;
        };
        const std::vector<std::string> owed = missing(held, done), more = missing(done, held);
        held.insert(held.end(), more.begin(), more.end());
        apply_unit_upgrades(cat, up, u.catalog_id, owed, u, &held);
        u.upgrades_owed = false;
    }
    if (u.upgrades_folded >= level) return switch_weapons(cat, up, list, u, &w) != nullptr;
    std::vector<std::string> rest(list.begin() + std::ptrdiff_t(sim::RuleAccess::upgrades_below(w, u.player, u.upgrades_folded)), list.end());
    if (u.upgrades_named && !owner_writes_old()) {
        std::vector<std::string> whole = u.upgrades_held;
        rest = untaken_upgrades(up, rest, u.upgrades_held, {list.begin(), list.end() - std::ptrdiff_t(rest.size())});
        whole.insert(whole.end(), rest.begin(), rest.end());
        apply_unit_upgrades(cat, up, u.catalog_id, rest, u, &whole);
        switch_weapons(cat, up, list, u, &w);
        u.upgrades_folded = level;
        return true;
    }
    if (u.upgrades_named) {
        std::vector<std::string>& held = u.upgrades_held;
        rest.erase(std::remove_if(rest.begin(), rest.end(), [&held](const std::string& id) { return std::find(held.begin(), held.end(), id) != held.end(); }),
                   rest.end());
        held.insert(held.end(), rest.begin(), rest.end());
    }
    apply_unit_upgrades(cat, up, u.catalog_id, rest, u, &list);
    switch_weapons(cat, up, list, u, &w);
    u.upgrades_folded = level;
    return true;
}

std::size_t fold_lagging_upgrades(sim::World& w, const data::Catalog& cat, const data::UpgradeCatalog& up) {
    std::size_t folded = 0;
    for (std::uint32_t id = 0; id < w.units().size(); ++id)
    {
        const std::string first = w.units()[id].wpn_id, second = w.units()[id].wpn2_id;
        if (!fold_unit_lagging(w, cat, up, w.unit(id))) continue;
        ++folded;
        if (w.units()[id].wpn_id != first || w.units()[id].wpn2_id != second) w.assign_weapon_side_fx(w.unit(id));
    }
    return folded;
}

void revert_live_upgrade(sim::World& w, std::vector<UpgradeRevert>& revert, std::size_t count) {
    for (std::size_t k = 0; k < count && !revert.empty(); ++k) {
        const UpgradeRevert r = revert.back();
        revert.pop_back();
        if (r.unit_id >= w.units().size()) continue;
        sim::Unit& u = w.unit(r.unit_id);
        if (r.armed) {
            copy_weapons(*r.armed, u);
            u.wpn_switched = r.armed->wpn_switched;
            w.assign_weapon_side_fx(u);
        }
        u.wpn_damage = r.wpn_damage;
        u.wpn2_damage = r.wpn2_damage;
        u.armor = r.armor;
        u.speed = r.speed;
        u.shield_armor = r.shield_armor;
        u.hp_max = r.hp_max;
        u.hp = r.hp;
        u.energy_max = r.energy_max;
        u.energy = r.energy;
        u.wpn_range = r.wpn_range;
        u.wpn2_range = r.wpn2_range;
        u.wpn_period = r.wpn_period;
        u.wpn2_period = r.wpn2_period;
        u.wpn_bonus_amount = r.wpn_bonus_amount;
        u.wpn_bonus_attr = r.wpn_bonus_attr;
        u.shields_max = r.shields_max;
        u.shields = r.shields;
        u.acquire_range = r.acquire_range;
        u.speed_mult_creep = r.speed_mult_creep;
        u.burrow_speed = r.burrow_speed;
        u.can_burrow_move = r.burrow_speed.raw() > 0;
        u.accel = r.accel;
        u.burrowed_wpn = r.burrowed_wpn;
        u.toggle_wpn = r.toggle_wpn;
        u.life_regen = r.life_regen;
        u.life_regen_delay = r.life_regen_delay;
        u.unload_period = r.unload_period;
        u.cloak_drain = r.cloak_drain;
        u.cloak_free = r.cloak_free;
        u.set_first_area(r.area);
        u.wpn2_area = r.wpn2_area;
        u.sight = r.rest[0];
        u.shield_regen_rate = r.rest[1];
        u.shield_regen_delay = r.rest[2];
        u.wpn_min_range = r.rest[3];
        u.wpn2_min_range = r.rest[4];
        if (OMC_ENV_ONCE("OMC_CARGO_REVERT_OLD")) continue;
        u.cargo_space = r.cargo[0];
        u.cargo_count = r.cargo[1];
    }
}

std::pair<int, int> morph_cost_delta(const data::Catalog& cat, const std::string& source_unit,
                                     const std::string& target_unit) {
    const data::UnitCost s = data::unit_cost(cat, source_unit);
    const data::UnitCost t = data::unit_cost(cat, target_unit);
    return {std::max(0, t.minerals - s.minerals), std::max(0, t.gas - s.gas)};
}

std::pair<int, int> morph_charge(const data::Catalog& cat, const std::string& source_unit, const std::string& morph_abil) {
    const auto ms = cat.morph_spec(morph_abil);
    if (!ms || ms->target.empty()) return {0, 0};
    if (const auto mc = cat.morph_ability_cost(morph_abil); mc.found) return {mc.minerals, mc.gas};
    return morph_cost_delta(cat, source_unit, ms->target);
}

const std::string& burrow_form_id(const data::Catalog& cat, const sim::Unit& u) {
    static const bool kOld = std::getenv("OMC_BURROW_FORM_OLD") != nullptr;
    if (kOld || !u.burrowed || u.catalog_id.empty()) return u.catalog_id;
    return cat.burrowed_form(u.catalog_id);
}

std::string form_unit_id(const data::Catalog& cat, const sim::Unit& u) {
    static const bool kOld = std::getenv("OMC_FORM_TYPE_OLD") != nullptr;
    if (kOld || u.catalog_id.empty()) return u.catalog_id;
    static const bool kBurrowFormOld = std::getenv("OMC_BURROW_FORM_OLD") != nullptr;
    const bool buried = u.burrow_timer.raw() > 0 ? u.burrow_to : u.burrowed;
    if (!kBurrowFormOld && buried) return cat.burrowed_form(u.catalog_id);
    if (kBurrowFormOld && u.burrowed) return u.catalog_id;
    if (u.flying) {
        const std::string air = cat.liftoff_target(u.catalog_id);
        if (!air.empty() && cat.find("CUnit", air)) return air;
    }
    if (u.lowered) {
        const std::string lower = cat.depot_lower_ability(u.catalog_id);
        if (!lower.empty())
            if (const auto ms = cat.morph_spec(lower); ms && !ms->target.empty() && cat.find("CUnit", ms->target))
                return ms->target;
    }
    return u.catalog_id;
}

std::string death_customize(const data::Catalog& cat, const std::vector<data::ActorRule>& rules, const sim::World& w,
                            std::uint32_t unit, const std::map<std::string, int>* status,
                            const DeathCustomizeLook& look) {
    if (unit >= w.units().size()) return {};
    static const bool kFiltersOld = std::getenv("OMC_DEATH_FILTERS_OLD") != nullptr;
    static const bool kInAirOld = std::getenv("OMC_DEATH_INAIR_OLD") != nullptr;
    const sim::Unit& u = w.units()[unit];
    const std::string form = form_unit_id(cat, u);
    DeathValidatorCache local;
    DeathValidatorCache& cache = look.cache ? *look.cache : local;
    std::string custom;
    for (const data::ActorRule& r : rules) {
        if (r.event_head != "UnitDeathCustomize" || r.verb != "DeathCustomize" || r.args.empty()) continue;
        const std::size_t dot = r.event.find('.');
        if (dot != std::string::npos) {
            const std::string subject = r.event.substr(dot + 1);
            if (kFiltersOld || (subject != form && subject != u.catalog_id)) continue;
        }
        bool pass = true;
        for (std::string f : r.filters) {
            while (!f.empty() && f.front() == ' ') f.erase(f.begin());
            while (!f.empty() && f.back() == ' ') f.pop_back();
            if (f == "ValidateUnit IsHallucination") { pass = look.illusion; }
            else if (f == "ValidateUnit NoVespene") { pass = u.is_gas && u.resource_left <= 0; }
            else if (f.rfind("ModelVariation ", 0) == 0) { pass = look.variation >= 0 && std::atoi(f.c_str() + 15) == look.variation; }
            else if (f == "IsStatus InAir 1") { pass = kInAirOld ? u.flying : (status && status->count("InAir") && status->at("InAir") > 0); }
            else if (kFiltersOld) { pass = false; }
            else {
                const bool neg = !f.empty() && f[0] == '!';
                const std::string body = neg ? f.substr(1) : f;
                const std::size_t sp = body.find(' ');
                const std::string key = body.substr(0, sp);
                const std::string arg = sp == std::string::npos ? std::string() : body.substr(sp + 1);
                if (key == "ValidateUnit" && arg == "IsHallucination") {
                    pass = look.illusion != neg;
                } else if (key == "ValidateUnit") {
                    const int v = death_validator_passes(cat, w, unit, arg, cache);
                    pass = v >= 0 && (v == 1) != neg;
                } else if (key == "IsStatus" || key == "HasStatus") {
                    const std::size_t vs = arg.find(' ');
                    const std::string name = arg.substr(0, vs);
                    const int want = vs == std::string::npos ? 0 : std::atoi(arg.c_str() + vs + 1);
                    int have = 0;
                    bool known = false;
                    if (status)
                        if (const auto it = status->find(name); it != status->end()) { have = it->second; known = true; }
                    if (!known && name == "InAir" && kInAirOld) have = u.flying ? 1 : 0;
                    pass = (key == "HasStatus" ? have > 0 : have == want) != neg;
                } else if (key == "Death") {
                    pass = (arg == sim::death_name_of(u.death_code)) != neg;
                } else {
                    pass = false;
                }
            }
            if (!pass) break;
        }
        if (pass) custom = r.args.front();
    }
    return custom;
}

sim::Unit make_unit_upgraded(const data::Catalog& cat, const data::UpgradeCatalog& up,
                             const std::string& unit_id, int player,
                             const std::vector<std::string>& researched) {
    sim::Unit u = make_unit(cat, unit_id, player);
    apply_unit_upgrades(cat, up, unit_id, researched, u);
    switch_weapons(cat, up, researched, u);
    return u;
}

int add_sensor_tower(const data::Catalog& cat, sim::SensorTowerSystem& towers, std::int32_t owner,
                     sim::Fixed x, sim::Fixed y, const std::string& unit_id) {
    const double r = cat.radar_range(unit_id);
    if (r <= 0.0) return -1;
    return towers.add(owner, x, y, sim::Fixed::from_double(r));
}

sim::EffectRef route_primary_weapon_through_executor(sim::World& world, std::uint32_t unit) {
    if (unit >= world.units().size()) return sim::kNoEffect;
    const sim::Unit& u = world.units()[unit];
    sim::EffectNode wn;
    wn.kind = sim::EffectKind::WeaponDamage;
    wn.amount = u.wpn_damage;
    wn.wpn_bonus_attr = u.wpn_bonus_attr;
    wn.wpn_bonus_amount = u.wpn_bonus_amount;
    const sim::EffectRef ref = world.add_effect(std::move(wn));
    world.unit(unit).wpn_effect = ref;
    return ref;
}

bool is_resource_drop_off(const data::Catalog& cat, const std::string& unit_id,
                          const std::string& resource) {
    if (unit_id.empty() || resource.empty()) return false;
    bool declared = false, set = false;
    for (const core::XmlNode& n : cat.resolved("CUnit", unit_id)) {
        if (n.name != "ResourceDropOff") continue;
        const std::string* idx = n.attr("index");
        if (!idx || *idx != resource) continue;
        declared = true;
        const std::string v = n.attr_or("value", "1");
        set = !(v.empty() || v == "0" || v == "false");
    }
    return declared && set;
}

std::uint32_t nearest_drop_off(const data::Catalog& cat, const sim::World& world,
                               std::uint32_t worker) {
    const std::vector<sim::Unit>& us = world.units();
    if (worker >= us.size() || !us[worker].alive) return sim::kNoTarget;
    const sim::Unit& u = us[worker];
    const std::string resource = u.gathers_gas ? "Vespene" : "Minerals";
    std::uint32_t best = sim::kNoTarget;
    Fixed bd;
    for (const sim::Unit& o : us) {
        if (!o.alive || o.id == worker) continue;
        if (o.player != u.player) continue;
        if (o.constructing) continue;
        if (o.catalog_id.empty()) continue;
        if (!is_resource_drop_off(cat, o.catalog_id, resource)) continue;
        const Fixed dx = o.x - u.x, dy = o.y - u.y;
        const Fixed d = dx * dx + dy * dy;
        if (best == sim::kNoTarget || d < bd) {
            best = o.id;
            bd = d;
        }
    }
    return best;
}

bool order_return_cargo(const data::Catalog& cat, sim::World& world, std::uint32_t worker) {
    const std::vector<sim::Unit>& us = world.units();
    if (worker >= us.size()) return false;
    const sim::Unit& u = us[worker];
    if (!u.alive || !u.is_worker) return false;
    if (u.carrying <= 0) return false;
    const std::uint32_t hall = nearest_drop_off(cat, world, worker);
    if (hall == sim::kNoTarget) return false;
    world.unit(worker).home_depot = hall;
    world.issue(worker, sim::Order{sim::OrderType::Gather, Fixed(), Fixed(), sim::kNoTarget});
    return true;
}

}
