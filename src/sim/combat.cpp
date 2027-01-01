#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>
#include <limits>

#include "omc/core/env_once.hpp"
#include "omc/sim/combat.hpp"
#include "omc/sim/rule_access.hpp"
#include "omc/sim/weapon.hpp"

namespace omc::sim {

namespace {

bool fights(const World& world, const Unit& u) {
    const OrderType now = u.orders.empty() ? OrderType::Idle : u.orders.front().type;
    if (now != OrderType::Idle && now != OrderType::Attack && now != OrderType::AttackMove && now != OrderType::HoldPosition &&
        now != OrderType::Patrol)
        return false;
    const uint32_t at = now == OrderType::Attack ? u.orders.front().target : u.target;
    if (!u.alive || at >= world.units().size()) return false;
    const Unit& t = world.units()[at];
    return t.alive && !world.is_neutral(t.player) && !world.are_allied(u.player, t.player);
}

bool priority_reach_old() {
    static const bool old = std::getenv("OMC_PRIORITY_REACH_OLD") != nullptr;
    return old;
}

struct Pick {
    uint32_t id = kNoTarget;
    Fixed key, tie;
    int32_t priority = 0, in_range = 0;
    bool worker = false, shunned = false;
};

bool beats(const Pick& a, const Pick& b, bool near_first, bool workers_last) {
    if (b.id == kNoTarget) return true;
    if (a.shunned != b.shunned) return b.shunned;
    if (workers_last && a.worker != b.worker) return b.worker;
    const int32_t first = near_first ? a.in_range - b.in_range : a.priority - b.priority;
    const int32_t second = near_first ? a.priority - b.priority : a.in_range - b.in_range;
    if (first != 0 || second != 0) return first > 0 || (first == 0 && second > 0);
    return a.key < b.key || (a.key == b.key && a.tie < b.tie);
}

bool harmless_worker(const World& world, const Unit& u) {
    static const bool every_worker = std::getenv("OMC_AI_WORKER_FIGHTS_OLD") != nullptr;
    if (!u.is_worker || every_worker) return u.is_worker;
    if (fights(world, u)) return false;
    if (u.orders.empty() || u.orders.front().type != OrderType::Repair) return true;
    const uint32_t mended = u.orders.front().target;
    return mended >= world.units().size() || !fights(world, world.units()[mended]);
}

}

uint32_t World::acquire_target(const Unit& u, Fixed max_range, bool leashed) const {
    if (power_disabled(u)) return kNoTarget;
    if (passive(u) || (rules_.acquire_skips_neutral && is_neutral(u.player) && !OMC_ENV_ONCE("OMC_NEUTRAL_ACQUIRE_OLD"))) return kNoTarget;
    Pick best, plain, walked_to;
    int32_t least = std::numeric_limits<int32_t>::max();
    const bool workers_last = u.player >= 0 && u.player < 32 && (rules_.workers_last_mask >> u.player & 1u);
    static const bool kScanBonusOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
    const bool sort_on = rules_.target_sort && u.target_sort != kTargetSortDefault;
    auto sort_key = [&](const Unit& o) -> Fixed {
        if (!sort_on) return Fixed();
        if (u.target_sort == kTargetSortLifeFractionLow)
            return o.hp_max.raw() > 0 ? o.hp / o.hp_max : Fixed::from_int(1);
        return Fixed();
    };
    for (const BehaviorInstance& b : u.behaviors)
        if (!kScanBonusOld && b.scan_bonus.raw() != 0 && (b.permanent || b.timer.raw() > 0) && !innate_switched_off(b)) max_range = max_range + b.scan_bonus;
    const bool bounded = max_range.raw() > 0;
    if (u.wpn_damage.raw() <= 0 && u.wpn2_damage.raw() <= 0 && !u.has_burrowed_wpn && !hosts_interceptors(u.id))
        return kNoTarget;
    const bool w1_ready = !weapon_disabled(u, u.wpn_tag) && (u.wpn_damage.raw() > 0 || u.has_burrowed_wpn || hosts_interceptors(u.id));
    const bool w2_ready = !weapon_disabled(u, u.wpn2_tag) && u.wpn2_damage.raw() > 0;
    const auto reach_first = [&] {
        if (priority_reach_old() || u.fire_while_moving || !RuleAccess::may_walk(*this, u)) return true;
        return u.target < units_.size() && units_[u.target].alive && RuleAccess::in_fire_range(*this, u, units_[u.target]);
    };
    const bool near_first = rules_.target_priority && reach_first();
    const Fixed range1 = priority_reach_old() ? u.wpn_range : RuleAccess::fire_range(*this, u, false);
    const Fixed range2 = priority_reach_old() ? u.wpn2_range : RuleAccess::fire_range(*this, u, true);
    const bool by_grid = in_step_ && grid_live_ && bounded;
    if (by_grid) {
        if (grid_audit_) grid_audit();
        const Fixed half = max_range + grid_max_radius_ + Fixed::from_int(1);
        static const bool kSortOld = std::getenv("OMC_ACQUIRE_SORT_OLD") != nullptr;
        if (kSortOld) grid_.query_sorted(u.x - half, u.y - half, u.x + half, u.y + half, grid_cands_);
        else {
            grid_cands_.clear();
            grid_.any_in(u.x - half, u.y - half, u.x + half, u.y + half, [&](uint32_t id) {
                if (units_[id].alive && !are_allied(units_[id].player, u.player)) grid_cands_.push_back(id);
                return false;
            });
            std::sort(grid_cands_.begin(), grid_cands_.end());
        }
    }
    const std::vector<uint32_t>& scan_list = by_grid ? grid_cands_ : scan_ids_;
    const size_t scan_n = in_step_ ? scan_list.size() : units_.size();
    static const bool kSightFirst = std::getenv("OMC_TARGET_SIGHT_OLD") != nullptr;
    const Unit* self = !kSightFirst && u.id < units_.size() && &units_[u.id] == &u ? &u : nullptr;
    for (size_t scan_k = 0; scan_k < scan_n; ++scan_k) {
        const Unit& o = units_[in_step_ ? scan_list[scan_k] : scan_k];
        if (!o.alive || are_allied(o.player, u.player)) continue;
        static const bool kRawOnlyOld = std::getenv("OMC_ACQUIRE_RAW_ONLY_OLD") != nullptr;
        if (o.resource_left > 0 && (kRawOnlyOld || is_neutral(o.player))) continue;
        if (rules_.acquire_skips_neutral && is_neutral(o.player)) continue;
        if (stance_any_ && passive_toward(u.player, o.player)) continue;
        if (o.loaded) continue;
        if (untargetable(o) || out_of_weapons(o)) continue;
        if (benign(o)) continue;
        if (leashed && RuleAccess::beyond_leash(*this, u, o)) continue;
        if (o.mimic_player >= 0 && are_allied(o.mimic_player, u.player)) continue;
        const uint32_t plane_bit = o.flying ? 2u : 1u;
        const bool w1 = w1_ready && (u.wpn_target_filter & plane_bit) != 0;
        const bool w2 = w2_ready && (u.wpn2_target_filter & plane_bit) != 0;
        if (!w1 && !w2) continue;
        if (u.zone_radius.raw() > 0) {
            if (o.flying) continue;
            const Fixed zx = o.x - u.zone_x, zy = o.y - u.zone_y;
            if (zx * zx + zy * zy > u.zone_radius * u.zone_radius) continue;
        }
        Fixed d2 = dist2(u, o);
        {
            const Fixed edges = u.radius + o.radius;
            const Fixed m1 = u.wpn_min_range + edges, m2 = u.wpn2_min_range + edges;
            const bool by_foot = min_range_by_footprint(o);
            const bool w1_fire = w1 && (u.wpn_min_range.raw() <= 0 ||
                                        (by_foot ? footprint_gap(o, u.x, u.y) >= u.wpn_min_range + u.radius : d2 >= m1 * m1));
            const bool w2_fire = w2 && (u.wpn2_min_range.raw() <= 0 ||
                                        (by_foot ? footprint_gap(o, u.x, u.y) >= u.wpn2_min_range + u.radius : d2 >= m2 * m2));
            if (!w1_fire && !w2_fire) continue;
        }
        if (bounded) {
            const Fixed reach = max_range + o.radius;
            if (d2 > sq(reach)) continue;
        }
        if (o.attributes & kAttrStructure) {
            static const bool kRefuseOld = std::getenv("OMC_ATTACK_REFUSE_OLD") != nullptr;
            const bool w1_ok = w1 && !u.wpn_acquire_no_structure && (kRefuseOld || !u.wpn_target_no_structure);
            const bool w2_ok = w2 && !u.wpn2_acquire_no_structure && (kRefuseOld || !u.wpn2_target_no_structure);
            if (!w1_ok && !w2_ok) continue;
        }
        const auto hidden = [&] {
            if ((o.burrowed || o.cloaked_effective()) && !detected_by(u.player, o)) return true;
            return rules_.fog_acquire && !visible_to(u.player, o, self);
        };
        if (kSightFirst && hidden()) continue;
        const Fixed key = sort_key(o);
        int32_t in_range = 0;
        if (rules_.target_priority) {
            Fixed range = w1 ? range1 : Fixed();
            if (w2) range = std::max(range, range2);
            in_range = d2 <= sq(range + u.radius + o.radius) || (range.raw() > 0 && RuleAccess::choice_in_reach(*this, u, o, range + u.radius + o.radius)) ? 1 : 0;
        }
        const bool worker = harmless_worker(*this, o);
        const int32_t pri = rules_.target_priority && (in_range || (!near_first && !worker)) ? o.target_priority : 0;
        Fixed tie = d2;
        if (u.acquire_sort == kAcquireSortByAngle) {
            const Fixed bearing = fixed_atan2(o.y - u.y, o.x - u.x);
            int32_t err = (bearing - u.facing).raw() % trig_detail::kTwoPi;
            if (err > trig_detail::kPi) err -= trig_detail::kTwoPi;
            else if (err < -trig_detail::kPi) err += trig_detail::kTwoPi;
            tie = Fixed::from_raw(err < 0 ? -err : err);
        } else if (u.acquire_sort == kAcquireSortByDistanceFromTarget && u.target < units_.size() &&
                   units_[u.target].alive && u.target != o.id) {
            const Fixed tx = units_[u.target].x - o.x, ty = units_[u.target].y - o.y;
            tie = tx * tx + ty * ty;
        }
        const Pick next{o.id, key, tie, pri, in_range, worker, !in_range && !priority_reach_old() && RuleAccess::shunned(*this, u, o)};
        if (!near_first && !worker && !next.shunned && (kSightFirst || !hidden())) {
            least = std::min(least, pri);
            if (o.id == u.target) walked_to = next;
        }
        Pick nearest = next;
        nearest.priority = in_range ? pri : 0;
        const bool better = beats(next, best, near_first, workers_last);
        const bool nearer = !near_first && !workers_last && beats(nearest, plain, true, false);
        if ((better || nearer) && (kSightFirst || !hidden())) {
            if (better) best = next;
            if (nearer) plain = nearest;
        }
    }
    static const bool kWaverOld = std::getenv("OMC_PASSING_WAVER_OLD") != nullptr;
    const bool passes_lesser = rules_.target_priority && !kWaverOld && walked_to.id != kNoTarget && !best.in_range && walked_to.priority == best.priority && least < best.priority;
    return plain.worker ? plain.id : passes_lesser ? walked_to.id : best.id;
}

void World::apply_weapon_fire(uint32_t attacker, uint32_t target, Fixed w_dmg, uint32_t w_battr,
                              Fixed w_bamt, int hits, Fixed w_ar, std::uint8_t w_slot) {
    if (attacker >= units_.size() || target >= units_.size()) return;
    if (w_slot == 1 ? units_[attacker].wpn2_whole_tree : units_[attacker].wpn_whole_tree) {
        if (events_.hit_log.size() < 4096)
            events_.hit_log.push_back({attacker, target, w_slot, units_[target].x, units_[target].y, w_dmg,
                                units_[target].shields.raw() > 0});
        if (events_.event_tap && events_.tap_hits.size() < 4096 && !damage_events_old())
            events_.tap_hits.push_back({attacker, target, w_slot, units_[target].x, units_[target].y, w_dmg, units_[target].shields.raw() > 0});
        EffectContext ctx;
        ctx.source = units_[attacker].id;
        ctx.target = units_[target].id;
        ctx.origin = units_[attacker].player;
        ctx.sx = units_[attacker].x;
        ctx.sy = units_[attacker].y;
        ctx.tx = units_[target].x;
        ctx.ty = units_[target].y;
        ctx.marker = ++effect_state_.marker_seq;
        execute_effect(w_slot == 1 ? units_[attacker].wpn2_side_fx : units_[attacker].wpn_side_fx, ctx);
        return;
    }
    const std::int16_t st = w_slot == 1 ? units_[attacker].wpn2_strikes : units_[attacker].wpn_strikes;
    const Fixed delay = w_slot == 1 ? units_[attacker].wpn2_delay : units_[attacker].wpn_delay;
    const bool table = st >= 0 && hits > 1 && std::size_t(st) < combat_.strike_tables.size() &&
                       combat_.strike_tables[std::size_t(st)].size() == std::size_t(hits);
    if (delay.raw() > 0) {
        if (table) {
            const std::vector<Fixed>& at = combat_.strike_tables[std::size_t(st)];
            const Fixed per = w_dmg / Fixed::from_int(hits);
            for (int k = 0; k < hits; ++k)
                combat_.pending_strikes.push_back({attacker, target, k == hits - 1 ? w_dmg - per * Fixed::from_int(hits - 1) : per,
                                            w_bamt, w_ar, delay + dt() + (k == 0 ? Fixed() : at[std::size_t(k)]), w_battr, w_slot, 1});
        } else {
            combat_.pending_strikes.push_back({attacker, target, w_dmg, w_bamt, w_ar, delay + dt(), w_battr, w_slot, hits});
        }
    } else if (table) {
        const std::vector<Fixed>& at = combat_.strike_tables[std::size_t(st)];
        const Fixed per = w_dmg / Fixed::from_int(hits);
        apply_weapon_fire_core(attacker, target, per, w_battr, w_bamt, 1, w_ar, w_slot);
        for (int k = 1; k < hits; ++k)
            combat_.pending_strikes.push_back({attacker, target, k == hits - 1 ? w_dmg - per * Fixed::from_int(hits - 1) : per,
                                        w_bamt, w_ar, at[std::size_t(k)], w_battr, w_slot});
    } else {
        apply_weapon_fire_core(attacker, target, w_dmg, w_battr, w_bamt, hits, w_ar, w_slot);
    }
    const EffectRef side = w_slot == 1 ? units_[attacker].wpn2_side_fx : units_[attacker].wpn_side_fx;
    if (side < 0 || !units_[target].alive || !units_[attacker].alive) return;
    EffectContext ctx;
    ctx.source = units_[attacker].id;
    ctx.target = units_[target].id;
    ctx.origin = units_[attacker].player;
    execute_effect(side, ctx);
}

static Fixed line_edge(const Unit& victim) {
    static const bool centre_old = std::getenv("OMC_LINE_SPLASH_CENTRE_OLD") != nullptr;
    return centre_old ? Fixed() : victim.radius;
}

static PendingSpawn attack_spawn(const Unit& u, const Unit& at) {
    PendingSpawn s{u.attack_spawn_proto, u.attack_spawn_count, at.x, at.y, u.player};
    s.creator = u.id;
    return s;
}

void World::apply_weapon_fire_core(uint32_t attacker, uint32_t target, Fixed w_dmg, uint32_t w_battr,
                             Fixed w_bamt, int hits, Fixed w_ar, std::uint8_t w_slot) {
    Unit& u = units_[attacker];
    const ValueScope<std::uint8_t> death_scope(combat_.firing_death, w_slot == 1 ? u.wpn2_death : u.wpn_death);
    const DamageSourceScope source_scope(combat_.damage_source, {0, w_slot});
    if (events_.hit_log.size() < 4096)
        events_.hit_log.push_back({attacker, target, w_slot, units_[target].x, units_[target].y, w_dmg,
                            units_[target].shields.raw() > 0});
    if (events_.event_tap && events_.tap_hits.size() < 4096)
        events_.tap_hits.push_back({attacker, target, w_slot, units_[target].x, units_[target].y, w_dmg,
                             units_[target].shields.raw() > 0});
    if (u.deals_no_damage) return;
    struct KindScope {
        std::uint8_t& k; std::uint8_t saved;
        KindScope(std::uint8_t& ref, std::uint8_t v) : k(ref), saved(ref) { k = v; }
        ~KindScope() { k = saved; }
    } kind_scope(combat_.hit_kind, w_slot == 1 ? u.wpn2_kind : u.wpn_kind);
    const ValueScope<std::uint32_t> shield_scope(combat_.reaches_shielded, ((w_slot == 1 ? u.wpn2_target_filter : u.wpn_target_filter) & kFilterShielded) != 0 ? target : kNoTarget);
    Unit& tgt = units_[target];
    const uint32_t atk = target;
    const Fixed primary_dmg =
        u.behaviors.empty() ? w_dmg : w_dmg + behavior_weapon_bonus(u, tgt.attributes);
    static const bool kSlotEffectOld = std::getenv("OMC_WEAPON_SLOT_AREA_OLD") != nullptr;
    if (u.wpn_effect >= 0 && (w_slot == 0 || kSlotEffectOld)) {
        const int n = (rules_.multi_hit_armor && hits > 1) ? hits : 1;
        const Fixed per = primary_dmg / Fixed::from_int(n);
        Fixed dacc;
        for (int k = 0; k < n; ++k) {
            const bool last = (k == n - 1);
            EffectContext ctx;
            ctx.source = u.id;
            ctx.target = tgt.id;
            ctx.origin = u.player;
            ctx.has_weapon = true;
            ctx.wpn_amount = last ? (primary_dmg - dacc) : per;
            ctx.wpn_bonus_attr = w_battr;
            ctx.wpn_bonus_amount = w_bamt;
            ctx.wpn_armor_reduction = w_ar;
            dacc = dacc + per;
            execute_effect(u.wpn_effect, ctx);
        }
    } else if (rules_.multi_hit_armor && hits > 1) {
        const Fixed per = primary_dmg / Fixed::from_int(hits);
        Fixed dacc;
        for (int k = 0; k < hits; ++k) {
            const bool last = (k == hits - 1);
            const Fixed h = last ? (primary_dmg - dacc) : per;
            dacc = dacc + per;
            apply_weapon_hit(tgt.id, h, w_battr, w_bamt, u.id, w_ar);
        }
    } else {
        apply_weapon_hit(tgt.id, primary_dmg, w_battr, w_bamt, u.id, w_ar);
    }
    if (u.attack_spawn_proto >= 0 && u.attack_spawn_count > 0 &&
        u.attack_spawn_proto < int32_t(spawn_protos_.size()))
        effect_state_.pending_spawns.push_back(attack_spawn(u, tgt));
    const Fixed w_btot = w_bamt * Fixed::from_int(hits);
    static const bool kSlotAreaOld = std::getenv("OMC_WEAPON_SLOT_AREA_OLD") != nullptr;
    static const bool kCleaveOld = std::getenv("OMC_CLEAVE_BANDS_OLD") != nullptr;
    const bool second_slot = w_slot == 1 && !kSlotAreaOld;
    const Unit::WeaponArea area = second_slot ? u.wpn2_area : u.first_area();
    const bool suppress_splash = area.no_splash_radius.raw() > 0 && tgt.radius >= area.no_splash_radius;
    const int splash_level = area.splash_same_cliff ? cliff_level_at(tgt.x, tgt.y) : -1;
    auto off_level = [&](const Unit& o) { return splash_level >= 0 && !o.flying && cliff_level_at(o.x, o.y) != splash_level; };
    if (area.splash_outer.raw() > 0 && !suppress_splash) {
        const Fixed tx = tgt.x, ty = tgt.y;
        for (size_t k_o = 0, n_o = scan_count(); k_o < n_o; ++k_o) {
            Unit& o = units_[scan_id(k_o)];
            if (!o.alive || o.id == atk || !splash_hits(u, area, o) || off_level(o)) continue;
            if (o.loaded || o.burrowed || o.in_gas_structure) continue;
            const Fixed dx = o.x - tx, dy = o.y - ty;
            const Fixed d2 = dx * dx + dy * dy;
            const Fixed ri = area.splash_inner + o.radius, rm = area.splash_mid + o.radius, ro = area.splash_outer + o.radius;
            Fixed frac;
            if (d2 <= ri * ri) frac = area.splash_inner_frac;
            else if (d2 <= rm * rm) frac = area.splash_mid_frac;
            else if (d2 <= ro * ro) frac = area.splash_outer_frac;
            else continue;
            { const std::uint8_t sk = combat_.hit_kind; combat_.hit_kind = kDamageKindSplash; apply_weapon_hit(o.id, w_dmg * frac, w_battr, w_btot * frac, u.id, w_ar); combat_.hit_kind = sk; }
        }
    }
    if (area.splash_line_count > 0) {
        const Fixed tx = tgt.x, ty = tgt.y;
        for (size_t k_o = 0, n_o = scan_count(); k_o < n_o; ++k_o) {
            Unit& o = units_[scan_id(k_o)];
            if (!o.alive || o.id == atk || !splash_hits(u, area, o) || off_level(o)) continue;
            if (o.loaded || o.burrowed || o.flying || o.in_gas_structure) continue;
            if (in_line_splash(u.x, u.y, tx, ty, area.splash_line_first, area.splash_line_step,
                               area.splash_line_count, area.splash_line_radius + line_edge(o), o.x, o.y,
                               area.splash_line_from_source))
                { const std::uint8_t sk = combat_.hit_kind; combat_.hit_kind = kDamageKindSplash; apply_weapon_hit(o.id, w_dmg, w_battr, w_btot, u.id, w_ar); combat_.hit_kind = sk; }
        }
    }
    if (area.arc_radius[0].raw() > 0 || area.arc_radius[1].raw() > 0) {
        const Fixed tx = tgt.x, ty = tgt.y;
        for (size_t k_o = 0, n_o = scan_count(); k_o < n_o; ++k_o) {
            Unit& o = units_[scan_id(k_o)];
            if (!o.alive || o.id == atk || !splash_hits(u, area, o) || off_level(o)) continue;
            if (o.loaded || o.burrowed || o.flying || o.in_gas_structure) continue;
            Fixed frac;
            for (int k = 0; k < 2; ++k) {
                if (area.arc_radius[k].raw() <= 0 || area.arc_frac[k].raw() <= 0) continue;
                if (kCleaveOld) {
                    if (in_arc(u.x, u.y, tx, ty, area.arc_radius[k], area.arc_cos[k], o.x, o.y))
                        frac = frac + area.arc_frac[k];
                } else if (in_cleave(u.x, u.y, tx, ty, u.radius, area.arc_radius[k], area.arc_cos[k], o.radius, o.x, o.y)) {
                    frac = area.arc_frac[k];
                    break;
                }
            }
            if (frac.raw() > 0)
                { const std::uint8_t sk = combat_.hit_kind; combat_.hit_kind = kDamageKindSplash; apply_weapon_hit(o.id, w_dmg * frac, w_battr, w_btot * frac, u.id, w_ar); combat_.hit_kind = sk; }
        }
    }
    if (area.bounce_count > 0 && area.bounce_range.raw() > 0) {
        const std::uint32_t n = std::uint32_t(units_.size());
        std::vector<std::uint8_t> hit(n, 0);
        if (atk < n) hit[atk] = 1;
        std::uint32_t from = atk;
        const std::int64_t r2 = std::int64_t(area.bounce_range.raw()) * std::int64_t(area.bounce_range.raw());
        const int nb = area.bounce_count < Unit::kMaxBounce ? area.bounce_count : Unit::kMaxBounce;
        const std::uint32_t bounce_filter = second_slot ? u.wpn2_target_filter : u.wpn_target_filter;
        for (int b = 0; b < nb; ++b) {
            const Unit& src = units_[from];
            const Fixed fx = src.x, fy = src.y;
            std::uint32_t best = kNoTarget;
            std::int64_t best_d2 = 0;
            for (std::uint32_t i = 0; i < n; ++i) {
                if (hit[i]) continue;
                const Unit& o = units_[i];
                if (!o.alive || are_allied(o.player, u.player)) continue;
                if (o.loaded || o.burrowed || o.in_gas_structure) continue;
                const std::uint32_t plane_bit = o.flying ? 2u : 1u;
                if ((bounce_filter & plane_bit) == 0) continue;
                const std::int64_t dx = std::int64_t((o.x - fx).raw()), dy = std::int64_t((o.y - fy).raw());
                const std::int64_t d2 = dx * dx + dy * dy;
                if (d2 > r2) continue;
                if (best == kNoTarget || d2 < best_d2) {
                    best = i;
                    best_d2 = d2;
                }
            }
            if (best == kNoTarget) break;
            apply_weapon_hit(best, area.bounce_amount[b], 0u, Fixed(), u.id, w_ar);
            hit[best] = 1;
            from = best;
        }
    }
}

void World::step_point_defense(Fixed dt) {
    (void)dt;
    if (!rules_.point_defense_enabled || combat_.pending_hits.empty()) return;
    for (size_t k_d = 0, n_d = scan_count(); k_d < n_d; ++k_d) {
        const Unit& d = units_[scan_id(k_d)];
        if (!d.alive || d.point_defense_radius.raw() <= 0 || d.point_defense_max <= 0) continue;
        const std::int64_t r2 =
            std::int64_t(d.point_defense_radius.raw()) * std::int64_t(d.point_defense_radius.raw());
        std::vector<std::pair<std::int64_t, std::size_t>> cand;
        for (std::size_t i = 0; i < combat_.pending_hits.size(); ++i) {
            PendingHit& p = combat_.pending_hits[i];
            if (p.life.raw() <= 0) continue;
            if (p.attacker >= units_.size()) continue;
            if (are_allied(units_[p.attacker].player, d.player)) continue;
            const std::int64_t dx = std::int64_t((p.px - d.x).raw()), dy = std::int64_t((p.py - d.y).raw());
            const std::int64_t dd = dx * dx + dy * dy;
            if (dd > r2) continue;
            cand.emplace_back(dd, i);
        }
        std::stable_sort(cand.begin(), cand.end(),
                         [](const auto& a, const auto& b) { return a.first < b.first; });
        int killed = 0;
        for (const auto& c : cand) {
            if (killed >= d.point_defense_max) break;
            combat_.pending_hits[c.second].life = Fixed();
            ++killed;
        }
    }
}

void World::step_windup(Fixed dt) {
    if (!rules_.attack_windup) return;
    const std::uint32_t n = std::uint32_t(units_.size());
    for (std::uint32_t i = 0; i < n; ++i) {
        Unit& u = units_[i];
        if (u.free_shot.timer.raw() > 0) RuleAccess::step_free_shot(*this, u, dt);
        if (u.windup_timer.raw() <= 0) continue;
        u.windup_timer = u.windup_timer - unit_dt(u, dt);
        if (u.windup_timer.raw() > 0) continue;
        u.windup_timer = Fixed();
        const std::uint32_t t = u.windup_target;
        u.windup_target = kNoTarget;
        const Fixed ps = u.windup_ps;
        u.windup_ps = Fixed();
        const Fixed slop_reach = u.windup_reach;
        u.windup_reach = Fixed();
        if (slop_reach.raw() > 0 && u.alive && t < units_.size() && units_[t].alive) {
            const Fixed reach = slop_reach + u.radius + units_[t].radius;
            if (!within_reach(nav_, u, units_[t], reach)) {
                (u.split_fire && u.windup_slot == 1 ? u.wpn2_cooldown : u.cooldown) = Fixed();
                u.backswing_timer = Fixed();
                continue;
            }
        }
        if (u.alive && t < units_.size() && units_[t].alive) {
            if (rules_.projectile_travel && ps.raw() > 0)
                queue_projectile(i, u.x, u.y, t, ps, u.windup_dmg, u.windup_battr, u.windup_bamt, u.windup_ar,
                                 u.windup_hits, u.windup_slot);
            else
                apply_weapon_fire(i, t, u.windup_dmg, u.windup_battr, u.windup_bamt, u.windup_hits,
                                  u.windup_ar, u.windup_slot);
            if (rules_.backswing &&
                (u.orders.empty() || u.orders.front().type != OrderType::Move))
                u.backswing_timer = u.windup_bs + dt;
        }
    }
}

void World::queue_projectile(std::uint32_t attacker, Fixed px, Fixed py, std::uint32_t target, Fixed speed,
                             Fixed dmg, std::uint32_t battr, Fixed bamt, Fixed ar, int hits,
                             std::uint8_t slot) {
    Fixed accel, vmax, pre;
    Fixed dist;
    if (target < units_.size()) {
        const Fixed fdx = units_[target].x - px, fdy = units_[target].y - py;
        dist = isqrt(fdx * fdx + fdy * fdy);
    }
    if (rules_.accelerating_movers && attacker < units_.size()) {
        const Unit& a = units_[attacker];
        const Unit::WeaponMover* mv = slot == 1 ? a.wpn2_movers : a.wpn_movers;
        const int n = slot == 1 ? a.wpn2_mover_count : a.wpn_mover_count;
        if (n > 0) {
            int pick = n - 1;
            for (int k = 0; k < n; ++k)
                if (mv[k].range_lte.raw() <= 0 || dist <= mv[k].range_lte) { pick = k; break; }
            if (mv[pick].speed.raw() > 0 || mv[pick].max_speed.raw() > 0) {
                speed = mv[pick].speed.raw() > 0 ? mv[pick].speed : mv[pick].max_speed;
                accel = mv[pick].accel;
                vmax = mv[pick].max_speed.raw() > 0 ? mv[pick].max_speed : speed;
                pre = mv[pick].pre;
            }
        }
    }
    Fixed flife = Fixed::from_int(1);
    if (target < units_.size()) flife = dist * Fixed::from_int(4) / speed + Fixed::from_int(1) + pre;
    combat_.pending_hits.push_back({attacker, target, px, py, speed, dmg, battr, bamt, flife, ar, hits, slot, px, py, accel, vmax, tick_, pre});
}

void World::step_strikes(Fixed dt) {
    if (combat_.pending_strikes.empty()) return;
    static const bool kFloor = std::getenv("OMC_STRIKE_FLOOR_OLD") == nullptr;
    std::vector<PendingStrike> due;
    std::size_t w = 0;
    for (std::size_t r = 0; r < combat_.pending_strikes.size(); ++r) {
        PendingStrike p = combat_.pending_strikes[r];
        if (p.attacker >= units_.size() || p.target >= units_.size() || !units_[p.target].alive) continue;
        p.wait = p.wait - dt;
        if (p.wait.raw() <= 0 || (kFloor && p.wait < dt)) due.push_back(p);
        else combat_.pending_strikes[w++] = p;
    }
    combat_.pending_strikes.resize(w);
    for (const PendingStrike& p : due)
        if (units_[p.target].alive) apply_weapon_fire_core(p.attacker, p.target, p.dmg, p.battr, p.bamt, p.hits, p.ar, p.slot);
}

void World::step_projectiles(Fixed dt) {
    if (combat_.pending_hits.empty()) return;
    std::size_t w = 0;
    for (std::size_t r = 0; r < combat_.pending_hits.size(); ++r) {
        PendingHit p = combat_.pending_hits[r];
        if (p.attacker >= units_.size() || p.target >= units_.size() || !units_[p.target].alive)
            continue;
        static const bool kStartOld = std::getenv("OMC_MISSILE_START_OLD") != nullptr;
        if (!kStartOld && in_step_ && tick_ - p.born < 2) {
            combat_.pending_hits[w++] = p;
            continue;
        }
        p.life = p.life - dt;
        if (p.life.raw() <= 0) continue;
        if (p.pre.raw() > 0) {
            p.pre = p.pre - dt;
            combat_.pending_hits[w++] = p;
            continue;
        }
        const Unit& t = units_[p.target];
        const Fixed step = p.speed * dt;
        const Fixed dx = t.x - p.px, dy = t.y - p.py;
        const Fixed d2 = dx * dx + dy * dy;
        const Fixed reach = kStartOld ? step : step + step / Fixed::from_int(4);
        if (d2 <= reach * reach) {
            apply_weapon_fire(p.attacker, p.target, p.dmg, p.battr, p.bamt, p.hits, p.ar, p.slot);
            continue;
        }
        const Fixed d = isqrt(d2);
        if (d.raw() > 0) {
            p.px = p.px + dx * step / d;
            p.py = p.py + dy * step / d;
        }
        if (p.accel.raw() > 0) {
            p.speed = p.speed + p.accel * dt;
            if (p.speed > p.vmax) p.speed = p.vmax;
        }
        combat_.pending_hits[w++] = p;
    }
    combat_.pending_hits.resize(w);
}

void World::step_effect_missiles(Fixed dt) {
    if (combat_.pending_effects.empty()) return;
    std::vector<PendingEffect> landing;
    std::size_t w = 0;
    for (std::size_t r = 0; r < combat_.pending_effects.size(); ++r) {
        PendingEffect p = combat_.pending_effects[r];
        static const bool kFlightOld = std::getenv("OMC_EFFECT_FLIGHT_OLD") != nullptr;
        if (!kFlightOld && p.hold && in_step_) {
            if (tick_ - p.born < 2 || p.remaining > dt + dt / Fixed::from_int(4)) {
                if (tick_ - p.born >= 2) p.remaining = p.remaining - dt;
                static const bool kCarryHoldOld = std::getenv("OMC_CARRY_HOLD_OLD") != nullptr;
                if (!kCarryHoldOld && p.carry < units_.size() && units_[p.carry].alive && p.flight.raw() > 0) {
                    Fixed ix = p.ctx.tx, iy = p.ctx.ty;
                    if (p.home && p.ctx.target < units_.size() && units_[p.ctx.target].alive) {
                        ix = units_[p.ctx.target].x;
                        iy = units_[p.ctx.target].y;
                    }
                    const Fixed f = (p.flight - p.remaining) / p.flight;
                    carry_missile_to(p.carry, p.lx + (ix - p.lx) * f, p.ly + (iy - p.ly) * f);
                }
                combat_.pending_effects[w++] = p;
                continue;
            }
            landing.push_back(p);
            continue;
        }
        p.remaining = p.remaining - dt;
        if (p.remaining.raw() > 0) {
            if (p.carry < units_.size() && units_[p.carry].alive && p.flight.raw() > 0) {
                Fixed ix = p.ctx.tx, iy = p.ctx.ty;
                if (p.home && p.ctx.target < units_.size() && units_[p.ctx.target].alive) {
                    ix = units_[p.ctx.target].x;
                    iy = units_[p.ctx.target].y;
                }
                const Fixed f = (p.flight - p.remaining) / p.flight;
                carry_missile_to(p.carry, p.lx + (ix - p.lx) * f, p.ly + (iy - p.ly) * f);
            }
            combat_.pending_effects[w++] = p;
            continue;
        }
        landing.push_back(p);
    }
    combat_.pending_effects.resize(w);
    for (PendingEffect& p : landing) {
        if (p.home && p.ctx.target < units_.size() && units_[p.ctx.target].alive) {
            p.ctx.tx = units_[p.ctx.target].x;
            p.ctx.ty = units_[p.ctx.target].y;
        }
        if (p.carry < units_.size() && units_[p.carry].alive) carry_missile_to(p.carry, p.ctx.tx, p.ctx.ty);
        if (p.impact == kNoEffect) continue;
        if (p.home && p.interrupt != kNoEffect && p.ctx.target < units_.size() && !units_[p.ctx.target].alive) {
            execute_effect(p.interrupt, p.ctx);
            continue;
        }
        execute_effect(p.impact, p.ctx);
    }
}

Fixed World::reload_after_shot(const Unit& u, Fixed period, Fixed rd_min, Fixed rd_max) {
    Fixed mult = u.atk_speed_mult * innate_attack_speed(u);
    if (mult.raw() > 0 && mult.raw() != Fixed::from_int(1).raw()) {
        if (mult < Fixed::from_ratio(1, 4)) mult = Fixed::from_ratio(1, 4);
        if (mult > Fixed::from_int(128)) mult = Fixed::from_int(128);
    }
    Fixed cd = (mult.raw() == Fixed::from_int(1).raw() || mult.raw() <= 0) ? period : period / mult;
    if (rd_min.raw() != 0 || rd_max.raw() != 0) {
        const Fixed u01 = Fixed::from_ratio(int(rng_.below(4096)), 4096);
        cd = cd + rd_min + (rd_max - rd_min) * u01;
        if (cd.raw() < 0) cd = Fixed();
    }
    return cd;
}

void World::step_bunker_fire(Fixed dt) {
    for (size_t k_ti = 0; k_ti < scan_ids_.size(); ++k_ti) {
        const uint32_t ti = scan_ids_[k_ti];
        if (!units_[ti].alive || !units_[ti].attack_relay || units_[ti].cargo_space <= 0) continue;
        const Fixed bx = units_[ti].x, by = units_[ti].y, bonus = units_[ti].relay_range_bonus;
        for (size_t k_pi = 0; k_pi < scan_ids_.size(); ++k_pi) {
            const uint32_t pi = scan_ids_[k_pi];
            Unit& p = units_[pi];
            if (!p.alive || !p.loaded || p.transport_id != ti) continue;
            static const bool kFilterOld = std::getenv("OMC_RELAY_FILTER_OLD") != nullptr;
            if ((p.wpn_damage.raw() <= 0 && (kFilterOld || p.wpn2_damage.raw() <= 0)) || p.is_worker) continue;
            if (p.split_fire && !kFilterOld && !OMC_ENV_ONCE("OMC_HOLD_SLOTS_OLD")) {
                RuleAccess::fire_split_from_hold(*this, pi, ti, dt);
                continue;
            }
            if (p.cooldown.raw() > 0) {
                p.cooldown = p.cooldown - unit_dt(p, dt);
                if (p.cooldown.raw() < 0) p.cooldown = Fixed();
                continue;
            }
            if (!kFilterOld) {
                fire_from_hold(uint32_t(pi), uint32_t(ti));
                continue;
            }
            const Fixed blind = weapon_range_bonus(p) + (p.wpn_melee ? Fixed() : ranged_range_bonus(p));
            if (blind.raw() < 0 && p.wpn_range + blind <= Fixed()) continue;
            const Fixed reach = p.wpn_range + bonus;
            uint32_t best = kNoTarget;
            Fixed best_d2;
            for (size_t k_ei = 0; k_ei < scan_ids_.size(); ++k_ei) {
                const uint32_t ei = scan_ids_[k_ei];
                const Unit& e = units_[ei];
                if (!e.alive || e.loaded || e.in_gas_structure || are_allied(e.player, p.player)) continue;
                const Fixed dx = e.x - bx, dy = e.y - by, r = reach + e.radius;
                const Fixed d2 = dx * dx + dy * dy;
                if (d2 > r * r) continue;
                if (best == kNoTarget || d2 < best_d2) { best = ei; best_d2 = d2; }
            }
            if (best == kNoTarget) continue;
            apply_weapon_fire(pi, best, p.wpn_damage, p.wpn_bonus_attr, p.wpn_bonus_amount, p.wpn_hits,
                              p.wpn_armor_reduction, 0);
            if (events_.launch_log.size() < 4096) events_.launch_log.push_back({pi, best, 0});
            p.cooldown = reload_after_shot(p, p.wpn_period, p.wpn_random_delay_min, p.wpn_random_delay_max);
        }
    }
}

bool World::start_heal(std::uint32_t caster, std::uint32_t target, Fixed heal_rate, Fixed drain_factor,
                       Fixed range, HealVital vital) {
    if (caster >= units_.size() || target >= units_.size() || caster == target) return false;
    const Unit& c = units_[caster];
    const Unit& t = units_[target];
    const bool full = vital == HealVital::Shields ? (t.shields_max.raw() <= 0 || t.shields >= t.shields_max)
                                                  : t.hp >= t.hp_max;
    if (!c.alive || !t.alive || full) return false;
    for (HealerInstance& h : effect_state_.healers)
        if (h.caster == caster && h.target == target) {
            h.vital = vital;
            h.heal_rate = heal_rate;
            h.drain_factor = drain_factor;
            h.range = range;
            return true;
        }
    effect_state_.healers.push_back(HealerInstance{caster, target, heal_rate, drain_factor, range, vital});
    return true;
}

bool World::stop_heal(std::uint32_t caster) {
    const std::size_t before = effect_state_.healers.size();
    effect_state_.healers.erase(std::remove_if(effect_state_.healers.begin(), effect_state_.healers.end(),
                                  [caster](const HealerInstance& h) { return h.caster == caster; }),
                   effect_state_.healers.end());
    return effect_state_.healers.size() != before;
}

void World::step_healers(Fixed dt) {
    for (size_t i = 0; i < effect_state_.healers.size();) {
        HealerInstance& h = effect_state_.healers[i];
        bool retire = h.caster >= units_.size() || h.target >= units_.size();
        if (!retire) {
            Unit& c = units_[h.caster];
            Unit& t = units_[h.target];
            const bool shields = h.vital == HealVital::Shields;
            if (!c.alive || !t.alive || (shields ? t.shields >= t.shields_max : t.hp >= t.hp_max))
                retire = true;
            else {
                const Fixed reach = h.range + c.radius + t.radius;
                if (h.range.raw() > 0 && !within_reach(nav_, c, t, reach)) {
                    retire = true;
                } else {
                    const Fixed heal = h.heal_rate * dt;
                    const Fixed cost = heal * h.drain_factor;
                    if (c.energy_max.raw() > 0 && c.energy < cost) {
                        retire = true;
                    } else {
                        if (c.energy_max.raw() > 0) c.energy = c.energy - cost;
                        Fixed& v = shields ? t.shields : t.hp;
                        const Fixed vmax = shields ? t.shields_max : t.hp_max;
                        Fixed nh = v + heal;
                        if (nh > vmax) nh = vmax;
                        v = nh;
                    }
                }
            }
        }
        if (retire)
            effect_state_.healers.erase(effect_state_.healers.begin() + i);
        else
            ++i;
    }
}

bool World::weapon_tree_ready(const Unit& u, uint32_t target, std::uint8_t slot) const {
    static const bool kGateOld = std::getenv("OMC_WEAPON_TREE_GATE_OLD") != nullptr;
    if (kGateOld || !(slot == 1 ? u.wpn2_whole_tree : u.wpn_whole_tree) || target >= units_.size()) return true;
    const EffectRef r = slot == 1 ? u.wpn2_side_fx : u.wpn_side_fx;
    if (r < 0 || std::size_t(r) >= effects_.size()) return true;
    EffectContext ctx;
    ctx.source = u.id;
    ctx.target = target;
    ctx.origin = u.player;
    ctx.sx = u.x;
    ctx.sy = u.y;
    ctx.tx = units_[target].x;
    ctx.ty = units_[target].y;
    for (const EffectRef c : effects_[std::size_t(r)].children) {
        if (c < 0 || std::size_t(c) >= effects_.size()) continue;
        const EffectNode& n = effects_[std::size_t(c)];
        for (const std::uint16_t root : n.validator_roots)
            if (!validator_passes(n.validators, root, ctx)) return false;
    }
    return true;
}

bool World::launch_nova(uint32_t caster, Fixed tx, Fixed ty) {
    if (production_.nova_launch_reg.empty() || caster >= units_.size() || !units_[caster].alive) return false;
    auto it = production_.nova_launch_reg.find(units_[caster].catalog_id);
    if (it == production_.nova_launch_reg.end()) return false;
    const NovaArm& a = it->second;
    if (ability_cooldown_left(caster, kNovaCooldownSlot).raw() > 0) return false;
    Nova n;
    n.x = units_[caster].x;
    n.y = units_[caster].y;
    n.tx = tx;
    n.ty = ty;
    n.speed = a.speed;
    n.radius = a.radius;
    n.damage = a.damage;
    n.shield_bonus = a.shield_bonus;
    n.remaining = a.duration.raw() > 0 ? a.duration : Fixed::from_int(3);
    n.duration = n.remaining;
    n.owner = units_[caster].player;
    n.caster = caster;
    n.active = true;
    production_.novas.push_back(n);
    if (a.cooldown.raw() > 0) arm_ability_cooldown(caster, kNovaCooldownSlot, a.cooldown);
    return true;
}

std::vector<World::NovaBody> World::nova_bodies() const {
    std::vector<NovaBody> out;
    for (const Nova& n : production_.novas) {
        if (!n.active) continue;
        NovaBody b;
        b.x = float(n.x.to_double());
        b.y = float(n.y.to_double());
        b.tx = float(n.tx.to_double());
        b.ty = float(n.ty.to_double());
        b.age = float((n.duration - n.remaining).to_double());
        b.owner = n.owner;
        b.caster = n.caster;
        out.push_back(b);
    }
    return out;
}

void World::step_nova(Fixed dt) {
    if (production_.novas.empty()) return;
    for (Nova& n : production_.novas) {
        if (!n.active) continue;
        n.remaining = n.remaining - dt;
        const Fixed dx = n.tx - n.x, dy = n.ty - n.y;
        const Fixed dist = isqrt(dx * dx + dy * dy);
        const Fixed step = n.speed * dt;
        if (dist <= step || dist.raw() <= 0) {
            n.x = n.tx;
            n.y = n.ty;
        } else {
            n.x = n.x + dx * step / dist;
            n.y = n.y + dy * step / dist;
        }
        if (n.remaining.raw() <= 0) {
            const Fixed r2 = sq(n.radius);
            const uint32_t k = uint32_t(units_.size());
            for (uint32_t i = 0; i < k; ++i) {
                Unit& u = units_[i];
                if (!u.alive || out_of_area(u) || are_allied(u.player, n.owner)) continue;
                const Fixed ux = u.x - n.x, uy = u.y - n.y;
                if (ux * ux + uy * uy > r2) continue;
                if (n.shield_bonus.raw() > 0 && u.shields.raw() > 0) {
                    const Fixed strip = u.shields < n.shield_bonus ? u.shields : n.shield_bonus;
                    u.shields = u.shields - strip;
                    note_shield_hit(u, u.hp + u.shields + strip);
                }
                apply_spell_damage(i, n.damage, n.caster);
            }
            n.active = false;
        }
    }
}

void World::step_charge() {
    const uint32_t n = uint32_t(units_.size());
    for (const uint32_t id : scan_ids_) {
        Unit& u = units_[id];
        if (!u.charge_augment || !u.alive || u.orders.empty()) continue;
        const Order& o = u.orders.front();
        if (o.type != OrderType::Attack || o.target >= n) continue;
        bool holding = false;
        for (const Order& q : u.orders)
            if (q.type == OrderType::HoldPosition) holding = true;
        if (holding) continue;
        if (!u.charge_requirement.empty() && !has_upgrade(u.player, u.charge_requirement)) continue;
        bool on_cd = false;
        for (const auto& e : u.ability_cd)
            if (e.first == kChargeCooldownSlot) on_cd = true;
        if (on_cd) continue;
        const Unit& t = units_[o.target];
        if (!t.alive) continue;
        const Fixed d2 = dist2(u, t);
        const Fixed min_reach = u.charge_min + u.radius + t.radius;
        if (d2.raw() <= (min_reach * min_reach).raw()) continue;
        if (d2.raw() >= sq(u.charge_range).raw()) continue;
        BehaviorInstance b;
        b.kind = kChargeBehaviorKind;
        b.src = id;
        b.timer = u.charge_duration;
        b.speed_mult = u.charge_speed_mult;
        b.remove_when_firing = true;
        add_behavior(id, b);
        u.ability_cd.push_back({kChargeCooldownSlot, u.charge_cd});
    }
}

bool World::out_of_weapons(const Unit& u) const {
    static const bool kOld = std::getenv("OMC_INVULNERABLE_TARGET_OLD") != nullptr;
    return !kOld && is_invulnerable(u);
}

bool World::hidden_target_old() {
    static const bool kOld = [] {
        const char* e = std::getenv("OMC_HIDDEN_TARGET_OLD");
        return e && *e && *e != '0';
    }();
    return kOld;
}

bool World::splash_hits(const Unit& attacker, const Unit::WeaponArea& area, const Unit& victim) const {
    std::uint8_t rel = 0;
    if (victim.id == attacker.id) rel = 1;
    else if (victim.player == attacker.player) rel = 2;
    else if (victim.player < 0) rel = 16;
    else if (are_allied(victim.player, attacker.player)) rel = 4;
    else rel = 8;
    if ((area.splash_affiliation & rel) == 0) return false;
    if ((area.splash_planes & (victim.flying ? 2 : 1)) == 0) return false;
    if (area.splash_excludes_structure && (victim.attributes & kAttrStructure)) return false;
    return true;
}

bool World::splash_hits(const Unit& attacker, const Unit& victim) const {
    std::uint8_t rel = 0;
    if (victim.id == attacker.id) rel = 1;
    else if (victim.player == attacker.player) rel = 2;
    else if (victim.player < 0) rel = 16;
    else if (are_allied(victim.player, attacker.player)) rel = 4;
    else rel = 8;
    if ((attacker.splash_affiliation & rel) == 0) return false;
    if ((attacker.splash_planes & (victim.flying ? 2 : 1)) == 0) return false;
    if (attacker.splash_excludes_structure && (victim.attributes & kAttrStructure)) return false;
    return true;
}

void World::cancel_windup(Unit& u) {
    if (u.free_shot.timer.raw() > 0) {
        (u.free_shot.slot == 1 ? u.wpn2_cooldown : u.cooldown) = Fixed();
        u.free_shot = FreeShot{};
    }
    if (u.windup_timer.raw() <= 0) return;
    u.windup_timer = Fixed();
    u.windup_target = kNoTarget;
    u.windup_ps = Fixed();
    u.windup_reach = Fixed();
    u.windup_total = Fixed();
    (u.split_fire && u.windup_slot == 1 ? u.wpn2_cooldown : u.cooldown) = Fixed();
    u.backswing_timer = Fixed();
}

void World::set_weapon_executor(bool on) {
    rules_.weapon_executor = on;
    if (!on) return;
    for (Unit& u : units_)
        if (u.wpn_effect == kNoEffect &&
            (u.wpn_damage.raw() > 0 || u.wpn2_damage.raw() > 0))
            u.wpn_effect = ensure_weapon_effect();
}

void World::assign_weapon_side_fx(Unit& u) {
    const auto a = combat_.weapon_side_fx.find(u.wpn_id);
    u.wpn_side_fx = a == combat_.weapon_side_fx.end() ? kNoEffect : a->second;
    const auto b = combat_.weapon_side_fx.find(u.wpn2_id);
    u.wpn2_side_fx = b == combat_.weapon_side_fx.end() ? kNoEffect : b->second;
    u.wpn_whole_tree = whole_weapon_tree(u.wpn_side_fx);
    u.wpn2_whole_tree = whole_weapon_tree(u.wpn2_side_fx);
    if (!u.burrowed_wpn.id.empty()) {
        const auto bw = combat_.weapon_side_fx.find(u.burrowed_wpn.id);
        EffectRef bfx = bw == combat_.weapon_side_fx.end() ? kNoEffect : bw->second;
        bool bwhole = whole_weapon_tree(bfx);
        if (u.burrowed_wpn_on) {
            std::swap(u.wpn_side_fx, bfx);
            std::swap(u.wpn_whole_tree, bwhole);
        }
        u.burrowed_wpn.side_fx = bfx;
        u.burrowed_wpn.whole_tree = bwhole;
    }
    const auto c = combat_.strike_index.find(u.wpn_id);
    u.wpn_strikes = c == combat_.strike_index.end() ? std::int16_t(-1) : c->second;
    const auto d = combat_.strike_index.find(u.wpn2_id);
    u.wpn2_strikes = d == combat_.strike_index.end() ? std::int16_t(-1) : d->second;
    const auto e = combat_.weapon_delay.find(u.wpn_id);
    u.wpn_delay = e == combat_.weapon_delay.end() ? Fixed() : e->second;
    const auto f = combat_.weapon_delay.find(u.wpn2_id);
    u.wpn2_delay = f == combat_.weapon_delay.end() ? Fixed() : f->second;
}

void World::set_weapon_strikes(const std::unordered_map<std::string, std::vector<Fixed>>& m) {
    combat_.strike_tables.clear();
    combat_.strike_index.clear();
    std::vector<std::string> keys;
    for (const auto& kv : m) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());
    for (const std::string& k : keys) {
        combat_.strike_index.emplace(k, std::int16_t(combat_.strike_tables.size()));
        combat_.strike_tables.push_back(m.at(k));
    }
}

