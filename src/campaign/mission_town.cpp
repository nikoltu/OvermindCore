#include <algorithm>
#include <cstdlib>
#include <string>
#include <vector>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr int kAiFlagRepair = 1;
constexpr int kAiFlagWorkersDefend = 4;
constexpr sim::Fixed kRepairReach = sim::Fixed::from_int(12);

bool defend_old() {
    static const bool old = std::getenv("OMC_AI_DEFEND_OLD") != nullptr;
    return old;
}

std::int64_t raw_dist2(const sim::Unit& u, sim::Fixed x, sim::Fixed y) {
    const std::int64_t dx = std::int64_t(u.x.raw()) - x.raw(), dy = std::int64_t(u.y.raw()) - y.raw();
    return dx * dx + dy * dy;
}

bool within(const sim::Unit& u, sim::Fixed x, sim::Fixed y, sim::Fixed reach) {
    return raw_dist2(u, x, y) <= std::int64_t(reach.raw()) * reach.raw();
}

bool repairs(const data::Catalog& cat, const std::string& ability) {
    const data::Catalog::Entry* e = cat.find("CAbil", ability);
    if (!e) return false;
    if (e->tag == "CAbilRepair") return true;
    if (e->tag != "CAbilEffectTarget") return false;
    bool smart = false, autocast = false;
    for (const core::XmlNode& n : cat.resolved("CAbil", ability)) {
        if (n.name == "Effect" || n.name == "EffectArray") return false;
        if (n.name != "Flags" && n.name != "FlagArray") continue;
        const std::string index = n.attr_or("index", "");
        if (index == "Smart") smart = n.attr_or("value", "") == "1";
        if (index == "AutoCast") autocast = n.attr_or("value", "") == "1";
    }
    const std::string filters = cat.scalar("CAbil", ability, "TargetFilters").value_or("");
    return smart && autocast && filters.substr(0, filters.find(';')).find("Mechanical") != std::string::npos;
}

}

void MissionScript::bind_town() {
    if (defend_old()) return;
    rt_.vm().bind_since(script::kRunVersion, "AISetDefenseRadii", [this](NativeCall& c) {
        const auto cells = [&](int k) {
            const script::Program& program = rt_.vm().program();
            const bool whole = program.type(program.natives[std::size_t(c.native)].params[std::size_t(k)]).kind == script::TypeKind::Int;
            return whole ? sim::Fixed::from_int(int(c.i(k))) : sim::Fixed::from_raw(std::int32_t(c.i(k)));
        };
        town_radii_[int(c.i(0))] = {cells(1), cells(2), cells(3)};
        return Value{};
    });
}

TownRadii MissionScript::town_radii(int player) const {
    const auto it = town_radii_.find(player);
    return it == town_radii_.end() ? TownRadii{} : it->second;
}

void MissionScript::note_town_hit(std::uint32_t attacker, std::uint32_t target) {
    if (campaign_ai_.empty() || defend_old()) return;
    const sim::Unit& a = world_.units()[attacker];
    const sim::Unit& t = world_.units()[target];
    if (!campaign_ai(script_player(t.player)) || script_player(a.player) <= 0 || world_.are_allied(a.player, t.player)) return;
    town_hits_[unit_handle(target)] = unit_handle(attacker);
}

bool MissionScript::town_can_use(int player, std::uint32_t id, bool repairs) const {
    const sim::Unit& u = world_.units()[id];
    const std::int64_t h = unit_handle(id);
    return u.alive && script_player(u.player) == player && !u.hidden && !u.loaded && !u.burrowed && !u.constructing && u.speed.raw() > 0 &&
           !(u.attributes & sim::kAttrStructure) && !natives_.script_controlled.count(h) && !natives_.suicide.count(h) && !in_wave_.count(h) &&
           !world_.worker_committed(id) && (repairs || !u.is_worker || ai_flag(player, kAiFlagWorkersDefend));
}

bool MissionScript::town_enemy_near(int player, sim::Fixed x, sim::Fixed y, sim::Fixed reach) const {
    return std::any_of(world_.units().begin(), world_.units().end(), [&](const sim::Unit& u) {
        return u.alive && !u.hidden && !u.loaded && script_player(u.player) > 0 && !world_.are_allied(u.player, world_player(player)) &&
               !world_.out_of_weapons(u) && within(u, x, y, reach);
    });
}

void MissionScript::step_town_calls() {
    for (auto it = town_calls_.begin(); it != town_calls_.end();) {
        TownCall& call = it->second;
        const std::uint32_t id = std::uint32_t(it->first - 1);
        const sim::Unit& u = world_.units()[id];
        const int player = script_player(u.player);
        const sim::Order* order = u.orders.empty() ? nullptr : &u.orders.front();
        const bool fights = unit_fights(u) || (order && order->type == sim::OrderType::Attack);
        const sim::OrderType type = call.returns ? sim::OrderType::Move : sim::OrderType::AttackMove;
        const bool under_way = order && order->type == type && order->tx == (call.returns ? call.home_x : call.x) &&
                               order->ty == (call.returns ? call.home_y : call.y);
        if (!campaign_ai(player) || !town_can_use(player, id) || (order && !under_way && !fights) || (call.returns && !order && !fights)) {
            it = town_calls_.erase(it);
            continue;
        }
        const sim::Fixed threat = town_radii(player).threat;
        if (!call.returns && !town_enemy_near(player, u.x, u.y, threat) && !(under_way && town_enemy_near(player, call.x, call.y, threat)))
            call.returns = wave_order(it->first, sim::OrderType::Move, call.home_x, call.home_y, false);
        ++it;
    }
}

