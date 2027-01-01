#include "omc/sim/custom_resource.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/sim/effect_shares.hpp"
#include "omc/sim/fixed_math.hpp"
#include "omc/sim/transport.hpp"
#include "omc/sim/weapon.hpp"

namespace omc::sim {

struct World::FxStop {
    World* w = nullptr;
    std::uint32_t tag = 0;
    std::uint64_t start = 0;
    const EffectContext* c = nullptr;
    ~FxStop() {
        if (w) w->log_effect_edge(tag, true, start, *c);
    }
};

static std::uint8_t area_relation(const World& world, const EffectContext& ctx, const Unit& u) {
    static const bool kOld = std::getenv("OMC_AREA_ALLIANCE_OLD") != nullptr;
    if (u.id == ctx.source) return kAffilSelf;
    if (World::is_neutral(u.player)) return kAffilNeutral;
    if (u.player == ctx.origin) return kAffilPlayer;
    if (ctx.origin < 0) return kAffilEnemy;
    const int32_t team = world.team_of(ctx.origin);
    const bool ally = kOld ? team >= 0 && team == world.team_of(u.player) : world.are_allied(ctx.origin, u.player);
    return ally ? kAffilAlly : kAffilEnemy;
}

void World::effect_enum_area(const EffectNode& n, const EffectContext& ctx, int depth) {
    if (n.children.empty()) return;
    const EffectRef child = n.children[0];
    Fixed cx = ctx.tx, cy = ctx.ty;
    const Fixed rad = effect_field(ctx.origin, n.frame_tag, 0, 0, n.radius) + n.radius_bonus * Fixed::from_int(ctx.period_index);
    if (n.area_at_source) {
        if (ctx.source < units_.size()) { cx = units_[ctx.source].x; cy = units_[ctx.source].y; }
        else { cx = ctx.sx; cy = ctx.sy; }
    }
    const std::uint8_t affil = n.search_affiliation;
    const bool skip_structures = n.search_exclude_structure;
    std::vector<uint32_t> ids;
    static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    for (size_t k_u = 0, n_u = scan_count(); k_u < n_u; ++k_u) {
        const Unit& u = units_[scan_id(k_u)];
        if (!u.alive) continue;
        if (!kBlindOld && u.loaded) continue;
        if (skip_structures && (u.attributes & kAttrStructure)) continue;
        if (n.search_exclude_target && u.id == ctx.target) continue;
        if ((u.attributes & n.search_req_attr) != n.search_req_attr) continue;
        if (u.attributes & n.search_exc_attr) continue;
        if (n.search_req_plane | n.search_exc_plane) {
            const std::uint8_t plane = u.flying ? 2 : 1;
            if (n.search_req_plane && !(n.search_req_plane & plane)) continue;
            if (n.search_exc_plane & plane) continue;
        }
        const std::uint8_t rel = area_relation(*this, ctx, u);
        if (!(affil & rel)) continue;
        const Fixed dx = u.x - cx, dy = u.y - cy, reach = rad + u.radius;
        if (dx * dx + dy * dy <= sq(reach) && rocks_fit(n.search_visible, u) && search_sees(n.search_visible & 3u, ctx.origin, u)) ids.push_back(u.id);
    }
    for (const std::uint32_t tag : n.search_include_frames)
        for (const EffectFrame& fr : ctx.frames) {
            if (fr.tag != tag || fr.unit >= units_.size() || !units_[fr.unit].alive) continue;
            if (std::find(ids.begin(), ids.end(), fr.unit) != ids.end()) continue;
            const Unit& iu = units_[fr.unit];
            const Fixed dx = iu.x - cx, dy = iu.y - cy, reach = rad + iu.radius;
            if (dx * dx + dy * dy <= sq(reach)) ids.push_back(fr.unit);
        }
    static const bool kSortsOld = std::getenv("OMC_TARGET_SORTS_OLD") != nullptr;
    const bool sorts = !n.search_sorts.empty() && !kSortsOld;
    if (sorts && ids.size() > 1) {
        auto d2 = [&](uint32_t id) {
            const Fixed dx = units_[id].x - cx, dy = units_[id].y - cy;
            return dx * dx + dy * dy;
        };
        auto passes = [&](const EffectNode::SearchSort& k, uint32_t id) {
            EffectContext sc = ctx;
            sc.target = id;
            sc.has_cast_point = false;
            return validator_passes(n.sort_ops, k.root, sc, false);
        };
        std::stable_sort(ids.begin(), ids.end(), [&](uint32_t a, uint32_t b) {
            for (const EffectNode::SearchSort& k : n.search_sorts) {
                if (k.kind == 0) {
                    const bool pa = passes(k, a), pb = passes(k, b);
                    if (pa != pb) return pa;
                } else if (k.kind == 1) {
                    const int32_t qa = units_[a].target_priority, qb = units_[b].target_priority;
                    if (qa != qb) return k.descending ? qa > qb : qa < qb;
                } else {
                    const Fixed da = d2(a), db = d2(b);
                    if (!(da == db)) return k.descending ? db < da : da < db;
                }
            }
            return false;
        });
    }
    if (n.search_max_count > 0 && ids.size() > size_t(n.search_max_count)) {
        auto d2 = [&](uint32_t id) {
            const Fixed dx = units_[id].x - cx, dy = units_[id].y - cy;
            return dx * dx + dy * dy;
        };
        if (!sorts)
            std::stable_sort(ids.begin(), ids.end(), [&](uint32_t a, uint32_t b) { return d2(a) < d2(b); });
        ids.resize(size_t(n.search_max_count));
    }
    if (n.search_min_count > 0 && ids.size() < size_t(n.search_min_count)) return;
    int32_t ridx = 0;
    for (uint32_t id : ids) {
        EffectContext cc = ctx;
        cc.target = id;
        cc.recall_index = ridx++;
        execute_effect(child, cc, depth + 1);
    }
}

void World::effect_random_point_in_circle(const EffectNode& n, const EffectContext& ctx, int depth) {
    if (n.children.empty()) return;
    const uint32_t angle = rng_.below(4096), area = n.circle_edge ? 4096 : rng_.below(4096);
    Fixed ox, oy;
    if (fixed_math_old()) {
        const double r = n.circle_radius.to_double();
        const double ang = double(angle) / 4096.0 * 6.283185307179586;
        const double rho = n.circle_edge ? r : r * std::sqrt(double(area) / 4096.0);
        ox = Fixed::from_double(rho * std::cos(ang));
        oy = Fixed::from_double(rho * std::sin(ang));
    } else {
        circle_offset(n.circle_radius, angle, area, ox, oy);
    }
    EffectContext cc = ctx;
    cc.target = kNoTarget;
    cc.tx = ctx.tx + ox;
    cc.ty = ctx.ty + oy;
    execute_effect(n.children[0], cc, depth + 1);
}

void World::effect_issue_order(const EffectNode& n, const EffectContext& ctx, int depth) {
    const uint32_t who = n.issue_on_source && ctx.holder < units_.size() ? ctx.holder
                         : n.beh_on_caster                                ? ctx.source
                                                                          : ctx.target;
    if (who >= units_.size() || !units_[who].alive) return;
    if (!n.issue_autocast.empty()) {
        if (rules_.order_autocast) rules_.order_autocast(who, n.issue_autocast, n.issue_autocast_on);
        return;
    }
    if (!n.issue_morph.empty()) {
        static const bool kPreemptOld = std::getenv("OMC_MORPH_PREEMPT_OLD") != nullptr;
        if (rules_.order_morph && !rules_.order_morph(who, n.issue_morph)) ++order_morph_failures_;
        else if (!kPreemptOld && n.issue_preempt && units_[who].morph_proto >= 0) units_[who].morph_keep_orders = true;
        return;
    }
    if (n.issue_effect != kNoEffect) {
        EffectContext oc = ctx;
        oc.source = who;
        oc.holder = kNoTarget;
        oc.sx = units_[who].x;
        oc.sy = units_[who].y;
        oc.target = kNoTarget;
        for (const EffectFrame& fr : ctx.frames)
            if (fr.tag != 0 && fr.tag == n.issue_frame) {
                oc.target = n.issue_frame_point ? kNoTarget : fr.unit;
                oc.tx = fr.x;
                oc.ty = fr.y;
            }
        Fixed reach = n.issue_range;
        if (n.issue_keep_target && n.issue_frame == 0 && ctx.target < units_.size() && units_[ctx.target].alive &&
            ctx.target != who) {
            oc.target = ctx.target;
            reach = reach + units_[who].radius + units_[ctx.target].radius;
        }
        if (oc.target < units_.size() && units_[oc.target].alive) {
            oc.tx = units_[oc.target].x;
            oc.ty = units_[oc.target].y;
        }
        const Fixed dx = oc.tx - oc.sx, dy = oc.ty - oc.sy;
        if (n.issue_range.raw() > 0 && dx * dx + dy * dy > sq(reach)) return;
        execute_effect(n.issue_effect, oc, depth + 1);
        return;
    }
    if (n.issue_order == kIssueOrderStop) { stop(who); return; }
    Order o{};
    o.type = OrderType(n.issue_order);
    o.tx = ctx.tx;
    o.ty = ctx.ty;
    if (o.type == OrderType::Attack || o.type == OrderType::Gather) o.target = ctx.target;
    for (const EffectFrame& fr : ctx.frames)
        if (n.issue_frame != 0 && fr.tag == n.issue_frame) {
            o.tx = fr.x;
            o.ty = fr.y;
            o.target = !n.issue_frame_point && fr.unit < units_.size() && units_[fr.unit].alive && fr.unit != who ? fr.unit : kNoTarget;
            if (o.type == OrderType::Attack && o.target == kNoTarget) o.type = OrderType::AttackMove;
        }
    issue(who, o, n.issue_queued);
}

void World::effect_teleport(const EffectNode& n, const EffectContext& ctx) {
    if (n.teleport_delay.raw() > 0 && !n.children.empty()) {
        PendingEffect pe;
        pe.impact = n.children[0];
        pe.ctx = ctx;
        pe.remaining = n.teleport_delay - Fixed::from_ratio(1, kTicksPerSecond);
        combat_.pending_effects.push_back(pe);
        return;
    }
    if (n.teleport_to_source) {
        static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1};
        static const int DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
        static const bool kRecallOld = std::getenv("OMC_RECALL_DELAY_OLD") != nullptr;
        const bool by_caster = ctx.source < units_.size() && units_[ctx.source].alive && ctx.source != ctx.target &&
                               ctx.target < units_.size() && units_[ctx.source].flying == units_[ctx.target].flying;
        if (ctx.recall_index >= 0 && !kRecallOld && by_caster) {
            static const int RX[8] = {1, 0, -1, 0, 1, -1, -1, 1};
            static const int RY[8] = {0, 1, 0, -1, 1, 1, -1, -1};
            static const Fixed kDiag = Fixed::from_double(0.70710678);
            const int k = ctx.recall_index, ring = k / 8 + 1;
            const Unit& t = units_[ctx.target];
            const Fixed clear = units_[ctx.source].radius + Fixed::from_raw(Fixed::kOne >> 4) + Fixed::from_int(ring - 1);
            const Fixed scale = (k & 7) >= 4 ? kDiag : Fixed::from_int(1);
            Fixed px = ctx.sx + Fixed::from_int(RX[k & 7]) * scale * clear;
            Fixed py = ctx.sy + Fixed::from_int(RY[k & 7]) * scale * clear;
            if (!t.flying) nearest_open_spot(px, py, Fixed(), t.mover_avoids_nospawn);
            teleport_unit(ctx.target, px, py);
        } else if (ctx.recall_index >= 0 && !kRecallOld && ctx.target < units_.size()) {
            static const Fixed kDiag = Fixed::from_double(0.70710678);
            const int k = ctx.recall_index, ring = k / 8 + 1;
            const Unit& t = units_[ctx.target];
            Fixed clear = t.radius + Fixed::from_int(ring - 1);
            if (ctx.source < units_.size() && units_[ctx.source].alive && ctx.source != ctx.target &&
                units_[ctx.source].flying == t.flying)
                clear = clear + units_[ctx.source].radius;
            const Fixed scale = (k & 1) ? kDiag : Fixed::from_int(1);
            Fixed px = ctx.sx + Fixed::from_int(DX[k & 7]) * scale * clear;
            Fixed py = ctx.sy + Fixed::from_int(DY[k & 7]) * scale * clear;
            if (!t.flying) nearest_open_spot(px, py, t.radius, t.mover_avoids_nospawn);
            teleport_unit(ctx.target, px, py);
        } else if (ctx.recall_index >= 0) {
            const int k = ctx.recall_index, ring = k / 8 + 1;
            teleport_unit(ctx.target, ctx.sx + Fixed::from_int(DX[k & 7] * ring),
                          ctx.sy + Fixed::from_int(DY[k & 7] * ring));
        } else {
            teleport_unit(ctx.target, ctx.sx, ctx.sy);
        }
        if (n.teleport_clear_orders && ctx.target != ctx.source && ctx.target < units_.size())
            units_[ctx.target].orders.clear();
        return;
    }
    auto place_teleport = [&](uint32_t id, Fixed px, Fixed py) {
        if (n.teleport_place_range.raw() > 0 && id < units_.size() && !units_[id].flying) {
            const Fixed ox = px, oy = py;
            nearest_open_spot(px, py, units_[id].radius, units_[id].mover_avoids_nospawn);
            const Fixed ex = px - ox, ey = py - oy;
            if (ex * ex + ey * ey > n.teleport_place_range * n.teleport_place_range) {
                px = ox;
                py = oy;
            }
        }
        teleport_unit(id, px, py);
    };
    if (n.teleport_to_cast_point) {
        if (ctx.has_cast_point) place_teleport(ctx.source, ctx.cast_x, ctx.cast_y);
        return;
    }
    const Fixed dx = ctx.tx - ctx.sx, dy = ctx.ty - ctx.sy;
    static const bool kClampOld = std::getenv("OMC_TELEPORT_CLAMP_OLD") != nullptr;
    const Fixed reach = !kClampOld && n.teleport_range.raw() > 0 ? n.teleport_range : ctx.range;
    if (reach.raw() <= 0 || dx * dx + dy * dy <= sq(reach)) {
        place_teleport(ctx.source, ctx.tx, ctx.ty);
        return;
    }
    if (kClampOld || n.teleport_range.raw() <= 0) return;
    const Fixed d = isqrt(dx * dx + dy * dy);
    if (d.raw() <= 0) return;
    place_teleport(ctx.source, ctx.sx + dx * reach / d, ctx.sy + dy * reach / d);
}