bool World::set_weapon_toggle(uint32_t id, bool engage, bool needs_energy) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    if (!u.has_toggle_wpn) return false;
    if (engage == u.toggle_wpn_on) return u.toggle_wpn_on;
    if (engage && needs_energy && u.energy.raw() <= 0) return false;
    u.swap_weapon_block(u.toggle_wpn);
    u.toggle_wpn_on = engage;
    return u.toggle_wpn_on;
}

int32_t World::add_force_field(Fixed x, Fixed y, Fixed radius, Fixed duration, std::uint32_t unit_tag) {
    ForceFieldInstance ff;
    ff.unit_tag = unit_tag;
    ff.x = x;
    ff.y = y;
    ff.radius = radius;
    ff.timer = duration.raw() > 0 ? duration : Fixed::from_raw(1);
    ff.duration = ff.timer;
    if (nav_.configured() && radius.raw() > 0) {
        int cx0, cy0, cx1, cy1;
        nav_.to_cell(x - radius, y - radius, cx0, cy0);
        nav_.to_cell(x + radius, y + radius, cx1, cy1);
        const Fixed r2 = radius * radius;
        for (int cy = cy0; cy <= cy1; ++cy)
            for (int cx = cx0; cx <= cx1; ++cx) {
                Fixed wx, wy;
                nav_.cell_center(cx, cy, wx, wy);
                const Fixed dx = wx - x, dy = wy - y;
                if (dx * dx + dy * dy <= r2 && claim_nav_cell(cx, cy, true)) {
                    nav_.mark_ff(cx, cy, true);
                    ff.cells.emplace_back(cx, cy);
                }
            }
    }
    displace_from_force_field(ff);
    combat_.force_fields.push_back(std::move(ff));
    return int32_t(combat_.force_fields.size()) - 1;
}

