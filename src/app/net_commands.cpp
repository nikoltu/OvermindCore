#include <algorithm>
#include <cstdlib>
#include <optional>
#include <utility>

#include "omc/app/melee_commands.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/data/economy.hpp"
#include "omc/data/upgrades.hpp"

namespace omc::app {

namespace {

bool plain_order(sim::OrderType t) {
    switch (t) {
        case sim::OrderType::Idle:
        case sim::OrderType::Move:
        case sim::OrderType::AttackMove:
        case sim::OrderType::Attack:
        case sim::OrderType::HoldPosition:
        case sim::OrderType::Gather:
        case sim::OrderType::Patrol:
        case sim::OrderType::Unload:
        case sim::OrderType::Load:
        case sim::OrderType::Repair: return true;
        case sim::OrderType::Cast:
        case sim::OrderType::Deferred: return false;
    }
    return false;
}

sim::Fixed authored_time(double seconds) { return seconds > 0 ? sim::Fixed::from_double(seconds) : sim::Fixed(); }

}

Match::Localized MeleeGame::localize_command(std::int32_t player, TimedOrder& t) {
    using L = Match::Localized;
    if (replay_drive_ || !cat_ || t.is_stop) return L::Run;
    if (t.is_action) {
        if (t.action.kind != ActionKind::CastPoint || t.action.units.empty()) return L::Run;
        const std::uint32_t caster = t.action.units.front();
        if (!is_nova_cast(caster, t.action.abil)) return L::Run;
        const int was_player = std::exchange(cfg_.human_player, int(world_.units()[caster].player));
        const bool launched = world_.units()[caster].alive && launch_nova(caster, t.action.x, t.action.y);
        cfg_.human_player = was_player;
        return launched ? L::Done : L::Refuse;
    }
    if (!t.is_command) {
        if (!plain_order(t.order.type) || t.order.pay_due) return L::Refuse;
        sim::Order o;
        o.type = t.order.type;
        o.tx = t.order.tx;
        o.ty = t.order.ty;
        o.target = t.order.target;
        o.px = t.order.px;
        o.py = t.order.py;
        o.lone = t.order.lone;
        t.order = o;
        return L::Run;
    }
    switch (t.command.kind) {
        case sim::CommandKind::Train: return localize_train(player, t) ? L::Run : L::Refuse;
        case sim::CommandKind::WorkerBuild:
            if (t.unit_id < world_.units().size() && !world_.units()[t.unit_id].is_worker)
                return execute_charged_build(player, t) ? L::Done : L::Refuse;
            return localize_build(player, t) ? L::Run : L::Refuse;
        case sim::CommandKind::RallySet:
        case sim::CommandKind::RallyClear: return L::Run;
        case sim::CommandKind::TrainAt:
        case sim::CommandKind::TrainLarva:
        case sim::CommandKind::Addon:
        case sim::CommandKind::Research: return L::Refuse;
    }
    return L::Refuse;
}

bool MeleeGame::localize_train(std::int32_t player, TimedOrder& t) const {
    const PlayerView view(ctx_, t.unit_id < world_.units().size() ? world_.units()[t.unit_id].player : -1);
    const std::string unit = t.command.proto.catalog_id;
    if (unit.empty() || t.unit_id >= world_.units().size()) return false;
    const sim::Unit& p = world_.units()[t.unit_id];
    const std::int32_t owner = p.player;
    if (!p.alive || !ctx_.match.controls(player, t.unit_id) || morph_blocks_queue(t.unit_id)) return false;
    for (const data::Catalog::TrainProduct& tp : cat_->unit_train_products(p.catalog_id)) {
        if (tp.unit != unit) continue;
        if (unpowered_offer_blocked(t.unit_id, tp.ability)) return false;
        if (!order_rules_.production.can_produce(*cat_, tp.ability, unit, tech_state_of(owner, t.unit_id))) return false;
        double seconds = tp.time;
        if (ctx_.research)
            if (const data::UpgradeCatalog* up = ctx_.research->upgrades())
                seconds = data::fold_upgrade_field(*up, world_.researched(owner), "Abil", tp.ability,
                                                   "InfoArray[" + tp.command + "].Time", seconds);
        int count = 1;
        if (!std::getenv("OMC_TRAIN_PAIR_SINGLE"))
            if (const auto row = cat_->ability_info_row(tp.ability, tp.command)) count = std::max(1, int(row->unit_count));
        const data::UnitCost cost = data::unit_cost(*cat_, unit);
        sim::Command c;
        c.kind = sim::CommandKind::Train;
        c.proto = make_unit(*cat_, unit, owner);
        c.mineral_cost = cost.minerals;
        c.gas_cost = cost.gas;
        c.build_time = authored_time(seconds);
        c.count = count;
        t.command = std::move(c);
        return true;
    }
    return false;
}

bool MeleeGame::localize_build(std::int32_t player, TimedOrder& t) const {
    const PlayerView view(ctx_, t.unit_id < world_.units().size() ? world_.units()[t.unit_id].player : -1);
    const std::string unit = t.command.proto.catalog_id;
    if (unit.empty() || t.unit_id >= world_.units().size()) return false;
    const sim::Unit& w = world_.units()[t.unit_id];
    const std::int32_t owner = w.player;
    if (!w.alive || !ctx_.match.controls(player, t.unit_id) || !w.is_worker) return false;
    for (const data::Catalog::BuildProduct& bp : cat_->unit_build_products(w.catalog_id)) {
        if (bp.unit != unit) continue;
        if (bp.instant_placement || bp.is_gas) return false;
        if (!order_rules_.production.can_produce(*cat_, bp.ability, unit, tech_state_of(owner, t.unit_id))) return false;
        const data::UnitCost cost = data::build_charge(*cat_, unit, w.catalog_id, bp.ability);
        sim::Command c;
        c.kind = sim::CommandKind::WorkerBuild;
        c.proto = make_unit(*cat_, unit, owner);
        c.proto.speed = sim::Fixed();
        c.x = t.command.x;
        c.y = t.command.y;
        c.mineral_cost = cost.minerals;
        c.gas_cost = cost.gas;
        c.build_time = authored_time(bp.time);
        c.arrive = sim::Fixed::from_int(2);
        c.verb = build_verb_for(t.unit_id);
        t.command = std::move(c);
        return true;
    }
    return false;
}

bool MeleeGame::execute_charged_build(std::int32_t player, const TimedOrder& t) {
    const PlayerView view(ctx_, t.unit_id < world_.units().size() ? world_.units()[t.unit_id].player : -1);
    const std::string unit = t.command.proto.catalog_id;
    const sim::Unit& w = world_.units()[t.unit_id];
    const std::int32_t owner = w.player;
    if (unit.empty() || !w.alive || !ctx_.match.controls(player, t.unit_id)) return false;
    const bool remote = w.build_charges < 0 && w.speed.raw() == 0;
    if (!remote && !world_.build_charge_ready(t.unit_id)) return false;
    for (const data::Catalog::BuildProduct& bp : cat_->unit_build_products(w.catalog_id)) {
        if (bp.unit != unit) continue;
        if (bp.instant_placement || bp.is_gas) return false;
        if (!order_rules_.production.can_produce(*cat_, bp.ability, unit, tech_state_of(owner, t.unit_id))) return false;
        sim::Unit proto = make_unit(*cat_, unit, owner);
        proto.speed = sim::Fixed();
        const sim::Fixed x = t.command.x, y = t.command.y;
        for (const sim::Unit& u : world_.units()) {
            if (!u.alive) continue;
            const sim::Fixed dx = u.x - x, dy = u.y - y, reach = proto.radius + u.radius;
            if (dx * dx + dy * dy < reach * reach) return false;
        }
        if (!world_.creep_placement_ok(proto, x, y) || !world_.resource_halo_ok(proto, x, y)) return false;
        if (proto.needs_power && !world_.powered_at(x, y, owner)) return false;
        const data::UnitCost cost = data::build_charge(*cat_, unit, w.catalog_id, bp.ability);
        const bool transfers = !remote && cat_->ability_transfers_selection(bp.ability);
        const int was_player = std::exchange(cfg_.human_player, int(owner));
        std::swap(armed_.proto, proto);
        const int was_cost = std::exchange(armed_.cost, cost.minerals);
        const int was_gas = std::exchange(armed_.gas_cost, cost.gas);
        const sim::Fixed was_time = std::exchange(armed_.time, authored_time(bp.time));
        const std::uint32_t founded = place_charged_build(t.unit_id, x, y);
        cfg_.human_player = was_player;
        std::swap(armed_.proto, proto);
        armed_.cost = was_cost;
        armed_.gas_cost = was_gas;
        armed_.time = was_time;
        if (founded == sim::kNoTarget) return false;
        if (transfers && player == cfg_.human_player && !std::getenv("OMC_TUMOR_SPREAD_OLD")) {
            for (std::uint32_t& s : selection_)
                if (s == t.unit_id) s = founded;
            groups_.replace(t.unit_id, founded);
        }
        return true;
    }
    return false;
}

}
