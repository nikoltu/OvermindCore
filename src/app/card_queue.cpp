#include "omc/app/melee_game.hpp"

#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "omc/rules/ability.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

bool MeleeGame::card_queue_rest_old() {
    static const bool v = std::getenv("OMC_CARD_QUEUE_REST_OLD") != nullptr;
    return v || card_queue_old();
}

bool MeleeGame::defer_at(std::uint32_t id, const std::string& cmd, sim::Fixed x, sim::Fixed y, bool shift) {
    if (!shift || card_queue_rest_old() || cfg_.human_player < 0 || id >= world_.units().size()) return false;
    const sim::Unit& u = world_.unit(id);
    if (!u.alive || u.player != cfg_.human_player) return false;
    if (route_action()) {
        ClientAction a;
        a.kind = ActionKind::Deferred;
        a.units = {id};
        a.abil = cmd;
        a.x = x;
        a.y = y;
        act(std::move(a));
        return true;
    }
    if (u.orders.empty() && !world_.orders_parked(id)) return false;
    issue_deferred(id, cmd, x, y);
    return true;
}

bool MeleeGame::issue_deferred(std::uint32_t id, const std::string& cmd, sim::Fixed x, sim::Fixed y) {
    sim::Order o;
    o.type = sim::OrderType::Deferred;
    o.ability = world_.intern_deferred(cmd);
    o.tx = x;
    o.ty = y;
    return world_.issue(id, o, true);
}

bool MeleeGame::run_deferred_action(const ClientAction& a) {
    bool any = false;
    for (const std::uint32_t id : a.units) {
        if (id >= world_.units().size() || !world_.unit(id).alive) continue;
        any = true;
        if (!card_queue_rest_old() && world_.unit(id).orders.empty() && !world_.is_building_now(id) &&
            !world_.orders_parked(id))
            run_deferred(id, sim::World::deferred_text(a.abil, a.x, a.y));
        else
            issue_deferred(id, a.abil, a.x, a.y);
    }
    return any;
}

std::string MeleeGame::card_toggle_verb(const std::string& abil) const {
    for (const std::string& beh : cat_->array_links("CAbil", abil, "BehaviorArray")) {
        if (beh.empty()) continue;
        if (cat_->cloak_drain(beh)) return "cloak";
        if (!cat_->behavior_weapon_enable(beh).empty()) return "weapon";
        if (cat_->scalar("CBehavior", beh, "Grown")) return "creep";
    }
    return {};
}

bool MeleeGame::queue_card_ability(const std::string& abil, const std::string& command, bool shift) {
    if (!shift || card_queue_rest_old() || !cat_ || cfg_.human_player < 0) return false;
    if (command == "Return" && cat_->is_harvest_ability(abil)) {
        const std::uint32_t worker = human_lead_caster();
        if (worker >= world_.units().size()) return false;
        for (const sim::Order& o : world_.unit(worker).orders)
            if (o.type == sim::OrderType::Gather) return false;
        return defer_at(worker, "return:", sim::Fixed(), sim::Fixed(), true);
    }
    std::string verb = card_toggle_verb(abil);
    std::string cmd = verb + ":" + abil + "|" + command;
    if (verb.empty()) {
        const data::Catalog::Entry* ce = command == "LoadAll" ? cat_->find("CAbil", abil) : nullptr;
        if (!ce || ce->tag != "CAbilTransport") return false;
        verb = "loadall";
        cmd = verb + ":" + abil;
    } else if (cast_policy_ && cast_policy_->ability_flag(abil, "Transient")) {
        return false;
    }
    std::vector<std::uint32_t> ids;
    for (const std::uint32_t id : selection_) {
        if (id >= world_.units().size()) continue;
        const sim::Unit& u = world_.unit(id);
        if (!u.alive || u.player != cfg_.human_player) continue;
        const bool carries = verb == "cloak"    ? u.cloak_drain.raw() > 0
                             : verb == "weapon" ? u.has_toggle_wpn
                             : verb == "creep"  ? u.has_toggle_creep
                                                : u.cargo_space > 0;
        if (carries) ids.push_back(id);
    }
    if (ids.empty()) return false;
    for (const std::uint32_t id : defer_busy(ids, cmd, true)) run_deferred(id, cmd);
    return true;
}

