#include "omc/rules/train_row.hpp"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>

#include "ability/ability_internal.hpp"
#include "omc/data/abil_charge.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/upgrades.hpp"
#include "omc/rules/player_catalog.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

namespace {

struct RowRecord {
    RowCosts costs;
    std::string ability, command, effect, location;
};

struct RowBook {
    std::map<std::string, RowRecord> rows;
    std::map<std::string, sim::EffectRef> effects;
    PlayerCatalogs views;
};

std::optional<data::TrainProduct> row_product(const data::Catalog& cat, const std::string& producer, const std::string& unit) {
    for (data::TrainProduct& p : cat.unit_train_products(producer))
        if (p.unit == unit) return std::move(p);
    for (const std::string& ability : cat.array_links("CUnit", producer, "AbilArray")) {
        const data::Catalog::Entry* e = ability.empty() ? nullptr : cat.find("CAbil", ability);
        if (!e || e->tag != "CAbilTrain") continue;
        for (const data::AbilInfoRow& r : cat.ability_info_rows(ability)) {
            if (r.unit != unit) continue;
            data::TrainProduct p;
            p.ability = ability;
            p.command = r.index;
            p.unit = r.unit;
            p.row_minerals = r.minerals;
            p.row_gas = r.gas;
            p.count = r.unit_count;
            p.effect = r.effect;
            p.location = r.location;
            return p;
        }
    }
    return std::nullopt;
}

RowRecord read_row(const data::Catalog& cat, const std::string& producer, const std::string& unit) {
    RowRecord out;
    const std::optional<data::TrainProduct> p = row_product(cat, producer, unit);
    const data::Catalog::Entry* e = p ? cat.find("CAbil", p->ability) : nullptr;
    if (!e || e->tag != "CAbilTrain") return out;
    out.ability = p->ability;
    out.command = p->command;
    out.effect = p->effect;
    out.location = p->location;
    out.costs = read_row_costs(cat, p->ability, p->command);
    out.costs.row.minerals = p->row_minerals;
    out.costs.row.gas = p->row_gas;
    return out;
}

bool build_whole(const data::Catalog& cat, const std::string& effect, AbilityBuild& b, bool outer_is_source = false) {
    b.full_tree = true;
    TreeBuild tb;
    tb.full_validators = true;
    tb.full_tolerated = &b.tolerated;
    tb.ability_tree = !campaign_tree_old();
    tb.outer_is_source = outer_is_source;
    return build_effect(cat, tb, effect, b) >= 0 && b.unbuilt.empty();
}

}

int row_ticks(double seconds) { return int(seconds * double(sim::World::kTicksPerSecond) + 0.5); }

bool player_wide(const std::string& location) { return location == "Global" || location == "Player"; }

sim::TrainRow RowCosts::at(std::uint32_t unit) const {
    sim::TrainRow out = row;
    if (unit_charge) out.charge += "#" + std::to_string(unit);
    if (unit_cooldown) out.cooldown += "#" + std::to_string(unit);
    return out;
}

RowCosts read_row_costs(const data::Catalog& cat, const std::string& ability, const std::string& command) {
    RowCosts out;
    const std::string own = ability + "," + command;
    const data::ChargeSpec ch = data::ability_charge(cat, ability, command);
    if (ch.found && ch.count_max > 0) {
        out.row.charge = ch.link.empty() ? own : ch.link;
        out.row.charge_max = int32_t(ch.count_max);
        out.row.charge_start = ch.count_start > 0 ? int32_t(ch.count_start) : out.row.charge_max;
        out.row.charge_use = std::max(1, int32_t(ch.count_use));
        out.row.charge_start_ticks = row_ticks(ch.time_start);
        out.row.charge_ticks = row_ticks(ch.time_use);
        out.unit_charge = !player_wide(ch.location);
    }
    const data::CooldownSpec cd = data::ability_cooldown(cat, ability, command);
    if (cd.found && (cd.time_start > 0 || cd.time_use > 0)) {
        out.row.cooldown = "cooldown:" + (cd.link.empty() ? own : cd.link);
        out.row.cooldown_start_ticks = row_ticks(cd.time_start);
        out.row.cooldown_ticks = row_ticks(cd.time_use);
        out.unit_cooldown = !player_wide(cd.location);
    }
    return out;
}

std::vector<std::string> train_effect_gaps(const data::Catalog& cat, const std::string& effect) {
    AbilityBuild b;
    build_whole(cat, effect, b);
    return b.unbuilt;
}

sim::EffectRef install_effect(const data::Catalog& cat, sim::World& world, const std::string& effect,
                              bool outer_is_source) {
    AbilityBuild b;
    if (effect.empty() || !build_whole(cat, effect, b, outer_is_source)) return sim::kNoEffect;
    mark_growing_area(b);
    for (sim::EffectNode& n : b.tree)
        if (std::find(b.frame_refs.begin(), b.frame_refs.end(), n.frame_tag) != b.frame_refs.end()) n.frame_saved = true;
    for (const auto& [node, unit] : b.tree_spawns)
        if (node >= 0 && node < int32_t(b.tree.size()) && b.tree[std::size_t(node)].spawn_proto < 0)
            b.tree[std::size_t(node)].spawn_proto = world.add_spawn_proto(make_unit(cat, unit, 0));
    b.def.kind = b.tree[std::size_t(b.tree_root)].kind;
    return world.ability_root(register_ability(world, b));
}

void enable_train_rows(sim::World& world, const data::Catalog& cat, UpgradesOf upgrades) {
    if (std::getenv("OMC_TRAIN_ROW_OLD")) return;
    const bool drops = !std::getenv("OMC_TRAIN_DROP_OLD");
    const auto book = std::make_shared<RowBook>();
    world.set_train_rows([book, drops, upgrades = std::move(upgrades), &world, &cat](std::uint32_t producer, const std::string& unit, bool install) {
        if (producer >= world.units().size() || unit.empty()) return sim::TrainRow{};
        const std::string& type = world.units()[producer].catalog_id;
        if (type.empty()) return sim::TrainRow{};
        const auto [it, added] = book->rows.try_emplace(type + '\x1f' + unit);
        if (added) it->second = read_row(cat, type, unit);
        book->views.set_upgrades(upgrades ? upgrades() : nullptr);
        const std::shared_ptr<const data::Catalog> mine = book->views.of(&cat, world, world.units()[producer].player);
        const RowRecord own = mine.get() == &cat ? RowRecord{} : read_row(*mine, type, unit);
        const RowRecord& record = mine.get() == &cat ? it->second : own;
        sim::TrainRow row = record.costs.at(producer);
        if (!install || record.ability.empty()) return row;
        std::string effect = record.effect, location = record.location;
        const data::UpgradeCatalog* up = drops && upgrades ? upgrades() : nullptr;
        if (const std::int32_t player = world.units()[producer].player; up && player >= 0) {
            const std::string field = "InfoArray[" + record.command + "].";
            const std::vector<std::string>& done = world.researched(player);
            effect = data::fold_upgrade_text(*up, done, "Abil", record.ability, field + "Effect", std::move(effect));
            location = data::fold_upgrade_text(*up, done, "Abil", record.ability, field + "Location", std::move(location));
        }
        row.at_rally = drops && location == "Rally";
        if (!effect.empty()) {
            const auto [fx, fresh] = book->effects.try_emplace(effect, sim::kNoEffect);
            if (fresh) fx->second = install_effect(cat, world, effect);
            row.effect = fx->second;
        }
        return row;
    });
}

}