void World::effect_launch_missile(const EffectNode& n, const EffectContext& ctx, int depth) {
    auto point_of = [&](std::uint8_t loc, Fixed& x, Fixed& y) {
        switch (loc) {
            case 0:
                if (ctx.source < units_.size()) { x = units_[ctx.source].x; y = units_[ctx.source].y; }
                else { x = ctx.sx; y = ctx.sy; }
                break;
            case 1: x = ctx.sx; y = ctx.sy; break;
            case 2:
                if (ctx.target < units_.size()) { x = units_[ctx.target].x; y = units_[ctx.target].y; }
                else { x = ctx.tx; y = ctx.ty; }
                break;
            default: x = ctx.tx; y = ctx.ty; break;
        }
    };
    Fixed lx, ly, ix, iy;
    point_of(n.missile_launch_loc, lx, ly);
    point_of(n.missile_impact_loc, ix, iy);
    if (n.missile_launch_fx >= 0) execute_effect(n.missile_launch_fx, ctx, depth + 1);
    const std::uint32_t carried =
        n.missile_carry_source && ctx.source < units_.size() && units_[ctx.source].alive ? ctx.source : kNoTarget;
    static const bool kEscortOld = std::getenv("OMC_BROOD_ESCORT_OLD") != nullptr;
    if (carried != kNoTarget && !kEscortOld)
        for (Carrier& c : production_.carriers) {
            const auto at = std::find(c.wing.begin(), c.wing.end(), carried);
            if (at == c.wing.end()) continue;
            c.wing.erase(at);
            if (!c.ext_angles.empty() && c.count > 0) --c.count;
        }
    if (n.impact < 0 && carried == kNoTarget) return;
    EffectContext ictx = ctx;
    ictx.tx = ix;
    ictx.ty = iy;
    Fixed lz = n.missile_launch_z;
    static const bool kLaunchHeightOld = std::getenv("OMC_LAUNCH_HEIGHT_OLD") != nullptr;
    if (!kLaunchHeightOld && n.missile_launch_loc == 0 && n.missile_drop && ctx.source < units_.size() &&
        units_[ctx.source].flying)
        lz = lz + units_[ctx.source].fly_height;
    const Fixed dx = ix - lx, dy = iy - ly, dz = n.missile_impact_z - lz;
    const Fixed dist = isqrt(dx * dx + dy * dy + dz * dz);
    Fixed flight = n.missile_speed.raw() > 0 ? dist / n.missile_speed : Fixed();
    if (n.missile_accel.raw() > 0 && n.missile_speed.raw() > 0 && !fixed_math_old()) {
        flight = accelerated_flight(dist, n.missile_start_speed, n.missile_speed, n.missile_accel);
    } else if (n.missile_accel.raw() > 0 && n.missile_speed.raw() > 0) {
        const double a = n.missile_accel.to_double(), v = n.missile_speed.to_double(), d = dist.to_double();
        const double v0 = std::min(n.missile_start_speed.to_double(), v);
        const double ramp = (v - v0) / a, ramp_d = v0 * ramp + 0.5 * a * ramp * ramp;
        flight = Fixed::from_double(d <= ramp_d ? (std::sqrt(v0 * v0 + 2.0 * a * d) - v0) / a : ramp + (d - ramp_d) / v);
    }
    if (flight.raw() > 0) flight = flight + n.missile_pre;
    if (n.missile_flight.raw() > 0) flight = n.missile_flight;
    if (!kLaunchHeightOld && n.missile_drop && flight.raw() > 0)
        flight = flight + Fixed::from_int(2) / Fixed::from_int(kTicksPerSecond);
    if (flight.raw() <= 0 && n.missile_never_instant) flight = Fixed::from_raw(1);
    if (flight.raw() <= 0) {
        if (carried != kNoTarget) carry_missile_to(carried, ix, iy);
        if (n.impact >= 0) execute_effect(n.impact, ictx, depth + 1);
        return;
    }
    PendingEffect pe;
    pe.carry = carried;
    pe.impact = n.impact;
    pe.interrupt = n.missile_interrupt;
    pe.ctx = ictx;
    pe.remaining = flight;
    pe.home = n.missile_impact_loc == 2 && ctx.target < units_.size();
    pe.missile_tag = n.missile_tag;
    pe.lx = lx;
    pe.ly = ly;
    pe.flight = flight;
    pe.born = tick_;
    static const bool kDropHeldOld = std::getenv("OMC_DROP_HELD_OLD") != nullptr;
    pe.hold = n.missile_flight.raw() <= 0 && n.missile_speed.raw() > 0 &&
              (kDropHeldOld || kLaunchHeightOld || !n.missile_drop);
    if (n.missile_launch != kNoEffect) pe.id = ++combat_.next_missile_id;
    combat_.pending_effects.push_back(pe);
    if (n.missile_launch != kNoEffect) {
        EffectContext lctx = ctx;
        lctx.source = kNoTarget;
        lctx.missile = pe.id;
        lctx.sx = lx;
        lctx.sy = ly;
        lctx.tx = lx;
        lctx.ty = ly;
        lctx.has_cast_point = false;
        execute_effect(n.missile_launch, lctx, depth + 1);
    }
}

