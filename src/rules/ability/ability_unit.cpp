#include "ability_internal.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <utility>

#include "omc/rules/spawn.hpp"
#include "omc/core/env_once.hpp"
#include "omc/core/xml.hpp"
#include "omc/data/behavior_layers.hpp"
#include "omc/data/economy.hpp"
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

static void fold_unit_upgrades(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& unit_name,
                               const std::vector<std::string>& researched, sim::Unit& u);

void apply_unit_upgrades(const data::Catalog& cat, const data::UpgradeCatalog& up,
                         const std::string& unit_name, const std::vector<std::string>& researched,
                         sim::Unit& u) {
    if (researched.empty()) return;
    const bool swapped = u.burrowed_wpn_on && !OMC_ENV_ONCE("OMC_BURROW_UPGRADE_OLD");
    if (swapped) u.swap_burrow_weapon();
    fold_unit_upgrades(cat, up, unit_name, researched, u);
    if (swapped) u.swap_burrow_weapon();
    fold_burrowed_weapon(cat, up, researched, u);
    fold_toggled_weapon(cat, up, researched, u);
}

static void fold_unit_upgrades(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& unit_name,
                               const std::vector<std::string>& researched, sim::Unit& u) {
    std::vector<std::string> weapons;
    for (const std::string& w : cat.equipped_weapons(unit_name))
        if (cat.weapon_damage(w)) weapons.push_back(w);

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

    if (!weapons.empty())
        fold_live_attribute_bonus(cat, up, weapons[0], researched, u.wpn_bonus_attr, u.wpn_bonus_amount);
    if (weapons.size() >= 2)
        fold_live_attribute_bonus(cat, up, weapons[1], researched, u.wpn2_bonus_attr, u.wpn2_bonus_amount);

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
        u.hp_max = Fixed::from_double(new_life_max);
        u.hp = u.hp + Fixed::from_double(new_life_max - base_life_max);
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
        u.shields = u.shields + Fixed::from_double(new_shields_max - base_shields_max);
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
            break;
        }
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
            double v = seed;
            for (const std::string& upg : researched) {
                if (!up.contains(upg)) continue;
                const data::UpgradeEffect* last = nullptr;
                for (const data::UpgradeEffect& e : up.resolve(upg))
                    if (e.catalog == "Weapon" && e.field == "RateMultiplier" && e.entry == weapons[i]) last = &e;
                if (last) v = last->apply(v);
            }
            rate[i] = v / seed;
        }
    }
    for (double& r : rate)
        if (rate_last_wins) r = r != 0.0 ? 1.0 + r : 1.0;
    if (rate[0] != 1.0 && rate[0] > 0.0 && u.wpn_period.raw() > 0)
        u.wpn_period = u.wpn_period / Fixed::from_double(rate[0]);
    if (rate[1] != 1.0 && rate[1] > 0.0 && u.wpn2_period.raw() > 0)
        u.wpn2_period = u.wpn2_period / Fixed::from_double(rate[1]);
}

static UpgradeRevert snapshot_revert(std::uint32_t id, const sim::Unit& u) {
    return UpgradeRevert{id, u.wpn_damage, u.wpn2_damage, u.armor, u.speed, u.shield_armor,
                         u.hp_max, u.hp, u.energy_max, u.energy, u.wpn_range, u.wpn2_range,
                         u.wpn_period, u.wpn2_period, u.wpn_bonus_amount, u.shields_max, u.shields,
                         u.acquire_range, u.speed_mult_creep, u.burrow_speed, u.wpn_bonus_attr, u.accel, u.burrowed_wpn, u.toggle_wpn};
}
static bool block_differs(const sim::Unit::BurrowWeapon& a, const sim::Unit::BurrowWeapon& b) {
    return a.damage != b.damage || a.period != b.period || a.range != b.range || a.acquire != b.acquire ||
           a.bonus_attr != b.bonus_attr || a.bonus_amount != b.bonus_amount;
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
           block_differs(r.toggle_wpn, u.toggle_wpn);
}

std::size_t apply_upgrade_to_live(sim::World& w, const data::Catalog& cat,
                                  const data::UpgradeCatalog& up, const std::string& upgrade_id,
                                  int player, std::vector<UpgradeRevert>* revert, bool units) {
    if (!up.contains(upgrade_id)) return 0;
    const std::vector<std::string> just{upgrade_id};
    std::size_t pushed = 0;
    const std::vector<std::string>& list = w.researched(player);
    const auto at = std::find(list.begin(), list.end(), upgrade_id);
    const std::uint32_t idx = at == list.end() ? 0xFFFFFFFFu : std::uint32_t(at - list.begin());
    for (std::uint32_t id = 0; units && id < w.units().size(); ++id) {
        sim::Unit& u = w.unit(id);
        if (!u.alive || u.player != player || u.catalog_id.empty()) continue;
        const UpgradeRevert pre = snapshot_revert(id, u);
        apply_unit_upgrades(cat, up, u.catalog_id, just, u);
        if (u.upgrades_folded == idx) u.upgrades_folded = idx + 1;
        if (revert && revert_differs(pre, u)) {
            revert->push_back(pre);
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
    if (u.upgrades_folded >= list.size()) return false;
    const std::vector<std::string> rest(list.begin() + std::ptrdiff_t(u.upgrades_folded), list.end());
    apply_unit_upgrades(cat, up, u.catalog_id, rest, u);
    u.upgrades_folded = std::uint32_t(list.size());
    return true;
}

std::size_t fold_lagging_upgrades(sim::World& w, const data::Catalog& cat, const data::UpgradeCatalog& up) {
    std::size_t folded = 0;
    for (std::uint32_t id = 0; id < w.units().size(); ++id)
        if (fold_unit_lagging(w, cat, up, w.unit(id))) ++folded;
    return folded;
}

void revert_live_upgrade(sim::World& w, std::vector<UpgradeRevert>& revert, std::size_t count) {
    for (std::size_t k = 0; k < count && !revert.empty(); ++k) {
        const UpgradeRevert r = revert.back();
        revert.pop_back();
        if (r.unit_id >= w.units().size()) continue;
        sim::Unit& u = w.unit(r.unit_id);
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