bool World::attack_target_refused(const Unit& u, const Unit& o) const {
    if (power_disabled(u) || RuleAccess::weapon_kept_off(*this, u, o)) return true;
    if (u.wpn_damage.raw() <= 0 && u.wpn2_damage.raw() <= 0 && !hosts_interceptors(u.id))
        return true;
    const uint32_t plane_bit = o.flying ? 2u : 1u;
    const bool w1 = !weapon_disabled(u, u.wpn_tag) && (u.wpn_damage.raw() > 0 || hosts_interceptors(u.id)) &&
                    (u.wpn_target_filter & plane_bit) != 0;
    const bool w2 = !weapon_disabled(u, u.wpn2_tag) && u.wpn2_damage.raw() > 0 && (u.wpn2_target_filter & plane_bit) != 0;
    if (!w1 && !w2) return true;
    if (o.attributes & kAttrStructure) {
        const bool w1_ok = w1 && !u.wpn_target_no_structure;
        const bool w2_ok = w2 && !u.wpn2_target_no_structure;
        if (!w1_ok && !w2_ok) return true;
    }
    return false;
}

int World::novas_active() const {
    int k = 0;
    for (const Nova& n : production_.novas)
        if (n.active) ++k;
    return k;
}

void World::add_knockback(uint32_t target, Fixed vx, Fixed vy, Fixed distance, Fixed duration) {
    if (distance.raw() <= 0 || duration.raw() <= 0) return;
    const Fixed len = isqrt(vx * vx + vy * vy);
    KnockImpulse im;
    im.target = target;
    if (len.raw() <= 0) { im.dx = Fixed::from_int(1); im.dy = Fixed(); }
    else { im.dx = vx / len; im.dy = vy / len; }
    im.remaining = distance;
    im.speed = distance / duration;
    combat_.knockbacks.push_back(im);
}

EffectRef World::ensure_weapon_effect() {
    if (combat_.weapon_effect == kNoEffect) {
        EffectNode n;
        n.kind = EffectKind::WeaponDamage;
        combat_.weapon_effect = add_effect(std::move(n));
    }
    return combat_.weapon_effect;
}

}
