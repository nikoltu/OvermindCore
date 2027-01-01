#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <string>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

namespace {

std::string lowered(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}

}

bool OrderRefusals::off() {
    static const bool old = std::getenv("OMC_SCRIPT_REFUSAL_LOG_OLD") != nullptr;
    return old;
}

void OrderRefusals::put(const char* head, const std::string& line) {
    if (lines_.size() < 1000 && lines_.insert(line).second) std::fprintf(stderr, "[mission] %s: %s\n", head, line.c_str());
}

static bool passes(const std::string& why) {
    static const char* const kPassing[] = {"cooldown", "energy", "energy or cooldown", "life", "charges", "too near", "the target is dead", "the target cannot be aimed at",
                                           "the target is in the wrong plane", "the target filter", "relation of the target or a condition on it",
                                           "range, relation of the target or a condition on it"};
    return std::find(std::begin(kPassing), std::end(kPassing), why) != std::end(kPassing);
}

void OrderRefusals::note(const Asked& a) {
    if (off()) return;
    std::string why;
    if (!a.unit) why = "no such unit";
    else if (!a.unit->alive) why = "the unit is dead";
    else if (a.at_unit && !a.target) why = "no such target";
    else if (a.at_unit && !a.target->alive) why = "the target is dead";
    else if (a.autocast) why = "the ability has no autocast";
    else if (!a.carried) why = "the unit does not carry the ability";
    else if (sim::World::ability_off(*a.unit, app::behavior_id_hash(a.ability))) why = "the ability is switched off on this unit";
    else if (reason_) why = reason_(a);
    if (why.empty()) why = "not known";
    if (a.thought && passes(why)) return;
    std::string line = a.unit ? a.unit->catalog_id + " of player " + std::to_string(a.player) : std::string("nobody");
    line += ": " + (a.ability.empty() ? std::string("smart") : a.ability) + "," + std::to_string(a.command);
    line += a.at_unit ? " at unit" : a.at_point ? " at point" : " at no target";
    if (a.target) line += " " + a.target->catalog_id;
    put("order refused", line + ": " + why);
}

void OrderRefusals::note_far_center(const sim::NavGrid& nav, const sim::Unit& center, double range) {
    if (off() || !nav.configured() || range <= 0) return;
    const sim::Fixed r = sim::Fixed::from_double(range);
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    nav.to_cell(center.x - r, center.y - r, x0, y0);
    nav.to_cell(center.x + r, center.y + r, x1, y1);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            if (!nav.in_bounds(x, y) || nav.is_blocked_cell(x, y)) continue;
            sim::Fixed cx, cy;
            nav.cell_center(x, y, cx, cy);
            const sim::Fixed dx = cx - center.x, dy = cy - center.y;
            if (dx * dx + dy * dy <= r * r) return;
        }
    put("no ground unit can come so near", center.catalog_id + " range " + std::to_string(range));
}

bool relative_point_old(const script::Vm& vm) {
    static const bool old = std::getenv("OMC_RELATIVE_POINT_OLD") != nullptr;
    return old || vm.first_run_version();
}

bool MissionScript::issue_unit_order(std::int64_t handle, const OrderObj& order, int queue, bool lone) {
    OrderObj asked = order;
    if (asked.kind == 3 && !relative_point_old(rt_.vm())) asked.kind = 1;
    if (const sim::Unit* t = unit(asked.target); asked.targets.size() > 1 && !(t && t->alive))
        for (std::int64_t h : asked.targets)
            if (const sim::Unit* u = unit(h); u && u->alive) {
                asked.target = h;
                break;
            }
    if (carry_out_order(handle, asked, queue, lone)) {
        if (asked.autocast < 0) natives_.computer_forms.script_ordered(cat_, std::uint32_t(handle - 1), asked.ability);
        return true;
    }
    if (OrderRefusals::off()) return false;
    OrderRefusals::Asked a;
    a.unit = unit(handle);
    a.target = asked.kind == 2 ? unit(asked.target) : nullptr;
    a.ability = asked.ability;
    a.command = int(asked.cmd);
    a.at_unit = asked.kind == 2;
    a.at_point = asked.kind == 1 || asked.kind == 3;
    a.autocast = asked.autocast >= 0;
    a.thought = natives_.thinking.in_thought();
    a.x = asked.x;
    a.y = asked.y;
    if (const sim::Unit* u = a.unit) {
        a.player = script_player(u->player);
        if (!asked.ability.empty() && cat_ && cat_->find("CUnit", u->catalog_id)) a.carried = carries_ability(*u, lowered(asked.ability));
        if (asked.kind == 3) {
            a.x += u->x.to_double();
            a.y += u->y.to_double();
        }
    }
    order_refusals_.note(a);
    return false;
}

void take_ground(const sim::World& world, sim::Unit& u) {
    static const bool spot_old = std::getenv("OMC_SCRIPT_CREATE_SPOT_OLD") != nullptr;
    static const bool spread_old = std::getenv("OMC_SCRIPT_CREATE_SPREAD_OLD") != nullptr;
    if (u.flying || u.glides || u.burrowed || u.speed.raw() <= 0) return;
    if ((u.attributes & sim::kAttrStructure) != 0) return;
    const sim::NavGrid& nav = world.nav();
    int cx = 0, cy = 0;
    if (nav.configured()) nav.to_cell(u.x, u.y, cx, cy);
    if (!spot_old && nav.configured() && nav.in_bounds(cx, cy) && nav.is_blocked_cell(cx, cy))
        world.nearest_open_spot(u.x, u.y, u.inner_radius.raw() > 0 ? u.inner_radius : u.radius);
    if (spread_old) return;
    u.arrived = true;
    u.arrive_x = u.x;
    u.arrive_y = u.y;
}

}
