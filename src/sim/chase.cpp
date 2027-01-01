#include <algorithm>
#include <cstdlib>

#include "omc/sim/rule_access.hpp"
#include "omc/sim/world.hpp"

namespace omc::sim {

namespace {

constexpr int kStuckTicks = 2 * World::kTicksPerSecond;
constexpr int kShunTicks = 3 * World::kTicksPerSecond;

Fixed gap2(Fixed ax, Fixed ay, Fixed bx, Fixed by) { return (ax - bx) * (ax - bx) + (ay - by) * (ay - by); }

}

Fixed RuleAccess::fire_range(const World& w, const Unit& u, bool second) {
    Fixed range = (second ? u.wpn2_range : u.wpn_range) + w.weapon_range_bonus(u);
    if (!(second ? u.wpn2_melee : u.wpn_melee)) range = range + w.ranged_range_bonus(u);
    return range.raw() < 0 ? Fixed() : range;
}

Fixed RuleAccess::shot_reach(const World& w, const Unit& u, bool second) {
    static const bool kOld = std::getenv("OMC_SHOT_REACH_OLD") != nullptr;
    const Fixed base = second ? u.wpn2_range : u.wpn_range, slop = second ? u.wpn2_range_slop : u.wpn_range_slop;
    if (slop.raw() < 0 || base.raw() <= 0) return Fixed();
    return (kOld ? base : fire_range(w, u, second)) + slop;
}

bool RuleAccess::in_fire_range(const World& w, const Unit& u, const Unit& o) {
    const std::uint32_t plane = o.flying ? 2u : 1u;
    const bool first = !w.weapon_disabled(u, u.wpn_tag) && (u.wpn_damage.raw() > 0 || u.has_burrowed_wpn || w.hosts_interceptors(u.id)) && (u.wpn_target_filter & plane) != 0;
    const bool second = !w.weapon_disabled(u, u.wpn2_tag) && u.wpn2_damage.raw() > 0 && (u.wpn2_target_filter & plane) != 0;
    Fixed range = first ? fire_range(w, u, false) : Fixed();
    if (second) range = std::max(range, fire_range(w, u, true));
    const Fixed reach = range + u.radius + o.radius;
    return range.raw() > 0 && choice_in_reach(w, u, o, reach);
}

bool RuleAccess::choice_in_reach(const World& w, const Unit& u, const Unit& o, Fixed reach) {
    static const bool kCirclesOnly = std::getenv("OMC_TOUCH_CHOICE_OLD") != nullptr;
    return kCirclesOnly ? gap2(u.x, u.y, o.x, o.y) <= reach * reach : within_reach(w.nav_, u, o, reach);
}

bool RuleAccess::may_walk(const World& w, const Unit& u) {
    if (u.burrowed || World::behavior_rooted(u) || u.script_state(kScriptMoveSuppressed)) return false;
    if (!u.orders.empty() && u.orders.front().type == OrderType::HoldPosition) return false;
    return w.top_speed(u).raw() > 0;
}

bool RuleAccess::beyond_leash(const World& w, const Unit& u, const Unit& o) {
    const Fixed leash = w.rules_.leash_radius.raw() > 0 ? w.rules_.leash_radius : u.acquire_range;
    return gap2(o.x, o.y, u.guard_x, u.guard_y) > leash * leash;
}

bool RuleAccess::shunned(const World& w, const Unit& u, const Unit& o) {
    const Chase& c = u.chase;
    if (c.shunned != o.id || w.tick() >= c.until) return false;
    return !c.walled || gap2(o.x, o.y, c.seen_x, c.seen_y) <= Fixed::from_int(1);
}

void RuleAccess::note_chase(World& w, Unit& u, std::uint32_t picked) {
    Chase& c = u.chase;
    const auto shun = [&](const Unit& o, bool walled) {
        c.shunned = o.id;
        c.until = w.tick() + kShunTicks;
        c.walled = walled;
        c.seen_x = o.x;
        c.seen_y = o.y;
    };
    if (c.shunned < w.units_.size() && !shunned(w, u, w.units_[c.shunned])) c.shunned = kNoTarget;
    static const bool kReachedOld = std::getenv("OMC_REACHED_SHUNNED_OLD") != nullptr;
    if (!kReachedOld && picked != kNoTarget && picked == c.shunned && in_fire_range(w, u, w.units_[picked])) c.shunned = kNoTarget;
    const bool told = !u.orders.empty() && u.orders.front().type == OrderType::Attack;
    if (c.target != kNoTarget && c.target != picked && !told) {
        const Unit& o = w.units_[c.target];
        const Fixed scan = u.acquire_range + o.radius;
        const bool left = gap2(u.x, u.y, o.x, o.y) > scan * scan || w.hidden_from(u.player, o) || (w.rules_.leash && u.guarding && beyond_leash(w, u, o));
        if (o.alive && left) shun(o, false);
    }
    const bool walks = !told && picked < w.units_.size() && !u.fire_while_moving && !in_fire_range(w, u, w.units_[picked]) && may_walk(w, u);
    if (!walks) {
        c.target = kNoTarget;
        return;
    }
    const Fixed stride = w.top_speed(u) * Fixed::from_ratio(1, 4);
    if (c.target == picked && gap2(u.x, u.y, c.from_x, c.from_y) <= stride * stride) {
        if (w.tick() - c.since < kStuckTicks) return;
        shun(w.units_[picked], true);
    }
    c.target = picked;
    c.from_x = u.x;
    c.from_y = u.y;
    c.since = w.tick();
}

}