void World::effect_create_persistent(const EffectNode& n, const EffectContext& ctx, int depth) {
    static const bool kForeverOld = std::getenv("OMC_PERSIST_FOREVER_OLD") != nullptr;
    const int32_t period_count = !kForeverOld && n.period_count >= (1 << 18)
                                     ? n.period_count
                                     : effect_field(ctx.origin, n.frame_tag, 1, 0, Fixed::from_int(n.period_count)).floor();
    PersistentInstance p;
    p.x = ctx.tx;
    p.y = ctx.ty;
    p.radius = n.radius;
    p.period = n.period;
    p.timer = Fixed();
    p.count = period_count + 1;
    effect_state_.apply_persistent_now = true;
    p.amount = n.amount;
    p.owner = ctx.origin;
    p.source = ctx.source;
    p.target = ctx.target;
    p.missile = ctx.missile;
    p.frames[0] = ctx.frames[0];
    p.frames[1] = ctx.frames[1];
    p.channeled = n.persist_channeled;
    p.of_weapon = n.persist_of_weapon;
    p.weapon_hold = n.weapon_hold;
    if (!n.periodic_validator_roots.empty()) {
        p.pval = n.validators;
        p.pval_roots = n.periodic_validator_roots;
    }
    p.allies = n.persist_allies;
    p.affiliation = n.persist_affiliation;
    p.excludes_structure = n.persist_excludes_structure;
    p.rocks = n.persist_rocks;
    if (n.persist_caster_point && ctx.source < units_.size()) {
        p.x = units_[ctx.source].x;
        p.y = units_[ctx.source].y;
    }
    if (n.persist_follow_source && ctx.source < units_.size()) {
        p.follow = ctx.source;
        p.x = units_[ctx.source].x;
        p.y = units_[ctx.source].y;
    }
    if (n.persist_follow_target && ctx.target < units_.size()) {
        p.follow = ctx.target;
        p.x = units_[ctx.target].x;
        p.y = units_[ctx.target].y;
    }
    p.periodic = n.periodic;
    p.periodic_seq = n.periodic_seq;
    p.keeps_frames = n.persist_keeps_frames;
    p.period_seq = n.period_seq;
    p.marker = n.persist_marks && ctx.marker == 0 ? ++effect_state_.marker_seq : ctx.marker;
    p.radius_bonus = n.radius_bonus;
    EffectContext ictx = ctx;
    ictx.marker = p.marker;
    if (!n.persist_offsets.empty()) {
        p.offsets = n.persist_offsets;
        fold_offsets(*this, ctx.origin, n.frame_tag, p.offsets);
        p.offsets_repeat = n.persist_offsets_repeat;
        Fixed fx = ctx.tx - p.x, fy = ctx.ty - p.y;
        if (n.persist_offsets_repeat) {
            const bool has_src = ctx.source < units_.size();
            fx = ctx.tx - (has_src ? units_[ctx.source].x : ctx.sx);
            fy = ctx.ty - (has_src ? units_[ctx.source].y : ctx.sy);
            if (has_src) fixed_sincos(units_[ctx.source].facing, p.face_x, p.face_y);
        }
        const Fixed len = isqrt(fx * fx + fy * fy);
        if (len.raw() > 0) {
            p.face_x = fx / len;
            p.face_y = fy / len;
        }
    }
    shift_persistent(*this, n, ctx, p, ictx);
    p.expire = n.expire;
    p.final_effect = n.final_effect;
    p.expire_delay = n.persist_expire_delay;
    p.src = n.persist_src;
    p.present_tag = n.persist_src != 0 ? n.persist_src : n.fx_tag;
    const bool offset_delay = n.persist_offsets_repeat && n.persist_initial_delay.raw() > 0;
    const bool stepped = !n.persist_offsets.empty() && !n.period_seq.empty() && !(offset_delay && n.initial >= 0);
    const bool delayed = n.persist_initial_delay.raw() > 0;
    if (stepped || n.persist_wait_first || delayed || n.initial >= 0) {
        p.count = period_count;
        effect_state_.apply_persistent_now = false;
    }
    if (stepped) {
        p.timer = offset_delay ? n.persist_initial_delay + n.period_seq[0] : n.period_seq[0];
        effect_state_.apply_persistent_now = p.timer.raw() <= 0;
        if (n.initial >= 0) execute_effect(n.initial, ictx, depth + 1);
    } else if (n.persist_wait_first && (persist_first_old() || !delayed || n.initial < 0)) {
        p.timer = delayed && !persist_first_old() ? n.persist_initial_delay + n.period : n.period;
        if (n.initial >= 0 && !persist_first_old()) execute_effect(n.initial, ictx, depth + 1);
    } else if (delayed) {
        p.timer = n.persist_initial_delay;
        p.initial_deferred = n.initial;
    } else if (n.initial >= 0) {
        p.timer = n.period;
        execute_effect(n.initial, ictx, depth + 1);
    }
    p.silent_end = period_count > 0 && p.count > period_count && !period_count_old();
    if (n.persist_marks) p.first_index = p.count == period_count ? 1 : 0;
    add_persistent(p);
}

