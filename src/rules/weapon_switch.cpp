#include "omc/rules/weapon_switch.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iterator>

#include "omc/core/env_once.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/requirements.hpp"
#include "omc/rules/ability.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/sim/rule_access.hpp"

namespace omc::app {

namespace {

using Switches = std::vector<data::Catalog::WeaponSwitch>;

bool switch_old() { return OMC_ENV_ONCE("OMC_WEAPON_SWITCH_OLD") != nullptr; }
bool live_old() { return OMC_ENV_ONCE("OMC_WEAPON_SWITCH_LIVE_OLD") != nullptr; }

constexpr std::uint32_t kWritten = sim::RuleAccess::kWeaponsWritten;

bool weapon_field(const data::UpgradeEffect& e) {
    return e.catalog == "Weapon" && ((e.field == "Options" && !e.field_index.empty()) || e.field == "TargetFilters");
}

std::shared_ptr<const data::Catalog> written_weapons(const data::Catalog& cat, const data::UpgradeCatalog& up, const std::string& unit_id,
                                                     const std::vector<std::string>& held) {
    if (OMC_ENV_ONCE("OMC_WEAPON_OPTIONS_OLD")) return nullptr;
    const std::vector<std::string> own = cat.array_links("CUnit", unit_id, "WeaponArray");
    std::vector<const data::UpgradeEffect*> writes;
    std::string key = unit_id;
    for (const std::string& id : held) {
        if (data::is_script_write(id) || !up.contains(id)) continue;
        const std::size_t before = writes.size();
        for (const data::UpgradeEffect& e : up.resolve(id))
            if (weapon_field(e) && std::find(own.begin(), own.end(), e.entry) != own.end()) writes.push_back(&e);
        if (writes.size() > before) key += '\x1f' + id;
    }
    if (writes.empty()) return nullptr;
    std::shared_ptr<const data::Catalog>& slot = up.layer(cat, "weapon\x1e" + key);
    if (slot) return slot;
    std::shared_ptr<data::Catalog> layer = data::Catalog::layer_over(cat);
    for (const data::UpgradeEffect* e : writes) {
        const bool flag = e->field == "Options";
        const std::string path = flag ? "Options[" + e->field_index + "]" : e->field;
        std::string value = e->value;
        if (flag && e->op != data::UpgradeEffect::Op::Set) {
            std::string was = layer->value_at("CWeapon", e->entry, path);
            if (was.empty()) was = e->field_index == "LinkedCooldown" ? "1" : "0";
            value = e->apply(std::strtod(was.c_str(), nullptr)) > 0.0 ? "1" : "0";
        }
        layer->write_over("CWeapon", e->entry, path, value);
    }
    slot = std::move(layer);
    return slot;
}

std::vector<std::string> chosen_weapons(const data::Catalog& cat, const std::string& unit_id, const Switches& all,
                                        std::uint32_t active) {
    Switches on;
    for (std::size_t i = 0; i < all.size() && i < 32; ++i)
        if (active >> i & 1u) on.push_back(all[i]);
    std::vector<std::string> out;
    for (const std::string& w : on.empty() ? cat.equipped_weapons(unit_id) : cat.equipped_weapons(unit_id, on))
        if (out.size() < 2 && cat.weapon_damage(w)) out.push_back(w);
    return out;
}

bool free_slots(const data::Catalog& cat, const std::vector<std::string>& weapons) {
    return weapons.size() == 2 && (!cat.weapon_links_cooldown(weapons[0]) || !cat.weapon_links_cooldown(weapons[1]));
}

void carry_changes(const sim::Unit& live, const sim::Unit& plain, const sim::Unit& armed, sim::Unit& to) {
    const auto change = [](sim::Fixed now, sim::Fixed base) {
        const sim::Fixed d = now - base;
        return d.raw() > 8 || d.raw() < -8 ? d : sim::Fixed();
    };
    to.wpn_damage = armed.wpn_damage + change(live.wpn_damage, plain.wpn_damage);
    if (!live.wpn_id.empty() && !armed.wpn_id.empty())
        to.wpn_range = armed.wpn_range + change(live.wpn_range, plain.wpn_range);
    to.wpn2_cooldown = !armed.split_fire                    ? sim::Fixed()
                       : armed.wpn2_id == live.wpn2_id      ? live.wpn2_cooldown
                       : armed.wpn2_id == live.wpn_id       ? live.cooldown
                                                            : sim::Fixed();
    if (live.split_fire && !armed.wpn_id.empty() && armed.wpn_id == live.wpn2_id) to.cooldown = live.wpn2_cooldown;
}

}

std::vector<std::string> carried_weapons(const data::Catalog& cat, const std::string& unit_id, const sim::Unit& u) {
    std::vector<std::string> out;
    if (!switch_old() && !u.has_toggle_wpn && !u.has_burrowed_wpn && (u.wpn_switched & kWritten || !cat.weapon_switches(unit_id).empty())) {
        if (!u.wpn_id.empty()) out.push_back(u.wpn_id);
        if (!u.wpn2_id.empty()) out.push_back(u.wpn2_id);
        return out;
    }
    for (const std::string& w : cat.equipped_weapons(unit_id))
        if (cat.weapon_damage(w)) out.push_back(w);
    return out;
}

void copy_weapons(const sim::Unit& from, sim::Unit& to) {
    to.wpn_id = from.wpn_id;
    to.wpn_kind = from.wpn_kind;
    to.wpn_death = from.wpn_death;
    to.wpn_damage = from.wpn_damage;
    to.wpn_melee = from.wpn_melee;
    to.wpn_tag = from.wpn_tag;
    to.wpn_period = from.wpn_period;
    to.wpn_range = from.wpn_range;
    to.wpn_min_range = from.wpn_min_range;
    to.wpn_target_filter = from.wpn_target_filter;
    to.wpn_target_no_structure = from.wpn_target_no_structure;
    to.wpn_bonus_attr = from.wpn_bonus_attr;
    to.wpn_bonus_amount = from.wpn_bonus_amount;
    to.wpn_damage_point = from.wpn_damage_point;
    to.wpn_backswing = from.wpn_backswing;
    to.wpn_fire_arc = from.wpn_fire_arc;
    to.wpn_range_slop = from.wpn_range_slop;
    to.acquire_sort = from.acquire_sort;
    to.wpn_teleport_reset = from.wpn_teleport_reset;
    to.wpn_random_delay_min = from.wpn_random_delay_min;
    to.wpn_random_delay_max = from.wpn_random_delay_max;
    to.wpn_armor_reduction = from.wpn_armor_reduction;
    to.wpn_hits = from.wpn_hits;
    to.wpn_projectile_speed = from.wpn_projectile_speed;
    to.wpn_mover_count = from.wpn_mover_count;
    std::copy(std::begin(from.wpn_movers), std::end(from.wpn_movers), std::begin(to.wpn_movers));
    to.fire_slowing = from.fire_slowing;
    to.fire_while_moving = from.fire_while_moving;
    to.acquire_range = from.acquire_range;
    to.wpn_acquire_no_structure = from.wpn_acquire_no_structure;
    to.set_first_area(from.first_area());

    to.wpn2_id = from.wpn2_id;
    to.wpn2_kind = from.wpn2_kind;
    to.wpn2_death = from.wpn2_death;
    to.wpn2_damage = from.wpn2_damage;
    to.wpn2_melee = from.wpn2_melee;
    to.wpn2_tag = from.wpn2_tag;
    to.wpn2_period = from.wpn2_period;
    to.wpn2_range = from.wpn2_range;
    to.wpn2_min_range = from.wpn2_min_range;
    to.wpn2_close_range = from.wpn2_close_range;
    to.wpn2_target_filter = from.wpn2_target_filter;
    to.wpn2_target_no_structure = from.wpn2_target_no_structure;
    to.wpn2_bonus_attr = from.wpn2_bonus_attr;
    to.wpn2_bonus_amount = from.wpn2_bonus_amount;
    to.wpn2_damage_point = from.wpn2_damage_point;
    to.wpn2_backswing = from.wpn2_backswing;
    to.wpn2_fire_arc = from.wpn2_fire_arc;
    to.wpn2_range_slop = from.wpn2_range_slop;
    to.wpn2_teleport_reset = from.wpn2_teleport_reset;
    to.wpn2_random_delay_min = from.wpn2_random_delay_min;
    to.wpn2_random_delay_max = from.wpn2_random_delay_max;
    to.wpn2_armor_reduction = from.wpn2_armor_reduction;
    to.wpn2_hits = from.wpn2_hits;
    to.wpn2_projectile_speed = from.wpn2_projectile_speed;
    to.wpn2_mover_count = from.wpn2_mover_count;
    std::copy(std::begin(from.wpn2_movers), std::end(from.wpn2_movers), std::begin(to.wpn2_movers));
    to.wpn2_acquire_no_structure = from.wpn2_acquire_no_structure;
    to.wpn2_area = from.wpn2_area;
    to.split_fire = from.split_fire;
    to.wpn2_cooldown = from.wpn2_cooldown;
}

bool birth_weapons(const data::Catalog& cat, const std::string& unit_id, std::vector<std::string>& out, sim::Unit& u) {
    if (switch_old() || live_old()) return false;
    const Switches& all = cat.weapon_switches(unit_id);
    std::uint32_t active = 0;
    for (std::size_t i = 0; i < all.size() && i < 32; ++i)
        if (all[i].requirement.empty() && !all[i].conditional) active |= 1u << i;
    if (active == 0) return false;
    out = chosen_weapons(cat, unit_id, all, active);
    u.wpn_switched = active;
    u.split_fire = free_slots(cat, out);
    return true;
}

static std::shared_ptr<const sim::Unit> arm_written(const data::Catalog& cat, const data::Catalog& mine, const data::UpgradeCatalog& up,
                                                    const std::vector<std::string>& applied, sim::Unit& u, std::uint32_t active) {
    const std::vector<std::string> weapons = chosen_weapons(mine, u.catalog_id, cat.weapon_switches(u.catalog_id), active);
    std::vector<std::string> held;
    if (!u.wpn_id.empty()) held.push_back(u.wpn_id);
    if (!u.wpn2_id.empty()) held.push_back(u.wpn2_id);
    const auto fresh = [&](const std::vector<std::string>& list) {
        sim::Unit made = make_unit_armed(mine, u.catalog_id, u.player, list);
        made.wpn_switched = active | kWritten;
        apply_unit_upgrades(cat, up, u.catalog_id, applied, made);
        made.split_fire = free_slots(mine, list);
        return made;
    };
    const sim::Unit armed = fresh(weapons);
    if (held == weapons && armed.split_fire == u.split_fire && armed.wpn_target_filter == u.wpn_target_filter &&
        armed.wpn2_target_filter == u.wpn2_target_filter) {
        u.wpn_switched = active | kWritten;
        return nullptr;
    }
    const sim::Unit plain = fresh(held);
    auto before = std::make_shared<const sim::Unit>(u);
    copy_weapons(armed, u);
    carry_changes(*before, plain, armed, u);
    u.wpn_switched = active | kWritten;
    return before;
}

std::shared_ptr<const sim::Unit> fit_weapons(const data::Catalog& cat, const data::UpgradeCatalog& up,
                                             const std::vector<std::string>& applied, sim::Unit& u, std::uint32_t active) {
    if (u.has_toggle_wpn || u.has_burrowed_wpn || active == (u.wpn_switched & ~kWritten)) return nullptr;
    if (const auto mine = written_weapons(cat, up, u.catalog_id, applied)) return arm_written(cat, *mine, up, applied, u, active);
    const std::vector<std::string> weapons = chosen_weapons(cat, u.catalog_id, cat.weapon_switches(u.catalog_id), active);
    std::vector<std::string> held;
    if (!u.wpn_id.empty()) held.push_back(u.wpn_id);
    if (!u.wpn2_id.empty()) held.push_back(u.wpn2_id);
    if (held == weapons) {
        u.wpn_switched = active;
        return nullptr;
    }
    const auto fresh = [&](const std::vector<std::string>& list) {
        sim::Unit made = make_unit_armed(cat, u.catalog_id, u.player, list);
        apply_unit_upgrades(cat, up, u.catalog_id, applied, made);
        made.split_fire = free_slots(cat, list);
        return made;
    };
    const sim::Unit armed = fresh(weapons), plain = fresh(held);
    auto before = std::make_shared<const sim::Unit>(u);
    copy_weapons(armed, u);
    carry_changes(*before, plain, armed, u);
    u.wpn_switched = active;
    return before;
}

std::shared_ptr<const sim::Unit> switch_weapons(const data::Catalog& cat, const data::UpgradeCatalog& up,
                                                const std::vector<std::string>& researched, sim::Unit& u, const sim::World* world) {
    if (switch_old() || u.catalog_id.empty() || u.player < 0 || u.has_toggle_wpn || u.has_burrowed_wpn) return nullptr;
    const Switches& all = cat.weapon_switches(u.catalog_id);
    const auto mine = live_old() ? nullptr : written_weapons(cat, up, u.catalog_id, researched);
    if (all.empty()) return mine ? arm_written(cat, *mine, up, researched, u, 0) : nullptr;
    std::uint32_t on = 0;
    const auto fit = [&] { return mine ? arm_written(cat, *mine, up, researched, u, on) : fit_weapons(cat, up, researched, u, on); };
    if (!live_old() && world && sim::RuleAccess::weapon_switches_active(*world, u, on)) return fit();
    data::TechState tech;
    for (const std::string& id : researched) tech.upgrades[id] = 1;
    if (!live_old()) {
        for (std::size_t i = 0; i < all.size() && i < 32; ++i)
            if (!all[i].conditional && (all[i].requirement.empty() || data::eval_requirement(cat, all[i].requirement, "Use", tech))) on |= 1u << i;
        return fit();
    }
    Switches active = all;
    active.erase(std::remove_if(active.begin(), active.end(),
                                [&](const data::Catalog::WeaponSwitch& s) {
                                    return !s.requirement.empty() && !data::eval_requirement(cat, s.requirement, "Use", tech);
                                }),
                 active.end());
    if (active.empty()) return nullptr;
    std::vector<std::string> weapons;
    for (const std::string& w : cat.equipped_weapons(u.catalog_id, active))
        if (weapons.size() < 2 && cat.weapon_damage(w)) weapons.push_back(w);
    if (u.wpn_id == (weapons.empty() ? std::string() : weapons[0]) &&
        u.wpn2_id == (weapons.size() < 2 ? std::string() : weapons[1]))
        return nullptr;
    sim::Unit armed = make_unit_armed(cat, u.catalog_id, u.player, weapons);
    apply_unit_upgrades(cat, up, u.catalog_id, researched, armed);
    armed.split_fire = weapons.size() == 2 && (!cat.weapon_links_cooldown(weapons[0]) || !cat.weapon_links_cooldown(weapons[1]));
    auto before = std::make_shared<const sim::Unit>(u);
    copy_weapons(armed, u);
    return before;
}

void wire_weapon_switches(const data::Catalog& cat, const data::UpgradeCatalog& up, sim::World& world) {
    if (switch_old() || live_old() || OMC_ENV_ONCE("OMC_BEHAVIOR_REQ_OLD")) return;
    std::unordered_map<std::string, std::vector<std::uint32_t>> tags;
    for (const std::string& unit : cat.ids("CUnit"))
        for (const data::Catalog::WeaponSwitch& s : cat.weapon_switches(unit)) tags[unit].push_back(behavior_id_hash(s.behavior));
    if (tags.empty()) return;
    sim::RuleAccess::set_weapon_fit(
        world, [&cat, &up](const std::vector<std::string>& applied, sim::Unit& u, std::uint32_t active) {
            return fit_weapons(cat, up, applied, u, active) != nullptr;
        },
        std::move(tags));
}

}
