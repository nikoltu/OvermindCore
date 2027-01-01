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

bool World::revealed_by_behavior(int32_t player, const Unit& target, bool by_detection) const {
    if (player < 0) return false;
    for (const BehaviorInstance& b : target.behaviors) {
        if (!(b.reveal || (by_detection && b.detected)) || b.disabled) continue;
        if (!b.permanent && b.timer.raw() <= 0) continue;
        int32_t owner = b.fx_origin;
        if (owner < 0 && b.caster < units_.size()) owner = units_[b.caster].player;
        if (owner >= 0 && are_allied(owner, player)) return true;
    }
    return false;
}

void World::follow_scans() {
    std::vector<ScanSweep::Scan>& all = map_.scan_sweep.all();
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
    static const bool kRevealedOld = std::getenv("OMC_REVEALED_POINT_OLD") != nullptr;
    if (player < 0) return true;
    if (!kRevealedOld && script_revealed(player, x, y)) return true;
    if (scan_reveals(player, x, y, false)) return true;
    for (const Unit& a : units_) {
        const Fixed sight = unit_sight(a, a.sight);
        if (!a.alive || sight.raw() <= 0 || aboard_unseeing(a)) continue;
        const bool by_team = are_allied(a.player, player);
        const bool by_grant = a.vision_player >= 0 && are_allied(a.vision_player, player);
        if (!by_team && !by_grant) continue;
        const Fixed dx = x - a.x, dy = y - a.y;
        if (dx * dx + dy * dy > sight * sight) continue;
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
            const bool firing = u.windup_timer.raw() > 0 || u.free_shot.timer.raw() > 0 || u.backswing_timer.raw() > 0;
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
            return ctx.marker == 0 || std::none_of(u.markers.begin(), u.markers.end(), [&](const Unit::Mark& m) { return m.cast == ctx.marker && (v.marker_link == 0 || m.link == v.marker_link) && (m.until == 0 || m.until > tick_); });
        default: break;
    }
    return true;
}