void World::effect_create_unit(const EffectNode& n, const EffectContext& ctx, int depth) {
    if (n.spawn_transient) {
        if (n.initial >= 0) {
            EffectContext c = ctx;
            c.target = kNoTarget;
            c.virtual_unit = true;
            c.has_cast_point = false;
            execute_effect(n.initial, c, depth + 1);
        }
        return;
    }
    if (n.spawn_blocks_ground && n.radius.raw() > 0)
        add_force_field(ctx.tx, ctx.ty, n.radius, n.duration, n.spawn_unit_tag);
    if (n.spawn_proto >= 0 && n.spawn_proto < int32_t(spawn_protos_.size()) &&
        n.spawn_count > 0) {
        PendingSpawn ps{n.spawn_proto, n.spawn_count, ctx.tx, ctx.ty,
                        n.spawn_neutral ? -1 : ctx.origin};
        ps.creator = ctx.source;
        ps.node = EffectRef(&n - effects_.data());
        if (n.spawn_owner_target && ctx.target < units_.size()) ps.owner = units_[ctx.target].player;
        if (n.spawn_face_source && ctx.source < units_.size()) {
            ps.face_source = true;
            ps.facing = units_[ctx.source].facing;
        }
        if (n.spawn_select_caster && ctx.source < units_.size()) {
            ps.select_from = ctx.source;
            ps.select_groups = n.spawn_select_groups;
        }
        ps.range = n.spawn_range;
        if (n.spawn_blocks_ground) ps.exact_point = true;
        if (n.spawn_exact) {
            ps.exact_point = true;
            ps.fx = n.initial;
            ps.fx_source = ctx.source;
            ps.cast_x = ctx.cast_x;
            ps.cast_y = ctx.cast_y;
            ps.has_cast_point = ctx.has_cast_point;
            ps.frame0 = ctx.frames[0];
            ps.frame1 = ctx.frames[1];
            const uint32_t at = n.area_at_holder && ctx.holder < units_.size() ? ctx.holder : ctx.source;
            if (n.area_at_source && at < units_.size()) {
                ps.x = units_[at].x;
                ps.y = units_[at].y;
            }
            ps.x = ps.x + n.spawn_off_x;
            ps.y = ps.y + n.spawn_off_y;
        }
        const bool snap_target = !n.spawn_snap_unit_only ||
                                 (ctx.target < units_.size() && units_[ctx.target].alive &&
                                  units_[ctx.target].resource_left > 0 && !units_[ctx.target].is_gas);
        if (n.spawn_snap_resource && !snap_target) ps.exact_point = true;
        if (n.spawn_snap_resource && snap_target) {
            const uint32_t node = nearest_mineral_node(ctx.tx, ctx.ty);
            if (node != kNoTarget) {
                ps.x = units_[node].x;
                ps.y = units_[node].y;
                ps.gather_node = node;
                ps.depot = ctx.source;
            }
        }
        if (events_.presentation_log) {
            std::uint64_t inst = 0;
            const bool has_src = ctx.source < units_.size();
            const Fixed sx = has_src ? units_[ctx.source].x : ctx.sx, sy = has_src ? units_[ctx.source].y : ctx.sy;
            for (const auto& st : n.fx_spawn_tags) {
                if (st.second.raw() <= 0) {
                    const std::uint64_t s = log_presentation(st.first, false, inst, ctx.source, kNoTarget, sx, sy,
                                                             ps.x, ps.y, ctx.origin);
                    if (inst == 0) inst = s;
                    continue;
                }
                DelayedPresentation dp;
                dp.left = st.second;
                dp.e.fx_tag = st.first;
                dp.e.source = ctx.source;
                dp.e.src_x = sx;
                dp.e.src_y = sy;
                dp.e.tx = ps.x;
                dp.e.ty = ps.y;
                dp.e.player = ctx.origin;
                events_.presentation_delayed.push_back(dp);
            }
            for (DelayedPresentation& dp : events_.presentation_delayed)
                if (dp.e.instance == 0) dp.e.instance = inst;
        }
        if (n.spawn_delay.raw() > 0) {
            ps.delay = n.spawn_delay;
            effect_state_.delayed_spawns.push_back(ps);
        } else {
            effect_state_.pending_spawns.push_back(ps);
        }
    }
}

void World::effect_reveal(const EffectNode& n, const EffectContext& ctx, FxStop& fx_stop) {
    static const bool kScanOld = std::getenv("OMC_SCAN_VISION_OLD") != nullptr;
    if (kScanOld) {
        drop_scan(ctx.tx, ctx.ty, n.radius, n.duration);
    } else {
        const int32_t owner = ctx.origin >= 0 ? ctx.origin : (ctx.source < units_.size() ? units_[ctx.source].player : -1);
        Fixed rx = ctx.tx, ry = ctx.ty;
        std::uint32_t follow = kNoTarget;
        if (n.reveal_follow && ctx.target < units_.size() && units_[ctx.target].alive) {
            follow = ctx.target;
            rx = units_[ctx.target].x;
            ry = units_[ctx.target].y;
        }
        drop_scan(rx, ry, n.radius, n.duration, owner, n.reveal_detect, follow);
    }
    static const bool kRevealEdgeOld = std::getenv("OMC_REVEAL_EDGE_OLD") != nullptr;
    if (!kRevealEdgeOld && fx_stop.w && n.duration.raw() > 0) {
        DelayedPresentation dp;
        dp.left = n.duration;
        dp.e.fx_tag = fx_stop.tag;
        dp.e.stop = true;
        dp.e.instance = fx_stop.start;
        dp.e.source = ctx.source;
        dp.e.target = ctx.target;
        const bool has_src = ctx.source < units_.size();
        dp.e.src_x = has_src ? units_[ctx.source].x : ctx.sx;
        dp.e.src_y = has_src ? units_[ctx.source].y : ctx.sy;
        dp.e.tx = ctx.tx;
        dp.e.ty = ctx.ty;
        dp.e.player = ctx.origin;
        events_.presentation_delayed.push_back(dp);
        fx_stop.w = nullptr;
    }
}

void World::effect_force(const EffectNode& n, const EffectContext& ctx) {
    if (ctx.target >= units_.size() || !units_[ctx.target].alive) return;
    const Unit& t = units_[ctx.target];
    if (n.force_by_amount) {
        const bool own = n.force_from_source && ctx.source < units_.size();
        const auto shift = force_shift(t, own ? units_[ctx.source].x : ctx.tx, own ? units_[ctx.source].y : ctx.ty, n.amount);
        Fixed px = t.x + shift.first, py = t.y + shift.second;
        if (!t.flying) nearest_open_spot(px, py, Fixed(), t.mover_avoids_nospawn);
        const Fixed vx = px - t.x, vy = py - t.y;
        add_knockback(ctx.target, vx, vy, isqrt(vx * vx + vy * vy), dt());
        return;
    }
    const Fixed dx = t.x - ctx.sx, dy = t.y - ctx.sy;
    if (n.amount.raw() > 0) {
        const Fixed len = isqrt(dx * dx + dy * dy);
        Fixed ux = Fixed::from_int(1), uy;
        if (len.raw() > 0) {
            ux = dx / len;
            uy = dy / len;
        }
        static const bool kPushByOld = std::getenv("OMC_KD8_PUSH_BY_OLD") != nullptr;
        Fixed px = (kPushByOld ? ctx.sx : t.x) + ux * n.amount, py = (kPushByOld ? ctx.sy : t.y) + uy * n.amount;
        if (!t.flying) nearest_open_spot(px, py, Fixed(), t.mover_avoids_nospawn);
        const Fixed vx = px - t.x, vy = py - t.y;
        add_knockback(ctx.target, vx, vy, isqrt(vx * vx + vy * vy), n.duration);
        return;
    }
    apply_knockback_to(ctx.target, ctx.sx, ctx.sy, isqrt(dx * dx + dy * dy), n.duration);
}

void World::effect_phase_shift(const EffectNode& n, const EffectContext& ctx) {
    if (ctx.source >= units_.size() || !units_[ctx.source].alive) return;
    if (n.spawn_proto < 0 || n.spawn_proto >= int32_t(spawn_protos_.size())) return;
    if (n.duration.raw() <= 0) return;
    if (units_[ctx.source].phase_timer.raw() > 0) return;
    PendingSpawn ps{n.spawn_proto, 1, ctx.sx, ctx.sy, ctx.origin};
    ps.phase_link = ctx.source;
    ps.creator = ctx.source;
    ps.node = EffectRef(&n - effects_.data());
    ps.move_x = ctx.tx;
    ps.move_y = ctx.ty;
    effect_state_.pending_spawns.push_back(ps);
    units_[ctx.source].phase_timer = n.duration;
    units_[ctx.source].phase_caster_tag = n.behavior_tag;
    units_[ctx.source].phase_cancel_tag = n.phase_cancel_tag;
    if (n.behavior_tag != 0) {
        BehaviorInstance cb;
        cb.kind = kCastBehaviorKind;
        cb.src = n.behavior_tag;
        cb.timer = n.period.raw() > 0 ? n.period : n.duration;
        add_behavior(ctx.source, cb);
    }
}

void World::effect_inject(const EffectNode& n, const EffectContext& ctx) {
    if (ctx.source >= units_.size() || !units_[ctx.source].alive) return;
    if (ctx.target >= units_.size() || !units_[ctx.target].alive) return;
    Unit& hall = units_[ctx.target];
    if (hall.spawner_proto < 0 || n.spawn_count <= 0 || n.duration.raw() <= 0) return;
    if (n.inject_stack_max > 0 && hall.inject_proto >= 0 && hall.inject_count > 0) {
        if (hall.inject_stack < n.inject_stack_max) ++hall.inject_stack;
        hall.inject_stack_count = n.spawn_count;
        hall.inject_stack_period = n.duration + n.inject_stack_delay;
    } else {
        hall.inject_proto = hall.spawner_proto;
        hall.inject_count = n.spawn_count;
        hall.inject_timer = n.duration;
    }
    if (n.period.raw() > 0) {
        BehaviorInstance b;
        b.kind = kCastBehaviorKind;
        b.timer = n.period;
        b.stun = true;
        add_behavior(ctx.source, b);
    }
}