bool MeleeGame::lift_now(std::uint32_t id) {
    if (!cat_ || id >= world_.units().size() || liftoff_busy(id)) return false;
    const auto ls = cat_->liftoff_spec(cat_->liftoff_ability(world_.units()[id].catalog_id));
    return world_.lift_off(id, ls ? sim::Fixed::from_double(ls->lock) : sim::Fixed(),
                           ls ? sim::Fixed::from_double(ls->rise_delay) : sim::Fixed(),
                           ls ? sim::Fixed::from_double(ls->rise) : sim::Fixed());
}

bool MeleeGame::human_return_cargo(std::uint32_t worker) {
    static const bool kOld = std::getenv("OMC_RETURN_CARGO_ROUTE_OLD") != nullptr;
    if (!cat_ || worker >= world_.units().size()) return false;
    if (!kOld && route_action()) return act(ClientAction{ActionKind::ReturnCargo, {worker}});
    return order_return_cargo(*cat_, world_, worker);
}

void MeleeGame::run_card_deferred(std::uint32_t id, const std::string& verb, std::string arg) {
    if (!cat_) return;
    sim::Fixed x, y;
    if (const std::size_t at = arg.rfind('@'); at != std::string::npos) {
        char* end = nullptr;
        x = sim::Fixed::from_raw(std::int32_t(std::strtol(arg.c_str() + at + 1, &end, 10)));
        if (end && *end == ',') y = sim::Fixed::from_raw(std::int32_t(std::strtol(end + 1, nullptr, 10)));
        arg.resize(at);
    }
    if (verb == "cloak" || verb == "weapon" || verb == "creep" || verb == "loadall") {
        const std::size_t bar = arg.find('|');
        const std::string abil = arg.substr(0, bar), command = bar == std::string::npos ? std::string() : arg.substr(bar + 1);
        const std::vector<std::uint32_t> keep = selection_;
        selection_ = {id};
        if (verb == "cloak") human_toggle_cloak(abil, command);
        else if (verb == "weapon") human_toggle_weapon(abil, command);
        else if (verb == "creep") human_toggle_creep(abil, command);
        else human_load_all(abil);
        selection_ = keep;
        return;
    }
    std::vector<sim::Order> rest;
    rest.swap(world_.unit(id).orders);
    if (verb == "body") {
        human_morph(id, arg);
    } else if (verb == "return") {
        order_return_cargo(*cat_, world_, id);
    } else if (verb == "lift") {
        lift_now(id);
    } else if (verb == "land") {
        world_.order_land(id, x, y);
    } else if (verb == "landaddon") {
        human_land_addon(id, x, y, arg);
    } else if (verb == "unload") {
        const sim::Unit& u = world_.unit(id);
        world_.issue(id, sim::Order{sim::OrderType::Unload, u.x, u.y, sim::kNoTarget});
    } else if (verb == "defender") {
        human_siege_defender(id, x, y);
    } else if (verb == "root") {
        if (morph_command_allowed(id, arg) &&
            world_.issue(id, sim::Order{sim::OrderType::Move, x, y, sim::kNoTarget}))
            begin_root_walk(id, arg, x, y);
    }
    world_.resume_orders(id, std::move(rest));
}

void MeleeGame::begin_root_walk(std::uint32_t id, const std::string& abil, sim::Fixed x, sim::Fixed y) {
    order_rules_.kept.root_walks[id] = RootWalk{abil, x, y};
    world_.hold_orders(id, true);
}

void MeleeGame::sync_root_holds() {
    for (const sim::Unit& u : world_.units())
        if (u.orders_held && !order_rules_.kept.root_walks.count(u.id)) world_.hold_orders(u.id, false);
}

std::vector<sim::Order> MeleeGame::drawn_orders(std::uint32_t id) const {
    static const bool kOld = std::getenv("OMC_HELD_WAYPOINTS_OLD") != nullptr;
    if (id >= world_.units().size()) return {};
    const sim::Unit& u = world_.units()[id];
    std::vector<sim::Order> out = u.orders;
    if (kOld) return out;
    const bool gliding = u.land_pending && u.flying && u.land_timer.raw() < 0;
    if (out.empty() && (u.land_wait || gliding))
        out.push_back(sim::Order{sim::OrderType::Move, u.land_x, u.land_y, sim::kNoTarget});
    else if (out.empty() && u.relocate_addon != 0)
        out.push_back(sim::Order{sim::OrderType::Move, u.relocate_x, u.relocate_y, sim::kNoTarget});
    if (world_.orders_parked(id)) out.insert(out.end(), u.after_build.begin(), u.after_build.end());
    return out;
}

}
