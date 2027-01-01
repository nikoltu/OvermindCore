#include "omc/app/plan_hand.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/melee_game.hpp"
#include "omc/app/order_rules.hpp"
#include "omc/data/catalog.hpp"
#include "omc/rules/ability.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/sim/addon_forms.hpp"
#include "omc/sim/transport.hpp"

namespace omc::app {

namespace {

constexpr int kSecond = sim::World::kTicksPerSecond;
constexpr double kTown = 14.0;

bool carries(const data::Catalog& cat, const sim::Unit& u, const std::string& abil) {
    const std::vector<std::string> all = cat.array_links("CUnit", u.catalog_id, "AbilArray");
    return std::find(all.begin(), all.end(), abil) != all.end();
}

bool building(const sim::Unit& u) { return (u.attributes & sim::kAttrStructure) != 0; }

std::int32_t kind_of(const data::Catalog& cat, const std::string& type) {
    if (type == "TechLab") return sim::World::kAddonTechLab;
    if (type == "Reactor") return sim::World::kAddonReactor;
    return OrderRules::addon_kind_of(cat, type);
}

int row_of(const std::string& index) {
    const std::size_t digits = index.find_first_of("0123456789");
    return digits == std::string::npos ? -1 : std::atoi(index.c_str() + digits) - 1;
}

}

void PlanHand::duties() {
    if (!game_.catalog()) return;
    bool saving = false;
    crowded_ = false;
    for (const plan::Line& line : duties_) {
        const bool pays = line.verb == plan::Verb::Train || line.verb == plan::Verb::Build || line.verb == plan::Verb::Supply;
        if (pays && saving) continue;
        saving = duty(line) || saving;
    }
}

bool PlanHand::duty(const plan::Line& line) {
    const sim::World& world = game_.world();
    const int human = game_.human_player();
    switch (line.verb) {
        case plan::Verb::Mine: mine(line); return false;
        case plan::Verb::Train: return train(line);
        case plan::Verb::Build:
            if (const std::int32_t kind = kind_of(*game_.catalog(), line.goal.which.type); kind != sim::World::kAddonNone) return addon(line, kind);
            return build(line, double(find(line.goal).size()) < (line.amount < 0 ? 1.0 : line.amount));
        case plan::Verb::Supply: {
            const double top = world.supply_max(human).to_double();
            return build(line, top < 200.0 && top - world.supply_used(human).to_double() < std::max(5.0, double(buildings_.size())));
        }
        case plan::Verb::Fill: fill(line); return false;
        case plan::Verb::Repair: repair(line); return false;
        case plan::Verb::Cast: cast(line); return false;
        default: return false;
    }
}

void PlanHand::mine(const plan::Line& line) {
    std::map<std::uint32_t, int> at;
    int gas = 0;
    for (const std::uint32_t id : workers_) {
        const sim::Unit& w = unit(id);
        if (w.gather_target >= game_.world().units().size()) continue;
        ++at[w.gather_target];
        gas += unit(w.gather_target).is_gas;
    }
    const auto best = [&](std::uint32_t worker, bool vespene) {
        std::uint32_t out = sim::kNoTarget;
        double least = 1e9;
        for (const sim::Unit& n : game_.world().units()) {
            if (!n.alive || n.hidden || n.resource_left <= 0 || n.is_gas != vespene || n.constructing) continue;
            if (vespene ? n.player != game_.human_player() || at[n.id] >= 3 : at[n.id] >= 3) continue;
            double town = 1e9;
            for (const std::uint32_t b : buildings_)
                if (unit(b).drop_off_ground) town = std::min(town, away(b, spot(n)));
            if (town > kTown) continue;
            const double cost = 20.0 * double(at[n.id]) + town + 0.1 * away(worker, spot(n));
            if (cost < least) least = cost, out = n.id;
        }
        return out;
    };
    for (const std::uint32_t id : workers_) {
        const sim::Unit& w = unit(id);
        const bool idle = w.orders.empty() && !game_.world().worker_committed(id);
        const bool more_gas = line.amount > gas && !idle && w.gather_target < game_.world().units().size() && !unit(w.gather_target).is_gas;
        if (!idle && !more_gas) continue;
        std::uint32_t node = line.amount > gas ? best(id, true) : sim::kNoTarget;
        if (node != sim::kNoTarget) ++gas;
        else if (idle) node = best(id, false);
        if (node == sim::kNoTarget) continue;
        ++at[node];
        send(id, "!smart", 0, node, spot(unit(node)));
    }
}

bool PlanHand::train(const plan::Line& line) {
    sim::World& world = game_.world();
    const int human = game_.human_player();
    const std::string& type = line.goal.which.type;
    int have = 0;
    for (const sim::Unit& u : world.units()) have += u.alive && u.player == human && u.catalog_id == type;
    if (crowded_ || !world.tech_requirements_met(human, type)) return false;
    const data::UnitCost cost = data::unit_cost(*game_.catalog(), type);
    const bool fits = world.supply_room(human, make_unit(*game_.catalog(), type, human).supply_uses);
    for (const data::ProductInfo& how : production_.producers_of(type)) {
        if (how.from_morph || row_of(how.index) < 0) continue;
        Ids makers;
        for (const std::uint32_t id : buildings_)
            if (!unit(id).constructing && carries(*game_.catalog(), unit(id), how.ability)) makers.push_back(id);
        for (const std::uint32_t id : makers) have += world.queue_count(id);
        for (const std::uint32_t id : makers) {
            if (line.amount >= 0 && double(have) >= line.amount) return false;
            if (!fits) {
                crowded_ = line.amount >= 0;
                return false;
            }
            if (world.queue_count(id) >= 2 || !game_.script_command_open(id, how.ability, how.index)) continue;
            if (world.player(human).minerals < cost.minerals || world.player(human).gas < cost.gas) return world.queue_count(id) == 0;
            const data::Catalog::Entry* made_by = game_.catalog()->find("CAbil", how.ability);
            if (made_by && made_by->tag == "CAbilWarpTrain") have += world.warp_ready(id) && warp(line, how, id);
            else have += order(id, how.ability, row_of(how.index), sim::kNoTarget, std::nullopt);
        }
    }
    return false;
}

bool PlanHand::warp(const plan::Line& line, const data::ProductInfo& how, std::uint32_t gate) {
    const sim::World& world = game_.world();
    const int human = game_.human_player();
    sim::Unit proto = make_unit(*game_.catalog(), how.product, human);
    const std::optional<Spot> wanted = line.at.kind == plan::Where::Kind::None ? std::optional<Spot>(spot(unit(gate))) : place(line.at);
    if (!wanted) return false;
    std::vector<Spot> centres{*wanted};
    for (const sim::Unit& u : world.units())
        if (u.alive && u.player == human && !u.constructing && world.field_covers(u, u.x, u.y, human)) centres.push_back(spot(u));
    std::stable_sort(centres.begin(), centres.end(), [&](Spot a, Spot b) { return std::hypot(a.x - wanted->x, a.y - wanted->y) < std::hypot(b.x - wanted->x, b.y - wanted->y); });
    for (const Spot& c : centres)
        for (int ring = 0; ring <= 7; ++ring)
            for (int k = 0; k < std::max(1, ring * 6); ++k) {
                const double turn = 6.283185307179586 * double(k) / double(std::max(1, ring * 6));
                const Spot p{c.x + ring * std::cos(turn), c.y + ring * std::sin(turn)};
                const sim::Fixed x = sim::Fixed::from_double(p.x), y = sim::Fixed::from_double(p.y);
                int cx = 0, cy = 0;
                world.nav().to_cell(x, y, cx, cy);
                if (!world.powered_at(x, y, human) || !world.nav().in_bounds(cx, cy) || (!proto.flying && world.nav().is_blocked_cell(cx, cy))) continue;
                if (std::any_of(world.units().begin(), world.units().end(), [&](const sim::Unit& u) { return u.alive && !u.hidden && !u.loaded && u.flying == proto.flying && away(u.id, p) < (u.radius + proto.radius).to_double(); })) continue;
                return order(gate, how.ability, row_of(how.index), sim::kNoTarget, p);
            }
    return false;
}

bool PlanHand::addon(const plan::Line& line, std::int32_t kind) {
    const sim::World& world = game_.world();
    const auto hosts = [&](const sim::Unit& u) {
        return line.with.empty() || line.with.count(u.catalog_id) || std::any_of(line.with.begin(), line.with.end(), [&](const std::string& host) { return game_.catalog()->liftoff_target(host) == u.catalog_id; });
    };
    Ids free;
    int have = 0;
    for (const sim::Unit& u : world.units()) {
        if (!u.alive || u.player != game_.human_player() || u.constructing || !building(u) || !hosts(u)) continue;
        if (sim::addon_has(u.addon, kind) || u.addon_building == kind || u.land_addon == kind || u.relocate_addon == kind) ++have;
        else if (u.addon == 0 && u.addon_building == 0 && u.land_addon == 0 && u.relocate_addon == 0 && !u.flying) free.push_back(u.id);
    }
    if (double(have) >= (line.amount < 0 ? 1.0 : line.amount)) return false;
    for (const std::uint32_t id : free) {
        const std::vector<data::Catalog::BuildProduct> made = game_.catalog()->unit_build_products(unit(id).catalog_id);
        const auto own_kind = std::find_if(made.begin(), made.end(), [&](const data::Catalog::BuildProduct& p) { return p.instant_placement && kind_of(*game_.catalog(), p.unit) == kind; });
        if (own_kind == made.end() || world.queue_count(id) > 0 || !world.tech_requirements_met(game_.human_player(), own_kind->unit)) continue;
        const std::string& type = own_kind->unit;
        const data::UnitCost cost = data::unit_cost(*game_.catalog(), type);
        const sim::Player& own = world.player(game_.human_player());
        if (own.minerals < cost.minerals || own.gas < cost.gas) return true;
        if (world.addon_slot_clear(id, unit(id).x, unit(id).y, kind)) return !game_.human_relocate_addon(id, unit(id).x, unit(id).y, type);
        plan::Where near;
        near.kind = plan::Where::Kind::Spot;
        near.x = spot(unit(id)).x, near.y = spot(unit(id)).y;
        for (const Spot& p : sites(line.at.kind == plan::Where::Kind::None ? near : line.at, unit(id))) {
            const sim::Fixed x = sim::Fixed::from_double(p.x), y = sim::Fixed::from_double(p.y);
            if (away(id, p) < 0.5 || !world.morph_site_ok(unit(id), x, y, id) || !world.addon_slot_clear(id, x, y, kind)) continue;
            if (game_.human_relocate_addon(id, x, y, type)) return false;
        }
    }
    return false;
}

std::vector<PlanHand::Spot> PlanHand::sites(const plan::Where& at, const sim::Unit& proto) const {
    std::vector<Spot> out;
    const std::optional<Spot> centre = at.kind == plan::Where::Kind::None ? home_ : place(at);
    if (!centre) return out;
    if (proto.requires_vespene) {
        for (const sim::Unit& n : game_.world().units())
            if (n.alive && n.is_gas && n.player < 0 && away(n.id, *centre) < 2.0 * kTown) out.push_back(spot(n));
        return out;
    }
    double half_x = 0.5, half_y = 0.5;
    if (!game_.catalog()->unit_placement_grid_phase(proto.catalog_id, half_x, half_y)) half_x = half_y = 0.0;
    const auto open = [&](Spot p) {
        for (const sim::Unit& n : game_.world().units())
            if (n.alive && n.resource_left > 0 && away(n.id, p) < 4.5) return false;
        return true;
    };
    for (int ring = at.kind == plan::Where::Kind::None ? 3 : 0; ring <= 12; ++ring)
        for (int k = 0; k < std::max(1, ring * 4); ++k) {
            const double turn = 6.283185307179586 * double(k) / double(std::max(1, ring * 4));
            const Spot p{std::floor(centre->x + 2.0 * ring * std::cos(turn) - half_x + 0.5) + half_x,
                         std::floor(centre->y + 2.0 * ring * std::sin(turn) - half_y + 0.5) + half_y};
            if (open(p)) out.push_back(p);
        }
    return out;
}

bool PlanHand::place_building(const plan::Line& line, const data::ProductInfo& how, std::uint32_t worker) {
    const std::string& type = line.goal.which.type;
    sim::Unit proto = make_unit(*game_.catalog(), type, game_.human_player());
    proto.speed = sim::Fixed();
    for (const Spot& p : sites(line.at, proto)) {
        sim::CmdError why = sim::CmdError::None;
        if (!game_.world().build_site_fits(worker, sim::Fixed::from_double(p.x), sim::Fixed::from_double(p.y), proto, why)) continue;
        if (!order(worker, how.ability, row_of(how.index), sim::kNoTarget, p)) continue;
        building_[type] = {worker, game_.world().tick() + 5 * kSecond};
        return true;
    }
    say("no_site line=" + std::to_string(line.number));
    building_[type] = {sim::kNoTarget, game_.world().tick() + 10 * kSecond};
    return false;
}

bool PlanHand::build(const plan::Line& line, bool wanted) {
    if (!wanted) return false;
    sim::World& world = game_.world();
    const int human = game_.human_player();
    const std::string& type = line.goal.which.type;
    if (const auto on_way = building_.find(type); on_way != building_.end()) {
        const auto [worker, until] = on_way->second;
        if (world.tick() < until || (worker != sim::kNoTarget && unit(worker).alive && world.worker_committed(worker))) return false;
    }
    for (const std::uint32_t id : buildings_)
        if (line.verb == plan::Verb::Supply && unit(id).constructing && unit(id).catalog_id == type) return false;
    if (!world.tech_requirements_met(human, type)) return false;
    for (const data::ProductInfo& how : production_.producers_of(type)) {
        if (how.from_morph || row_of(how.index) < 0) continue;
        for (const std::uint32_t id : workers_) {
            if (world.worker_committed(id) || !carries(*game_.catalog(), unit(id), how.ability)) continue;
            if (!game_.script_command_open(id, how.ability, how.index)) return false;
            const data::UnitCost cost = data::build_charge(*game_.catalog(), type, unit(id).catalog_id, how.ability);
            if (world.player(human).minerals < cost.minerals || world.player(human).gas < cost.gas) return true;
            place_building(line, how, id);
            return false;
        }
    }
    return false;
}

void PlanHand::fill(const plan::Line& line) {
    std::map<std::uint32_t, int> coming;
    for (const std::uint32_t id : army_)
        if (!unit(id).orders.empty() && unit(id).orders.front().type == sim::OrderType::Load) {
            ++coming[unit(id).orders.front().target];
            taken_.insert(id);
        }
    for (const std::uint32_t b : buildings_) {
        const sim::Unit& holder = unit(b);
        if (!holder.attack_relay || holder.constructing) continue;
        for (int space = std::min(holder.cargo_space - game_.world().cargo_used(b), sim::cargo_places(game_.world(), b)) - coming[b]; space > 0; --space) {
            std::uint32_t best = sim::kNoTarget;
            for (const std::uint32_t id : army_)
                if (!taken_.count(id) && unit(id).catalog_id == line.goal.which.type && (best == sim::kNoTarget || away(id, spot(holder)) < away(best, spot(holder)))) best = id;
            if (best == sim::kNoTarget) return;
            taken_.insert(best);
            send(best, "!smart", 0, b, spot(holder));
        }
    }
}

void PlanHand::repair(const plan::Line& line) {
    std::map<std::uint32_t, int> on;
    for (const std::uint32_t id : workers_)
        if (!unit(id).orders.empty() && unit(id).orders.front().type == sim::OrderType::Repair) ++on[unit(id).orders.front().target];
    const bool named = !line.goal.text.empty();
    for (const std::uint32_t b : named ? find(line.goal) : buildings_) {
        const sim::Unit& hurt = unit(b);
        if (hurt.constructing || enemy(hurt) || hurt.repair_time.raw() <= 0 || hurt.hp.to_double() >= 0.8 * hurt.hp_max.to_double()) continue;
        for (int n = on[b]; n < 3; ++n) {
            std::uint32_t best = sim::kNoTarget;
            for (const std::uint32_t id : workers_) {
                const sim::Unit& w = unit(id);
                const bool busy = game_.world().worker_committed(id) || (!w.orders.empty() && w.orders.front().type == sim::OrderType::Repair) || taken_.count(id);
                if (!busy && (named || away(id, spot(hurt)) < 30.0) && (best == sim::kNoTarget || away(id, spot(hurt)) < away(best, spot(hurt)))) best = id;
            }
            if (best == sim::kNoTarget) return;
            taken_.insert(best);
            send(best, "!repair", 0, b, spot(hurt));
        }
    }
}

void PlanHand::cast(const plan::Line& line) {
    if (looks_ % 2 != 0) return;
    const bool on_enemy = line.side == "enemy";
    for (const std::uint32_t id : find(line.goal)) {
        const sim::Unit& u = unit(id);
        if (u.player != game_.human_player() || u.constructing || (!u.orders.empty() && u.orders.front().type == sim::OrderType::Cast)) continue;
        int seen = 0;
        std::uint32_t best = sim::kNoTarget;
        double least = 1e9;
        for (const sim::Unit& t : game_.world().units()) {
            if (!t.alive || t.hidden || t.loaded || away(id, spot(t)) > line.range || t.id == id) continue;
            const double share = t.hp.to_double() / std::max(1.0, t.hp_max.to_double());
            if (on_enemy ? !enemy(t) || !hittable(t) || !game_.world().visible_to(u.player, t) : t.player != u.player || share > 0.7) continue;
            ++seen;
            const double worth = on_enemy ? away(id, spot(t)) : share;
            if (worth < least) least = worth, best = t.id;
        }
        if (best == sim::kNoTarget || double(seen) < line.amount || !game_.script_command_open(id, line.ability, "Execute")) continue;
        const AbilTargetMode aim = ability_target_mode(*game_.catalog(), line.ability);
        if (aim == AbilTargetMode::Instant) send(id, line.ability, line.command, sim::kNoTarget, std::nullopt);
        else send(id, line.ability, line.command, aim == AbilTargetMode::Unit ? best : sim::kNoTarget, spot(unit(best)));
    }
}

}