void World::effect_damage(const EffectNode& n, const EffectContext& ctx) {
    if (EffectNode own; weapon_strike(n, ctx, units_, &World::behavior_weapon_bonus, own)) return effect_damage(own, ctx);
    const ValueScope<std::int32_t> owner_scope(combat_.damage_owner, ctx.origin);
    const DamageSourceScope source_scope(combat_.damage_source, {n.frame_tag, kNoWeaponSlot});
    if (n.damage_kill) {
        const std::uint32_t victim = n.kill_holder ? (ctx.holder < units_.size() ? ctx.holder : ctx.source)
                                     : n.kill_source ? ctx.source
                                                     : ctx.target;
        if (n.kill_source && victim >= units_.size() && ctx.missile != 0) {
            for (std::size_t k = 0; k < combat_.pending_effects.size(); ++k)
                if (combat_.pending_effects[k].id == ctx.missile) {
                    combat_.pending_effects.erase(combat_.pending_effects.begin() + long(k));
                    break;
                }
            return;
        }
        if (victim < units_.size() && units_[victim].alive) {
            const Fixed vitals = units_[victim].hp + units_[victim].shields;
            units_[victim].hp = Fixed();
            units_[victim].alive = false;
            DamageTap::note(*this, victim, ctx.source, vitals, vitals, n.damage_kind);
            tap_death(victim, ctx.source);
            if (stat_sink_) stat_sink_->on_kill(victim, ctx.source);
            if (n.kill_holder || (n.kill_source && n.death_code != 0)) units_[victim].death_code = n.death_code;
        }
        return;
    }
    const auto strip_shield_bonus = [this](uint32_t id, Fixed amount) {
        if (id >= units_.size() || (!invulnerable_strip_old() && is_invulnerable(units_[id]))) return;
        const Fixed before = units_[id].hp + units_[id].shields;
        if (strip_shields(units_[id], amount)) note_shield_hit(units_[id], before);
    };
    const bool excludes = n.area_exclude != 0 || !n.area_exclude_frames.empty();
    if (n.area_ring_count > 0 && (ctx.target >= units_.size() || n.area_at_source || excludes || n.area_on_unit)) {
        Fixed ax = ctx.tx, ay = ctx.ty;
        if ((excludes || n.area_on_unit) && !n.area_at_point && ctx.target < units_.size()) {
            ax = units_[ctx.target].x;
            ay = units_[ctx.target].y;
        }
        if (n.area_at_source) {
            if (ctx.source < units_.size()) { ax = units_[ctx.source].x; ay = units_[ctx.source].y; }
            else { ax = ctx.sx; ay = ctx.sy; }
        }
        Fixed ring_r[3];
        for (std::uint8_t k = 0; k < n.area_ring_count && k < 3; ++k)
            ring_r[k] = effect_field(ctx.origin, n.frame_tag, 0, k, n.area_ring_r[k]);
        Fixed widest;
        for (std::uint8_t k = 0; k < n.area_ring_count; ++k)
            if (ring_r[k] > widest) widest = ring_r[k];
        const bool spares_own = n.area_spares_own && ctx.target < units_.size() && !n.area_at_source;
        const int impact_level = n.area_same_cliff ? cliff_level_at(ax, ay) : -1;
        std::vector<std::pair<uint32_t, Fixed>> hits;
        for (size_t k_u = 0, n_u = scan_count(); k_u < n_u; ++k_u) {
            const Unit& u = units_[scan_id(k_u)];
            if (!u.alive || out_of_area(u) || (excludes && left_out_of_area(n, ctx, u.id))) continue;
            if (impact_level >= 0 && !u.flying && cliff_level_at(u.x, u.y) != impact_level) continue;
            const std::uint8_t rel = area_relation(*this, ctx, u);
            if ((n.area_affiliation != 0 && !(n.area_affiliation & rel)) || (spares_own && u.id != ctx.target && (rel & kOwnSide))) continue;
            const std::uint8_t plane = u.flying ? 2 : 1;
            if ((n.search_req_plane != 0 && !(n.search_req_plane & plane)) || (n.search_exc_plane & plane)) continue;
            if ((u.attributes & n.search_req_attr) != n.search_req_attr || (u.attributes & n.search_exc_attr)) continue;
            const Fixed dx = u.x - ax, dy = u.y - ay, d2 = dx * dx + dy * dy;
            const Fixed reach = widest + u.radius;
            if (d2 > sq(reach)) continue;
            if (!rocks_fit(n.search_visible, u) || !search_sees(n.search_visible & 3u, ctx.origin, u)) continue;
            Fixed frac;
            Fixed best_r = widest + Fixed::from_int(1);
            for (std::uint8_t k = 0; k < n.area_ring_count; ++k) {
                const Fixed rr = ring_r[k] + u.radius;
                if (d2 <= sq(rr) && ring_r[k] < best_r) { best_r = ring_r[k]; frac = n.area_ring_frac[k]; }
            }
            if (frac.raw() > 0) hits.emplace_back(u.id, frac);
        }
        const Fixed amount = folded_damage(*this, ctx.origin, n);
        for (const auto& [id, frac] : hits) {
            const Fixed bonus = folded_bonus(*this, ctx.origin, n, units_[id].attributes);
            const Fixed dmg = area_amount(n, units_[id], frac, amount, bonus);
            if (!area_shares_old()) strip_shield_bonus(id, n.shield_bonus * frac);
            deal_damage(*this, n, ctx, id, area_order_old() ? dmg : area_amount(n, units_[id], frac, amount, bonus));
            if (id == ctx.target && !area_marker_old()) leave_marker(n, ctx, units_[id], tick_);
        }
        return;
    }
    strip_shield_bonus(ctx.target, n.shield_bonus);
    if (const Fixed dmg = direct_damage(*this, n, ctx); !share_too_small(n, dmg)) {
        const ValueScope<std::uint32_t> shield_scope(combat_.reaches_shielded, n.reaches_shielded ? ctx.target : combat_.reaches_shielded);
        deal_damage(*this, n, ctx, ctx.target, dmg);
    }
    if (ctx.target < units_.size()) leave_marker(n, ctx, units_[ctx.target], tick_);
}

void World::effect_redirect_passengers(const EffectNode& n, const EffectContext& ctx, int depth) {
    if (ctx.source >= units_.size() || !units_[ctx.source].alive) return;
    const std::vector<uint32_t> hold = passengers(ctx.source);
    for (uint32_t pid : hold) {
        if (pid >= units_.size() || !units_[pid].alive) continue;
        if (n.redirect_order == 0xFE) {
            stop(pid);
            continue;
        }
        if (n.redirect_order != 0xFF) {
            issue(pid, Order{OrderType(n.redirect_order), ctx.tx, ctx.ty, ctx.target}, false);
            continue;
        }
        for (size_t s = 0; s < abilities_.size(); ++s) {
            if (abilities_[s].abil_tag != n.redirect_tag || n.redirect_tag == 0) continue;
            const AbilityDef& rd = abilities_[s];
            if (rd.root == kNoEffect) break;
            if (rd.cooldown.raw() > 0 && ability_cooldown_left(pid, int32_t(s)).raw() > 0) break;
            if (rd.passenger_life_cost.raw() > 0 && !spend_life(pid, rd.passenger_life_cost)) break;
            EffectContext pc;
            pc.source = pid;
            pc.target = pid;
            pc.origin = units_[pid].player;
            pc.sx = pc.tx = pc.cast_x = units_[pid].x;
            pc.sy = pc.ty = pc.cast_y = units_[pid].y;
            pc.range = rd.range;
            if (rd.cooldown.raw() > 0) arm_ability_cooldown(pid, int32_t(s), rd.cooldown);
            execute_effect(rd.root, pc, depth + 1);
            ++units_[pid].cast_count;
            tap_cast(pid, uint32_t(s), pid);
            ScriptAccess::tap_stage(*this, {pid, uint32_t(s), pid, -1, kStageCast});
            ScriptAccess::tap_stage(*this, {pid, uint32_t(s), pid, -1, kStageFinish});
            break;
        }
    }
}

void World::effect_modify_vitals(const EffectNode& n, const EffectContext& ctx) {
    const uint32_t who = n.beh_on_caster ? ctx.source : ctx.target;
    if (who >= units_.size() || !units_[who].alive) return;
    Unit& t = units_[who];
    auto apply = [](Fixed& cur, Fixed max, Fixed flat, Fixed frac) {
        cur = cur + flat + max * frac;
        if (cur.raw() < 0) cur = Fixed();
        if (cur > max) cur = max;
    };
    const Fixed hp_before = t.hp;
    apply(t.hp, t.hp_max, n.vit_life, n.vit_life_frac);
    apply(t.shields, t.shields_max, n.vit_shields, n.vit_shields_frac);
    apply(t.energy, t.energy_max, n.vit_energy, n.vit_energy_frac);
    static const bool kVitalAlertOld = std::getenv("OMC_ALERT_VITAL_CHANGE_OLD") != nullptr;
    if (!kVitalAlertOld && t.hp < hp_before) t.life_paid = t.life_paid + (hp_before - t.hp);
    if (t.hp.raw() <= 0) t.alive = false;
    if (n.salvage_mineral_frac.raw() > 0 || n.salvage_gas_frac.raw() > 0) {
        if (t.player >= 0) {
            Player& sp = player(t.player);
            sp.minerals += (Fixed::from_int(n.mineral_cost) * n.salvage_mineral_frac).trunc();
            sp.gas += (Fixed::from_int(n.gas_cost) * n.salvage_gas_frac).trunc();
        }
        t.hp = Fixed();
        t.alive = false;
        if (stat_sink_) stat_sink_->on_salvage(t.id);
        return;
    }
    if (n.charge_delta != 0) give_unit_charge(who, n.cd_abil_tag, n.charge_delta);
    if (n.cd_abil_tag != 0) {
        for (std::size_t s = 0; s < abilities_.size(); ++s) {
            if (abilities_[s].abil_tag != n.cd_abil_tag) continue;
            const int32_t slot = int32_t(s);
            const Fixed cur = ability_cooldown_left(who, slot);
            const Fixed next = n.cd_op == 1 ? n.cd_time : cur + n.cd_time;
            auto& cds = t.ability_cd;
            for (std::size_t i = 0; i < cds.size();) {
                if (cds[i].first == slot) cds.erase(cds.begin() + long(i));
                else ++i;
            }
            if (next.raw() > 0) arm_ability_cooldown(who, slot, next);
        }
    }
}

