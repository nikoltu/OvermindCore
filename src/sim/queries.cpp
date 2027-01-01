#include "omc/sim/effect_shares.hpp"
#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/sim/weapon.hpp"

namespace omc::sim {

int World::alive_count(int player) const {
    int n = 0;
    for (const Unit& u : units_)
        if (u.alive && u.player == player) ++n;
    return n;
}

int World::defeat_holders(int player) const {
    int n = 0;
    for (const Unit& u : units_)
        if (u.alive && u.player == player && (!rules_.defeat_rule_authored || u.prevent_defeat)) ++n;
    return n;
}

int World::winner() const {
    int found = -1;
    for (const Unit& u : units_) {
        if (!u.alive || u.player < 0) continue;
        if (rules_.defeat_rule_authored && !u.prevent_defeat) continue;
        if (found == -1)
            found = u.player;
        else if (found != u.player)
            return -1;
    }
    return found;
}

int32_t World::winning_team() const {
    bool found = false;
    int32_t key = -1;
    for (const Unit& u : units_) {
        if (!u.alive || u.player < 0) continue;
        if (rules_.defeat_rule_authored && !u.prevent_defeat) continue;
        if (player(u.player).defeated) continue;
        const int32_t k = alliance_key(u.player);
        if (!found) {
            found = true;
            key = k;
        } else if (k != key) {
            return -1;
        }
    }
    return found ? key : -1;
}

bool World::visible_to(int32_t player, const Unit& target, const Unit* first) const {
    auto sees = [&](const Unit& a) {
        const Fixed sight = unit_sight(a, a.sight);
        if (!a.alive || sight.raw() <= 0 || aboard_unseeing(a)) return false;
        const bool by_team = are_allied(a.player, player);
        const bool by_grant = a.vision_player >= 0 && are_allied(a.vision_player, player);
        if (!by_team && !by_grant) return false;
        const Fixed dx = target.x - a.x, dy = target.y - a.y;
        if (dx * dx + dy * dy > sq(sight)) return false;
        if (placement_.configured()) {
            const bool sees_over = a.flying || a.vision_height.raw() >= Fixed::from_int(15).raw();
            const std::uint8_t viewer_level =
                sees_over ? std::uint8_t(0xFF) : placement_.level_at(a.x, a.y);
            int tx = 0, ty = 0;
            placement_.to_cell(target.x, target.y, tx, ty);
            if (!placement_.vision_reaches(viewer_level, tx, ty)) return false;
        }
        return true;
    };
    if (first && first->sight.raw() > 0 && (!grid_live_ || grid_.contains(first->id))) {
        const Fixed near = first->sight, dx = target.x - first->x, dy = target.y - first->y;
        if (dx <= near && -dx <= near && dy <= near && -dy <= near && sees(*first)) return true;
    }
    if (script_revealed(player, target.x, target.y)) return true;
    if (target.reveal_timer.raw() > 0 && target.reveal_to >= 0 && are_allied(target.reveal_to, player)) return true;
    if (revealed_by_behavior(player, target)) return true;
    if (scan_reveals(player, target.x, target.y, false)) return true;
    if (grid_live_) {
        if (grid_audit_) grid_audit();
        const Fixed half = grid_max_sight_ + Fixed::from_int(1);
        return grid_.any_in(target.x - half, target.y - half, target.x + half, target.y + half,
                            [&](uint32_t id) { return sees(units_[id]); });
    }
    for (const Unit& a : units_)
        if (sees(a)) return true;
    return false;
}

Player& World::player(int32_t p) {
    if (p < 0) {
        static const bool kOld = std::getenv("OMC_NEUTRAL_BANK_OLD") != nullptr;
        if (!kOld) {
            no_bank_ = Player{};
            no_bank_.minerals = no_bank_.gas = 0;
            return no_bank_;
        }
        p = 0;
    }
    while (int32_t(players_.size()) <= p) players_.push_back(Player{});
    return players_[p];
}

const Player& World::player(int32_t p) const {
    static const Player kDefault{};
    if (p < 0 || p >= int32_t(players_.size())) return kDefault;
    return players_[p];
}

static bool repair_as_cast_old() {
    static const bool old = std::getenv("OMC_REPAIR_ORDER_OLD") != nullptr;
    return old;
}

Order World::smart_order(uint32_t actor, uint32_t target, Fixed tx, Fixed ty) const {
    if (target < units_.size() && units_[target].alive) {
        const Unit& t = units_[target];
        if (t.resource_left > 0) {
            if (actor < units_.size() && units_[actor].is_worker) {
                Order o;
                o.type = OrderType::Gather;
                o.target = target;
                return o;
            }
            Order o;
            o.type = OrderType::Move;
            o.tx = t.x;
            o.ty = t.y;
            return o;
        }
        const int32_t ap = actor < units_.size() ? units_[actor].player : 0;
        static const bool kUntouchableOld = std::getenv("OMC_SMART_UNTOUCHABLE_OLD") != nullptr;
        const bool untouchable = !kUntouchableOld && (is_invulnerable(t) || (stance_any_ && stance(ap, t.player) == Stance::Passive));
        if (!are_allied(t.player, ap) && !untouchable) {
            Order o;
            o.type = OrderType::Attack;
            o.target = target;
            return o;
        }
        static const bool kCarrierOld = std::getenv("OMC_CARRIER_BOARDS_OLD") != nullptr;
        if (rules_.smart_board && !t.constructing && can_board(target, actor) &&
            (units_[actor].cargo_space <= 0 || (!kCarrierOld && !units_[actor].flying && cargo_used(actor) == 0))) {
            Order o;
            o.type = OrderType::Load;
            o.target = target;
            return o;
        }
        if (actor < units_.size() && units_[actor].is_worker && t.repair_time.raw() > 0 &&
            (!t.constructing || repair_as_cast_old()) && (t.attributes & kAttrMechanical) && t.hp < t.hp_max) {
            Order o;
            o.type = OrderType::Repair;
            o.target = target;
            return o;
        }
        Order o;
        o.type = OrderType::Move;
        o.tx = t.x;
        o.ty = t.y;
        if (t.lowered && rules_.smart_lowered_open) {
            if (footprint_gap(t, tx, ty).raw() == 0) {
                o.tx = tx;
                o.ty = ty;
            }
            return o;
        }
        if (rules_.smart_structure_contact && t.speed.raw() == 0 && !t.footprint_offsets.empty() && target != actor) {
            o.target = target;
            o.contact = true;
        }
        return o;
    }
    Order o;
    o.type = OrderType::Move;
    o.tx = tx;
    o.ty = ty;
    return o;
}

bool World::min_range_by_footprint(const Unit& t) const {
    return !t.flying && (t.attributes & kAttrStructure) && !t.footprint_offsets.empty() && nav_.configured();
}

bool World::attack_too_close(const Unit& u, const Unit& t) const {
    const uint32_t plane_bit = t.flying ? 2u : 1u;
    const bool w1 = u.wpn_damage.raw() > 0 && (u.wpn_target_filter & plane_bit) != 0;
    const bool w2 = u.wpn2_damage.raw() > 0 && (u.wpn2_target_filter & plane_bit) != 0;
    const Fixed w_min = (w2 && (!w1 || u.wpn2_range > u.wpn_range)) ? u.wpn2_min_range : (w1 ? u.wpn_min_range : Fixed());
    if (w_min.raw() <= 0 || (u.speed.raw() > 0 && !u.burrowed)) return false;
    if (min_range_by_footprint(t)) return footprint_gap(t, u.x, u.y) < w_min + u.radius;
    const Fixed reach = w_min + u.radius + t.radius;
    return dist2(u, t) < reach * reach;
}

Fixed World::footprint_gap(const Unit& t, Fixed x, Fixed y) const {
    if (t.footprint_offsets.empty() || !nav_.configured()) {
        const Fixed ex = x - t.x, ey = y - t.y;
        const Fixed d = isqrt(ex * ex + ey * ey) - t.radius;
        return d.raw() > 0 ? d : Fixed();
    }
    int ocx = 0, ocy = 0;
    nav_.to_cell(t.x, t.y, ocx, ocy);
    const Fixed half = nav_.cell_size() / Fixed::from_int(2);
    bool first = true;
    Fixed best2;
    for (const auto& [ox, oy] : t.footprint_offsets) {
        Fixed cx, cy;
        nav_.cell_center(ocx + int(ox), ocy + int(oy), cx, cy);
        Fixed ex = x - cx, ey = y - cy;
        if (ex.raw() < 0) ex = Fixed() - ex;
        if (ey.raw() < 0) ey = Fixed() - ey;
        ex = ex > half ? ex - half : Fixed();
        ey = ey > half ? ey - half : Fixed();
        const Fixed d2 = ex * ex + ey * ey;
        if (first || d2 < best2) { best2 = d2; first = false; }
    }
    return isqrt(best2);
}

bool touches_body(const NavGrid& grid, const Unit& u, const Unit& t) {
    if (!grid.configured()) return false;
    const Fixed half = Fixed::from_raw(grid.cell_size().raw() / 2);
    const Fixed touch = u.radius + Fixed::from_ratio(1, 8);
    const auto outside = [&](Fixed at, Fixed low, Fixed high) { return at < low ? low - at : at > high ? at - high : Fixed(); };
    const auto touched = [&](Fixed x0, Fixed y0, Fixed x1, Fixed y1) {
        const Fixed ex = outside(u.x, x0 - half, x1 + half), ey = outside(u.y, y0 - half, y1 + half);
        return ex * ex + ey * ey <= touch * touch;
    };
    if (t.footprint_offsets.empty()) {
        if (t.radius.raw() <= 0) return false;
        int cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;
        grid.to_cell(t.x - t.radius, t.y - t.radius, cx0, cy0);
        grid.to_cell(t.x + t.radius, t.y + t.radius, cx1, cy1);
        Fixed x0, y0, x1, y1;
        grid.cell_center(cx0, cy0, x0, y0);
        grid.cell_center(cx1, cy1, x1, y1);
        return touched(x0, y0, x1, y1);
    }
    int ocx = 0, ocy = 0;
    grid.to_cell(t.x, t.y, ocx, ocy);
    for (const auto& [ox, oy] : t.footprint_offsets) {
        Fixed cx, cy;
        grid.cell_center(ocx + int(ox), ocy + int(oy), cx, cy);
        if (touched(cx, cy, cx, cy)) return true;
    }
    return false;
}

bool within_reach(const NavGrid& grid, const Unit& u, const Unit& t, Fixed reach) {
    static const bool kCirclesOnly = std::getenv("OMC_TOUCH_REACH_OLD") != nullptr;
    if (const Fixed dx = t.x - u.x, dy = t.y - u.y; dx * dx + dy * dy <= reach * reach) return true;
    return !kCirclesOnly && !u.flying && !t.flying && t.speed.raw() == 0 && ((t.attributes & kAttrStructure) != 0 || t.resource_left > 0 || t.is_gas) && touches_body(grid, u, t);
}

Fixed World::supply_used(int32_t p) const {
    Fixed s;
    for (const Unit& u : units_)
        if (u.alive && u.player == p) s = s + u.supply_counted();
    return s + supply_reserved(p);
}

Fixed World::supply_reserved(int32_t p) const {
    Fixed s;
    if (rules_.reserve_supply)
        for (const Pending& pd : production_.pending)
            if (pd.proto.player == p)
                s = s + pd.proto.supply_uses * Fixed::from_int(pd.count > 0 ? pd.count : 1);
    return s;
}

Fixed World::supply_max(int32_t p) const {
    Fixed s;
    for (const Unit& u : units_)
        if (u.alive && u.player == p && !u.constructing) s = s + u.supply_provides;
    const Fixed cap = supply_ceiling(p);
    return s > cap ? cap : s;
}

bool World::turret_aim_pending(std::uint32_t unit) const {
    for (const TurretAim& a : combat_.turret_aims)
        if (a.unit == unit && !a.done && a.complete != kNoEffect) return true;
    return false;
}

std::uint64_t World::log_presentation(std::uint32_t tag, bool stop, std::uint64_t instance, std::uint32_t source,
                                      std::uint32_t target, Fixed sx, Fixed sy, Fixed tx, Fixed ty, std::int32_t player) {
    PresentationEvent e;
    e.seq = ++events_.presentation_seq;
    e.instance = instance ? instance : e.seq;
    e.fx_tag = tag;
    e.stop = stop;
    e.source = source;
    e.target = target;
    e.src_x = sx;
    e.src_y = sy;
    e.tx = tx;
    e.ty = ty;
    e.player = player;
    if (events_.presentation_events.size() >= kPresentationLogCap)
        events_.presentation_events.erase(events_.presentation_events.begin(),
                                   events_.presentation_events.begin() + long(kPresentationLogCap / 4));
    events_.presentation_events.push_back(e);
    return e.seq;
}

std::uint64_t World::log_effect_edge(std::uint32_t tag, bool stop, std::uint64_t instance, const EffectContext& ctx) {
    const bool has_src = ctx.source < units_.size();
    return log_presentation(tag, stop, instance, ctx.source, ctx.target, has_src ? units_[ctx.source].x : ctx.sx,
                            has_src ? units_[ctx.source].y : ctx.sy, ctx.tx, ctx.ty, ctx.origin);
}

void World::log_cast_start(const Unit& u, const AbilityDef& ab, const EffectContext& ctx) {
    static const bool kOld = std::getenv("OMC_ABIL_CAST_EDGE_OLD") != nullptr;
    if (kOld || !events_.presentation_log || ab.abil_tag == 0) return;
    log_presentation(ab.abil_tag, false, 0, u.id, ctx.target, u.x, u.y, ctx.tx, ctx.ty, u.player);
    events_.presentation_events.back().abil = true;
}

bool World::missile_flying(std::uint32_t id) const {
    for (const PendingEffect& p : combat_.pending_effects)
        if (p.id == id) return true;
    return false;
}

int World::queued_count(uint32_t producer) const {
    int n = 0;
    for (const Pending& pd : production_.pending)
        if (pd.producer == producer) ++n;
    return n + hangar_queued(producer);
}

bool World::is_channelling(uint32_t id) const {
    for (const PersistentInstance& p : effect_state_.persistents)
        if (p.source == id && !p.weapon_hold && channel_runs(p)) return true;
    return false;
}

void World::set_tech_requirement(std::string unit_id, std::vector<std::string> prereqs) {
    rules_.tech_reqs[std::move(unit_id)] = std::move(prereqs);
}

bool World::tech_requirements_met(int32_t player, const std::string& unit_id) const {
    auto it = rules_.tech_reqs.find(unit_id);
    if (it == rules_.tech_reqs.end()) return true;
    for (const std::string& need : it->second) {
        bool have = false;
        for (const Unit& u : units_)
            if (u.alive && !u.constructing && u.player == player && u.catalog_id == need) { have = true; break; }
        if (!have) return false;
    }
    return true;
}

bool World::repair_target_ok(uint32_t worker, uint32_t target) const {
    if (worker >= units_.size() || target >= units_.size() || worker == target) return false;
    const Unit& w = units_[worker];
    const Unit& t = units_[target];
    return t.alive && w.is_worker && t.repair_time.raw() > 0 && (t.attributes & kAttrMechanical) && t.hp < t.hp_max &&
           (!t.constructing || repair_as_cast_old()) && are_allied(t.player, w.player);
}

bool World::is_healing(std::uint32_t caster) const {
    for (const HealerInstance& h : effect_state_.healers)
        if (h.caster == caster) return true;
    return false;
}

const std::vector<std::string>& World::researched(int32_t player) const {
    static const std::vector<std::string> kNone;
    auto it = production_.researched.find(player);
    return it == production_.researched.end() ? kNone : it->second;
}

bool World::has_upgrade(int32_t player, const std::string& id) const {
    const std::vector<std::string>& v = researched(player);
    return std::find(v.begin(), v.end(), id) != v.end();
}

bool World::research_pending(int32_t player, const std::string& id) const {
    for (const PendingResearch& p : production_.research_pending)
        if (p.player == player && p.id == id) return true;
    return false;
}

std::vector<World::ShotView> World::shots_in_flight() const {
    std::vector<ShotView> out;
    out.reserve(combat_.pending_hits.size());
    for (const PendingHit& p : combat_.pending_hits) {
        ShotView v;
        v.attacker = p.attacker;
        v.target = p.target;
        v.x = p.px;
        v.y = p.py;
        v.slot = p.slot;
        v.launch_x = p.launch_x;
        v.launch_y = p.launch_y;
        v.speed = p.speed;
        {
            const Fixed fx = p.px - p.launch_x, fy = p.py - p.launch_y;
            const Fixed flown = isqrt(fx * fx + fy * fy);
            Fixed remaining;
            if (p.target < units_.size()) {
                const Fixed rx = units_[p.target].x - p.px, ry = units_[p.target].y - p.py;
                remaining = isqrt(rx * rx + ry * ry);
            }
            const Fixed total = flown + remaining;
            v.progress = total.raw() > 0 ? flown / total : Fixed::from_int(1);
        }
        out.push_back(v);
    }
    return out;
}

}
