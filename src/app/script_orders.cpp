#include "omc/app/melee_game.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "omc/data/economy.hpp"
#include "omc/data/requirements.hpp"
#include "omc/rules/command_gate.hpp"
#include "omc/sim/set_down.hpp"

namespace omc::app {

namespace {

constexpr int kBuildHaltCommand = 30;

}

void MeleeGame::set_first_script_orders(bool on, bool player_roads) {
    script_orders_.first_orders = on;
    script_orders_.player_roads = player_roads;
    world_.set_smart_board(!on && !std::getenv("OMC_SMART_BOARD_OLD"));
}

bool MeleeGame::script_order_classes_old() const {
    static const bool v = std::getenv("OMC_SCRIPT_ORDER_CLASSES_OLD") != nullptr;
    return v || script_orders_.first_orders;
}

bool MeleeGame::script_order_rules_old() const {
    static const bool v = std::getenv("OMC_SCRIPT_ORDER_RULES_OLD") != nullptr;
    return v || script_orders_.first_orders;
}

struct MeleeGame::ScriptActor {
    MeleeGame& g;
    int player;
    std::vector<std::uint32_t> selection;
    const std::vector<std::uint32_t>* full;
    bool remote;

    ScriptActor(MeleeGame& game, std::int32_t as, std::vector<std::uint32_t> units)
        : g(game),
          player(std::exchange(game.cfg_.human_player, int(as))),
          selection(std::exchange(game.selection_, std::move(units))),
          full(std::exchange(game.card_full_selection_, nullptr)),
          remote(std::exchange(game.remote_act_, true)) {}
    ~ScriptActor() {
        g.cfg_.human_player = player;
        g.selection_ = std::move(selection);
        g.card_full_selection_ = full;
        g.remote_act_ = remote;
    }
    ScriptActor(const ScriptActor&) = delete;
    ScriptActor& operator=(const ScriptActor&) = delete;
};

bool MeleeGame::script_carries(const sim::Unit& u, const std::string& abil) const {
    const std::string lifted = u.flying ? cat_->liftoff_target(u.catalog_id) : std::string();
    for (const std::string& id : {u.catalog_id, lifted}) {
        if (id.empty()) continue;
        const std::vector<std::string> all = cat_->array_links("CUnit", id, "AbilArray");
        if (std::find(all.begin(), all.end(), abil) != all.end()) return true;
    }
    return false;
}

bool MeleeGame::script_command_open(std::uint32_t id, const std::string& abil, const std::string& command) const {
    if (unpowered_offer_blocked(id, abil)) return false;
    const std::string req = cat_->button_requirement(abil, command);
    if (req.empty()) return true;
    const data::TechState st = tech_state_of(world_.units()[id].player, id);
    return data::eval_requirement(*cat_, req, "Use", st) && !data::requirement_hidden(*cat_, req, st);
}

bool MeleeGame::script_order_ruled_out(std::uint32_t id, const std::string& abil, const std::string& tag, int cmd) const {
    const sim::Unit& u = world_.units()[id];
    if (script_order_rules_old() || u.player < 0 || cmd < 0) return false;
    const char* row = tag == "CAbilTrain" || tag == "CAbilWarpTrain" ? "Train" : tag == "CAbilBuild" ? "Build" : nullptr;
    if (row) {
        const std::string index = row + std::to_string(cmd + 1);
        const auto info = cat_->ability_info_row(abil, index);
        if (!info || info->unit.empty()) return false;
        return !world_.unit_allowed(u.player, info->unit) || !script_command_open(id, abil, index);
    }
    static const bool kMorphOld = std::getenv("OMC_SCRIPT_MORPH_GATE_OLD") != nullptr;
    if ((tag == "CAbilMorph" || tag == "CAbilMorphPlacement") && cmd == 0)
        return !kMorphOld && !rules::command_allowed(world_, u.player, abil, "Execute");
    if (tag != "CAbilBehavior" || cmd != 0) return false;
    static const bool kCommandOld = std::getenv("OMC_CAST_COMMAND_GATE_OLD") != nullptr;
    static const bool kForbiddenOld = std::getenv("OMC_SCRIPT_FORBIDDEN_OLD") != nullptr;
    return !script_command_open(id, abil, "On") || (!kCommandOld && kForbiddenOld && !rules::command_allowed(world_, u.player, abil, "On"));
}

std::optional<bool> MeleeGame::script_class_order(std::uint32_t id, const std::string& abil, const std::string& tag, int cmd,
                                                  std::uint32_t target, bool has_point, sim::Fixed px, sim::Fixed py, bool queued) {
    const bool aimed = target < world_.units().size();
    if (tag == "CAbilStop") {
        if (cmd != 0) return false;
        world_.stop(id);
        return true;
    }
    if (tag == "CAbilMove" || tag == "CAbilAttack") return script_walk_order(id, tag == "CAbilAttack", cmd, target, has_point, px, py, queued);
    if (tag == "CAbilTransport" && cmd >= 1 && cmd <= 3) {
        const sim::Unit& u = world_.units()[id];
        if (!script_carries(u, abil) || u.cargo_space <= 0 || u.constructing || world_.transport_disabled(u)) return false;
        if (cmd == 3) {
            const std::vector<std::uint32_t> hold = world_.passengers(id);
            const auto at = std::find(hold.begin(), hold.end(), target);
            return at != hold.end() && world_.unload_one(id, int(at - hold.begin())) != sim::kNoTarget;
        }
        sim::Order o{sim::OrderType::Unload, u.x, u.y, sim::kNoTarget};
        if (cmd == 2) {
            if (!aimed && !has_point) return false;
            o.tx = aimed ? world_.units()[target].x : px;
            o.ty = aimed ? world_.units()[target].y : py;
        }
        return world_.issue(id, o, queued, true, true);
    }
    const sim::Unit& u = world_.units()[id];
    if (tag == "CAbilResearch") {
        const std::string index = "Research" + std::to_string(cmd + 1);
        if (cmd < 0 || u.player < 0 || u.constructing || morph_blocks_queue(id) || !script_command_open(id, abil, index)) return false;
        const ScriptActor as(*this, u.player, {id});
        return human_research(abil, index, id);
    }
    static const bool kPlayerRoadOld = std::getenv("OMC_SCRIPT_PLAYER_ROAD_OLD") != nullptr;
    if (!kPlayerRoadOld && script_orders_.player_roads) {
        const bool cancels_morph = cmd == 1 && (tag == "CAbilMorph" || tag == "CAbilMorphPlacement");
        const bool lifts = cmd == 0 && tag == "CAbilMorph" && abil == cat_->liftoff_ability(u.catalog_id);
        const bool returns = cmd == 1 && tag == "CAbilHarvest";
        const bool rallies = cmd == 0 && tag == "CAbilRally";
        const bool drops_site = cmd == 0 && tag == "CAbilBuildInProgress";
        const bool halts = cmd == kBuildHaltCommand && tag == "CAbilBuild" && !cat_->ability_info_row(abil, "Build" + std::to_string(cmd + 1));
        if (cancels_morph || lifts || returns || rallies || drops_site || halts) {
            if (!script_carries(u, abil) && !(cancels_morph && world_.is_morphing(id))) return false;
            if (u.constructing != drops_site) return false;
            const ScriptActor as(*this, u.player, {id});
            if (cancels_morph) return human_cancel_morph(abil);
            if (lifts) return !u.flying && !liftoff_busy(id) && (defer_at(id, "lift:", {}, {}, queued) || lift_now(id));
            if (returns) return u.is_worker && u.carrying > 0 && (defer_at(id, "return:", {}, {}, queued) || human_return_cargo(id));
            if (drops_site) return dispatch_action(ClientAction{ActionKind::CancelConstruction, {id}});
            if (halts) return human_halt_build(abil);
            if (!aimed && !has_point) return false;
            sim::SetDown::rally(world_, id, target, aimed ? world_.units()[target].x : px, aimed ? world_.units()[target].y : py, queued);
            return true;
        }
    }
    if (tag == "CAbilSpecialize") return cmd == 0 && world_.restock(id, abil);
    if (tag == "CAbilMerge") return script_merge_order(id, abil, target);
    if (tag == "CAbilBuild" && cmd >= 0 && u.player >= 0) return script_place_order(id, abil, cmd, target, has_point, px, py, queued);
    if (tag == "CAbilBehavior" && (cmd == 0 || cmd == 1) && u.player >= 0 && script_carries(u, abil)) {
        const bool on = cmd == 0;
        const auto any = [&](auto&& is) {
            const std::vector<std::string> all = cat_->array_links("CAbil", abil, "BehaviorArray");
            return std::any_of(all.begin(), all.end(), is);
        };
        const bool weapon = u.has_toggle_wpn && any([&](const std::string& b) { return !cat_->behavior_weapon_enable(b).empty(); });
        const bool creep = !weapon && u.has_toggle_creep &&
                           any([&](const std::string& b) { return !b.empty() && cat_->scalar("CBehavior", b, "Grown").has_value(); });
        if (!weapon && !creep) return std::nullopt;
        if (u.constructing) return false;
        if ((weapon ? u.toggle_wpn_on : u.creep_gen_on) == on) return true;
        const ScriptActor as(*this, u.player, {id});
        return weapon ? human_toggle_weapon(abil, on ? "On" : "Off") : human_toggle_creep(abil, on ? "On" : "Off");
    }
    return std::nullopt;
}

bool MeleeGame::script_walk_order(std::uint32_t id, bool attack, int cmd, std::uint32_t target, bool has_point, sim::Fixed px, sim::Fixed py,
                                  bool queued) {
    const bool aimed = target < world_.units().size();
    if (cmd < 0 || cmd > (attack ? 0 : 3)) return false;
    const sim::Unit& u = world_.units()[id];
    sim::Order o;
    if (!attack && cmd == 2) {
        o.type = sim::OrderType::HoldPosition;
        o.tx = u.x;
        o.ty = u.y;
        return world_.issue(id, o, queued, true, true);
    }
    if (!aimed && !has_point) return false;
    if (attack) o.type = aimed ? sim::OrderType::Attack : sim::OrderType::AttackMove;
    else o.type = cmd == 1 ? sim::OrderType::Patrol : cmd == 3 ? sim::OrderType::AttackMove : sim::OrderType::Move;
    o.tx = aimed ? world_.units()[target].x : px;
    o.ty = aimed ? world_.units()[target].y : py;
    if (aimed) o.target = target;
    if (o.type == sim::OrderType::Patrol) world_.start_patrol(id, o, queued && !script_order_rules_old());
    return world_.issue(id, o, queued, true, true);
}

bool MeleeGame::script_merge_order(std::uint32_t id, const std::string& abil, std::uint32_t target) {
    const auto fit = [&](std::uint32_t one) {
        if (one >= world_.units().size()) return false;
        const sim::Unit& u = world_.units()[one];
        return u.alive && u.player >= 0 && !u.constructing && !u.loaded && !world_.is_morphing(one) &&
               cat_->merge_ability(u.catalog_id) == abil;
    };
    if (!fit(id)) return false;
    const auto spec = cat_->merge_spec(abil);
    if (!spec || spec->target.empty()) return false;
    std::uint32_t partner = target;
    if (target == sim::kNoTarget) {
        const ScriptMergeWait last = std::exchange(script_orders_.merge_wait, ScriptMergeWait{});
        if (last.tick != world_.tick() || last.abil != abil || last.unit == id || !fit(last.unit) ||
            world_.units()[last.unit].player != world_.units()[id].player) {
            script_orders_.merge_wait = ScriptMergeWait{world_.tick(), id, abil};
            return true;
        }
        partner = last.unit;
    }
    if (partner == id || !fit(partner) || world_.units()[partner].player != world_.units()[id].player) return false;
    const ScriptActor as(*this, world_.units()[id].player, {id, partner});
    return human_merge();
}

std::optional<bool> MeleeGame::script_place_order(std::uint32_t id, const std::string& abil, int cmd, std::uint32_t target, bool has_point,
                                                  sim::Fixed px, sim::Fixed py, bool queued) {
    const sim::Unit& u = world_.units()[id];
    const std::string index = "Build" + std::to_string(cmd + 1);
    const auto row = cat_->ability_info_row(abil, index);
    if (!row || row->unit.empty() || !cat_->find("CUnit", row->unit) || !script_carries(u, abil) || u.constructing) return false;
    const ScriptActor as(*this, u.player, {id});
    if (cat_->ability_flag(abil, "InstantPlacement")) {
        if (queued || morph_blocks_queue(id)) return false;
        if (!has_point) return !u.flying && addon_now(id, row->unit);
        return u.flying ? human_land_addon(id, px, py, row->unit) : human_relocate_addon(id, px, py, row->unit);
    }
    if (row->is_gas) {
        if (!has_point && target >= world_.units().size()) return false;
        if (queued || !u.is_worker || row->unit != human_gas_structure()) return std::nullopt;
        std::uint32_t node = target;
        if (node >= world_.units().size()) {
            sim::Fixed best;
            for (const sim::Unit& g : world_.units()) {
                if (!g.alive || g.player >= 0 || !g.is_gas || g.resource_left <= 0) continue;
                const sim::Fixed r = g.radius + sim::Fixed::from_int(2), dx = g.x - px, dy = g.y - py, d2 = dx * dx + dy * dy;
                if (d2 > r * r || (node < world_.units().size() && !(d2 < best))) continue;
                node = g.id;
                best = d2;
            }
        }
        if (node >= world_.units().size() || world_.worker_committed(id)) return false;
        return geyser_build(id, node);
    }
    if (!has_point) return false;
    const bool remote = !u.is_worker && u.build_charges < 0 && u.speed.raw() == 0;
    if (u.is_worker || (u.build_charges < 0 && !remote)) return std::nullopt;
    if (queued || (!remote && !world_.build_charge_ready(id))) return false;
    const data::UnitCost c = data::build_charge(*cat_, row->unit, u.catalog_id, abil);
    sim::Unit proto = make_unit(*cat_, row->unit, u.player);
    proto.speed = sim::Fixed();
    std::swap(armed_.proto, proto);
    const int minerals = std::exchange(armed_.cost, c.minerals), gas = std::exchange(armed_.gas_cost, c.gas);
    const sim::Fixed time = std::exchange(armed_.time, row->time > 0 ? sim::Fixed::from_double(row->time) : sim::Fixed());
    snap_build_site(px, py);
    const bool placed = pending_site_clear(px, py) && place_charged_build(id, px, py) != sim::kNoTarget;
    std::swap(armed_.proto, proto);
    armed_.cost = minerals;
    armed_.gas_cost = gas;
    armed_.time = time;
    return placed;
}

}