void World::effect_apply_behavior(const EffectNode& n, const EffectContext& ctx, int depth, FxStop& fx_stop) {
    BehaviorInstance b = behavior_from_node(n, ctx);
    if (n.beh_rate_mult > Fixed::from_int(1) && ctx.target < units_.size()) {
        units_[ctx.target].chrono_timer = n.duration;
        units_[ctx.target].chrono_mult = n.beh_rate_mult;
    }
    if (n.beh_control_transfer && ctx.target < units_.size() && ctx.source < units_.size()) {
        Unit& ctgt = units_[ctx.target];
        int32_t orig = ctgt.player;
        for (const BehaviorInstance& e : ctgt.behaviors)
            if (e.ctrl_orig_owner != -2) { orig = e.ctrl_orig_owner; break; }
        b.ctrl_orig_owner = orig;
        b.ctrl_caster = ctx.source;
        ScriptAccess::change_owner(*this, ctgt, units_[ctx.source].player, false);
    }
    b.caster = ctx.source;
    const bool fresh = add_behavior(ctx.target, b);
    for (int32_t k = 1; k < n.beh_apply_count; ++k) add_behavior(ctx.target, b);
    if (n.behavior_tag != 0 && ctx.target < units_.size() && units_[ctx.target].phase_timer.raw() > 0 &&
        units_[ctx.target].phase_cancel_tag == n.behavior_tag)
        phase_cancel(ctx.target);
    const EffectRef then = fresh || buff_refresh_old() ? n.initial : n.refresh;
    if (then != kNoEffect && ctx.target < units_.size() && units_[ctx.target].alive) {
        EffectContext ic = ctx;
        ic.tx = units_[ctx.target].x;
        ic.ty = units_[ctx.target].y;
        execute_effect(then, ic, depth + 1);
    }
    if (n.beh_lift && ctx.target < units_.size() && units_[ctx.target].alive &&
        !units_[ctx.target].flying && !units_[ctx.target].land_early) {
        units_[ctx.target].flying = units_[ctx.target].lift_raised = true;
        units_[ctx.target].orders.clear();
    }
    if (n.beh_lift && n.lift_height.raw() > 0 && ctx.target < units_.size() && units_[ctx.target].alive) {
        Unit& lt = units_[ctx.target];
        if (lt.lift_h.raw() <= 0) lt.lift_hold_t = Fixed();
        lt.lift_h = n.lift_height;
        lt.lift_up = n.lift_up;
        lt.lift_down = n.lift_down;
    }
    static const bool kChannelWeaponOld = std::getenv("OMC_CHANNEL_WEAPON_OLD") != nullptr;
    if (!kChannelWeaponOld && n.beh_lift && n.fx_hold && n.duration.raw() > 0 && ctx.source < units_.size() &&
        ctx.target < units_.size()) {
        units_[ctx.source].channel_lock = n.duration;
        units_[ctx.source].channel_target = ctx.target;
    }
    static const bool kAtkOld = std::getenv("OMC_BEHAVIOR_ATK_SPEED_OLD") != nullptr;
    if (kAtkOld && fresh && ctx.target < units_.size() && n.attack_speed_mult.raw() > 0 &&
        n.attack_speed_mult.raw() != Fixed::from_int(1).raw())
        units_[ctx.target].atk_speed_mult = units_[ctx.target].atk_speed_mult * n.attack_speed_mult;
    if (n.fx_hold && fx_stop.w && n.duration.raw() > 0) {
        DelayedPresentation dp;
        dp.left = n.duration;
        dp.e.fx_tag = fx_stop.tag;
        dp.e.stop = true;
        dp.e.instance = fx_stop.start;
        dp.e.source = ctx.source;
        dp.e.target = ctx.target;
        const bool has_src = ctx.source < units_.size();
        dp.e.src_x = has_src ? units_[ctx.source].x : ctx.sx;
        dp.e.src_y = has_src ? units_[ctx.source].y : ctx.sy;
        dp.e.tx = ctx.tx;
        dp.e.ty = ctx.ty;
        dp.e.player = ctx.origin;
        events_.presentation_delayed.push_back(dp);
        fx_stop.w = nullptr;
    }
}

void World::effect_destroy_persistent(const EffectNode& n, const EffectContext& ctx, int depth, bool with_waiting) {
    const Fixed px = n.destroy_at_source ? ctx.sx : ctx.tx, py = n.destroy_at_source ? ctx.sy : ctx.ty;
    int32_t left = n.destroy_count > 0 ? n.destroy_count : INT32_MAX;
    const size_t count = effect_state_.persistents.size();
    for (size_t i = 0; i < count && left > 0; ++i) {
        PersistentInstance& p = effect_state_.persistents[i];
        if (p.count <= 0 && !(with_waiting && !p.expire_done && (p.expire_delay.raw() > 0 || p.initial_deferred >= 0))) continue;
        if (n.destroy_src != 0 && p.src != n.destroy_src) continue;
        if (n.destroy_own_only && p.owner != ctx.origin) continue;
        if (ctx.marker != 0 && p.marker != 0 && p.marker != ctx.marker) continue;
        if (n.radius.raw() > 0) {
            const Fixed dx = p.x - px, dy = p.y - py;
            if (dx * dx + dy * dy > sq(n.radius)) continue;
        }
        p.count = 0;
        p.expire_done = true;
        if (with_waiting) p.initial_deferred = kNoEffect;
        --left;
        if (p.final_effect >= 0) {
            static const bool kPersistSourceOld = std::getenv("OMC_PERSIST_SOURCE_OLD") != nullptr;
            EffectContext ectx;
            ectx.source = kNoTarget;
            ectx.origin = p.owner;
            ectx.sx = ectx.tx = p.x;
            ectx.sy = ectx.ty = p.y;
            if (!kPersistSourceOld) {
                ectx.source = p.source;
                ectx.target = p.target;
                ectx.frames[0] = p.frames[0];
                ectx.frames[1] = p.frames[1];
                ectx.cast_x = p.x;
                ectx.cast_y = p.y;
                ectx.has_cast_point = true;
            }
            const EffectRef fi = p.final_effect;
            execute_effect(fi, ectx, depth + 1);
        }
    }
}

void World::effect_cancel_order(const EffectNode& n, const EffectContext& ctx) {
    const uint32_t who = n.beh_on_caster ? ctx.source : ctx.target;
    if (who >= units_.size()) return;
    Unit& u = units_[who];
    int32_t left = n.remove_count > 0 ? n.remove_count : INT32_MAX;
    auto matches = [&](const Order& o) {
        if (n.cancel_kind == 1) return o.type == OrderType::Attack || o.type == OrderType::AttackMove;
        return o.type != OrderType::Idle;
    };
    std::vector<Order> kept;
    for (size_t k = 0; k < u.orders.size(); ++k) {
        const bool active = k == 0;
        const bool eligible = active ? n.cancel_active : n.cancel_queued;
        if (eligible && left > 0 && matches(u.orders[k])) {
            --left;
            if (active) cancel_windup(u);
            continue;
        }
        kept.push_back(u.orders[k]);
    }
    u.orders.swap(kept);
}

