#include "omc/campaign/computer_forms.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/rules/ability.hpp"
#include "omc/rules/command_gate.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/sim/script_access.hpp"

namespace omc::campaign {

namespace {

constexpr std::int64_t kFormScanTicks = 16;

void trace(const sim::World& world, const sim::Unit& u, const std::string& change, const char* reason, std::uint32_t other) {
    static const bool on = std::getenv("OMC_COMPUTER_FORMS_TRACE") != nullptr;
    if (!on) return;
    char far[48] = "none";
    if (other < world.units().size()) {
        const sim::Unit& o = world.units()[other];
        std::snprintf(far, sizeof far, "%s %.2f", o.catalog_id.c_str(), std::hypot((o.x - u.x).to_double(), (o.y - u.y).to_double()));
    }
    std::printf("overmindcore: computer form t %.1f p%d unit %u %s %s at %.1f,%.1f reason %s distance %s\n",
                double(world.tick()) / sim::World::kTicksPerSecond, int(u.player), unsigned(u.id), u.catalog_id.c_str(), change.c_str(),
                u.x.to_double(), u.y.to_double(), reason, far);
}

std::uint32_t nearest_enemy(const sim::World& world, const sim::Unit& u) {
    std::uint32_t best = sim::kNoTarget;
    double near = 0;
    for (const sim::Unit& o : world.units()) {
        if (!o.alive || o.hidden || o.loaded || o.player < 0 || world.are_allied(o.player, u.player)) continue;
        const double dx = (o.x - u.x).to_double(), dy = (o.y - u.y).to_double(), d = dx * dx + dy * dy;
        if (best != sim::kNoTarget && d >= near) continue;
        best = o.id;
        near = d;
    }
    return best;
}

bool changes_form(const data::Catalog& cat, const std::string& ability) {
    const data::Catalog::Entry* e = cat.find("CAbil", ability);
    return e && (e->tag == "CAbilMorph" || e->tag == "CAbilMorphPlacement");
}

std::string way_to(const data::Catalog& cat, const std::string& from, const std::string& to) {
    for (const std::string& a : cat.array_links("CUnit", from, "AbilArray")) {
        const data::Catalog::Entry* e = cat.find("CAbil", a);
        if (!e || e->tag != "CAbilMorph" || app::morph_charge(cat, from, a) != std::pair<int, int>{0, 0}) continue;
        if (const auto ms = cat.morph_spec(a); ms && ms->target == to) return a;
    }
    return {};
}

bool may_leave_form(const sim::Unit& u) {
    if (u.orders.empty()) return true;
    const sim::OrderType t = u.orders.front().type;
    return t == sim::OrderType::AttackMove || t == sim::OrderType::Attack || t == sim::OrderType::Patrol || t == sim::OrderType::HoldPosition;
}

bool walks_against(const sim::Unit& o, const sim::Unit& depot) {
    if (!o.alive || o.flying || o.burrowed || o.loaded || o.hidden || o.speed.raw() <= 0 || o.player != depot.player) return false;
    const sim::Fixed reach = depot.radius + o.radius + sim::Fixed::from_int(1);
    const sim::Fixed dx = o.x - depot.x, dy = o.y - depot.y;
    return dx * dx + dy * dy <= reach * reach;
}

}

bool ComputerForms::off() {
    static const bool old = std::getenv("OMC_COMPUTER_FORMS_OLD") != nullptr;
    return old;
}

void ComputerForms::script_ordered(const data::Catalog* cat, std::uint32_t unit, const std::string& ability) {
    if (off() || !cat) return;
    state_.told.insert(unit);
    if (!ability.empty() && changes_form(*cat, ability)) state_.given.insert(unit);
}

const std::vector<ComputerForms::Form>& ComputerForms::forms(const data::Catalog& cat, const std::string& type) {
    if (read_ != &cat) {
        read_ = &cat;
        forms_.clear();
        production_ = {};
        production_.build(cat);
    }
    const auto known = forms_.find(type);
    if (known != forms_.end()) return known->second;
    std::vector<Form>& out = forms_[type];
    const bool trained = !production_.producers_of(type).empty();
    for (const std::string& a : cat.array_links("CUnit", type, "AbilArray")) {
        const data::Catalog::Entry* e = cat.find("CAbil", a);
        if (!e || e->tag != "CAbilMorph") continue;
        const auto ms = cat.morph_spec(a);
        if (!ms || ms->target.empty() || ms->target == type || !cat.find("CUnit", ms->target)) continue;
        if (way_to(cat, type, ms->target) != a || way_to(cat, ms->target, type).empty()) continue;
        if (!trained && !production_.producers_of(ms->target).empty()) continue;
        out.push_back({a, ms->target});
    }
    return out;
}

bool ComputerForms::change_form(sim::World& world, const data::Catalog& cat, std::uint32_t id, const Change& change) {
    const sim::Unit& u = world.units()[id];
    if (!may_leave_form(u)) return false;
    const bool fights = sim::ScriptAccess::target_in_reach(world, u) != sim::kNoTarget;
    if (const auto left = state_.home.find(id); left != state_.home.end()) {
        if (fights) return false;
        const std::string back = way_to(cat, u.catalog_id, left->second);
        if (back.empty()) state_.home.erase(left);
        const sim::Unit was = u;
        if (back.empty() || !change(id, back)) return false;
        trace(world, was, back, "no_enemy_in_reach", nearest_enemy(world, was));
        return true;
    }
    if (fights || u.burrowed || u.speed.raw() <= 0) return false;
    for (const Form& f : forms(cat, u.catalog_id)) {
        std::optional<sim::Unit> next = body_ ? body_(id, f.ability, f.type) : app::make_unit(cat, f.type, u.player, u.x, u.y);
        if (!next) continue;
        next->id = id;
        next->player = u.player;
        next->x = u.x;
        next->y = u.y;
        next->alive = true;
        const std::uint32_t enemy = sim::ScriptAccess::target_in_reach(world, *next);
        if (enemy == sim::kNoTarget) continue;
        const sim::Unit was = u;
        if (!change(id, f.ability)) continue;
        state_.home[id] = was.catalog_id;
        trace(world, was, f.ability, "only_other_form_reaches", enemy);
        return true;
    }
    return false;
}

void ComputerForms::change_depot(sim::World& world, const data::Catalog& cat, std::uint32_t id) {
    const sim::Unit& u = world.units()[id];
    if (!depot_ || world.is_depot_morphing(id)) return;
    const bool ours = state_.depots.count(id) != 0;
    if (u.lowered != ours) {
        state_.depots.erase(id);
        return;
    }
    const std::string lower = cat.depot_lower_ability(u.catalog_id);
    if (lower.empty() || (!ours && !rules::command_allowed(world, u.player, lower, "Execute"))) return;
    const std::vector<sim::Unit>& all = world.units();
    const auto passer = std::find_if(all.begin(), all.end(), [&](const sim::Unit& o) { return walks_against(o, u) && (ours || !o.orders.empty()); });
    const bool needed = passer != all.end();
    const std::uint32_t who = needed ? passer->id : sim::kNoTarget;
    if (needed == ours || !depot_(id, needed)) return;
    trace(world, world.units()[id], needed ? lower : "raise", needed ? "own_unit_passes" : "nobody_near", who);
    if (needed) state_.depots.insert(id);
    else state_.depots.erase(id);
}

void ComputerForms::step(sim::World& world, const data::Catalog& cat, std::int64_t now,
                         const std::function<bool(const sim::Unit&)>& ours, const Change& change) {
    if (off()) return;
    const std::uint32_t count = std::uint32_t(world.units().size());
    for (std::uint32_t id = std::uint32_t(((-now) % kFormScanTicks + kFormScanTicks) % kFormScanTicks); id < count; id += std::uint32_t(kFormScanTicks)) {
        const sim::Unit& u = world.units()[id];
        if (!u.alive) {
            state_.given.erase(id);
            state_.told.erase(id);
            state_.depots.erase(id);
            state_.home.erase(id);
            continue;
        }
        if (u.orders.empty()) state_.told.erase(id);
        if (state_.given.count(id)) state_.home.erase(id);
        if (state_.given.count(id) || state_.told.count(id) || !ours(u)) continue;
        if (u.hidden || u.loaded || u.constructing || u.script_paused || world.is_morphing(id) || world.is_burrowing(id) || world.uncommandable(u)) continue;
        if (u.attributes & sim::kAttrStructure) change_depot(world, cat, id);
        else change_form(world, cat, id, change);
    }
}

}