void World::update_toggled_creep() {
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

static bool compare_token(std::uint8_t cmp, Fixed a, Fixed b) {
    switch (cmp) {
        case 1: return a.raw() != b.raw();
        case 2: return a < b;
        case 3: return a <= b;
        case 4: return a > b;
        case 5: return a >= b;
        default: return a.raw() == b.raw();
    }
}

bool World::validator_passes(const std::vector<ValidatorOp>& ops, std::uint16_t i, const EffectContext& ctx,
                             bool no_unit_passes) const {
    if (i >= ops.size()) return true;
    const ValidatorOp& v = ops[i];
    bool r = true;
    if (v.kind == ValidatorOp::And) {
        for (const std::uint16_t k : v.kids)
            if (!validator_passes(ops, k, ctx, no_unit_passes)) { r = false; break; }
    } else if (v.kind == ValidatorOp::Or) {
        r = false;
        for (const std::uint16_t k : v.kids)
            if (validator_passes(ops, k, ctx, no_unit_passes)) { r = true; break; }
    } else if (v.kind == ValidatorOp::ConstFalse) {
        r = false;
    } else if (v.kind >= ValidatorOp::BehaviorState) {
        r = validator_passes_ext(ops, v, ctx, no_unit_passes);
    } else if (v.kind == ValidatorOp::Pathable) {
        const Fixed px = ctx.has_cast_point || ctx.target >= units_.size() ? ctx.tx : units_[ctx.target].x;
        const Fixed py = ctx.has_cast_point || ctx.target >= units_.size() ? ctx.ty : units_[ctx.target].y;
        r = !nav_.configured() || !nav_.is_blocked(px, py);
    } else if (v.kind == ValidatorOp::EnumArea) {
        Fixed px = ctx.tx, py = ctx.ty;
        if (v.loc_source) {
            if (ctx.source < units_.size()) { px = units_[ctx.source].x; py = units_[ctx.source].y; }
            else { px = ctx.sx; py = ctx.sy; }
        } else if (!ctx.has_cast_point && ctx.target < units_.size()) {
            px = units_[ctx.target].x;
            py = units_[ctx.target].y;
        }
        const int32_t owner = ctx.origin >= 0 ? ctx.origin
                                              : (ctx.source < units_.size() ? units_[ctx.source].player : -1);
        std::int32_t n = 0;
        for (size_t k_u = 0, n_u = scan_count(); k_u < n_u; ++k_u) {
            const Unit& u = units_[scan_id(k_u)];
            if (!u.alive) continue;
            const Fixed reach = v.area_extend ? v.area_radius + u.radius : v.area_radius;
            const Fixed dx = u.x - px, dy = u.y - py;
            if (dx * dx + dy * dy > sq(reach)) continue;
            const std::uint8_t plane = u.flying ? 2 : 1;
            std::uint8_t rel = 8;
            if (u.id == ctx.source) rel = 1;
            else if (u.player == owner) rel = 2;
            else if (u.player < 0) rel = 16;
            else if (owner >= 0 && are_allied(u.player, owner)) rel = 4;
            if ((u.attributes & v.req_attr) != v.req_attr || (u.attributes & v.exc_attr) != 0) continue;
            if ((v.req_plane != 0 && (v.req_plane & plane) == 0) || (v.exc_plane & plane) != 0) continue;
            if ((v.exc_rel & rel) != 0) continue;
            if (v.exc_worker && u.is_worker) continue;
            if (v.exc_constructing && u.constructing) continue;
            if (!v.kids.empty()) {
                EffectContext c2 = ctx;
                c2.target = u.id;
                c2.has_cast_point = false;
                if (!validator_passes(ops, v.kids[0], c2, no_unit_passes)) continue;
            }
            ++n;
        }
        r = compare_token(v.area_cmp, Fixed::from_int(n), Fixed::from_int(v.area_count)) &&
            compare_token(v.cmp, Fixed::from_int(n), Fixed::from_int(v.count_value));
    } else {
        std::uint32_t who = v.on_source && ctx.holder < units_.size() ? ctx.holder : v.on_caster ? ctx.source : ctx.target;
        if (v.frame_tag != 0)
            for (const EffectFrame& fr : ctx.frames)
                if (fr.tag == v.frame_tag) who = fr.unit;
        if (who >= units_.size() && v.on_caster && v.frame_tag == 0 && ctx.missile != 0 && v.kind == ValidatorOp::Filters) {
            r = !v.exc_dead || missile_flying(ctx.missile);
            return v.negate ? !r : r;
        }
        if (who >= units_.size()) return no_unit_passes;
        const Unit& u = units_[who];
        switch (v.kind) {
            case ValidatorOp::OrderCount: {
                std::int32_t held = 0;
                for (const Order& o : u.orders)
                    if (o.ability < abilities_.size() && abilities_[o.ability].abil_tag == v.abil_tag) ++held;
                r = compare_token(v.cmp, Fixed::from_int(held), Fixed::from_int(v.count_value));
                break;
            }
            case ValidatorOp::Vital: r = vital_gate_passes(v.vital, u); break;
            case ValidatorOp::UnitType: {
                static const bool kSpineOld = std::getenv("OMC_LURKER_SPINE_OLD") != nullptr;
                r = u.catalog_id == v.unit_type ||
                    (!kSpineOld && u.burrowed && !u.burrow_catalog_id.empty() && u.burrow_catalog_id == v.unit_type);
                break;
            }
            case ValidatorOp::NoBehavior:
                if (v.conjoined) {
                    r = !(u.spawn_parent < units_.size() && units_[u.spawn_parent].alive);
                    break;
                }
                for (const BehaviorInstance& b : u.behaviors)
                    if (b.src == v.behavior) { r = false; break; }
                break;
            case ValidatorOp::BehaviorCount: {
                std::int32_t n = 0;
                if (v.conjoined) n = u.spawn_parent < units_.size() && units_[u.spawn_parent].alive ? 1 : 0;
                else
                    for (const BehaviorInstance& b : u.behaviors) n += b.src == v.behavior;
                r = compare_token(v.cmp, Fixed::from_int(n), Fixed::from_int(v.count_value));
                break;
            }
            case ValidatorOp::Compare: {
                Fixed have;
                static const bool kCargoDeathOld = std::getenv("OMC_CARGO_AT_DEATH_OLD") != nullptr;
                if (v.field == 0) have = Fixed::from_int(cargo_used(u.id) + (u.alive || kCargoDeathOld ? 0 : u.cargo_at_death));
                else if (v.field == 1) have = Fixed::from_int(u.resource_left);
                else if (v.field == 2) have = u.radius;
                else if (v.field == 4) have = u.flying ? Fixed::from_int(1) : Fixed();
                else if (v.field == 5) have = (u.wpn_damage.raw() > 0 || u.wpn2_damage.raw() > 0 || u.has_burrowed_wpn || hosts_interceptors(u.id)) ? Fixed::from_int(1) : Fixed();
                else if (v.field == 6) have = Fixed::from_int(u.race_code);
                else if (v.field == 7) {
                    if (const UnitCharge* c = unit_charge(v.abil_tag)) have = Fixed::from_int(c->spec.max - unit_charge_count(u.id, v.abil_tag));
                }
                else {
                    for (std::size_t s = 0; s < abilities_.size(); ++s)
                        if (abilities_[s].abil_tag == v.abil_tag) {
                            const Fixed left = ability_cooldown_left(u.id, int32_t(s));
                            if (left > have) have = left;
                        }
                }
                r = compare_token(v.cmp, have, v.value);
                break;
            }
            case ValidatorOp::Mover: r = (u.flying == v.want_fly) == v.find; break;
            case ValidatorOp::PlayerRequirement: {
                const int32_t who = v.player_target ? u.player
                                    : ctx.source < units_.size() ? units_[ctx.source].player
                                                                 : ctx.origin;
                const bool met = !rules_.requirement_gate || rules_.requirement_gate(who, v.requirement);
                r = met == v.find;
                break;
            }
            case ValidatorOp::OrderQueue: {
                bool held = false;
                if (v.order_mask == 0) {
                    held = u.orders.empty();
                } else {
                    for (const Order& o : u.orders)
                        if ((v.order_mask & std::uint16_t(1u << int(o.type))) &&
                            (v.order_target_which == 0 ||
                             o.target == (v.order_target_which == 1   ? ctx.source
                                          : v.order_target_which == 2 ? (ctx.holder < units_.size() ? ctx.holder : ctx.source)
                                                                      : ctx.target))) {
                            held = true;
                            break;
                        }
                }
                r = held == v.find;
                break;
            }
            case ValidatorOp::CompareRange: {
                const Fixed ax = v.loc_a_target ? (ctx.target < units_.size() ? units_[ctx.target].x : ctx.tx) : ctx.sx;
                const Fixed ay = v.loc_a_target ? (ctx.target < units_.size() ? units_[ctx.target].y : ctx.ty) : ctx.sy;
                const Fixed bx = v.loc_b_target ? ctx.tx : ctx.sx, by = v.loc_b_target ? ctx.ty : ctx.sy;
                const Fixed dx = ax - bx, dy = ay - by;
                r = compare_token(v.cmp, isqrt(dx * dx + dy * dy), v.range);
                break;
            }
            case ValidatorOp::Filters: {
                if (v.exc_dead && !u.alive) { r = false; break; }
                if (v.exc_constructing && u.constructing) { r = false; break; }
                if (v.exc_stunned && behavior_stunned(u)) { r = false; break; }
                if (v.exc_hidden && u.loaded) { r = false; break; }
                if (v.exc_warping && u.warp_forming && u.constructing) { r = false; break; }
                if (v.req_cloaked && !u.cloaked_effective()) { r = false; break; }
                if (v.req_buried && !u.burrowed) { r = false; break; }
                if (v.req_constructing && !u.constructing) { r = false; break; }
                if (v.req_visible) {
                    const int32_t viewer = ctx.origin >= 0 ? ctx.origin : (ctx.source < units_.size() ? units_[ctx.source].player : -1);
                    if (viewer >= 0 && u.cloaked_effective() && !detected_by(viewer, u)) { r = false; break; }
                }
                const std::uint8_t plane = u.flying ? 2 : 1;
                std::uint8_t rel = 8;
                if (u.id == ctx.source) rel = 1;
                else if (u.player == ctx.origin) rel = 2;
                else if (u.player < 0) rel = 16;
                else if (ctx.origin >= 0 && are_allied(u.player, ctx.origin)) rel = 4;
                r = (u.attributes & v.req_attr) == v.req_attr && (u.attributes & v.exc_attr) == 0 &&
                    (v.req_plane == 0 || (v.req_plane & plane) != 0) && (v.exc_plane & plane) == 0 &&
                    (v.exc_rel & rel) == 0 && !(v.exc_invulnerable && is_invulnerable(u));
                break;
            }
            default: break;
        }
    }
    return v.negate ? !r : r;
}

bool World::validators_pass(const std::vector<ValidatorOp>& ops, std::uint16_t root, std::uint32_t source, std::uint32_t target) const {
    EffectContext c;
    c.source = source;
    c.target = target;
    if (source < units_.size()) {
        c.origin = units_[source].player;
        c.sx = units_[source].x;
        c.sy = units_[source].y;
    }
    if (target < units_.size()) {
        c.tx = units_[target].x;
        c.ty = units_[target].y;
    }
    return validator_passes(ops, root, c);
}

bool World::script_revealed(int32_t player, Fixed x, Fixed y) const {
    if (map_.script_revealers.empty()) return false;
    const int cx = x.floor(), cy = y.floor();
    for (const ScriptRevealer& r : map_.script_revealers) {
        if (!r.enabled || r.removed || !are_allied(r.player, player)) continue;
        if (cx < 0 || cy < 0 || cx >= r.w || cy >= r.h) continue;
        if (r.cells[std::size_t(cy) * std::size_t(r.w) + std::size_t(cx)]) return true;
    }
    return false;
}

}