void World::effect_modify_unit_flags(const EffectNode& n, const EffectContext& ctx) {
    const uint32_t impact = ctx.target;
    uint32_t launch = ctx.source;
    for (const EffectFrame& fr : ctx.frames)
        if (n.transfer_from_frame != 0 && fr.tag == n.transfer_from_frame) launch = fr.unit;
    if (impact >= units_.size() || !units_[impact].alive) return;
    if (n.mod_owner == 1) {
        const int32_t to = ctx.source < units_.size() ? units_[ctx.source].player : ctx.origin;
        Unit& iu = units_[impact];
        for (BehaviorInstance& bi : iu.behaviors)
            if (bi.innate && bi.fx_origin == iu.player) bi.fx_origin = to;
        ScriptAccess::change_owner(*this, iu, to, true);
    }
    if (n.mod_mimic && launch < units_.size() && launch != impact) units_[launch].mimic_player = units_[impact].player;
    if (n.copy_orders > 0 && launch < units_.size() && launch != impact) {
        std::vector<Order> copied;
        for (const Order& o : units_[launch].orders) {
            if (int32_t(copied.size()) >= n.copy_orders) break;
            if (o.type == OrderType::Idle) continue;
            static const bool kPhaseOld = std::getenv("OMC_COPY_ORDER_PHASE_OLD") != nullptr;
            if (!kPhaseOld && o.phase > 1) continue;
            Order c = o;
            if (!kPhaseOld) {
                c.phase = 0;
                c.phase_left = Fixed();
                c.approach_braked = false;
            }
            if (c.target == impact) c.target = kNoTarget;
            copied.push_back(c);
        }
        units_[impact].orders = std::move(copied);
    }
}

void World::effect_transfer_behavior(const EffectNode& n, const EffectContext& ctx) {
    uint32_t from = n.transfer_from_caster ? ctx.source : ctx.target;
    for (const EffectFrame& fr : ctx.frames)
        if (n.transfer_from_frame != 0 && fr.tag == n.transfer_from_frame) from = fr.unit;
    const uint32_t to = n.transfer_to_caster ? ctx.source : ctx.target;
    if (from >= units_.size() || to >= units_.size() || from == to) return;
    std::vector<BehaviorInstance> moved;
    for (const BehaviorInstance& bi : units_[from].behaviors)
        if (bi.src == n.behavior_tag) moved.push_back(bi);
    if (moved.empty()) return;
    if (!n.transfer_copy) {
        static const bool kAtkOld = std::getenv("OMC_BEHAVIOR_ATK_SPEED_OLD") != nullptr;
        static const bool kStatsOld = std::getenv("OMC_TRANSFER_STATS_OLD") != nullptr;
        auto& bs = units_[from].behaviors;
        for (BehaviorInstance& bi : bs) {
            if (bi.src != n.behavior_tag) continue;
            if (kAtkOld) bi.atk_speed_mult = Fixed::from_int(1);
            if (kStatsOld) bi.food = bi.life_max = Fixed();
            end_behavior(units_[from], bi, true);
        }
        bs.erase(std::remove_if(bs.begin(), bs.end(), [&](const BehaviorInstance& bi) { return bi.src == n.behavior_tag; }), bs.end());
    }
    for (BehaviorInstance& bi : moved) {
        start_moved_behavior(units_[from], units_[to], bi);
        add_behavior(to, bi);
    }
}

void World::effect_remove_behavior(const EffectNode& n, const EffectContext& ctx) {
    const uint32_t who = n.beh_on_caster ? ctx.source : ctx.target;
    if (who >= units_.size()) return;
    auto& bs = units_[who].behaviors;
    int32_t left = n.remove_count > 0 ? n.remove_count : INT32_MAX;
    auto take = [&](const BehaviorInstance& bi) {
        if (bi.src != n.behavior_tag || left <= 0) return false;
        --left;
        return true;
    };
    for (BehaviorInstance& bi : bs) {
        if (!take(bi)) continue;
        end_behavior(units_[who], bi);
        queue_behavior_final(units_[who], bi);
    }
    left = n.remove_count > 0 ? n.remove_count : INT32_MAX;
    bs.erase(std::remove_if(bs.begin(), bs.end(), take), bs.end());
    sync_shields_max(units_[who]);
}

struct World::EffectRun {
    World& world;
    const EffectNode& n;
    const EffectContext& ctx;
    const int depth;

    void frame(EffectContext& framed) const {
        framed = ctx;
        if (n.frame_saved) {
            framed.frames[1] = framed.frames[0];
            framed.frames[0].tag = n.frame_tag;
            framed.frames[0].unit = ctx.target;
            framed.frames[0].x = ctx.tx;
            framed.frames[0].y = ctx.ty;
            framed.frames[0].caster = ctx.source;
        }
        if (n.ctx_frame == 0) return;
        for (const EffectFrame& fr : ctx.frames)
            if (fr.tag == n.ctx_frame) {
                framed.target = n.ctx_frame_caster ? fr.caster : fr.unit;
                if (n.ctx_frame_point) {
                    if (n.kind == EffectKind::Damage) framed.target = kNoTarget;
                    if (n.kind == EffectKind::Force) framed.target = ctx.target;
                    framed.tx = fr.x;
                    framed.ty = fr.y;
                } else if (framed.target < world.units_.size()) {
                    framed.tx = world.units_[framed.target].x;
                    framed.ty = world.units_[framed.target].y;
                }
            }
    }

    bool allowed() const {
        if (!n.gates.empty() && ctx.target < world.units_.size()) {
            const Unit& tgt = world.units_[ctx.target];
            for (const VitalGate& g : n.gates)
                if (!vital_gate_passes(g, tgt)) return false;
        }
        for (const std::uint16_t r : n.validator_roots)
            if (!world.validator_passes(n.validators, r, ctx)) return false;
        return true;
    }

    void modify_player() {
        const int32_t pl = ctx.source < world.units_.size() ? world.units_[ctx.source].player : ctx.origin;
        if (pl < 0) return;
        const auto share = [&](std::uint8_t which, int32_t base) {
            return world.effect_field(ctx.origin, n.frame_tag, kFieldIncome, which, Fixed::from_int(base)).floor();
        };
        const int32_t minerals = share(0, n.res_minerals), gas = share(1, n.res_gas);
        world.player(pl).minerals += minerals;
        world.player(pl).gas += gas;
        if (world.stat_sink_) world.stat_sink_->on_income(pl, minerals, gas);
    }

    void enum_transport() {
        if (n.children.empty()) return;
        for (uint32_t id : world.passengers(ctx.target)) {
            EffectContext cc = ctx;
            cc.target = id;
            world.execute_effect(n.children[0], cc, depth + 1);
        }
    }

    void switch_case() {
        const size_t ncase = n.switch_case_roots.size();
        for (size_t i = 0; i < ncase && i < n.children.size(); ++i)
            if (world.validator_passes(n.switch_ops, n.switch_case_roots[i], ctx, false)) {
                world.execute_effect(n.children[i], ctx, depth + 1);
                return;
            }
        if (n.children.size() > ncase) world.execute_effect(n.children[ncase], ctx, depth + 1);
    }

    void create_healer() {
        if (start_folded_heal(world, n, ctx))
            for (EffectRef c : n.children) world.execute_effect(c, ctx, depth + 1);
    }

    void morph() {
        if (ctx.source >= world.units_.size()) return;
        static const bool kRepeatOld = std::getenv("OMC_MORPH_EFFECT_REPEAT_OLD") != nullptr;
        if (!kRepeatOld && (!world.units_[ctx.source].alive || world.units_[ctx.source].morph_proto >= 0)) return;
        if (n.spawn_proto < 0 || n.spawn_proto >= int32_t(world.spawn_protos_.size())) return;
        Player& pl = world.player(ctx.origin);
        if (pl.minerals < n.mineral_cost || pl.gas < n.gas_cost) return;
        pl.minerals -= n.mineral_cost;
        pl.gas -= n.gas_cost;
        Unit& u = world.units_[ctx.source];
        u.morph_proto = n.spawn_proto;
        u.morph_timer = n.duration;
        u.morph_heal_life_frac = n.morph_heal_life_frac;
        u.morph_heal_shield_frac = n.morph_heal_shield_frac;
    }

    void use_calldown() {
        if (n.children.empty()) return;
        std::vector<uint32_t> stock;
        for (const Unit& u : world.units_)
            if (u.alive && u.player == ctx.origin && u.catalog_id == n.calldown_unit) stock.push_back(u.id);
        if (int32_t(stock.size()) < n.calldown_count) return;
        for (int32_t k = 0; k < n.calldown_count; ++k) {
            world.units_[stock[std::size_t(k)]].hp = Fixed();
            world.units_[stock[std::size_t(k)]].alive = false;
        }
        world.execute_effect(n.children[0], ctx, depth + 1);
    }

    void weapon_cooldown() {
        const uint32_t who = n.beh_on_caster ? ctx.source : ctx.target;
        if (who >= world.units_.size() || !world.units_[who].alive) return;
        Unit& t = world.units_[who];
        const Fixed period = (!n.wpn_cd_weapon.empty() && t.wpn2_id == n.wpn_cd_weapon) ? t.wpn2_period : t.wpn_period;
        t.cooldown = period * n.wpn_cd_fraction;
        t.cd_carry = Fixed();
    }

    void drain_energy() {
        if (ctx.target >= world.units_.size()) return;
        Unit& et = world.units_[ctx.target];
        const Fixed drain = et.energy < n.amount ? et.energy : n.amount;
        et.energy = et.energy - drain;
    }

