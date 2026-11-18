#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

namespace omc::sim {

namespace {

bool cmp_fixed(std::uint8_t cmp, Fixed a, Fixed b) {
    switch (cmp) {
        case 1: return a.raw() != b.raw();
        case 2: return a < b;
        case 3: return a <= b;
        case 4: return a > b;
        case 5: return a >= b;
        default: return a.raw() == b.raw();
    }
}

}

bool World::revealed_by_behavior(int32_t player, const Unit& target) const {
    if (player < 0) return false;
    for (const BehaviorInstance& b : target.behaviors) {
        if (!b.reveal || b.disabled) continue;
        if (!b.permanent && b.timer.raw() <= 0) continue;
        int32_t owner = b.fx_origin;
        if (owner < 0 && b.caster < units_.size()) owner = units_[b.caster].player;
        if (owner >= 0 && are_allied(owner, player)) return true;
    }
    return false;
}

void World::follow_scans() {
    std::vector<ScanSweep::Scan>& all = scan_sweep_.all();
    for (std::size_t i = 0; i < all.size();) {
        ScanSweep::Scan& s = all[i];
        if (s.follow != kNoTarget) {
            if (s.follow >= units_.size() || !units_[s.follow].alive) {
                all.erase(all.begin() + long(i));
                continue;
            }
            s.x = units_[s.follow].x;
            s.y = units_[s.follow].y;
        }
        ++i;
    }
}

bool World::point_visible_to(int32_t player, Fixed x, Fixed y) const {
    if (player < 0) return true;
    if (scan_reveals(player, x, y, false)) return true;
    for (const Unit& a : units_) {
        if (!a.alive || a.sight.raw() <= 0) continue;
        const bool by_team = are_allied(a.player, player);
        const bool by_grant = a.vision_player >= 0 && are_allied(a.vision_player, player);
        if (!by_team && !by_grant) continue;
        const Fixed dx = x - a.x, dy = y - a.y;
        if (dx * dx + dy * dy > a.sight * a.sight) continue;
        if (placement_.configured()) {
            const bool sees_over = a.flying || a.vision_height.raw() >= Fixed::from_int(15).raw();
            const std::uint8_t viewer_level = sees_over ? std::uint8_t(0xFF) : placement_.level_at(a.x, a.y);
            int tx = 0, ty = 0;
            placement_.to_cell(x, y, tx, ty);
            if (!placement_.vision_reaches(viewer_level, tx, ty)) continue;
        }
        return true;
    }
    return false;
}

int World::cliff_level_at(Fixed x, Fixed y) const {
    if (placement_.configured()) return int(placement_.level_at(x, y));
    if (!nav_.configured() || !nav_.has_levels()) return -1;
    int cx = 0, cy = 0;
    nav_.to_cell(x, y, cx, cy);
    return int(nav_.level_cell(cx, cy));
}

bool World::validator_passes_ext(const std::vector<ValidatorOp>& ops, const ValidatorOp& v, const EffectContext& ctx,
                                 bool no_unit_passes) const {
    auto source_point = [&](Fixed& x, Fixed& y) {
        if (ctx.source < units_.size()) {
            x = units_[ctx.source].x;
            y = units_[ctx.source].y;
        } else {
            x = ctx.sx;
            y = ctx.sy;
        }
    };
    auto target_point = [&](Fixed& x, Fixed& y) {
        if (!ctx.has_cast_point && ctx.target < units_.size()) {
            x = units_[ctx.target].x;
            y = units_[ctx.target].y;
        } else {
            x = ctx.tx;
            y = ctx.ty;
        }
    };
    auto where = [&](std::uint8_t which, Fixed& x, Fixed& y) {
        if (which == 1) source_point(x, y);
        else target_point(x, y);
    };
    auto caster_player = [&]() -> int32_t {
        if (ctx.origin >= 0) return ctx.origin;
        return ctx.source < units_.size() ? units_[ctx.source].player : -1;
    };
    auto cliff_level = [&](Fixed x, Fixed y) -> int { return cliff_level_at(x, y); };

    switch (v.kind) {
        case ValidatorOp::CliffLevel: {
            static const bool kFlatOld = std::getenv("OMC_CLIFF_FLAT_OLD") != nullptr;
            const bool levels = placement_.configured() || (nav_.configured() && nav_.has_levels());
            if (!levels && kFlatOld) return true;
            Fixed ax, ay;
            where(v.loc_which, ax, ay);
            const int a = levels ? cliff_level(ax, ay) : 0;
            int b = v.value.floor();
            if (v.other_which != 0xFF) {
                Fixed bx, by;
                where(v.other_which, bx, by);
                b = levels ? cliff_level(bx, by) : 0;
            }
            return cmp_fixed(v.cmp, Fixed::from_int(a), Fixed::from_int(b));
        }
        case ValidatorOp::LocVision: {
            Fixed x, y;
            where(v.loc_which, x, y);
            int32_t viewer = caster_player();
            if (v.player_target) viewer = ctx.target < units_.size() ? units_[ctx.target].player : -1;
            return point_visible_to(viewer, x, y) == v.find;
        }
        case ValidatorOp::LocPlacement: {
            Fixed x, y;
            where(v.loc_which, x, y);
            if (!nav_.configured()) return true;
            int cx = 0, cy = 0;
            nav_.to_cell(x, y, cx, cy);
            if (v.want_fly) return nav_.in_bounds(cx, cy);
            if (!nav_.is_blocked(x, y)) return true;
            const Fixed step = nav_.cell_size();
            if (step.raw() <= 0 || v.range.raw() <= 0) return false;
            const int reach = (v.range / step).floor();
            const Fixed r2 = v.range * v.range;
            for (int dy = -reach; dy <= reach; ++dy)
                for (int dx = -reach; dx <= reach; ++dx) {
                    const Fixed ox = step * Fixed::from_int(dx), oy = step * Fixed::from_int(dy);
                    if (ox * ox + oy * oy > r2) continue;
                    if (!nav_.in_bounds(cx + dx, cy + dy)) continue;
                    if (!nav_.is_blocked(x + ox, y + oy)) return true;
                }
            return false;
        }
        case ValidatorOp::LocType: {
            const bool on_unit = !ctx.has_cast_point && ctx.target < units_.size();
            const std::uint16_t k = on_unit ? v.unit_kid : v.point_kid;
            if (k == 0xFFFF) return true;
            return validator_passes(ops, k, ctx, no_unit_passes);
        }
        case ValidatorOp::LocPower: {
            Fixed x, y;
            where(v.loc_which, x, y);
            const int32_t player = caster_player();
            int level = 0;
            for (const Unit& s : units_)
                if (field_covers(s, x, y, player)) {
                    const int l = field_level(s);
                    if (l > level) level = l;
                }
            return cmp_fixed(v.cmp, Fixed::from_int(level), v.value);
        }
        default: break;
    }

    std::uint32_t who = v.on_source && ctx.holder < units_.size() ? ctx.holder : v.on_caster ? ctx.source : ctx.target;
    if (who >= units_.size()) return no_unit_passes;
    const Unit& u = units_[who];
    switch (v.kind) {
        case ValidatorOp::BehaviorState: {
            bool has = false;
            if (v.field == 1) has = untargetable(u);
            return has == v.find;
        }
        case ValidatorOp::Speed: return cmp_fixed(v.cmp, u.prev_moved * Fixed::from_int(kTicksPerSecond), v.value);
        case ValidatorOp::OrderTargetRange: {
            for (const Order& o : u.orders) {
                bool match = false;
                if (v.order_mask != 0) match = (v.order_mask & std::uint16_t(1u << int(o.type))) != 0;
                else match = o.ability < abilities_.size() && abilities_[o.ability].abil_tag == v.abil_tag;
                if (!match) continue;
                Fixed d;
                if (o.target < units_.size()) {
                    const Unit& t = units_[o.target];
                    const Fixed dx = t.x - u.x, dy = t.y - u.y;
                    d = isqrt(dx * dx + dy * dy) - u.radius - t.radius;
                } else {
                    const Fixed dx = o.tx - u.x, dy = o.ty - u.y;
                    d = isqrt(dx * dx + dy * dy);
                }
                if (d.raw() < 0) d = Fixed();
                return cmp_fixed(v.cmp, d, v.value);
            }
            return false;
        }
        case ValidatorOp::WeaponFiring: {
            const bool firing = u.windup_timer.raw() > 0 || u.backswing_timer.raw() > 0;
            return firing == v.find;
        }
        case ValidatorOp::UnitTracked: {
            const std::uint32_t tracked = v.on_caster ? ctx.target : ctx.source;
            bool found = false;
            for (const auto& e : u.tracked_units)
                if (e.first == v.behavior && e.second == tracked) found = true;
            return found == v.find;
        }
        case ValidatorOp::InWeaponRange: {
            const std::uint32_t other = v.on_caster ? ctx.target : ctx.source;
            Fixed range = u.wpn_range;
            if (u.wpn2_range > range) range = u.wpn2_range;
            if (other >= units_.size()) {
                if (!(ctx.virtual_unit && v.on_caster)) return no_unit_passes;
                const Fixed dx = ctx.tx - u.x, dy = ctx.ty - u.y;
                const Fixed reach = range + u.radius;
                return dx * dx + dy * dy <= reach * reach;
            }
            const Unit& t = units_[other];
            const Fixed dx = t.x - u.x, dy = t.y - u.y;
            const Fixed reach = range + u.radius + t.radius;
            return dx * dx + dy * dy <= reach * reach;
        }
        case ValidatorOp::NoMarker:
            return ctx.marker == 0 || std::find(u.markers.begin(), u.markers.end(), ctx.marker) == u.markers.end();
        default: break;
    }
    return true;
}

void World::update_toggled_creep() {
    static const bool kCreepOld = std::getenv("OMC_OVERLORD_CREEP_OLD") != nullptr;
    if (kCreepOld) return;
    for (Unit& u : units_) {
        if (!u.alive || !u.has_toggle_creep) continue;
        if (!u.creep_gen_on) continue;
        EffectContext c;
        c.source = c.target = c.holder = u.id;
        c.origin = u.player;
        c.sx = c.tx = u.x;
        c.sy = c.ty = u.y;
        bool enabled = true;
        for (const std::uint16_t r : u.toggle_creep_roots)
            if (!validator_passes(u.toggle_creep_ops, r, c)) { enabled = false; break; }
        if (!enabled) {
            if (u.creep_source_idx >= 0) {
                creep_.kill_source(u.creep_source_idx);
                u.creep_source_idx = -1;
            }
            u.toggle_creep_wait = u.toggle_creep_delay;
            continue;
        }
        if (u.creep_source_idx >= 0) continue;
        if (u.toggle_creep_wait > 0) {
            --u.toggle_creep_wait;
            continue;
        }
        const int period = u.toggle_creep_period > 0 ? u.toggle_creep_period : 1;
        auto mit = creep_masks_.find(u.catalog_id);
        u.creep_source_idx = (mit != creep_masks_.end() && !mit->second.empty())
                                 ? creep_.add_source(u.x, u.y, u.toggle_creep_radius, period, mit->second)
                                 : creep_.add_source(u.x, u.y, u.toggle_creep_radius, period);
    }
}
}
