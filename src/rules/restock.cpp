#include "omc/rules/restock.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "ability/ability_internal.hpp"
#include "omc/data/abil_charge.hpp"
#include "omc/data/catalog.hpp"
#include "omc/rules/train_row.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

namespace {

struct Recipe {
    std::string ability, command;
    RowCosts costs;
    sim::Fixed time;
    bool offered = false, on_by_default = false;
};

struct Shelf {
    std::vector<Recipe> recipes;
    std::map<std::string, std::vector<std::size_t>> by_type;
};

bool add_charge(sim::World& world, const std::string& ability, const data::ChargeSpec& ch) {
    if (!ch.found || ch.count_max <= 0) return false;
    const std::uint32_t tag = behavior_id_hash(ability);
    if (world.unit_charge(tag)) return true;
    sim::UnitCharge c;
    c.ability = tag;
    c.per_unit = !player_wide(ch.location);
    c.spec.link = ch.link.empty() ? ability : ch.link;
    c.spec.max = int32_t(ch.count_max);
    c.spec.start = int32_t(ch.cast_start());
    c.spec.start_ticks = row_ticks(ch.time_start);
    c.spec.use_ticks = row_ticks(ch.time_use);
    world.add_unit_charge(std::move(c));
    return true;
}

bool add_charge_targets(sim::World& world, const data::Catalog& cat, const std::string& effect, int depth) {
    if (effect.empty() || depth > 8) return false;
    bool any = false;
    for (const std::string& child : cat.effect_set_children(effect)) any = add_charge_targets(world, cat, child, depth + 1) || any;
    for (const core::XmlNode& n : cat.resolved("CEffect", effect)) {
        if (n.name != "Cost" || n.attr_or("ChargeCountUse", "").empty()) continue;
        const std::string cost_abil = n.attr_or("Abil", "");
        const std::string ability = cost_abil.substr(0, cost_abil.find(','));
        const data::ChargeSpec ch = data::ability_cost_charge(cat, ability);
        any = add_charge(world, ability, ch) || any;
    }
    return any;
}

std::vector<Recipe> read_recipes(sim::World& world, const data::Catalog& cat) {
    std::vector<Recipe> out;
    std::vector<std::string> ids = cat.ids("CAbil");
    std::sort(ids.begin(), ids.end());
    for (const std::string& id : ids) {
        const data::Catalog::Entry* e = cat.find("CAbil", id);
        if (!e || e->tag != "CAbilSpecialize") continue;
        const auto autocast = cat.ability_autocast(id);
        for (const data::AbilInfoRow& row : cat.ability_info_rows(id)) {
            if (!add_charge_targets(world, cat, row.effect, 0)) continue;
            Recipe r;
            r.ability = id;
            r.command = row.index;
            r.costs = read_row_costs(cat, id, row.index);
            r.costs.row.minerals = row.minerals;
            r.costs.row.gas = row.gas;
            r.costs.row.effect = install_effect(cat, world, row.effect);
            r.time = sim::Fixed::from_double(row.time);
            r.offered = autocast.offered;
            r.on_by_default = autocast.on_by_default;
            out.push_back(std::move(r));
        }
    }
    return out;
}

}

void enable_unit_charges(sim::World& world, const data::Catalog& cat) {
    if (std::getenv("OMC_UNIT_CHARGE_OLD")) return;
    std::vector<std::string> ids = cat.ids("CAbil");
    std::sort(ids.begin(), ids.end());
    for (const std::string& id : ids)
        if (const data::ChargeSpec ch = data::ability_cost_charge(cat, id); ch.location != "Player") add_charge(world, id, ch);
}

void enable_restocks(sim::World& world, const data::Catalog& cat, RestockGates gates) {
    enable_unit_charges(world, cat);
    if (std::getenv("OMC_MINE_RESTOCK_OLD")) return;
    const auto shelf = std::make_shared<Shelf>();
    shelf->recipes = read_recipes(world, cat);
    if (shelf->recipes.empty()) return;
    world.set_restocks([shelf, gates = std::move(gates), &world, &cat](std::uint32_t id, const std::string& ability, bool automatic) {
        if (id >= world.units().size()) return false;
        const auto [it, fresh] = shelf->by_type.try_emplace(world.units()[id].catalog_id);
        if (fresh)
            for (std::size_t i = 0; i < shelf->recipes.size(); ++i) {
                const std::vector<std::string> held = cat.array_links("CUnit", it->first, "AbilArray");
                if (std::find(held.begin(), held.end(), shelf->recipes[i].ability) != held.end()) it->second.push_back(i);
            }
        for (const std::size_t i : it->second) {
            const Recipe& r = shelf->recipes[i];
            if (automatic ? !r.offered : r.ability != ability) continue;
            if (automatic && !(gates.autocast ? gates.autocast(id, r.ability, r.on_by_default) : r.on_by_default)) continue;
            if (gates.allowed && !gates.allowed(id, r.ability, r.command)) continue;
            if (world.begin_restock(id, behavior_id_hash(r.ability), r.costs.at(id), r.time, automatic)) return true;
        }
        return false;
    });
}

}