    void weapon_damage() {
        const std::uint32_t hit = ctx.target < world.units_.size() ? world.units_[ctx.target].attributes & n.wpn_bonus_attr : 0;
        const Fixed amt = ctx.has_weapon ? ctx.wpn_amount : folded_damage(world, ctx.origin, n);
        const std::uint32_t battr = ctx.has_weapon ? ctx.wpn_bonus_attr : n.wpn_bonus_attr;
        const Fixed bamt = ctx.has_weapon ? ctx.wpn_bonus_amount : hit ? folded_bonus(world, ctx.origin, n, hit) : n.wpn_bonus_amount;
        if (amt.raw() <= 0) return;
        const Fixed ar = ctx.has_weapon ? ctx.wpn_armor_reduction : Fixed::from_int(1);
        const std::uint8_t sd = world.combat_.firing_death;
        const DamageSourceScope source_scope(world.combat_.damage_source, {n.frame_tag, world.combat_.damage_source.slot});
        if (n.death_code != 0) world.combat_.firing_death = n.death_code;
        world.apply_weapon_hit(ctx.target, amt, battr, bamt, ctx.source, ar);
        world.combat_.firing_death = sd;
    }

    void buff() {
        if (ctx.target >= world.units_.size()) return;
        Unit& tgt = world.units_[ctx.target];
        if (tgt.buff_timer.raw() <= 0) {
            tgt.wpn_damage = tgt.wpn_damage + n.amount;
            tgt.buff_damage = n.amount;
        }
        tgt.buff_timer = n.duration;
    }

    void modify_turret() {
        if (ctx.source >= world.units_.size()) return;
        for (std::size_t i = 0; i < world.combat_.turret_aims.size();) {
            if (world.combat_.turret_aims[i].unit == ctx.source) world.combat_.turret_aims.erase(world.combat_.turret_aims.begin() + long(i));
            else ++i;
        }
        if (n.turret_clear || ctx.target >= world.units_.size()) return;
        TurretAim a;
        a.unit = ctx.source;
        a.target = ctx.target;
        a.complete = n.impact;
        a.ctx = ctx;
        a.seq = ++world.combat_.turret_aim_seq;
        world.combat_.turret_aims.push_back(a);
    }

    void modify_energy() {
        if (ctx.target >= world.units_.size()) return;
        Unit& tgt = world.units_[ctx.target];
        const Fixed dmg = tgt.energy * n.energy_fraction;
        Fixed e = tgt.energy + n.vit_energy + tgt.energy_max * n.vit_energy_frac;
        if (e.raw() < 0) e = Fixed();
        if (e > tgt.energy_max) e = tgt.energy_max;
        tgt.energy = e;
        world.apply_spell_damage(ctx.target, dmg, ctx.source, n.armor_reduction);
    }

    void add_tracked_unit() {
        if (ctx.source >= world.units_.size() || ctx.target >= world.units_.size()) return;
        auto& list = world.units_[ctx.source].tracked_units;
        for (const auto& e : list)
            if (e.first == n.behavior_tag && e.second == ctx.target) return;
        if (n.track_max > 0) {
            int32_t held = 0;
            for (const auto& e : list)
                if (e.first == n.behavior_tag) ++held;
            if (held >= n.track_max) {
                if (!n.track_replace_oldest) return;
                for (auto it = list.begin(); it != list.end(); ++it)
                    if (it->first == n.behavior_tag) { list.erase(it); break; }
            }
        }
        list.emplace_back(n.behavior_tag, ctx.target);
    }

    void enum_magazine() {
        const uint32_t holder = n.mag_on_caster ? ctx.source : ctx.target;
        std::vector<std::pair<uint32_t, bool>> members;
        for (const Carrier& c : world.production_.carriers)
            if (c.carrier == holder)
                for (uint32_t id : c.wing)
                    if (id < world.units_.size() && world.units_[id].alive) members.emplace_back(id, world.units_[id].loaded);
        int32_t left = n.search_max_count > 0 ? n.search_max_count : INT32_MAX;
        for (const auto& m : members) {
            if (left <= 0) break;
            const EffectRef fx = m.second ? n.initial : n.impact;
            if (fx == kNoEffect) continue;
            --left;
            EffectContext mc = ctx;
            mc.target = m.first;
            mc.tx = world.units_[m.first].x;
            mc.ty = world.units_[m.first].y;
            mc.has_cast_point = false;
            world.execute_effect(fx, mc, depth + 1);
        }
    }

    void release_magazine() {
        const uint32_t who = n.mag_on_caster ? ctx.source : ctx.target;
        for (Carrier& c : world.production_.carriers)
            c.wing.erase(std::remove(c.wing.begin(), c.wing.end(), who), c.wing.end());
    }
};

void World::execute_effect(EffectRef ref, const EffectContext& ctx_in, int depth) {
    if (depth > kMaxEffectDepth) return;
    if (ref < 0 || ref >= EffectRef(effects_.size())) return;
    const EffectNode& n = effects_[ref];
    EffectContext framed;
    const bool reframed = n.frame_saved || n.ctx_frame != 0;
    if (reframed) EffectRun{*this, n, ctx_in, depth}.frame(framed);
    const EffectContext& ctx = reframed ? framed : ctx_in;
    if (n.kind == EffectKind::ApplyBehavior && n.beh_on_caster && ctx.target != ctx.source) {
        EffectContext self = ctx;
        self.target = ctx.source;
        execute_effect(ref, self, depth);
        return;
    }
    EffectRun run{*this, n, ctx, depth};
    if (!run.allowed()) return;
    const MarkAfter mark{n, ctx, units_, tick_};
    FxStop fx_stop;
    if (events_.presentation_log && n.fx_tag != 0 && n.kind != EffectKind::CreatePersistent) {
        fx_stop.start = log_effect_edge(n.fx_tag, false, 0, ctx);
        fx_stop.w = this;
        fx_stop.tag = n.fx_tag;
        fx_stop.c = &ctx;
    }
    switch (n.kind) {
        case EffectKind::Set:
            for (EffectRef c : n.children) execute_effect(c, ctx, depth + 1);
            return;
        case EffectKind::EnumArea: effect_enum_area(n, ctx, depth); return;
        case EffectKind::ModifyPlayer: run.modify_player(); return;
        case EffectKind::RandomPointInCircle: effect_random_point_in_circle(n, ctx, depth); return;
        case EffectKind::EnumTransport: run.enum_transport(); return;
        case EffectKind::Switch: run.switch_case(); return;
        case EffectKind::IssueOrder: effect_issue_order(n, ctx, depth); return;
        case EffectKind::CreateHealer: run.create_healer(); return;
        case EffectKind::Teleport: teleport_then(*this, n, ctx, [&] { effect_teleport(n, ctx); }, [&](EffectRef r, const EffectContext& c) { execute_effect(r, c, depth + 1); }); return;
        case EffectKind::LaunchMissile: effect_launch_missile(n, ctx, depth); return;
        case EffectKind::CreatePersistent: effect_create_persistent(n, ctx, depth); return;
        case EffectKind::CreateUnit: effect_create_unit(n, ctx, depth); return;
        case EffectKind::Reveal: effect_reveal(n, ctx, fx_stop); return;
        case EffectKind::Force: effect_force(n, ctx); return;
        case EffectKind::PhaseShift: effect_phase_shift(n, ctx); return;
        case EffectKind::Inject: effect_inject(n, ctx); return;
        case EffectKind::Morph: run.morph(); return;
        case EffectKind::Damage: effect_damage(n, ctx); return;
        case EffectKind::UseCalldown: run.use_calldown(); return;
        case EffectKind::RedirectPassengers: effect_redirect_passengers(n, ctx, depth); return;
        case EffectKind::WeaponCooldown: run.weapon_cooldown(); return;
        case EffectKind::ModifyVitals: effect_modify_vitals(n, ctx); return;
        case EffectKind::DrainEnergy: run.drain_energy(); return;
        case EffectKind::WeaponDamage: run.weapon_damage(); return;
        case EffectKind::Heal: heal_unit(ctx.target, n.amount); return;
        case EffectKind::Buff: run.buff(); return;
        case EffectKind::ApplyBehavior: effect_apply_behavior(n, ctx, depth, fx_stop); return;
        case EffectKind::DestroyPersistent: effect_destroy_persistent(n, ctx, depth); return;
        case EffectKind::CancelOrder: effect_cancel_order(n, ctx); return;
        case EffectKind::ModifyUnitFlags: effect_modify_unit_flags(n, ctx); return;
        case EffectKind::TransferBehavior: effect_transfer_behavior(n, ctx); return;
        case EffectKind::RemoveBehavior: effect_remove_behavior(n, ctx); return;
        case EffectKind::ModifyTurret: run.modify_turret(); return;
        case EffectKind::ModifyEnergy: run.modify_energy(); return;
        case EffectKind::AddTrackedUnit: run.add_tracked_unit(); return;
        case EffectKind::EnumMagazine: run.enum_magazine(); return;
        case EffectKind::ReleaseMagazine: run.release_magazine(); return;
    }
}

}