void MissionScript::call_defenders(std::int64_t victim, std::int64_t attacker) {
    const sim::Unit& v = world_.units()[std::size_t(victim - 1)];
    const sim::Unit& a = world_.units()[std::size_t(attacker - 1)];
    const int player = script_player(v.player);
    if (!campaign_ai(player) || !a.alive || world_.are_allied(a.player, v.player)) return;
    const TownRadii radii = town_radii(player);
    const sim::Fixed reach = (v.attributes & sim::kAttrStructure) ? radii.building_call : radii.threat_call;
    for (std::uint32_t i = 0; i < world_.units().size(); ++i) {
        const sim::Unit& u = world_.units()[i];
        if (!town_can_use(player, i) || (u.wpn_damage.raw() <= 0 && u.wpn2_damage.raw() <= 0) || !within(u, v.x, v.y, reach)) continue;
        const std::int64_t h = unit_handle(i);
        const auto known = town_calls_.find(h);
        const bool returns = known != town_calls_.end() && known->second.returns;
        if (unit_fights(u) || (!town_free(u) && !returns)) continue;
        TownCall call = known != town_calls_.end() ? known->second : TownCall{u.x, u.y, a.x, a.y, false};
        call.x = a.x;
        call.y = a.y;
        call.returns = false;
        if (wave_order(h, sim::OrderType::AttackMove, call.x, call.y, false)) town_calls_[h] = call;
    }
}

bool MissionScript::under_attack(std::uint32_t id) const {
    if (town_hits_.count(unit_handle(id))) return true;
    const int32_t owner = world_.units()[id].player;
    return std::any_of(world_.units().begin(), world_.units().end(),
                       [&](const sim::Unit& u) { return u.alive && u.target == id && !world_.are_allied(u.player, owner); });
}

bool MissionScript::worker_repairs(const std::string& type) const {
    if (!cat_) return false;
    const std::vector<std::string> abilities = cat_->array_links("CUnit", type, "AbilArray");
    return std::any_of(abilities.begin(), abilities.end(), [this](const std::string& a) { return !a.empty() && repairs(*cat_, a); });
}

void MissionScript::send_repairs() {
    if (std::none_of(campaign_ai_.begin(), campaign_ai_.end(), [this](int p) { return ai_flag(p, kAiFlagRepair); })) return;
    static const bool kTriggerOld = std::getenv("OMC_SCRIPT_BEHAVIOR_APPLY_OLD") != nullptr;
    std::vector<std::uint32_t> damaged;
    for (std::uint32_t i = 0; i < world_.units().size(); ++i) {
        const sim::Unit& u = world_.units()[i];
        if (u.alive && u.hp < u.hp_max && !u.hidden && !u.loaded && (u.attributes & sim::kAttrMechanical) && campaign_ai(script_player(u.player)) &&
            !under_attack(i))
            damaged.push_back(i);
    }
    if (damaged.empty()) return;
    for (std::uint32_t i = 0; i < world_.units().size(); ++i) {
        const sim::Unit& w = world_.units()[i];
        const int player = script_player(w.player);
        if (!w.is_worker || !town_free(w) || !campaign_ai(player) || !ai_flag(player, kAiFlagRepair) || !town_can_use(player, i, true) || unit_fights(w) || town_calls_.count(unit_handle(i)))
            continue;
        std::uint32_t target = sim::kNoTarget;
        std::int64_t best = 0;
        for (const std::uint32_t d : damaged) {
            const sim::Unit& t = world_.units()[d];
            if (t.player != w.player || !within(t, w.x, w.y, kRepairReach) || !world_.repair_target_ok(i, d)) continue;
            const std::int64_t away = raw_dist2(t, w.x, w.y);
            if (target != sim::kNoTarget && away >= best) continue;
            target = d;
            best = away;
        }
        if (target == sim::kNoTarget || !worker_repairs(w.catalog_id)) continue;
        sim::Order o;
        o.type = sim::OrderType::Repair;
        o.target = target;
        world_.issue(i, o, false, true, !kTriggerOld);
    }
}

void MissionScript::step_town() {
    if (campaign_ai_.empty() || defend_old() || rt_.vm().now() % script::Vm::kTicksPerSecond != 0) return;
    if (!natives_.ai_time_paused) {
        step_town_calls();
        for (const auto& [victim, attacker] : town_hits_) call_defenders(victim, attacker);
        send_repairs();
    }
    town_hits_.clear();
}

}
