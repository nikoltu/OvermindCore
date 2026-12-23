#include "omc/sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/sim/fixed_math.hpp"
#include "omc/sim/transport.hpp"
#include "omc/sim/build.hpp"
#include "omc/sim/combat.hpp"
#include "omc/sim/weapon.hpp"

namespace omc::sim {


bool World::default_gas_worker_inside() {
    static const bool kInside = std::getenv("OMC_GAS_WORKER_OUTSIDE") == nullptr;
    return kInside;
}

bool World::default_gas_harvest_ordered() {
    static const bool kOrdered = std::getenv("OMC_GAS_HARVEST_ANY") == nullptr;
    return kOrdered;
}

bool World::default_cargo_hidden() {
    static const bool kHidden = std::getenv("OMC_CARGO_SHOWN") == nullptr;
    return kHidden;
}

bool World::default_cliff_leap() {
    static const bool kLeap = std::getenv("OMC_REAPER_ONE_CELL_LEAP") == nullptr;
    return kLeap;
}

bool World::default_morph_vital_fraction() {
    static const bool kFraction = std::getenv("OMC_MORPH_HP_ABSOLUTE") == nullptr;
    return kFraction;
}

bool World::default_path_nearest_fallback() {
    static const bool kNearest = std::getenv("OMC_PATH_STRAIGHT_FALLBACK") == nullptr;
    return kNearest;
}

Fixed World::dist2(const Unit& a, const Unit& b) {
    return sq_sum(a.x - b.x, a.y - b.y);
}

int World::alive_count(int player) const {
    int n = 0;
    for (const Unit& u : units_)
        if (u.alive && u.player == player) ++n;
    return n;
}

int World::defeat_holders(int player) const {
    int n = 0;
    for (const Unit& u : units_)
        if (u.alive && u.player == player && (!defeat_rule_authored_ || u.prevent_defeat)) ++n;
    return n;
}

int World::winner() const {
    int found = -1;
    for (const Unit& u : units_) {
        if (!u.alive || u.player < 0) continue;
        if (defeat_rule_authored_ && !u.prevent_defeat) continue;
        if (found == -1)
            found = u.player;
        else if (found != u.player)
            return -1;
    }
    return found;
}

int World::refresh_defeats() {
    int latched = 0;
    for (std::size_t p = 0; p < players_.size(); ++p) {
        if (players_[p].defeated || defeat_holders(int(p)) > 0) continue;
        players_[p].defeated = true;
        ++latched;
    }
    return latched;
}

int32_t World::winning_team() const {
    bool found = false;
    int32_t key = -1;
    for (const Unit& u : units_) {
        if (!u.alive || u.player < 0) continue;
        if (defeat_rule_authored_ && !u.prevent_defeat) continue;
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

bool World::spatial_grid_default() {
    static const bool kOld = std::getenv("OMC_SPATIAL_GRID_OLD") != nullptr;
    return !kOld;
}

void World::grid_build() {
    grid_max_radius_ = Fixed();
    grid_max_sight_ = Fixed();
    grid_max_detect_ = Fixed();
    Fixed lo_x, lo_y, hi_x, hi_y;
    bool first = true;
    for (const uint32_t id : scan_ids_) {
        const Unit& u = units_[id];
        if (first || u.x < lo_x) lo_x = u.x;
        if (first || u.y < lo_y) lo_y = u.y;
        if (first || u.x > hi_x) hi_x = u.x;
        if (first || u.y > hi_y) hi_y = u.y;
        first = false;
    }
    grid_.reset(lo_x, lo_y, hi_x, hi_y, units_.size());
    for (const uint32_t id : scan_ids_) {
        const Unit& u = units_[id];
        grid_.insert(id, u.x, u.y);
        grid_bounds(u);
    }
}

void World::grid_audit() const {
    ++grid_queries_;
    if (grid_.size() != scan_ids_.size()) ++grid_stale_;
    for (const uint32_t id : scan_ids_) {
        const Unit& u = units_[id];
        if (!grid_.placed_at(id, u.x, u.y)) ++grid_stale_;
        if (u.radius > grid_max_radius_ || u.sight > grid_max_sight_ || u.detect_range > grid_max_detect_) ++grid_stale_;
    }
    for (const Unit& u : units_)
        if (u.alive && !grid_.contains(u.id)) ++grid_stale_;
}

bool World::visible_to(int32_t player, const Unit& target) const {
    if (script_revealed(player, target.x, target.y)) return true;
    if (target.reveal_timer.raw() > 0 && target.reveal_to >= 0 && are_allied(target.reveal_to, player)) return true;
    if (revealed_by_behavior(player, target)) return true;
    if (scan_reveals(player, target.x, target.y, false)) return true;
    auto sees = [&](const Unit& a) {
        if (!a.alive || a.sight.raw() <= 0 || aboard_unseeing(a)) return false;
        const bool by_team = are_allied(a.player, player);
        const bool by_grant = a.vision_player >= 0 && are_allied(a.vision_player, player);
        if (!by_team && !by_grant) return false;
        const Fixed dx = target.x - a.x, dy = target.y - a.y;
        if (dx * dx + dy * dy > sq(a.sight)) return false;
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

void World::update_watchtowers() {
    for (Watchtower& wt : watchtowers_) {
        if (wt.tower_id >= units_.size()) continue;
        Unit& tower = units_[wt.tower_id];
        if (!tower.alive) {
            tower.vision_player = -1;
            wt.owner = -1;
            continue;
        }
        bool incumbent_present = false;
        int32_t first = -1;
        const int tower_level = wt.same_cliff ? cliff_level_at(tower.x, tower.y) : -1;
        for (size_t k_u = 0, n_u = scan_count(); k_u < n_u; ++k_u) {
            const Unit& u = units_[scan_id(k_u)];
            if (!u.alive || u.flying || u.loaded || u.burrowed || u.player < 0 ||
                u.speed.raw() <= 0)
                continue;
            if (wt.skip_uncommandable && uncommandable(u)) continue;
            if (tower_level >= 0 && cliff_level_at(u.x, u.y) != tower_level) continue;
            const Fixed dx = u.x - tower.x, dy = u.y - tower.y;
            if (dx * dx + dy * dy > wt.capture_r2) continue;
            if (u.player == wt.owner) incumbent_present = true;
            if (first < 0 || u.player < first) first = u.player;
        }
        const int32_t new_owner = incumbent_present ? wt.owner : first;
        wt.owner = new_owner;
        tower.vision_player = new_owner;
    }
}

void World::release_dead_creep_sources() {
    for (Unit& u : units_) {
        if (u.alive || u.creep_source_idx < 0) continue;
        creep_.kill_source(u.creep_source_idx);
        u.creep_source_idx = -1;
    }
}

void World::return_dead_carry() {
    for (Unit& u : units_) {
        if (u.alive || u.carrying <= 0) continue;
        if (u.carry_source < units_.size()) {
            Unit& node = units_[u.carry_source];
            if (node.alive) node.resource_left += u.carrying;
        }
        u.carrying = 0;
    }
}

void World::update_destructibles() {
    static const bool kUprootOld = std::getenv("OMC_UPROOT_RELEASE_OLD") != nullptr;
    for (Destructible& d : destructibles_) {
        if (d.cleared) continue;
        if (d.id < units_.size() && units_[d.id].alive && !units_[d.id].flying &&
            !units_[d.id].lowered &&
            (kUprootOld || units_[d.id].speed.raw() == 0 || units_[d.id].constructing || is_morphing(d.id)))
            continue;
        for (const auto& c : d.cells) release_nav_cell(c.first, c.second);
        d.cleared = true;
    }
    destructibles_.erase(std::remove_if(destructibles_.begin(), destructibles_.end(),
                                        [](const Destructible& d) { return d.cleared; }),
                         destructibles_.end());
    for (auto it = morph_founder_.begin(); it != morph_founder_.end();) {
        const bool live = it->first < units_.size() && units_[it->first].alive && units_[it->first].constructing;
        it = live ? std::next(it) : morph_founder_.erase(it);
    }
    for (auto it = morph_origin_.begin(); it != morph_origin_.end();) {
        const bool live = it->first < units_.size() && units_[it->first].alive && units_[it->first].morph_proto >= 0;
        it = live ? std::next(it) : morph_origin_.erase(it);
    }
}

void World::update_conjoined() {
    for (Conjoined& g : conjoined_) {
        if (g.collapsed) continue;
        bool any_dead = false;
        for (uint32_t id : g.members)
            if (id < units_.size() && !units_[id].alive) {
                any_dead = true;
                break;
            }
        if (!any_dead) continue;
        for (uint32_t id : g.members) {
            if (id >= units_.size()) continue;
            units_[id].alive = false;
            units_[id].hp = Fixed();
            if (g.debris_proto >= 0 && g.debris_proto < int32_t(spawn_protos_.size())) {
                const Fixed mx = units_[id].x, my = units_[id].y;
                Unit debris = spawn_protos_[g.debris_proto];
                debris.x = mx;
                debris.y = my;
                debris.alive = true;
                add_unit(debris);
                if (debris.crush_damage.raw() > 0 && debris.crush_radius.raw() > 0) {
                    PersistentInstance rc;
                    rc.x = mx;
                    rc.y = my;
                    rc.radius = debris.crush_radius;
                    rc.amount = debris.crush_damage;
                    rc.period = World::dt();
                    rc.timer = World::dt();
                    rc.count = 8;
                    rc.owner = debris.player;
                    add_persistent(rc);
                }
            }
        }
        g.collapsed = true;
    }
}

uint32_t World::acquire_target(const Unit& u, Fixed max_range) const {
    if (power_disabled(u)) return kNoTarget;
    if (passive(u)) return kNoTarget;
    uint32_t best = kNoTarget;
    Fixed best_tie;
    Fixed best_key;
    int32_t best_pri = 0;
    int32_t best_in_range = 0;
    static const bool kScanBonusOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
    const bool sort_on = target_sort_ && u.target_sort != kTargetSortDefault;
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
    const bool by_grid = in_step_ && grid_live_ && bounded;
    if (by_grid) {
        if (grid_audit_) grid_audit();
        const Fixed half = max_range + grid_max_radius_ + Fixed::from_int(1);
        grid_.query_sorted(u.x - half, u.y - half, u.x + half, u.y + half, grid_cands_);
    }
    const std::vector<uint32_t>& scan_list = by_grid ? grid_cands_ : scan_ids_;
    const size_t scan_n = in_step_ ? scan_list.size() : units_.size();
    for (size_t scan_k = 0; scan_k < scan_n; ++scan_k) {
        const Unit& o = units_[in_step_ ? scan_list[scan_k] : scan_k];
        if (!o.alive || are_allied(o.player, u.player)) continue;
        static const bool kRawOnlyOld = std::getenv("OMC_ACQUIRE_RAW_ONLY_OLD") != nullptr;
        if (o.resource_left > 0 && (kRawOnlyOld || is_neutral(o.player))) continue;
        if (acquire_skips_neutral_ && is_neutral(o.player)) continue;
        if (stance_any_ && passive_toward(u.player, o.player)) continue;
        if (o.loaded) continue;
        if (untargetable(o)) continue;
        if (benign(o)) continue;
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
        if ((o.burrowed || o.cloaked_effective()) && !detected_by(u.player, o)) continue;
        if (fog_acquire_ && !visible_to(u.player, o)) continue;
        const Fixed key = sort_key(o);
        int32_t in_range = 0;
        if (target_priority_) {
            Fixed wr;
            if (w1) wr = u.wpn_range;
            if (w2 && u.wpn2_range > wr) wr = u.wpn2_range;
            const Fixed reach = wr + u.radius + o.radius;
            in_range = d2 <= sq(reach) ? 1 : 0;
        }
        const int32_t pri = (target_priority_ && in_range) ? o.target_priority : 0;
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
        const bool better = best == kNoTarget || in_range > best_in_range ||
                            (in_range == best_in_range &&
                             (pri > best_pri ||
                              (pri == best_pri && (key < best_key || (key == best_key && tie < best_tie)))));
        if (better) {
            best = o.id;
            best_tie = tie;
            best_key = key;
            best_pri = pri;
            best_in_range = in_range;
        }
    }
    return best;
}

namespace {
constexpr Fixed kContactSlack = kNavContactSlack;

inline Fixed arrival_near(const Unit& u) { return u.radius + Fixed::from_ratio(1, 8); }
constexpr Fixed kLarvaReleaseFlight = Fixed::from_ratio(3, 2);

inline Fixed sep_of(const Unit& u) {
    if (u.sep_radius.raw() < 0) return Fixed();
    return u.sep_radius.raw() > 0 ? u.sep_radius : u.radius;
}

bool move_toward(Unit& u, Fixed tx, Fixed ty, Fixed step) {
    Fixed dx = tx - u.x, dy = ty - u.y;
    Fixed d2 = dx * dx + dy * dy;
    if (d2 <= step * step) {
        u.x = tx;
        u.y = ty;
        return true;
    }
    Fixed dist = isqrt(d2);
    if (dist.raw() > 0) {
        u.x = u.x + dx * step / dist;
        u.y = u.y + dy * step / dist;
    }
    return false;
}
}

bool World::harvest_brake(bool drop) {
    static const char* kEnv = std::getenv("OMC_HARVEST_BRAKE");
    static const std::string kBrake = kEnv ? std::string(kEnv) : std::string("drop");
    return kBrake == "both" || kBrake == (drop ? "drop" : "mine");
}

Fixed World::top_speed(const Unit& u) const {
    Fixed speed = (u.flying && u.speed_air.raw() > 0) ? u.speed_air : u.speed;
    if (!u.behaviors.empty()) {
        speed = speed + behavior_speed_bonus(u, 0);
        if (speed.raw() < 0) speed = Fixed();
    }
    if (creep_.is_creep(u.x, u.y)) speed = speed * u.speed_mult_creep;
    if (!u.behaviors.empty()) speed = speed * behavior_speed_mult(u);
    if (!u.behaviors.empty()) {
        const Fixed cap = behavior_speed_cap(u);
        if (cap.raw() >= 0 && speed > cap) speed = cap;
    }
    return speed;
}

Fixed World::move_step(Unit& u, Fixed dt, Fixed brake_dist) {
    static const bool kBurrowCastOld = std::getenv("OMC_BURROW_CAST_OLD") != nullptr;
    if (!kBurrowCastOld && u.burrowed) {
        if (!u.can_burrow_move) return Fixed();
        if (u.burrow_speed.raw() > 0) return u.burrow_speed * dt;
    }
    Fixed speed = top_speed(u);
    if (!acceleration_ || u.accel.raw() <= 0) return speed * dt;
    u.moving_now = true;
    static const bool kFlyerBrakeOld = std::getenv("OMC_FLYER_BRAKE_OLD") != nullptr;
    const bool step_brake = u.flying && !kFlyerBrakeOld;
    bool braking = false;
    if (brake_dist.raw() >= 0) {
        Fixed d = u.decel.raw() > 0 ? u.decel : u.accel;
        if (!u.behaviors.empty()) d = (d + behavior_speed_bonus(u, 2)) * behavior_decel_mult(u);
        const Fixed root = isqrt(Fixed::from_int(2) * d * brake_dist);
        const Fixed cap = step_brake ? root : root + d * dt;
        if (cap < speed) {
            speed = cap;
            braking = step_brake;
        }
    }
    if (u.cur_speed < speed) {
        const Fixed a = u.behaviors.empty() ? u.accel : (u.accel + behavior_speed_bonus(u, 1)) * behavior_accel_mult(u);
        u.cur_speed = u.cur_speed + a * dt;
        if (u.cur_speed > speed) u.cur_speed = speed;
    } else if (u.cur_speed > speed) {
        Fixed d = u.decel.raw() > 0 ? u.decel : u.accel;
        if (!u.behaviors.empty()) d = (d + behavior_speed_bonus(u, 2)) * behavior_decel_mult(u);
        u.cur_speed = u.cur_speed - d * dt;
        if (u.cur_speed < speed && (!braking || u.cur_speed.raw() <= 0)) u.cur_speed = speed;
    }
    return u.cur_speed * dt;
}

bool World::advance_turret(Unit& u, Fixed tx, Fixed ty, Fixed fire_arc_deg) {
    const Fixed dx = tx - u.x, dy = ty - u.y;
    if (dx.raw() == 0 && dy.raw() == 0) return true;
    const int32_t kPi = trig_detail::kPi, kTwoPi = trig_detail::kTwoPi;
    auto wrap = [&](Fixed a) {
        int32_t r = a.raw() % kTwoPi;
        if (r > kPi) r -= kTwoPi;
        else if (r < -kPi) r += kTwoPi;
        return Fixed::from_raw(r);
    };
    if (!u.turret_set) {
        u.turret_facing = wrap(u.facing + u.turret_start);
        u.turret_set = true;
    }
    const Fixed desired = fixed_atan2(dy, dx);
    const Fixed err = wrap(desired - u.turret_facing);
    const Fixed budget = (u.turret_rate * World::dt()) * Fixed::from_raw(kPi) / Fixed::from_int(180);
    const int32_t mag = err.raw() >= 0 ? err.raw() : -err.raw();
    if (budget.raw() <= 0 || mag <= budget.raw())
        u.turret_facing = desired;
    else
        u.turret_facing = wrap(u.turret_facing + (err.raw() >= 0 ? budget : Fixed() - budget));
    const int32_t rem = [&] { const int32_t r = wrap(desired - u.turret_facing).raw(); return r >= 0 ? r : -r; }();
    const int32_t tol = fire_arc_deg.raw() > 0 ? int32_t(std::int64_t(kPi) * fire_arc_deg.raw() / (std::int64_t(180) * Fixed::from_int(1).raw()))
                                               : kPi / 16;
    return rem <= tol;
}

bool World::advance_turn(Unit& u, Fixed tx, Fixed ty, Fixed fire_arc_deg) {
    if (!turn_limit_) return true;
    const Fixed dx = tx - u.x, dy = ty - u.y;
    if (dx.raw() == 0 && dy.raw() == 0) return true;
    const int32_t kPi = trig_detail::kPi, kTwoPi = trig_detail::kTwoPi;
    auto wrap = [&](Fixed a) {
        int32_t r = a.raw() % kTwoPi;
        if (r > kPi) r -= kTwoPi;
        else if (r < -kPi) r += kTwoPi;
        return Fixed::from_raw(r);
    };
    const Fixed desired = fixed_atan2(dy, dx);
    const Fixed err = wrap(desired - u.facing);
    if (arc_movement_ && acceleration_ && !u.from_rest && u.cur_speed.raw() > 0 && u.lateral_accel.raw() > 0) {
        Fixed budget = (u.lateral_accel * World::dt()) / u.cur_speed;
        if (u.turn_rate.raw() > 0) {
            const Fixed rate_budget = (u.turn_rate * World::dt()) * Fixed::from_raw(kPi) / Fixed::from_int(180);
            if (rate_budget.raw() > 0 && rate_budget < budget) budget = rate_budget;
        }
        if (budget.raw() > 0) {
            const int32_t mag = err.raw() >= 0 ? err.raw() : -err.raw();
            u.facing = (mag <= budget.raw()) ? desired
                                             : wrap(u.facing + (err.raw() >= 0 ? budget : Fixed() - budget));
        }
        return true;
    }
    const Fixed rate = (acceleration_ && u.from_rest) ? u.stationary_turn_rate : u.turn_rate;
    if (rate.raw() <= 0) return true;
    const Fixed budget = (rate * World::dt()) * Fixed::from_raw(kPi) / Fixed::from_int(180);
    if (budget.raw() <= 0) return true;
    const int32_t mag = err.raw() >= 0 ? err.raw() : -err.raw();
    if (mag <= budget.raw()) {
        u.facing = desired;
    } else {
        u.facing = wrap(u.facing + (err.raw() >= 0 ? budget : Fixed() - budget));
    }
    const int32_t rem_mag = [&] { const int32_t r = wrap(desired - u.facing).raw(); return r >= 0 ? r : -r; }();
    const int32_t tol = fire_arc_deg.raw() > 0
                            ? int32_t(std::int64_t(kPi) * fire_arc_deg.raw() /
                                      (std::int64_t(180) * Fixed::from_int(1).raw()))
                            : (u.turn_before_move ? 0 : kPi / 16);
    return rem_mag <= tol;
}

static Fixed raw_length(Fixed dx, Fixed dy);

void World::displace_from_force_field(const ForceFieldInstance& ff) {
    if (ff.radius.raw() <= 0) return;
    for (Unit& u : units_) {
        if (!u.alive || u.flying || u.crushes_ff || u.loaded || u.in_gas_structure || (u.attributes & kAttrStructure))
            continue;
        const Fixed dx = u.x - ff.x, dy = u.y - ff.y;
        if (dx * dx + dy * dy >= ff.radius * ff.radius) continue;
        const Fixed rim = ff.radius + u.radius - kContactSlack;
        const Fixed len = raw_length(dx, dy);
        if (len.raw() == 0) {
            u.x = ff.x + rim;
            grid_touch(u);
            continue;
        }
        u.x = ff.x + dx * rim / len;
        u.y = ff.y + dy * rim / len;
        grid_touch(u);
    }
}

void World::glide_idle(Unit& u, Fixed step) {
    Fixed c, s;
    fixed_sincos(u.facing, c, s);
    const Fixed nx = u.x + c * step, ny = u.y + s * step;
    if (!u.flying && nav_.has_blocked() && !nav_.segment_walkable(u.x, u.y, nx, ny, u.walks_cliffs, u.radius)) {
        u.cur_speed = Fixed();
        return;
    }
    u.x = nx;
    u.y = ny;
    grid_touch(u);
}

void World::release_after_build() {
    for (size_t k_u = 0, n_u = scan_count(); k_u < n_u; ++k_u) {
        Unit& u = units_[scan_id(k_u)];
        if (u.after_build.empty() || !u.alive || is_building_now(u.id)) continue;
        if (rising(u.id)) continue;
        if (!queue_behind_land_old() && (order_held(u.id) || u.lift_lock.raw() > 0 || is_morphing(u.id))) continue;
        std::vector<Order> q;
        q.swap(u.after_build);
        prune_grounded(u, q);
        for (const Order& o : q) issue(u.id, o, true);
    }
}

void World::step_builder_fidget(Fixed dt) {
    static const int8_t kOx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
    static const int8_t kOy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
    for (size_t k_u = 0, n_u = scan_count(); k_u < n_u; ++k_u) {
        Unit& u = units_[scan_id(k_u)];
        if (!u.alive || u.fidget_max.raw() <= 0 || u.speed.raw() <= 0 || u.in_gas_structure) continue;
        if (!is_building_now(u.id)) {
            u.fidget_site = kNoTarget;
            u.fidget_going = false;
            continue;
        }
        const Unit& b = units_[u.construct_target];
        if (b.requires_vespene) continue;
        if (u.fidget_site != b.id) {
            u.fidget_site = b.id;
            u.fidget_timer = Fixed();
            u.fidget_going = false;
        }
        u.fidget_timer = u.fidget_timer - dt;
        if (u.fidget_timer.raw() <= 0 && !u.fidget_going) {
            Fixed off = site_half_extent(b) - u.radius;
            if (off.raw() < 0) off = Fixed();
            const int k = int(rng_.below(8));
            u.fidget_x = b.x + off * Fixed::from_int(kOx[k]);
            u.fidget_y = b.y + off * Fixed::from_int(kOy[k]);
            u.fidget_going = true;
            const Fixed span = u.fidget_max - u.fidget_min;
            u.fidget_timer = u.fidget_min + span * Fixed::from_ratio(int(rng_.below(4096)), 4096);
        }
        if (!u.fidget_going) continue;
        const Fixed dx = u.fidget_x - u.x, dy = u.fidget_y - u.y;
        const Fixed d = raw_length(dx, dy);
        if (d.raw() == 0) {
            u.fidget_going = false;
            u.cur_speed = Fixed();
            continue;
        }
        advance_turn(u, u.fidget_x, u.fidget_y);
        const Fixed step = move_step(u, dt, d);
        u.moved_this_tick = true;
        if (step >= d) {
            u.x = u.fidget_x;
            u.y = u.fidget_y;
            u.fidget_going = false;
            u.cur_speed = Fixed();
        } else {
            u.x = u.x + dx * step / d;
            u.y = u.y + dy * step / d;
        }
    }
}

bool World::move_unit_toward(Unit& u, Fixed gx, Fixed gy, Fixed step) {
    const Fixed from_x = u.x, from_y = u.y;
    if (u.loco_moved.raw() == 0) {
        u.loco_x0 = from_x;
        u.loco_y0 = from_y;
        u.arrived = false;
    }
    const bool done = move_unit_toward_impl(u, gx, gy, step);
    grid_touch(u);
    u.loco_moved = u.loco_moved + raw_length(u.x - from_x, u.y - from_y);
    return done;
}

bool World::move_unit_toward_impl(Unit& u, Fixed gx, Fixed gy, Fixed step) {
    u.moved_this_tick = true;
    if (!nav_.has_blocked() || u.flying) {
        u.move_target_x = gx;
        u.move_target_y = gy;
        static const bool kFlyerTurnOld = std::getenv("OMC_FLYER_TURN_MOVE_OLD") != nullptr;
        const bool fly_rule = !kFlyerTurnOld && u.flying && !u.turn_before_move && acceleration_ && turn_limit_;
        if (fly_rule && !u.from_rest && u.cur_speed.raw() > 0 && u.fly_hdg_set) {
            const Fixed dgx = gx - u.x, dgy = gy - u.y;
            const Fixed d = raw_length(dgx, dgy);
            advance_turn(u, gx, gy);
            if (d.raw() == 0) return true;
            if (d <= step) {
                u.fly_hdg = fixed_atan2(dgy, dgx);
                u.x = gx;
                u.y = gy;
                return true;
            }
            Fixed c, s;
            fixed_sincos(u.fly_hdg, c, s);
            const Fixed w = Fixed::from_ratio(13, 25);
            const Fixed k = Fixed::from_int(1) - w;
            const Fixed bx = k * c + w * dgx / d, by = k * s + w * dgy / d;
            u.fly_hdg = (bx.raw() == 0 && by.raw() == 0) ? fixed_atan2(dgy, dgx) : fixed_atan2(by, bx);
            fixed_sincos(u.fly_hdg, c, s);
            u.x = u.x + c * step;
            u.y = u.y + s * step;
            return false;
        }
        if (!advance_turn(u, gx, gy)) {
            static const bool kTurnMoveOld = std::getenv("OMC_TURN_MOVE_OLD") != nullptr;
            if (!kTurnMoveOld && !u.flying && !u.turn_before_move) return move_toward(u, gx, gy, step);
            if (!fly_rule && (kFlyerTurnOld || !u.flying || u.turn_before_move)) {
                u.cur_speed = Fixed();
                return false;
            }
        }
        if (fly_rule) {
            const Fixed dgx = gx - u.x, dgy = gy - u.y;
            if (dgx.raw() != 0 || dgy.raw() != 0) {
                u.fly_hdg = fixed_atan2(dgy, dgx);
                u.fly_hdg_set = true;
            }
            return move_toward(u, gx, gy, step);
        }
        if (arc_movement_ && acceleration_ && !u.from_rest && u.cur_speed.raw() > 0 && u.lateral_accel.raw() > 0) {
            const Fixed dgx = gx - u.x, dgy = gy - u.y;
            if (dgx * dgx + dgy * dgy <= step * step) {
                u.x = gx;
                u.y = gy;
                return true;
            }
            Fixed c, s;
            fixed_sincos(u.facing, c, s);
            u.x = u.x + c * step;
            u.y = u.y + s * step;
            return false;
        }
        return move_toward(u, gx, gy, step);
    }

    int scx, scy, gcx, gcy;
    nav_.to_cell(u.x, u.y, scx, scy);
    nav_.to_cell(gx, gy, gcx, gcy);

    const bool need_plan = u.path.empty() || u.path_next >= u.path.size() ||
                           u.path_gx != gcx || u.path_gy != gcy || u.path_rev != nav_.revision();
    if (need_plan) {
        std::vector<NavCell> cells;
        int leap = 1;
        if (cliff_leap_ && u.can_jump && u.jump_range.raw() > 0 && nav_.cell_size().raw() > 0)
            leap = std::max(1, int(u.jump_range.raw() / nav_.cell_size().raw()));
        nav_.set_gap_slack(wall_gap_slack());
        static const bool kJumpDataOld = std::getenv("OMC_REAPER_JUMP_DATA_OLD") != nullptr;
        if (!kJumpDataOld && u.can_jump && u.jump_dh_max.raw() > 0 && !level_heights_.empty())
            nav_.set_jump_window(u.jump_dh_min, u.jump_dh_max, &level_heights_);
        find_path(nav_, scx, scy, gcx, gcy, cells, u.can_jump, u.crushes_ff, u.walks_cliffs, &gx, &gy, wall_fit_radius(u), leap,
                  path_nearest_fallback_);
        nav_.set_jump_window(Fixed(), Fixed(), nullptr);
        ++nav_plans_;
        if (cells.empty()) ++nav_plan_failures_;
        u.path.clear();
        u.path_next = 0;
        u.leg_ticks = 0;
        u.path_gx = gcx;
        u.path_gy = gcy;
        u.path_rev = nav_.revision();
        u.path_partial = cells.empty() || cells.back().x != gcx || cells.back().y != gcy;
        for (size_t k = 1; k < cells.size(); ++k) {
            Fixed wx, wy;
            const int ddx = cells[k].x - cells[k - 1].x, ddy = cells[k].y - cells[k - 1].y;
            if (ddx != 0 && ddy != 0 && nav_.has_cuts() && nav_.is_blocked_cell(cells[k - 1].x + ddx, cells[k - 1].y) &&
                nav_.is_blocked_cell(cells[k - 1].x, cells[k - 1].y + ddy)) {
                nav_.corner_point(cells[k - 1].x, cells[k - 1].y, ddx, ddy, wx, wy);
                static const bool kGapMidOld = std::getenv("OMC_CORNER_GAP_MID_OLD") != nullptr;
                if (!kGapMidOld) {
                    const Fixed ca = nav_.corner_cut(cells[k - 1].x + ddx, cells[k - 1].y, ddx < 0, ddy > 0);
                    const Fixed cb = nav_.corner_cut(cells[k - 1].x, cells[k - 1].y + ddy, ddx > 0, ddy < 0);
                    if (ca.raw() > 0 && cb.raw() > 0 && ca != cb) {
                        const Fixed s = Fixed::from_raw((cb - ca).raw() / 4);
                        wx = wx - s * Fixed::from_int(ddx);
                        wy = wy + s * Fixed::from_int(ddy);
                    }
                }
                u.path.push_back(Waypoint{wx, wy});
            }
            nav_.cell_center(cells[k].x, cells[k].y, wx, wy);
            u.path.push_back(Waypoint{wx, wy});
        }
        if (!u.path.empty()) {
            u.path.back() = Waypoint{gx, gy};
            const NavCell& last = cells.back();
            if (last.x != gcx || last.y != gcy) {
                Fixed lx0, ly0;
                nav_.cell_center(last.x, last.y, lx0, ly0);
                const Fixed half = nav_.cell_size() / Fixed::from_int(2);
                const Fixed eps = Fixed::from_raw(1);
                Fixed cx0 = lx0 - half, cx1 = lx0 + half - eps, cy0 = ly0 - half, cy1 = ly0 + half - eps;
                static const bool kGoalFitOld = std::getenv("OMC_GOAL_FIT_OLD") != nullptr;
                const Fixed body_r = wall_fit_radius_old() ? (u.inner_radius.raw() > 0 ? u.inner_radius : u.radius) : wall_fit_radius(u);
                Fixed fit = body_r - wall_gap_slack();
                if (fit > half) fit = half;
                const bool fit_goal = !kGoalFitOld && fit.raw() > 0;
                auto wall = [&](int qx, int qy) {
                    if (!nav_.is_blocked_cell(qx, qy)) return false;
                    if (u.crushes_ff && nav_.has_ff() && nav_.is_ff_cell(qx, qy)) return false;
                    if (cliff_leap_ && u.can_jump && nav_.is_cliff_cell(qx, qy)) return false;
                    return true;
                };
                if (fit_goal) {
                    if (wall(last.x - 1, last.y)) cx0 = lx0 - half + fit;
                    if (wall(last.x + 1, last.y)) cx1 = lx0 + half - fit;
                    if (wall(last.x, last.y - 1)) cy0 = ly0 - half + fit;
                    if (wall(last.x, last.y + 1)) cy1 = ly0 + half - fit;
                }
                Fixed px = gx < cx0 ? cx0 : (gx > cx1 ? cx1 : gx), py = gy < cy0 ? cy0 : (gy > cy1 ? cy1 : gy);
                if (fit_goal)
                    for (int k = 0; k < 4; ++k) {
                        const int dx = (k & 1) ? 1 : -1, dy = (k & 2) ? 1 : -1;
                        if (!wall(last.x + dx, last.y + dy) || wall(last.x + dx, last.y) || wall(last.x, last.y + dy)) continue;
                        const Fixed kx = lx0 + half * Fixed::from_int(dx), ky = ly0 + half * Fixed::from_int(dy);
                        Fixed ex = px - kx, ey = py - ky;
                        Fixed d = isqrt(ex * ex + ey * ey);
                        if (d >= fit) continue;
                        if (d.raw() <= 0) {
                            ex = lx0 - kx;
                            ey = ly0 - ky;
                            d = isqrt(ex * ex + ey * ey);
                        }
                        if (d.raw() <= 0) continue;
                        px = kx + ex * fit / d;
                        py = ky + ey * fit / d;
                    }
                u.path.back() = Waypoint{px, py};
            }
        } else
            u.path.push_back(Waypoint{gx, gy});
        if (!cells.empty() && u.path.size() > 1) {
            std::vector<Waypoint> pulled;
            Fixed axp = u.x, ayp = u.y;
            std::size_t k = 0;
            const Fixed pull_r = pull_with_radius_ ? wall_fit_radius(u) : Fixed();
            while (k < u.path.size()) {
                std::size_t j = k;
                while (j + 1 < u.path.size() &&
                       nav_.segment_walkable(axp, ayp, u.path[j + 1].x, u.path[j + 1].y, u.walks_cliffs, pull_r))
                    ++j;
                pulled.push_back(u.path[j]);
                axp = u.path[j].x;
                ayp = u.path[j].y;
                k = j + 1;
            }
            u.path.swap(pulled);
        }
        nav_.set_gap_slack(Fixed());
    }

    if (path_lookahead_) {
        const Fixed near = u.radius * Fixed::from_int(4) + Fixed::from_int(1);
        const Fixed fit_r = wall_fit_radius(u);
        const Fixed look_r = u.radius > fit_r ? u.radius : fit_r;
        while (u.path_next + 1 < u.path.size()) {
            const Waypoint& cw = u.path[u.path_next];
            const Fixed ex = cw.x - u.x, ey = cw.y - u.y;
            if (ex * ex + ey * ey > near * near) break;
            const Waypoint& nw = u.path[u.path_next + 1];
            if (!nav_.segment_walkable(u.x, u.y, nw.x, nw.y, u.walks_cliffs, look_r)) break;
            ++u.path_next;
            u.leg_ticks = 0;
        }
    }
    if (u.path_next < u.path.size()) {
        const Waypoint wp = u.path[u.path_next];
        u.move_target_x = wp.x;
        u.move_target_y = wp.y;
        static const bool kTurnMoveOld = std::getenv("OMC_TURN_MOVE_OLD") != nullptr;
        if (!advance_turn(u, wp.x, wp.y) && (kTurnMoveOld || u.flying || u.turn_before_move)) {
            u.cur_speed = Fixed();
            return false;
        }
        const bool guard_cells = nav_.has_blocked() && !u.flying;
        int fcx = 0, fcy = 0;
        if (guard_cells) nav_.to_cell(u.x, u.y, fcx, fcy);
        const Fixed prev_x = u.x, prev_y = u.y;
        const bool arrived = move_toward(u, wp.x, wp.y, step);
        static const bool kPartialLegOld = std::getenv("OMC_PARTIAL_LEG_REPLAN_OLD") != nullptr;
        auto leg_stale = [&] {
            if (u.path_partial && (kPartialLegOld || (wp.x == gx && wp.y == gy) || nav_.is_blocked(wp.x, wp.y))) return false;
            if (nav_.segment_walkable(u.x, u.y, wp.x, wp.y, u.walks_cliffs)) return false;
            if (!u.path_partial) return true;
            const Fixed left = raw_length(wp.x - u.x, wp.y - u.y);
            if (u.leg_ticks == 0 || left + Fixed::from_ratio(1, 64) < u.leg_best) {
                u.leg_best = left;
                u.leg_ticks = 1;
                return false;
            }
            if (++u.leg_ticks < 16) return false;
            u.leg_ticks = 0;
            return true;
        };
        if (guard_cells && !nav_.is_blocked_cell(fcx, fcy)) {
            int tcx = 0, tcy = 0;
            nav_.to_cell(u.x, u.y, tcx, tcy);
            const Fixed fit_r = wall_fit_radius(u);
            const bool crushable_here =
                (u.crushes_ff && nav_.has_ff() && nav_.is_ff_cell(tcx, tcy)) ||
                (cliff_leap_ && u.can_jump && nav_.is_cliff_cell(tcx, tcy));
            static const bool kJumpDataGuardOld = std::getenv("OMC_REAPER_JUMP_DATA_OLD") != nullptr;
            auto traverse = [&](int ax, int ay, int bx, int by) {
                if (kJumpDataGuardOld || !u.can_jump || u.jump_dh_max.raw() <= 0 || level_heights_.empty())
                    return nav_.can_traverse(ax, ay, bx, by, u.can_jump, u.walks_cliffs);
                nav_.set_jump_window(u.jump_dh_min, u.jump_dh_max, &level_heights_);
                const bool ok = nav_.can_traverse(ax, ay, bx, by, u.can_jump, u.walks_cliffs);
                nav_.set_jump_window(Fixed(), Fixed(), nullptr);
                return ok;
            };
            auto closed_step = [&](int ax, int ay, int bx, int by) {
                if (nav_.is_blocked_cell(bx, by)) return true;
                if (!level_guard_ || (ax == bx && ay == by)) return false;
                if (!traverse(ax, ay, bx, by)) return true;
                if (ax != bx && ay != by) {
                    if (nav_.has_cuts() && nav_.corner_open(ax, ay, bx - ax, by - ay, fit_r)) return false;
                    if (nav_.is_blocked_cell(bx, ay) || !traverse(ax, ay, bx, ay)) return true;
                    if (nav_.is_blocked_cell(ax, by) || !traverse(ax, ay, ax, by)) return true;
                }
                return false;
            };
            if (nav_.has_cuts() && nav_.is_blocked_cell(tcx, tcy)) {
                const Fixed mdx = u.x - prev_x, mdy = u.y - prev_y;
                const Fixed one = Fixed::from_raw(1);
                int bcx = 0, bcy = 0;
                nav_.to_cell(u.x + (mdx.raw() < 0 ? -one : (mdx.raw() > 0 ? one : Fixed())),
                             u.y + (mdy.raw() < 0 ? -one : (mdy.raw() > 0 ? one : Fixed())), bcx, bcy);
                if (!nav_.is_blocked_cell(bcx, bcy) && (bcx != fcx || bcy != fcy) && !closed_step(fcx, fcy, bcx, bcy)) {
                    tcx = bcx;
                    tcy = bcy;
                }
            }
            if (wall_fit_tol_ && nav_.has_cuts() && nav_.is_blocked_cell(tcx, tcy)) {
                int lx = 0, ly = 0;
                nav_.to_cell(u.x - Fixed::from_raw(1), u.y - Fixed::from_raw(1), lx, ly);
                const int cand[3][2] = {{lx, tcy}, {tcx, ly}, {lx, ly}};
                for (const auto& c : cand) {
                    if ((c[0] == tcx && c[1] == tcy) || nav_.is_blocked_cell(c[0], c[1])) continue;
                    if ((c[0] != fcx || c[1] != fcy) && closed_step(fcx, fcy, c[0], c[1])) continue;
                    tcx = c[0];
                    tcy = c[1];
                    break;
                }
            }
            if (nav_.has_cuts() && nav_.is_blocked_cell(tcx, tcy) && nav_.in_wide_cut_open(tcx, tcy, u.x, u.y)) {
                tcx = fcx;
                tcy = fcy;
            }
            static const bool kCutGapOld = std::getenv("OMC_CORNER_GAP_ENTER_OLD") != nullptr;
            if (!kCutGapOld && nav_.has_cuts() && nav_.is_blocked_cell(tcx, tcy)) {
                int wcx = 0, wcy = 0;
                nav_.to_cell(wp.x, wp.y, wcx, wcy);
                if (wcx == tcx && wcy == tcy) {
                    Fixed mx, my;
                    nav_.cell_center(tcx, tcy, mx, my);
                    const Fixed cs = nav_.cell_size();
                    const Fixed x0 = mx - cs / Fixed::from_int(2), y0 = my - cs / Fixed::from_int(2);
                    for (int k = 0; k < 4; ++k) {
                        const bool right = (k & 1) != 0, top = (k & 2) != 0;
                        const Fixed c = nav_.corner_cut(tcx, tcy, right, top);
                        if (c.raw() <= 0) continue;
                        const Fixed a = right ? x0 + cs - u.x : u.x - x0;
                        const Fixed b = top ? y0 + cs - u.y : u.y - y0;
                        const Fixed wa = right ? x0 + cs - wp.x : wp.x - x0;
                        const Fixed wb = top ? y0 + cs - wp.y : wp.y - y0;
                        if (a + b < c && wa + wb < c) {
                            tcx = fcx;
                            tcy = fcy;
                            break;
                        }
                    }
                }
            }
            if ((tcx != fcx || tcy != fcy) && !crushable_here && closed_step(fcx, fcy, tcx, tcy)) {
                const Fixed full_x = u.x, full_y = u.y;
                u.x = prev_x;
                u.y = prev_y;
                auto free_at = [&](Fixed nx, Fixed ny) {
                    int qx = 0, qy = 0;
                    nav_.to_cell(nx, ny, qx, qy);
                    return !closed_step(fcx, fcy, qx, qy);
                };
                if (full_x.raw() != prev_x.raw() && free_at(full_x, prev_y)) {
                    u.x = full_x;
                } else if (full_y.raw() != prev_y.raw() && free_at(prev_x, full_y)) {
                    u.y = full_y;
                } else if (closed_step_replan_ && !u.wall_replanned) {
                    u.wall_replanned = true;
                    u.path.clear();
                    u.path_next = 0;
                }
                if (closed_step_replan_ && (u.x.raw() != prev_x.raw() || u.y.raw() != prev_y.raw())) u.wall_replanned = false;
                if (closed_step_replan_ && !u.can_jump && leg_stale()) {
                    u.path.clear();
                    u.path_next = 0;
                }
                return false;
            }
            const Fixed body_r = wall_fit_radius_old() ? (u.inner_radius.raw() > 0 ? u.inner_radius : u.radius) : fit_r;
            const Fixed gap_s = wall_gap_slack();
            const Fixed fit_tol = wall_fit_tol_ ? Fixed::from_raw(8) : Fixed();
            if (body_r.raw() > 0) {
                auto disc_overlaps = [&](Fixed cx, Fixed cy) {
                    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                    nav_.to_cell(cx - body_r, cy - body_r, x0, y0);
                    nav_.to_cell(cx + body_r, cy + body_r, x1, y1);
                    const Fixed half = nav_.cell_size() / Fixed::from_int(2);
                    for (int gy = y0; gy <= y1; ++gy)
                        for (int gx = x0; gx <= x1; ++gx) {
                            if (!nav_.is_blocked_cell(gx, gy)) continue;
                            if (u.crushes_ff && nav_.has_ff() && nav_.is_ff_cell(gx, gy)) continue;
                            if (cliff_leap_ && u.can_jump && nav_.is_cliff_cell(gx, gy)) continue;
                            Fixed mx, my;
                            nav_.cell_center(gx, gy, mx, my);
                            Fixed nx = cx < mx - half ? mx - half : (cx > mx + half ? mx + half : cx);
                            Fixed ny = cy < my - half ? my - half : (cy > my + half ? my + half : cy);
                            Fixed reach = body_r - gap_s;
                            bool cut_line = false;
                            if (nav_.has_cuts() && nav_.nearest_solid(gx, gy, cx, cy, nx, ny)) {
                                cut_line = true;
                                if (fit_tol.raw() > 0) {
                                    const Fixed ex0 = mx - half, ex1 = mx + half, ey0 = my - half, ey1 = my + half;
                                    cut_line = !(nx == ex0 || nx == ex1 || ny == ey0 || ny == ey1);
                                }
                                if (cut_line) reach = body_r - kContactSlack;
                            }
                            if (!cut_line) reach = reach - fit_tol;
                            const Fixed dx = nx - cx, dy = ny - cy;
                            if (reach.raw() > 0 && dx * dx + dy * dy < reach * reach) return true;
                        }
                    return false;
                };
                if (!disc_overlaps(prev_x, prev_y) && disc_overlaps(u.x, u.y)) {
                    const Fixed full_x = u.x, full_y = u.y;
                    u.x = prev_x;
                    u.y = prev_y;
                    const Fixed adx = full_x > prev_x ? full_x - prev_x : prev_x - full_x;
                    const Fixed ady = full_y > prev_y ? full_y - prev_y : prev_y - full_y;
                    const bool x_ok = full_x.raw() != prev_x.raw() && !disc_overlaps(full_x, prev_y) &&
                                      (!wall_minor_slide_ || !disc_slide_ || adx + adx >= ady);
                    const bool y_ok = !x_ok && full_y.raw() != prev_y.raw() && !disc_overlaps(prev_x, full_y) &&
                                      (!wall_minor_slide_ || !disc_slide_ || ady + ady >= adx);
                    if (x_ok) {
                        u.x = full_x;
                    } else if (y_ok) {
                        u.y = full_y;
                    } else {
                        if (disc_slide_) {
                            Fixed sx = full_x, sy = full_y;
                            const Fixed half = nav_.cell_size() / Fixed::from_int(2);
                            const Fixed eps = Fixed::from_raw(2);
                            for (int pass = 0; pass < 2; ++pass) {
                                int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
                                nav_.to_cell(sx - body_r, sy - body_r, x0, y0);
                                nav_.to_cell(sx + body_r, sy + body_r, x1, y1);
                                for (int gy = y0; gy <= y1; ++gy)
                                    for (int gx = x0; gx <= x1; ++gx) {
                                        if (!nav_.is_blocked_cell(gx, gy)) continue;
                                        if (u.crushes_ff && nav_.has_ff() && nav_.is_ff_cell(gx, gy)) continue;
                                        if (cliff_leap_ && u.can_jump && nav_.is_cliff_cell(gx, gy)) continue;
                                        Fixed mx, my;
                                        nav_.cell_center(gx, gy, mx, my);
                                        Fixed nx = sx < mx - half ? mx - half : (sx > mx + half ? mx + half : sx);
                                        Fixed ny = sy < my - half ? my - half : (sy > my + half ? my + half : sy);
                                        Fixed reach = body_r - gap_s;
                                        if (nav_.has_cuts() && nav_.nearest_solid(gx, gy, sx, sy, nx, ny)) reach = body_r - kContactSlack;
                                        const Fixed dx = sx - nx, dy = sy - ny;
                                        const Fixed d = isqrt(dx * dx + dy * dy);
                                        if (d.raw() <= 0 || d >= reach) continue;
                                        const Fixed push = reach - d + eps;
                                        sx = sx + dx * push / d;
                                        sy = sy + dy * push / d;
                                    }
                            }
                            const Fixed ox = wp.x - prev_x, oy = wp.y - prev_y, nx = wp.x - sx, ny = wp.y - sy;
                            int qx = 0, qy = 0;
                            nav_.to_cell(sx, sy, qx, qy);
                            static const bool kEdgeGoalOld = std::getenv("OMC_WALL_EDGE_GOAL_OLD") != nullptr;
                            bool side_slid = false;
                            const Fixed mvx = full_x - prev_x, mvy = full_y - prev_y;
                            const Fixed mvl = raw_length(mvx, mvy);
                            if (!kEdgeGoalOld && u.wall_replanned && mvl.raw() > 0 &&
                                (disc_overlaps(sx, sy) || nav_.is_blocked_cell(qx, qy) || nx * nx + ny * ny >= ox * ox + oy * oy)) {
                                const Fixed inc = Fixed::from_ratio(1, 64);
                                for (int n = 1; !side_slid && inc * Fixed::from_int(n) <= body_r; ++n)
                                    for (int side = 0; side < 2 && !side_slid; ++side) {
                                        const Fixed t = inc * Fixed::from_int(side == 0 ? n : -n);
                                        const Fixed cx = full_x - mvy * t / mvl, cy = full_y + mvx * t / mvl;
                                        int lx = 0, ly = 0;
                                        nav_.to_cell(cx, cy, lx, ly);
                                        if (nav_.is_blocked_cell(lx, ly) || closed_step(fcx, fcy, lx, ly) || disc_overlaps(cx, cy)) continue;
                                        const Fixed ex = wp.x - cx, ey = wp.y - cy;
                                        if (ex * ex + ey * ey >= ox * ox + oy * oy) continue;
                                        u.x = cx;
                                        u.y = cy;
                                        side_slid = true;
                                    }
                            }
                            if (!side_slid && !disc_overlaps(sx, sy) && !nav_.is_blocked_cell(qx, qy) && nx * nx + ny * ny < ox * ox + oy * oy) {
                                u.x = sx;
                                u.y = sy;
                            } else if (!u.wall_replanned) {
                                u.wall_replanned = true;
                                u.path.clear();
                                u.path_next = 0;
                            }
                        }
                    }
                    static const bool kMinorFallbackOld = std::getenv("OMC_WALL_MINOR_FALLBACK_OLD") != nullptr;
                    if (!kMinorFallbackOld && wall_minor_slide_ && disc_slide_ && u.x.raw() == prev_x.raw() && u.y.raw() == prev_y.raw()) {
                        if (full_x.raw() != prev_x.raw() && !disc_overlaps(full_x, prev_y)) u.x = full_x;
                        else if (full_y.raw() != prev_y.raw() && !disc_overlaps(prev_x, full_y)) u.y = full_y;
                    }
                    if (u.x.raw() != prev_x.raw() || u.y.raw() != prev_y.raw()) u.wall_replanned = false;
                    if (closed_step_replan_ && !u.can_jump && leg_stale()) {
                        u.path.clear();
                        u.path_next = 0;
                    }
                    return false;
                }
            }
        }
        u.wall_replanned = false;
        if (arrived || (u.leg_ticks != 0 && raw_length(wp.x - u.x, wp.y - u.y) + Fixed::from_ratio(1, 64) < u.leg_best)) u.leg_ticks = 0;
        if (arrived) {
            ++u.path_next;
            if (u.path_next >= u.path.size()) {
                u.path.clear();
                u.path_next = 0;
                return true;
            }
        }
        return false;
    }
    return true;
}

static bool anchor_zone_occupied(const std::vector<Unit>& units, const std::vector<uint32_t>& ids, const Unit& u) {
    const Fixed us = u.radius;
    for (const uint32_t id : ids) {
        const Unit& o = units[id];
        if (&o == &u) continue;
        if (!o.alive || o.flying || o.burrowed) continue;
        if (!o.orders.empty() || o.moved_this_tick || o.pushed_this_tick || o.push_release != 0)
            continue;
        if (u.collide_flags != 0 && o.collide_flags != 0 &&
            (u.collide_flags & o.collide_flags) == 0) continue;
        const Fixed os = o.radius;
        const Fixed zone = us + os - kContactSlack;
        const Fixed ddx = o.x - u.anchor_x, ddy = o.y - u.anchor_y;
        if (ddx * ddx + ddy * ddy < zone * zone) return true;
    }
    return false;
}

static Fixed raw_length(Fixed dx, Fixed dy) {
    const std::int64_t q = std::int64_t(dx.raw()) * dx.raw() + std::int64_t(dy.raw()) * dy.raw();
    if (q <= 0) return Fixed();
    std::int64_t lo = 0, hi = 0x7FFFFFFF;
    while (lo < hi) {
        const std::int64_t mid = lo + ((hi - lo + 1) >> 1);
        if (mid * mid <= q) lo = mid; else hi = mid - 1;
    }
    return Fixed::from_raw(std::int32_t(lo));
}

bool World::sep_drifted(const Unit& m, Fixed qx, Fixed qy) {
    const int64_t dx = int64_t(m.x.raw()) - qx.raw(), dy = int64_t(m.y.raw()) - qy.raw();
    const int64_t d = Fixed::from_int(1).raw();
    return dx > d || dx < -d || dy > d || dy < -d;
}

void World::sep_grid_fill(const std::vector<uint32_t>& ids, const std::vector<Fixed>& px, const std::vector<Fixed>& py,
                          Fixed& max_r) {
    max_r = Fixed();
    Fixed lo_x, lo_y, hi_x, hi_y;
    bool first = true;
    for (const uint32_t j : ids) {
        if (first || px[j] < lo_x) lo_x = px[j];
        if (first || py[j] < lo_y) lo_y = py[j];
        if (first || px[j] > hi_x) hi_x = px[j];
        if (first || py[j] > hi_y) hi_y = py[j];
        first = false;
    }
    sep_grid_.reset(lo_x, lo_y, hi_x, hi_y, units_.size());
    for (const uint32_t j : ids) {
        sep_grid_.insert(j, px[j], py[j]);
        if (units_[j].radius > max_r) max_r = units_[j].radius;
    }
}

void World::sep_grid_near(const Unit& m, Fixed half, Fixed& qx, Fixed& qy, bool after, uint32_t last) {
    qx = m.x;
    qy = m.y;
    sep_grid_.query_sorted(qx - half, qy - half, qx + half, qy + half, sep_cands_);
    if (after) sep_cands_.erase(sep_cands_.begin(), std::upper_bound(sep_cands_.begin(), sep_cands_.end(), last));
}

void World::apply_separation() {
    if (!separation_) return;
    const size_t n = units_.size();
    sep_all_.clear();
    for (size_t i = 0; i < n; ++i) {
        const Unit& u = units_[i];
        if (u.alive || u.air_expand != 0 || u.moved_this_tick || u.pushed_this_tick) sep_all_.push_back(uint32_t(i));
    }
    const bool by_grid = grid_on_;
    bool anchor_grid = false;
    Fixed anchor_max_r;
    for (const uint32_t i : sep_all_) {
        Unit& u = units_[i];
        if (!u.alive || !u.has_anchor) continue;
        if (u.flying) continue;
        const bool own_walk_home =
            u.orders.size() == 1 && u.orders.front().type == OrderType::Move &&
            u.orders.front().tx.raw() == u.anchor_x.raw() &&
            u.orders.front().ty.raw() == u.anchor_y.raw();
        if (!u.orders.empty() && !own_walk_home) { u.has_anchor = false; continue; }
        if (u.push_release != 0) continue;
        bool occupied = false;
        if (by_grid) {
            if (!anchor_grid) {
                anchor_grid = true;
                sep_ids_.clear();
                sep_ax_.resize(n);
                sep_ay_.resize(n);
                for (const uint32_t j : sep_all_) {
                    const Unit& o = units_[j];
                    sep_ax_[j] = o.x;
                    sep_ay_[j] = o.y;
                    if (o.alive && !o.flying && !o.burrowed) sep_ids_.push_back(j);
                }
                sep_grid_fill(sep_ids_, sep_ax_, sep_ay_, anchor_max_r);
            }
            const Fixed half = u.radius + anchor_max_r + Fixed::from_int(1);
            const std::vector<Unit>& all = units_;
            occupied = sep_grid_.any_in(u.anchor_x - half, u.anchor_y - half, u.anchor_x + half, u.anchor_y + half,
                                        [&](uint32_t j) {
                                            const Unit& o = all[j];
                                            if (&o == &u) return false;
                                            if (!o.orders.empty() || o.moved_this_tick || o.pushed_this_tick || o.push_release != 0)
                                                return false;
                                            if (u.collide_flags != 0 && o.collide_flags != 0 &&
                                                (u.collide_flags & o.collide_flags) == 0) return false;
                                            const Fixed zone = u.radius + o.radius - kContactSlack;
                                            const Fixed ddx = o.x - u.anchor_x, ddy = o.y - u.anchor_y;
                                            return ddx * ddx + ddy * ddy < zone * zone;
                                        });
        } else {
            occupied = anchor_zone_occupied(units_, sep_all_, u);
        }
        if (occupied) {
            u.has_anchor = false;
            if (own_walk_home) {
                u.orders.clear();
                u.moved_this_tick = false;
            }
        }
    }
    constexpr Fixed kSlack = kContactSlack;
    sep_budget_.resize(n);
    sep_allowance_.resize(n);
    sep_x0_.resize(n);
    sep_y0_.resize(n);
    sep_held_.assign(n, 0);
    if (sep_respects_nav_) {
        sep_in_x_.resize(n);
        sep_in_y_.resize(n);
        for (const uint32_t i : sep_all_) {
            sep_in_x_[i] = units_[i].x;
            sep_in_y_[i] = units_[i].y;
        }
    }
    std::vector<Fixed>& budget = sep_budget_;
    std::vector<Fixed>& allowance = sep_allowance_;
    std::vector<Fixed>& pass_x0 = sep_x0_;
    std::vector<Fixed>& pass_y0 = sep_y0_;
    for (const uint32_t i : sep_all_) {
        const Unit& u = units_[i];
        const Fixed step = u.speed * dt();
        allowance[i] = u.speed.raw() == 0 ? step : top_speed(u) * dt();
        budget[i] = step;
        const bool walked = u.loco_moved.raw() > 0;
        pass_x0[i] = walked ? u.loco_x0 : u.x;
        pass_y0[i] = walked ? u.loco_y0 : u.y;
    }
    static thread_local std::vector<uint32_t> sep_list;
    static thread_local std::vector<Fixed> sep_px, sep_py, sep_pr;
    sep_px.resize(n);
    sep_py.resize(n);
    sep_pr.resize(n);
    sep_list.clear();
    for (const uint32_t j : sep_all_) {
        const Unit& b = units_[j];
        sep_px[j] = b.x;
        sep_py[j] = b.y;
        sep_pr[j] = b.radius;
        if (!b.alive || b.burrowed || b.flying || b.speed.raw() == 0) continue;
        if (collision_suppressed(b) || b.construct_target != kNoTarget) continue;
        sep_list.push_back(j);
    }
    Fixed sep_max_r;
    if (by_grid) sep_grid_fill(sep_list, sep_px, sep_py, sep_max_r);
    for (const uint32_t i : sep_all_) {
        Unit& m = units_[i];
        if (!m.alive || m.burrowed || m.flying || !m.moved_this_tick) continue;
        if (collision_suppressed(m)) continue;
        if (m.speed.raw() == 0) continue;
        Fixed tdx = m.move_target_x - m.x, tdy = m.move_target_y - m.y;
        Fixed t2 = tdx * tdx + tdy * tdy;
        if (t2.raw() <= 0 && turn_limit_) {
            fixed_sincos(m.facing, tdx, tdy);
            t2 = tdx * tdx + tdy * tdy;
        }
        if (t2.raw() <= 0) continue;
        const Fixed tlen = raw_length(tdx, tdy);
        if (tlen.raw() <= 0) continue;
        const Fixed ux = tdx / tlen, uy = tdy / tlen;
        const Fixed lx = Fixed() - uy, ly = ux;
        auto press = [&](const size_t j) {
            if (j == i) return;
            {
                const Fixed pdx = sep_px[j] - m.x, pdy = sep_py[j] - m.y;
                const Fixed preach = m.radius + sep_pr[j] - kSlack;
                if (preach.raw() <= 0 || pdx * pdx + pdy * pdy >= preach * preach) return;
            }
            Unit& b = units_[j];
            if (m.collide_flags != 0 && b.collide_flags != 0 &&
                (m.collide_flags & b.collide_flags) == 0) return;
            if (harvesting(m) && harvesting(b) && b.moved_this_tick) return;
            const Fixed ms = sep_of(m);
            const Fixed bs = sep_of(b);
            const Fixed sum = ms + bs;
            const Fixed contact = m.radius + b.radius;
            if (sum.raw() <= 0) return;
            const Fixed dx = b.x - m.x, dy = b.y - m.y;
            const bool coincident = (dx.raw() == 0 && dy.raw() == 0);
            if (!coincident && (dx * ux + dy * uy).raw() <= 0) return;
            const Fixed d2 = dx * dx + dy * dy;
            const Fixed reach = contact - kSlack;
            if (reach.raw() <= 0) return;
            if (d2 >= reach * reach) return;
            {
                static const bool kGoalPress = std::getenv("OMC_SEP_NO_GOAL_PRESS") == nullptr;
                if (kGoalPress && !m.orders.empty() && are_allied(m.player, b.player)) {
                    const Order& mo = m.orders.front();
                    const bool pt = mo.type == OrderType::Move || mo.type == OrderType::AttackMove;
                    const bool b_crowd = b.arrived && b.arrive_x == mo.tx && b.arrive_y == mo.ty;
                    const Fixed gx = mo.tx - b.x, gy = mo.ty - b.y;
                    if (pt && !b_crowd && b.orders.empty() && !b.moved_this_tick && gx * gx + gy * gy < reach * reach) {
                        const Fixed d = raw_length(dx, dy);
                        const Fixed nx = d.raw() > 0 ? dx / d : ux, ny = d.raw() > 0 ? dy / d : uy;
                        const Fixed deficit = reach - d;
                        const Fixed recoil = Fixed::from_raw(deficit.raw() >> 3);
                        Fixed push = deficit - recoil;
                        if (push > budget[j]) push = budget[j];
                        budget[j] = budget[j] - push;
                        const Fixed pre_x = b.x, pre_y = b.y;
                        m.x = m.x - nx * recoil;
                        m.y = m.y - ny * recoil;
                        b.x = b.x + nx * push;
                        b.y = b.y + ny * push;
                        sep_px[i] = m.x;
                        sep_py[i] = m.y;
                        sep_px[j] = b.x;
                        sep_py[j] = b.y;
                        if (by_grid) {
                            sep_grid_.move(i, m.x, m.y);
                            sep_grid_.move(uint32_t(j), b.x, b.y);
                        }
                        if (push.raw() > 0) {
                            if (!b.has_anchor && b.orders.empty() && !b.moved_this_tick && b.push_release == 0) {
                                b.has_anchor = true;
                                b.anchor_x = pre_x;
                                b.anchor_y = pre_y;
                            }
                            b.pushed_this_tick = true;
                            b.push_dir_x = nx;
                            b.push_dir_y = ny;
                        }
                        return;
                    }
                }
            }
            Fixed lat = dx * lx + dy * ly;
            const Fixed sign = lat.raw() >= 0 ? Fixed::from_int(1) : Fixed::from_int(-1);
            if (lat.raw() < 0) lat = Fixed() - lat;
            if (lat >= sum) return;
            const Fixed need = sum - lat;
            bool m_stiff = m.allied_push_priority >= 1;
            bool b_stiff = b.allied_push_priority >= 1;
            static const bool kEnemyPushOld = std::getenv("OMC_SEP_ENEMY_PUSH_OLD") != nullptr;
            if (!kEnemyPushOld && !are_allied(m.player, b.player)) {
                m_stiff = false;
                b_stiff = true;
            } else if (sep_push_rules_) {
                const bool b_holds = !b.moved_this_tick && !b.orders.empty() &&
                                     b.orders.front().type == OrderType::HoldPosition;
                if (b_holds || m.push_priority < b.push_priority) {
                    m_stiff = false;
                    b_stiff = true;
                } else if (m.push_priority > b.push_priority) {
                    m_stiff = true;
                    b_stiff = false;
                }
            }
            Fixed share_m, share_b;
            if (m_stiff == b_stiff) {
                share_m = need / Fixed::from_int(2);
                share_b = need - share_m;
            } else if (m_stiff) {
                share_m = Fixed(); share_b = need;
            } else {
                share_m = need; share_b = Fixed();
                sep_held_[j] = 1;
            }
            const Fixed mcap = budget[i];
            const Fixed bcap = budget[j];
            if (share_m > mcap) share_m = mcap;
            if (share_b > bcap) share_b = bcap;
            budget[i] = budget[i] - share_m;
            budget[j] = budget[j] - share_b;
            const Fixed pre_x = b.x, pre_y = b.y;
            m.x = m.x - lx * sign * share_m;
            m.y = m.y - ly * sign * share_m;
            b.x = b.x + lx * sign * share_b;
            b.y = b.y + ly * sign * share_b;
            sep_px[i] = m.x;
            sep_py[i] = m.y;
            sep_px[j] = b.x;
            sep_py[j] = b.y;
            if (by_grid) {
                sep_grid_.move(i, m.x, m.y);
                sep_grid_.move(uint32_t(j), b.x, b.y);
            }
            if (share_b.raw() > 0) {
                if (!b.has_anchor && b.orders.empty() && !b.moved_this_tick &&
                    b.push_release == 0) {
                    b.has_anchor = true;
                    b.anchor_x = pre_x;
                    b.anchor_y = pre_y;
                }
                b.pushed_this_tick = true;
                b.push_dir_x = lx * sign;
                b.push_dir_y = ly * sign;
            }
        };
        if (by_grid) {
            const Fixed half = m.radius + sep_max_r + Fixed::from_int(2);
            Fixed qx, qy;
            sep_grid_near(m, half, qx, qy, false, 0);
            for (size_t k = 0; k < sep_cands_.size();) {
                if (k > 0 && sep_drifted(m, qx, qy)) {
                    sep_grid_near(m, half, qx, qy, true, sep_cands_[k - 1]);
                    k = 0;
                    continue;
                }
                press(sep_cands_[k++]);
            }
        } else {
            for (const uint32_t jl : sep_list) press(jl);
        }
    }
    sep_list.clear();
    for (const uint32_t j : sep_all_) {
        const Unit& b = units_[j];
        if (!b.alive || b.burrowed || b.flying || b.speed.raw() == 0) continue;
        if (!b.orders.empty() || b.moved_this_tick || b.pushed_this_tick || !b.arrived) continue;
        sep_list.push_back(j);
    }
    Fixed arrive_max_r;
    bool arrive_grid = false;
    for (const uint32_t i : sep_all_) {
        Unit& m = units_[i];
        if (!m.alive || m.burrowed || m.flying || !m.moved_this_tick || m.loco_moved.raw() <= 0) continue;
        if (m.orders.empty()) continue;
        const Order& mo = m.orders.front();
        if (mo.type != OrderType::Move && mo.type != OrderType::AttackMove) continue;
        auto settle = [&](const size_t j) {
            if (j == i) return;
            const Unit& b = units_[j];
            if (!(b.arrive_x == mo.tx) || !(b.arrive_y == mo.ty)) return;
            if (!are_allied(b.player, m.player)) return;
            {
                const Fixed gx = mo.tx - b.x, gy = mo.ty - b.y, blob = (m.radius + b.radius) * Fixed::from_int(4);
                if (gx * gx + gy * gy > blob * blob) return;
            }
            const Fixed contact = m.radius + b.radius - kSlack;
            if (contact.raw() <= 0) return;
            const Fixed c2 = contact * contact;
            const Fixed dx1 = m.x - b.x, dy1 = m.y - b.y;
            if (dx1 * dx1 + dy1 * dy1 >= c2) return;
            const Fixed dx0 = m.loco_x0 - b.x, dy0 = m.loco_y0 - b.y;
            if (dx0 * dx0 + dy0 * dy0 < c2) return;
            const Fixed vx = m.x - m.loco_x0, vy = m.y - m.loco_y0;
            int32_t lo = 0, hi = Fixed::from_int(1).raw();
            for (int it = 0; it < 12; ++it) {
                const int32_t mid = (lo + hi) / 2;
                const Fixed s = Fixed::from_raw(mid);
                const Fixed px = m.loco_x0 + vx * s - b.x, py = m.loco_y0 + vy * s - b.y;
                if (px * px + py * py >= c2) lo = mid; else hi = mid;
            }
            const Fixed s = Fixed::from_raw(lo);
            m.x = m.loco_x0 + vx * s;
            m.y = m.loco_y0 + vy * s;
        };
        if (by_grid) {
            if (!arrive_grid) {
                arrive_grid = true;
                sep_ax_.resize(n);
                sep_ay_.resize(n);
                for (const uint32_t j : sep_list) {
                    sep_ax_[j] = units_[j].x;
                    sep_ay_[j] = units_[j].y;
                }
                sep_grid_fill(sep_list, sep_ax_, sep_ay_, arrive_max_r);
            }
            const Fixed half = m.radius + arrive_max_r + Fixed::from_int(2);
            Fixed qx, qy;
            sep_grid_near(m, half, qx, qy, false, 0);
            for (size_t k = 0; k < sep_cands_.size();) {
                if (k > 0 && sep_drifted(m, qx, qy)) {
                    sep_grid_near(m, half, qx, qy, true, sep_cands_[k - 1]);
                    k = 0;
                    continue;
                }
                settle(sep_cands_[k++]);
            }
        } else {
            for (const uint32_t jl : sep_list) settle(jl);
        }
    }
    for (const uint32_t i : sep_all_) {
        Unit& u = units_[i];
        if (!u.alive || u.flying || u.burrowed) continue;
        if (u.pushed_this_tick) { u.push_release = 2; continue; }
        if (u.push_release == 2) {
            const Fixed step = u.speed / Fixed::from_int(32);
            u.x = u.x + u.push_dir_x * step;
            u.y = u.y + u.push_dir_y * step;
            u.push_release = 1;
            continue;
        }
        if (u.push_release == 1) {
            const Fixed step = u.speed / Fixed::from_int(64);
            u.x = u.x + u.push_dir_x * step;
            u.y = u.y + u.push_dir_y * step;
            u.push_release = 0;
            if (u.has_anchor) {
                if (anchor_zone_occupied(units_, sep_all_, u)) {
                    u.has_anchor = false;
                } else {
                    issue(u.id, Order{OrderType::Move, u.anchor_x, u.anchor_y, kNoTarget}, false,
                          false);
                }
            }
            continue;
        }
        if (u.has_anchor && u.orders.empty()) {
            if (move_toward(u, u.anchor_x, u.anchor_y, u.speed * dt()))
                u.has_anchor = false;
        }
    }
    sep_list.clear();
    for (const uint32_t j : sep_all_) {
        const Unit& b = units_[j];
        if (!b.alive || b.flying || b.burrowed || b.speed.raw() == 0) continue;
        if (!b.orders.empty() || !b.arrived || b.moved_this_tick) continue;
        sep_list.push_back(j);
    }
    Fixed idle_max_r;
    const bool idle_grid = by_grid && sep_list.size() > 1;
    if (idle_grid) {
        sep_ax_.resize(n);
        sep_ay_.resize(n);
        for (const uint32_t j : sep_list) {
            sep_ax_[j] = units_[j].x;
            sep_ay_[j] = units_[j].y;
        }
        sep_grid_fill(sep_list, sep_ax_, sep_ay_, idle_max_r);
    }
    for (size_t ia = 0; ia < sep_list.size(); ++ia) {
        Unit& a = units_[sep_list[ia]];
        auto part = [&](Unit& b) {
            if (!are_allied(a.player, b.player)) return;
            if (a.collide_flags != 0 && b.collide_flags != 0 && (a.collide_flags & b.collide_flags) == 0) return;
            const Fixed contact = a.radius + b.radius - kContactSlack;
            if (contact.raw() <= 0) return;
            Fixed dx = b.x - a.x, dy = b.y - a.y;
            Fixed d2 = dx * dx + dy * dy;
            if (d2 >= contact * contact) return;
            if (d2.raw() <= 0) {
                dx = Fixed::from_raw(1);
                dy = Fixed();
                d2 = dx * dx;
            }
            const Fixed d = raw_length(dx, dy);
            if (d.raw() <= 0) return;
            const Fixed half = (contact - d) / Fixed::from_int(2);
            const Fixed ux = dx / d, uy = dy / d;
            const Fixed step_a = a.speed * dt(), step_b = b.speed * dt();
            const Fixed sa = half < step_a ? half : step_a, sb = half < step_b ? half : step_b;
            a.x = a.x - ux * sa;
            a.y = a.y - uy * sa;
            b.x = b.x + ux * sb;
            b.y = b.y + uy * sb;
            if (idle_grid) {
                sep_grid_.move(a.id, a.x, a.y);
                sep_grid_.move(b.id, b.x, b.y);
            }
        };
        if (idle_grid) {
            const Fixed half = a.radius + idle_max_r + Fixed::from_int(2);
            Fixed qx, qy;
            sep_grid_near(a, half, qx, qy, true, a.id);
            for (size_t k = 0; k < sep_cands_.size();) {
                if (k > 0 && sep_drifted(a, qx, qy)) {
                    sep_grid_near(a, half, qx, qy, true, sep_cands_[k - 1]);
                    k = 0;
                    continue;
                }
                part(units_[sep_cands_[k++]]);
            }
        } else {
            for (size_t jb = ia + 1; jb < sep_list.size(); ++jb) part(units_[sep_list[jb]]);
        }
    }

    static constexpr std::uint8_t kAirPartnerFlag = 0x80;
    static constexpr std::int32_t kAirPeakMax = 7;
    auto air_quantum = [](const Unit& u) { return u.speed.raw() / 256; };
    static constexpr std::int32_t kAirOnsetPeriod = 8;
    if ((tick_ + 1) % kAirOnsetPeriod == 0) {
        sep_list.clear();
        for (const uint32_t j : sep_all_) {
            const Unit& b = units_[j];
            if (!b.alive || !b.flying || b.burrowed || b.loaded || b.moved_this_tick) continue;
            if (tick_ - b.air_onset_tick < kAirOnsetPeriod - 1 || b.speed.raw() == 0) continue;
            sep_list.push_back(j);
        }
        for (size_t ia = 0; ia < sep_list.size(); ++ia) {
            Unit& a = units_[sep_list[ia]];
            if (a.air_expand) continue;
            for (size_t jb = ia + 1; jb < sep_list.size(); ++jb) {
                Unit& b = units_[sep_list[jb]];
                if (b.air_expand) continue;
                if (a.collide_flags != 0 && b.collide_flags != 0 &&
                    (a.collide_flags & b.collide_flags) == 0) continue;
                const Fixed as = sep_of(a);
                const Fixed bs = sep_of(b);
                const Fixed sum = as + bs;
                if (sum.raw() <= 0) continue;
                Fixed dx = b.x - a.x, dy = b.y - a.y;
                Fixed d = raw_length(dx, dy);
                if (d >= sum) continue;
                if (d.raw() <= 0) {
                    dx = Fixed::from_raw(1);
                    dy = Fixed();
                    d = raw_length(dx, dy);
                    if (d.raw() <= 0) continue;
                }
                const Fixed nx = dx / d, ny = dy / d;
                const std::int32_t ua = air_quantum(a), ub = air_quantum(b);
                if (ua <= 0 && ub <= 0) continue;
                std::int32_t peak = 1, cumulative = 0;
                for (; peak <= kAirPeakMax; ++peak) {
                    cumulative += peak * ua + (peak - 1) * ub;
                    if (cumulative >= kSlack.raw()) break;
                }
                if (peak > kAirPeakMax) peak = kAirPeakMax;
                const std::uint8_t ticks = std::uint8_t(2 * peak - 1);
                const std::uint8_t head = std::uint8_t(peak << 4);
                a.air_expand = std::uint8_t(ticks | head);
                a.push_dir_x = Fixed() - nx;
                a.push_dir_y = Fixed() - ny;
                b.air_expand = std::uint8_t(ticks | head | kAirPartnerFlag);
                b.push_dir_x = nx;
                b.push_dir_y = ny;
                break;
            }
        }
    }
    for (const uint32_t i : sep_all_) {
        Unit& u = units_[i];
        if (u.air_expand == 0) continue;
        if (!u.alive || !u.flying) { u.air_expand = 0; continue; }
        const std::int32_t left = std::int32_t(u.air_expand & 0x0F);
        const std::int32_t peak = std::int32_t((u.air_expand >> 4) & 0x07);
        std::int32_t level = left <= peak ? left : 2 * peak - left;
        if (u.air_expand & kAirPartnerFlag) --level;
        if (level > 0) {
            const Fixed step = Fixed::from_raw(level * air_quantum(u));
            u.x = u.x + u.push_dir_x * step;
            u.y = u.y + u.push_dir_y * step;
        }
        u.air_expand = std::uint8_t((left - 1) | (u.air_expand & 0xF0));
        if ((u.air_expand & 0x0F) == 0) u.air_expand = 0;
    }
    static const bool kHoldsPushed = std::getenv("OMC_R701B_HOLDS_PUSHED") != nullptr;
    sep_list.clear();
    sep_px.clear();
    sep_py.clear();
    sep_pr.clear();
    for (const uint32_t j : sep_all_) {
        const Unit& r = units_[j];
        if (!r.alive || r.flying || r.burrowed || r.speed.raw() == 0 || r.moved_this_tick) continue;
        if (collision_suppressed(r)) continue;
        if (!kHoldsPushed && r.pushed_this_tick) continue;
        sep_list.push_back(j);
        sep_px.push_back(r.x);
        sep_py.push_back(r.y);
        sep_pr.push_back(sep_of(r));
    }
    for (const uint32_t i : sep_all_) {
        Unit& m = units_[i];
        if (!m.alive || m.flying || m.burrowed || !m.moved_this_tick || m.speed.raw() == 0) continue;
        if (collision_suppressed(m)) continue;
        const Fixed m_sr = sep_of(m);
        for (size_t k = 0; k < sep_list.size(); ++k) {
            const uint32_t rl = sep_list[k];
            {
                const Fixed pgap = m_sr + sep_pr[k] - kContactSlack;
                if (pgap.raw() <= 0) continue;
                const Fixed pdx = m.x - sep_px[k], pdy = m.y - sep_py[k];
                const Fixed q = pdx * pdx + pdy * pdy;
                if (q.raw() > 0 && (uint64_t(q.raw()) << Fixed::kShift) >= uint64_t(pgap.raw()) * uint64_t(pgap.raw())) continue;
            }
            const Unit& r = units_[rl];
            if (r.id == m.id) continue;
            if (rest_push_collide_ && m.collide_flags != 0 && r.collide_flags != 0 &&
                (m.collide_flags & r.collide_flags) == 0)
                continue;
            {
                static const bool kHeldInside = std::getenv("OMC_SEP_NO_HELD_INSIDE") == nullptr;
                const size_t ri = rl;
                if (kHeldInside && ri < sep_held_.size() && sep_held_[ri]) {
                    const Fixed hb_x = pass_x0[i] - r.x, hb_y = pass_y0[i] - r.y;
                    const Fixed held_gap = (sep_of(m)) +
                                           (sep_of(r)) - kContactSlack;
                    if (raw_length(hb_x, hb_y) + Fixed::from_raw(16) < held_gap) continue;
                }
            }
            const Fixed msr = sep_of(m);
            const Fixed rsr = sep_of(r);
            const Fixed gap = msr + rsr - kContactSlack;
            if (gap.raw() <= 0) continue;
            const Fixed dx = m.x - r.x, dy = m.y - r.y;
            const Fixed d = isqrt(dx * dx + dy * dy);
            if (d >= gap) continue;
            if (d.raw() > 0) {
                m.x = r.x + (dx / d) * gap;
                m.y = r.y + (dy / d) * gap;
            } else {
                const Fixed bx = pass_x0[i] - r.x, by = pass_y0[i] - r.y;
                const Fixed bl = isqrt(bx * bx + by * by);
                if (bl.raw() > 0) {
                    m.x = r.x + (bx / bl) * gap;
                    m.y = r.y + (by / bl) * gap;
                }
            }
        }
    }
    for (const uint32_t i : sep_all_) {
        Unit& u = units_[i];
        if (!u.alive || u.speed.raw() == 0) continue;
        const Fixed allow = allowance[i];
        const Fixed dx = u.x - pass_x0[i], dy = u.y - pass_y0[i];
        const Fixed travelled = raw_length(dx, dy);
        if (travelled <= allow || travelled.raw() <= 0) continue;
        u.x = pass_x0[i] + (dx / travelled) * allow;
        u.y = pass_y0[i] + (dy / travelled) * allow;
    }
    if (sep_respects_nav_ && nav_.configured() && nav_.has_blocked()) {
        auto blocked = [&](Fixed x, Fixed y) {
            int cx = 0, cy = 0;
            nav_.to_cell(x, y, cx, cy);
            return !nav_.in_bounds(cx, cy) || nav_.is_blocked_cell(cx, cy);
        };
        static const bool kSepLevelOld = std::getenv("OMC_SEP_LEVEL_OLD") != nullptr;
        for (const uint32_t i : sep_all_) {
            Unit& u = units_[i];
            if (!u.alive || u.speed.raw() == 0 || u.flying || u.loaded || u.walks_cliffs || collision_suppressed(u)) continue;
            const Fixed ix = sep_in_x_[i], iy = sep_in_y_[i];
            if (u.x == ix && u.y == iy) continue;
            if (blocked(ix, iy)) continue;
            auto closed = [&](Fixed x, Fixed y) {
                if (blocked(x, y)) return true;
                if (kSepLevelOld || !level_guard_) return false;
                int ax = 0, ay = 0, bx = 0, by = 0;
                nav_.to_cell(ix, iy, ax, ay);
                nav_.to_cell(x, y, bx, by);
                if (ax == bx && ay == by) return false;
                if (!nav_.can_traverse(ax, ay, bx, by, u.can_jump, u.walks_cliffs)) return true;
                if (ax != bx && ay != by)
                    return nav_.is_blocked_cell(bx, ay) || nav_.is_blocked_cell(ax, by) ||
                           !nav_.can_traverse(ax, ay, bx, ay, u.can_jump, u.walks_cliffs) ||
                           !nav_.can_traverse(ax, ay, ax, by, u.can_jump, u.walks_cliffs);
                return false;
            };
            if (!closed(u.x, u.y)) continue;
            if (!closed(u.x, iy)) u.y = iy;
            else if (!closed(ix, u.y)) u.x = ix;
            else {
                u.x = ix;
                u.y = iy;
            }
        }
    }
    if (creep_.has_sources())
        for (const uint32_t i : sep_all_) {
            Unit& u = units_[i];
            if (!u.alive || !u.mover_requires_creep || u.flying) continue;
            if (creep_.is_creep(u.x, u.y) || !creep_.is_creep(pass_x0[i], pass_y0[i])) continue;
            if (creep_.is_creep(u.x, pass_y0[i])) u.y = pass_y0[i];
            else if (creep_.is_creep(pass_x0[i], u.y)) u.x = pass_x0[i];
            else {
                u.x = pass_x0[i];
                u.y = pass_y0[i];
            }
        }
    for (const uint32_t i : sep_all_) {
        Unit& u = units_[i];
        u.moved_this_tick = false;
        u.pushed_this_tick = false;
    }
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

int32_t World::team_of(int32_t p) const {
    if (p < 0 || p >= int32_t(players_.size())) return -1;
    return players_[p].team;
}

bool World::are_allied(int32_t a, int32_t b) const {
    if (a == b) return true;
    if (stance_any_) {
        const Stance st = stance(a, b);
        if (st == Stance::Ally) return true;
        if (st != Stance::Default) return false;
    }
    const int32_t ta = team_of(a);
    return ta >= 0 && ta == team_of(b);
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
        if (!are_allied(t.player, ap)) {
            Order o;
            o.type = OrderType::Attack;
            o.target = target;
            return o;
        }
        if (actor < units_.size() && units_[actor].is_worker && t.repair_time.raw() > 0 &&
            (t.attributes & kAttrMechanical) && t.hp < t.hp_max) {
            Order o;
            o.type = OrderType::Repair;
            o.target = target;
            return o;
        }
        Order o;
        o.type = OrderType::Move;
        o.tx = t.x;
        o.ty = t.y;
        if (t.lowered && smart_lowered_open_) {
            if (footprint_gap(t, tx, ty).raw() == 0) {
                o.tx = tx;
                o.ty = ty;
            }
            return o;
        }
        if (smart_structure_contact_ && t.speed.raw() == 0 && !t.footprint_offsets.empty() && target != actor) {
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

Fixed World::supply_used(int32_t p) const {
    Fixed s;
    for (const Unit& u : units_)
        if (u.alive && u.player == p) s = s + u.supply_uses;
    if (reserve_supply_)
        for (const Pending& pd : pending_)
            if (pd.proto.player == p)
                s = s + pd.proto.supply_uses * Fixed::from_int(pd.count > 0 ? pd.count : 1);
    return s;
}

Fixed World::supply_max(int32_t p) const {
    Fixed s;
    for (const Unit& u : units_)
        if (u.alive && u.player == p && !u.constructing) s = s + u.supply_provides;
    Fixed cap = (p >= 0 && std::size_t(p) < supply_ceiling_.size()) ? supply_ceiling_[std::size_t(p)]
                                                                      : Fixed::from_int(200);
    return s > cap ? cap : s;
}

int32_t World::add_veterancy(VeterancyDef def) {
    vet_defs_.push_back(std::move(def));
    return int32_t(vet_defs_.size()) - 1;
}

int32_t World::add_ability(AbilityDef def) {
    EffectNode n;
    n.kind = def.kind;
    n.amount = def.amount;
    n.duration = def.duration;
    n.energy_fraction = def.energy_fraction;
    n.vit_energy = def.energy_change;
    n.vit_energy_frac = def.energy_change_frac;
    n.radius = def.radius;
    n.reveal_detect = def.reveal_detect;
    n.period = def.period;
    n.move_speed_mult = def.move_speed_mult;
    n.attack_speed_mult = def.attack_speed_mult;
    n.beh_root = def.beh_root;
    n.beh_stun = def.beh_stun;
    n.beh_suppress_attack = def.beh_suppress_attack;
    n.beh_invulnerable = def.beh_invulnerable;
    n.beh_uncommandable = def.beh_uncommandable;
    n.beh_untargetable = def.beh_untargetable;
    n.beh_suppress_cloak = def.beh_suppress_cloak;
    n.beh_disable_abils = def.beh_disable_abils;
    n.beh_disable_production = def.beh_disable_production;
    n.beh_disable_research = def.beh_disable_research;
    n.beh_disable_morph = def.beh_disable_morph;
    n.beh_disable_transport = def.beh_disable_transport;
    n.beh_weapon_range = def.beh_weapon_range;
    n.redirect_tag = def.redirect_tag;
    n.redirect_order = def.redirect_order;
    n.beh_speed_cap = def.beh_speed_cap;
    n.beh_disable_spawner = def.beh_disable_spawner;
    n.beh_disabled_abils = def.beh_disabled_abils;
    n.beh_disabled_weapons = def.beh_disabled_weapons;
    n.beh_speed_bonus = def.beh_speed_bonus;
    n.beh_accel_bonus = def.beh_accel_bonus;
    n.beh_decel_bonus = def.beh_decel_bonus;
    n.beh_decel_mult = def.beh_decel_mult;
    n.beh_accel_mult = def.beh_accel_mult;
    n.beh_wpn_bonus_attr = def.beh_wpn_bonus_attr;
    n.beh_wpn_bonus_amount = def.beh_wpn_bonus_amount;
    n.beh_suppress_collision = def.beh_suppress_collision;
    n.beh_suppress_passenger = def.beh_suppress_passenger;
    n.beh_no_life_regen = def.beh_no_life_regen;
    n.beh_no_shield_regen = def.beh_no_shield_regen;
    n.beh_no_energy_regen = def.beh_no_energy_regen;
    n.beh_benign = def.beh_benign;
    n.beh_summoned = def.beh_summoned;
    n.beh_passive = def.beh_passive;
    n.beh_life_armor = def.beh_life_armor;
    n.beh_shield_armor = def.beh_shield_armor;
    n.beh_lift = def.beh_lift;
    n.lift_height = def.lift_height;
    n.lift_up = def.lift_up;
    n.lift_down = def.lift_down;
    n.fx_hold = def.fx_hold;
    n.beh_control_transfer = def.beh_control_transfer;
    n.beh_dmg_per_tick = def.beh_dmg_per_tick;
    n.beh_rate_mult = def.beh_rate_mult;
    n.beh_dmg_period = def.beh_dmg_period;
    n.persist_affiliation = def.persist_affiliation;
    n.persist_excludes_structure = def.persist_excludes_structure;
    n.period_count = def.period_count;
    n.spawn_proto = def.spawn_proto;
    n.spawn_count = def.spawn_count;
    n.inject_stack_max = def.inject_stack_max;
    n.inject_stack_delay = def.inject_stack_delay;
    n.spawn_range = def.spawn_range;
    n.spawn_snap_resource = def.spawn_snap_resource;
    n.spawn_delay = def.spawn_delay;
    n.spawn_snap_unit_only = def.spawn_snap_unit_only;
    n.spawn_neutral = def.spawn_neutral;
    n.spawn_blocks_ground = def.spawn_blocks_ground;
    n.spawn_unit_tag = def.spawn_unit_tag;
    n.fx_tag = def.fx_tag;
    n.fx_spawn_tags = def.fx_spawn_tags;
    n.mineral_cost = def.mineral_cost;
    n.gas_cost = def.gas_cost;
    n.morph_heal_life_frac = def.morph_heal_life_frac;
    n.morph_heal_shield_frac = def.morph_heal_shield_frac;
    n.behavior_tag = def.behavior_tag;
    n.phase_cancel_tag = def.phase_cancel_tag;
    def.root = add_effect(std::move(n));
    abilities_.push_back(def);
    return int32_t(abilities_.size()) - 1;
}

BehaviorInstance World::behavior_from_node(const EffectNode& n, const EffectContext& ctx) const {
    BehaviorInstance b;
    b.kind = n.beh_control_transfer ? kCastBehaviorKindControl : kCastBehaviorKind;
    b.src = n.behavior_tag;
    b.present_src = n.fx_beh_tag;
    b.max_stack = n.beh_max_stack;
    b.max_stack_caster = n.beh_max_stack_caster;
    b.refresh_stack = n.beh_refresh_stack;
    b.timer = n.duration.raw() > 0 ? n.duration : Fixed::from_raw(1);
    b.speed_mult = n.move_speed_mult;
    b.root = n.beh_root;
    b.stun = n.beh_stun;
    b.suppress_attack = n.beh_suppress_attack;
    b.invulnerable = n.beh_invulnerable;
    b.uncommandable = n.beh_uncommandable;
    b.untargetable = n.beh_untargetable;
    b.reveal = n.beh_reveal;
    b.no_draw = n.beh_no_draw;
    b.suppress_cloak = n.beh_suppress_cloak;
    b.disable_abils = n.beh_disable_abils;
    b.disable_production = n.beh_disable_production;
    b.disable_research = n.beh_disable_research;
    b.disable_morph = n.beh_disable_morph;
    b.disable_transport = n.beh_disable_transport;
    b.weapon_range = n.beh_weapon_range;
    b.speed_cap = n.beh_speed_cap;
    b.disable_spawner = n.beh_disable_spawner;
    b.disabled_abils = n.beh_disabled_abils;
    b.disabled_weapons = n.beh_disabled_weapons;
    b.decel_mult = n.beh_decel_mult;
    b.accel_mult = n.beh_accel_mult;
    b.speed_bonus = n.beh_speed_bonus;
    b.accel_bonus = n.beh_accel_bonus;
    b.decel_bonus = n.beh_decel_bonus;
    b.wpn_bonus_attr = n.beh_wpn_bonus_attr;
    b.wpn_bonus_amount = n.beh_wpn_bonus_amount;
    {
        const uint32_t who = ctx.source < units_.size() ? ctx.source : ctx.target;
        if (who < units_.size() && !behavior_upgrade_mods_.empty())
            if (const BehaviorUpgradeMod* m = behavior_upgrade_mod(units_[who].player, b.src)) {
                if (m->move_speed_mult.raw() >= 0) b.speed_mult = m->move_speed_mult;
                if (m->accel_mult.raw() >= 0) b.accel_mult = m->accel_mult;
            }
    }
    b.suppress_collision = n.beh_suppress_collision;
    b.suppress_passenger = n.beh_suppress_passenger;
    b.no_life_regen = n.beh_no_life_regen;
    b.no_shield_regen = n.beh_no_shield_regen;
    b.no_energy_regen = n.beh_no_energy_regen;
    b.scan_bonus = n.beh_scan_bonus;
    b.resp_fatal = n.beh_resp_fatal;
    b.rv_frames[0] = ctx.frames[0];
    b.rv_frames[1] = ctx.frames[1];
    b.benign = n.beh_benign;
    b.summoned = n.beh_summoned;
    b.passive = n.beh_passive;
    if (!n.beh_remove_roots.empty()) {
        b.rv_ops = n.beh_remove_ops;
        b.rv_roots = n.beh_remove_roots;
    }
    b.life_armor_bonus = n.beh_life_armor;
    b.shield_armor_bonus = n.beh_shield_armor;
    b.lift = n.beh_lift;
    b.dmg_per_tick = n.beh_dmg_per_tick;
    b.dmg_period = n.beh_dmg_period;
    b.resp_amount = n.beh_resp_amount;
    b.resp_fraction = n.beh_resp_fraction;
    b.rate_mult = n.beh_rate_mult;
    b.cloak = n.beh_cloak;
    b.resp_kinds = n.beh_resp_kinds;
    b.resp_min = n.beh_resp_min;
    b.resp_clamp_min = n.beh_resp_clamp_min;
    b.resp_clamp_max = n.beh_resp_clamp_max;
    b.dmg_timer = n.beh_dmg_period;
    b.atk_speed_mult = n.attack_speed_mult.raw() > 0 ? n.attack_speed_mult : Fixed::from_int(1);
    b.fx_periodic = n.periodic;
    b.fx_final = n.final_effect;
    b.fx_expire = n.expire;
    b.fx_px = ctx.cast_x;
    b.fx_py = ctx.cast_y;
    b.fx_has_point = ctx.has_cast_point;
    b.fx_resp_handled = n.resp_handled;
    b.food = n.beh_food;
    b.life_max = n.beh_life_max;
    if (n.beh_permanent) b.permanent = true;
    b.fx_period = n.period;
    b.fx_timer = n.period;
    b.fx_caster = n.beh_self_caster ? ctx.target : ctx.source;
    b.fx_origin = ctx.origin;
    b.ranged_range = n.beh_ranged_range;
    b.no_detect = n.beh_no_detect;
    b.update_disabled = n.beh_update_disabled;
    b.fx_frame_tag = n.frame_saved ? n.frame_tag : 0;
    if (!n.beh_disable_roots.empty()) {
        b.dis_ops = n.beh_disable_ops;
        b.dis_roots = n.beh_disable_roots;
    }
    return b;
}

void World::apply_innate_behaviors(Unit& u) {
    const auto it = innate_behaviors_.find(u.catalog_id);
    if (it == innate_behaviors_.end()) return;
    static const bool kLifeOld = std::getenv("OMC_INNATE_SPAWN_LIFE_OLD") != nullptr;
    const bool full_life = u.hp == u.hp_max;
    for (const EffectRef r : it->second) {
        if (r < 0 || std::size_t(r) >= effects_.size()) continue;
        const EffectNode& n = effects_[std::size_t(r)];
        bool held = false;
        for (const BehaviorInstance& e : u.behaviors)
            if (e.src == n.behavior_tag) { held = true; break; }
        if (held) continue;
        u.behaviors.push_back(innate_instance(u, n));
        hold_innate_attack_speed(u.behaviors.back());
        hold_innate_stats(u.behaviors.back());
    }
    sync_innate_stats(u);
    if (full_life && !kLifeOld) u.hp = u.hp_max;
}

BehaviorInstance World::innate_instance(Unit& u, const EffectNode& n) {
    {
        BehaviorInstance b;
        if (n.beh_innate_full) {
            EffectContext c;
            c.source = u.id;
            c.target = u.id;
            c.holder = u.id;
            c.origin = u.player;
            c.sx = c.tx = u.x;
            c.sy = c.ty = u.y;
            b = behavior_from_node(n, c);
            b.innate_full = true;
            b.permanent = n.beh_permanent;
            static const bool kCloakOld = std::getenv("OMC_BEHAVIOR_CLOAK_OLD") != nullptr;
            b.cloak = n.beh_cloak && !kCloakOld;
            if (n.initial != kNoEffect)
                behavior_fx_.push_back({n.initial, u.id, u.id, u.player, u.x, u.y, false});
        } else {
            b.permanent = true;
            b.timer = Fixed::from_raw(1);
        }
        b.kind = kCastBehaviorKind;
        b.src = n.behavior_tag;
        b.innate = true;
        b.caster = u.id;
        b.fx_caster = u.id;
        b.fx_origin = u.player;
        b.fx_final = n.final_effect;
        b.fx_death = n.death_resp;
        b.death_off = n.death_resp_off;
        b.off_constructing = n.beh_off_constructing;
        b.fx_resp_handled = u.barrier_max.raw() > 0 ? kNoEffect : n.resp_handled;
        b.resp_fatal = n.beh_resp_fatal;
        b.resp_kinds = n.beh_resp_kinds;
        b.resp_min = n.beh_resp_min;
        b.resp_clamp_min = n.beh_resp_clamp_min;
        b.resp_clamp_max = n.beh_resp_clamp_max;
        if (!n.beh_disable_roots.empty()) {
            b.dis_ops = n.beh_disable_ops;
            b.dis_roots = n.beh_disable_roots;
        }
        if (b.innate_full) b.disabled = !innate_enabled(u, b);
        return b;
    }
}

bool World::add_script_behavior(uint32_t id, EffectRef r) {
    if (id >= units_.size() || r < 0 || std::size_t(r) >= effects_.size()) return false;
    Unit& u = units_[id];
    if (!u.alive) return false;
    const EffectNode& n = effects_[std::size_t(r)];
    for (const BehaviorInstance& e : u.behaviors)
        if (e.src == n.behavior_tag && !e.innate) return true;
    BehaviorInstance b = innate_instance(u, n);
    b.innate = false;
    return add_behavior(id, b);
}

int World::remove_script_behavior(uint32_t id, EffectRef r) {
    if (id >= units_.size() || r < 0 || std::size_t(r) >= effects_.size()) return 0;
    const uint32_t tag = effects_[std::size_t(r)].behavior_tag;
    Unit& u = units_[id];
    int removed = 0;
    for (BehaviorInstance& bi : u.behaviors) {
        if (bi.src != tag || bi.innate) continue;
        ++removed;
        end_behavior(u, bi);
    }
    u.behaviors.erase(std::remove_if(u.behaviors.begin(), u.behaviors.end(),
                                     [tag](const BehaviorInstance& bi) { return bi.src == tag && !bi.innate; }),
                      u.behaviors.end());
    return removed;
}

bool World::innate_enabled(const Unit& u, const BehaviorInstance& b) const {
    if (b.off_constructing && u.constructing) return false;
    if (b.dis_roots.empty()) return true;
    EffectContext c;
    c.source = b.fx_caster;
    c.target = u.id;
    c.holder = u.id;
    c.origin = b.fx_origin;
    c.sx = c.tx = u.x;
    c.sy = c.ty = u.y;
    for (const std::uint16_t r : b.dis_roots)
        if (!validator_passes(b.dis_ops, r, c)) return false;
    return true;
}

bool World::add_behavior(uint32_t id, const BehaviorInstance& applied) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    static const bool kBornOld = std::getenv("OMC_BEHAVIOR_BORN_OLD") != nullptr;
    BehaviorInstance b = applied;
    if (!kBornOld) {
        b.born = tick_;
        b.stamped = tick_;
    }
    static const bool kStackOld = std::getenv("OMC_BEHAVIOR_STACK_OLD") != nullptr;
    static const bool kAtkOld = std::getenv("OMC_BEHAVIOR_ATK_SPEED_OLD") != nullptr;
    const Fixed one = Fixed::from_int(1);
    auto atk_on = [&](const BehaviorInstance& x) { return x.atk_speed_mult.raw() > 0 && x.atk_speed_mult.raw() != one.raw(); };
    static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    auto replace = [&](BehaviorInstance& e) {
        if (!kAtkOld && e.atk_speed_mult.raw() != b.atk_speed_mult.raw()) {
            if (atk_on(e)) u.atk_speed_mult = u.atk_speed_mult / e.atk_speed_mult;
            if (atk_on(b)) u.atk_speed_mult = u.atk_speed_mult * b.atk_speed_mult;
        }
        const Fixed tick_left = e.fx_timer;
        const bool keep_tick = !kBlindOld && e.fx_periodic != kNoEffect && e.fx_period.raw() == b.fx_period.raw();
        static const bool kDotRefreshOld = std::getenv("OMC_DOT_REFRESH_OLD") != nullptr;
        const Fixed dmg_left = e.dmg_timer;
        const bool keep_dmg = !kDotRefreshOld && e.fx_periodic == kNoEffect && b.fx_periodic == kNoEffect &&
                              e.dmg_per_tick.raw() > 0 && e.dmg_period.raw() > 0 &&
                              e.dmg_period.raw() == b.dmg_period.raw();
        const int kept_born = e.born;
        if (!innate_stats_old()) {
            u.supply_provides = u.supply_provides - e.food;
            u.hp_max = u.hp_max - e.life_max;
            if (!b.innate_full) {
                u.supply_provides = u.supply_provides + b.food;
                u.hp_max = u.hp_max + b.life_max;
            }
        }
        e = b;
        if (b.innate_full && !innate_stats_old()) {
            hold_innate_stats(e);
            sync_innate_stats(u);
        }
        if (!kBornOld) e.born = kept_born;
        if (keep_tick) e.fx_timer = tick_left;
        if (keep_dmg) e.dmg_timer = dmg_left;
    };
    if (b.kind != 0) {
        int32_t same = 0, mine = 0;
        BehaviorInstance* oldest = nullptr;
        BehaviorInstance* oldest_mine = nullptr;
        for (BehaviorInstance& e : u.behaviors) {
            if (e.kind != b.kind || e.src != b.src) continue;
            ++same;
            if (!oldest || e.timer < oldest->timer) oldest = &e;
            if (e.caster == b.caster) {
                ++mine;
                if (!oldest_mine || e.timer < oldest_mine->timer) oldest_mine = &e;
            }
            if (!kStackOld && b.refresh_stack && !e.permanent && e.timer < b.timer) {
                e.timer = b.timer;
                if (!kBornOld) e.stamped = tick_;
            }
        }
        if (!kStackOld && oldest_mine && b.max_stack_caster > 0 && mine >= b.max_stack_caster) {
            replace(*oldest_mine);
            return false;
        }
        if (oldest && (b.max_stack == 1 || (b.max_stack > 1 && same >= b.max_stack))) {
            replace(*oldest);
            return false;
        }
    }
    if (!kAtkOld && atk_on(b)) u.atk_speed_mult = u.atk_speed_mult * b.atk_speed_mult;
    u.behaviors.push_back(b);
    if (b.innate_full) {
        hold_innate_stats(u.behaviors.back());
        sync_innate_stats(u);
        return true;
    }
    u.supply_provides = u.supply_provides + b.food;
    u.hp_max = u.hp_max + b.life_max;
    return true;
}

Fixed World::behavior_speed_mult(const Unit& u) {
    Fixed m = Fixed::from_int(1);
    for (const BehaviorInstance& b : u.behaviors)
        if (!innate_switched_off(b)) m = m * b.speed_mult;
    return m;
}
Fixed World::behavior_weapon_bonus(const Unit& u, std::uint32_t target_attrs) {
    Fixed bonus;
    for (const BehaviorInstance& b : u.behaviors)
        if (b.wpn_bonus_attr != 0 && (target_attrs & b.wpn_bonus_attr) != 0 && !innate_switched_off(b))
            bonus = bonus + b.wpn_bonus_amount;
    return bonus;
}
bool World::behavior_stunned(const Unit& u) {
    for (const BehaviorInstance& b : u.behaviors)
        if (b.stun && !innate_switched_off(b)) return true;
    return false;
}
bool World::behavior_rooted(const Unit& u) {
    for (const BehaviorInstance& b : u.behaviors)
        if ((b.root || b.stun) && !innate_switched_off(b)) return true;
    return false;
}

bool World::regen_off(const Unit& u, bool BehaviorInstance::*flag) {
    static const bool kOld = std::getenv("OMC_REGEN_SUPPRESS_OLD") != nullptr;
    if (kOld) return false;
    for (const BehaviorInstance& b : u.behaviors)
        if (b.*flag && (b.permanent || b.timer.raw() > 0) && !innate_switched_off(b)) return true;
    return false;
}

bool World::turret_aim_pending(std::uint32_t unit) const {
    for (const TurretAim& a : turret_aims_)
        if (a.unit == unit && !a.done && a.complete != kNoEffect) return true;
    return false;
}

void World::step_turret_aims() {
    static const bool kSkipOld = std::getenv("OMC_TURRET_AIM_SKIP_OLD") != nullptr;
    const std::uint64_t last = turret_aim_seq_;
    for (std::size_t i = 0; i < turret_aims_.size();) {
        TurretAim& a = turret_aims_[i];
        if (!kSkipOld && a.seq > last) break;
        if (a.unit >= units_.size() || a.target >= units_.size() || !units_[a.unit].alive || !units_[a.target].alive) {
            turret_aims_.erase(turret_aims_.begin() + long(i));
            continue;
        }
        if (a.done) {
            advance_turret(units_[a.unit], units_[a.target].x, units_[a.target].y, Fixed());
            ++i;
            continue;
        }
        if (!advance_turret(units_[a.unit], units_[a.target].x, units_[a.target].y, Fixed::from_ratio(1, 64))) {
            ++i;
            continue;
        }
        a.done = true;
        const EffectRef complete = a.complete;
        const std::size_t before = i;
        EffectContext ctx = a.ctx;
        ctx.tx = units_[a.target].x;
        ctx.ty = units_[a.target].y;
        const std::uint64_t seq = a.seq;
        execute_effect(complete, ctx);
        i = before + 1;
        if (kSkipOld) continue;
        i = 0;
        while (i < turret_aims_.size() && turret_aims_[i].seq <= seq) ++i;
    }
}

int32_t World::add_persistent(PersistentInstance p) {
    const bool defer_for_validators = !p.pval_roots.empty() && p.offsets.empty();
    if (presentation_log_ && p.present_tag != 0) {
        const bool has_src = p.source < units_.size();
        p.present_id = log_presentation(p.present_tag, false, 0, p.source, p.target, has_src ? units_[p.source].x : p.x,
                                        has_src ? units_[p.source].y : p.y, p.x, p.y, p.owner);
    }
    if (persist_step_depth_ > 0 && persistents_.size() == persistents_.capacity()) {
        persist_overflow_.emplace_back(std::move(p), apply_persistent_now_ && !defer_for_validators);
        apply_persistent_now_ = false;
        return int32_t(persistents_.size() + persist_overflow_.size()) - 1;
    }
    persistents_.push_back(p);
    if (apply_persistent_now_) {
        apply_persistent_now_ = false;
        if (!defer_for_validators) step_persistents(Fixed(), persistents_.size() - 1);
    }
    return int32_t(persistents_.size()) - 1;
}

bool World::cast_cost_payable(const Unit& u, const Order& o) const {
    if (!o.pay_due) return true;
    const CastCost& c = o.pay;
    if (ability_cooldown_left(u.id, int32_t(o.ability)).raw() > 0) return false;
    if (c.life.raw() > 0 && u.hp <= c.life) return false;
    if (c.energy.raw() > 0 && u.energy < c.energy) return false;
    if (c.charge >= 0 && std::size_t(c.charge) < cast_charges_.size()) {
        const CastChargeSpec& ch = cast_charges_[std::size_t(c.charge)];
        if (charge_pool_count(u.player, ch.link, ch.start, ch.max, ch.start_ticks, ch.use_ticks) <
            std::max<int32_t>(1, c.charge_use))
            return false;
    }
    return true;
}

bool World::effect_would_pass(EffectRef ref, const EffectContext& ctx, int depth) const {
    if (depth > kMaxEffectDepth || ref < 0 || ref >= EffectRef(effects_.size())) return true;
    const EffectNode& n = effects_[ref];
    for (const std::uint16_t r : n.validator_roots)
        if (!validator_passes(n.validators, r, ctx)) return false;
    if (n.kind != EffectKind::Switch) return true;
    const size_t ncase = n.switch_case_roots.size();
    for (size_t i = 0; i < ncase && i < n.children.size(); ++i)
        if (validator_passes(n.switch_ops, n.switch_case_roots[i], ctx, false))
            return effect_would_pass(n.children[i], ctx, depth + 1);
    return n.children.size() > ncase ? effect_would_pass(n.children[ncase], ctx, depth + 1) : true;
}

bool World::pay_cast_cost(Unit& u, Order& o) {
    if (!o.pay_due) return true;
    static const bool kBlindPreflightOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    if (!kBlindPreflightOld && o.ability < abilities_.size() && o.target < units_.size()) {
        EffectContext pc;
        pc.source = u.id;
        pc.target = o.target;
        pc.origin = u.player;
        pc.sx = u.x;
        pc.sy = u.y;
        pc.tx = units_[o.target].x;
        pc.ty = units_[o.target].y;
        if (!effect_would_pass(abilities_[o.ability].root, pc, 0)) return false;
    }
    if (!cast_cost_payable(u, o)) return false;
    const CastCost c = o.pay;
    o.pay_due = false;
    if (c.life.raw() > 0) spend_life(u.id, c.life);
    if (c.energy.raw() > 0) spend_energy(u.id, c.energy);
    if (c.charge >= 0 && std::size_t(c.charge) < cast_charges_.size()) {
        const CastChargeSpec ch = cast_charges_[std::size_t(c.charge)];
        charge_pool_take(u.player, ch.link, ch.start, ch.max, ch.start_ticks, ch.use_ticks,
                         std::max<int32_t>(1, c.charge_use));
    }
    if (c.cooldown.raw() > 0) arm_cast_cooldown(u, o.ability, c.cooldown);
    return true;
}

void World::step_cast(Unit& u, Fixed dt) {
    Order& o = u.orders.front();
    if (o.ability >= abilities_.size()) {
        u.orders.erase(u.orders.begin());
        return;
    }
    const uint32_t abil_ix = o.ability;
    const AbilityDef& ab = abilities_[o.ability];
    if (u.cast_prep.raw() <= 0 && (abils_disabled(u) || abil_link_disabled(u, ab.abil_tag))) {
        u.orders.erase(u.orders.begin());
        return;
    }

    EffectContext ctx;
    ctx.source = u.id;
    ctx.origin = u.player;
    ctx.sx = u.x;
    ctx.sy = u.y;
    ctx.tx = o.tx;
    ctx.ty = o.ty;
    ctx.cast_x = o.tx;
    ctx.cast_y = o.ty;
    ctx.has_cast_point = o.target == kNoTarget;
    ctx.target = o.target;
    ctx.range = ab.range;

    static const bool kCastPhaseOld = std::getenv("OMC_CAST_PHASE_OLD") != nullptr;
    static const bool kCostAtCast = !kCastPhaseOld && std::getenv("OMC_CAST_COST_INTRO_OLD") == nullptr;
    if (o.phase != 0) {
        o.phase_left = o.phase_left - dt;
        if (o.phase_left.raw() > 0) return;
        const std::uint8_t ph = o.phase;
        const uint32_t caster = u.id;
        if (ph == 1) {
            if (o.target != kNoTarget && (o.target >= units_.size() || !units_[o.target].alive)) {
                u.orders.erase(u.orders.begin());
                return;
            }
            if (kCostAtCast) {
                if (!pay_cast_cost(u, o)) {
                    u.orders.erase(u.orders.begin());
                    return;
                }
                if (ab.cooldown.raw() > 0 && ability_cooldown_left(u.id, int32_t(abil_ix)).raw() <= 0)
                    arm_cast_cooldown(u, abil_ix, cast_cooldown(u, int32_t(abil_ix), ab.cooldown));
            }
            u.orders.erase(u.orders.begin());
            execute_effect(ab.root, ctx);
            ++units_[caster].cast_count;
            hold_cast_after(caster, abil_ix, ab, 2);
            return;
        }
        u.orders.erase(u.orders.begin());
        if (ph == 2) hold_cast_after(caster, abil_ix, ab, 3);
        return;
    }

    const bool has_root = ab.root >= 0 && ab.root < EffectRef(effects_.size());
    const EffectKind kind = has_root ? effects_[ab.root].kind : ab.kind;

    static const bool kSetPointOld = std::getenv("OMC_SPAWN_OFFSET_OLD") != nullptr;
    const bool set_point = !kSetPointOld && has_root && o.target == kNoTarget && root_has_point_part(ab.root);
    if (has_root ? (root_is_point_cast(ab.root) || set_point) : is_point_self(kind)) {
        if (o.walk_in && ab.range.raw() > 0 && o.target == kNoTarget) {
            const Fixed reach = ab.range + u.radius;
            const Fixed ddx = o.tx - u.x, ddy = o.ty - u.y;
            const Fixed dd = ddx * ddx + ddy * ddy;
            static const bool kPlaceApproachOld = std::getenv("OMC_PLACE_APPROACH_OLD") != nullptr;
            if (!kPlaceApproachOld && ab.place_radius.raw() > 0 && acceleration_ && u.accel.raw() > 0) {
                const Fixed far = reach + ab.place_radius;
                if (dd > sq(reach) && !(o.approach_braked && dd <= far * far)) {
                    const Fixed before = u.cur_speed;
                    move_unit_toward(u, o.tx, o.ty, move_step(u, dt, isqrt(dd) - reach));
                    if (u.cur_speed < before) o.approach_braked = true;
                    return;
                }
                u.stop_slide = true;
            } else if (dd > sq(reach)) {
                move_unit_toward(u, o.tx, o.ty, move_step(u, dt));
                return;
            }
        }
        static const bool kTargetWalkOld = std::getenv("OMC_CAST_TARGET_WALK_OLD") != nullptr;
        if (!kTargetWalkOld && ab.range.raw() > 0 && o.target < units_.size() && o.target != u.id &&
            units_[o.target].alive &&
            (u.burrowed ? std::getenv("OMC_BURROW_CAST_OLD") == nullptr && u.can_burrow_move
                        : u.speed.raw() > 0 || (u.flying && u.speed_air.raw() > 0))) {
            const Unit& walk_tgt = units_[o.target];
            const Fixed reach = ab.range + u.radius + walk_tgt.radius;
            if (dist2(u, walk_tgt) > sq(reach)) {
                move_unit_toward(u, walk_tgt.x, walk_tgt.y, move_step(u, dt));
                return;
            }
        }
        static const bool kCastFaceOldPt = std::getenv("OMC_CAST_FACE_OLD") != nullptr;
        if (!kCastFaceOldPt && ab.face_arc.raw() >= 0 && o.target != u.id) {
            const bool on_unit = o.target < units_.size();
            const Fixed fx = on_unit ? units_[o.target].x : o.tx, fy = on_unit ? units_[o.target].y : o.ty;
            if (!advance_turn(u, fx, fy, ab.face_arc.raw() > 0 ? ab.face_arc : Fixed::from_raw(1))) return;
        }
        if (kCostAtCast && ab.cast_intro.raw() > 0) {
            if (!cast_cost_payable(u, o)) {
                u.orders.erase(u.orders.begin());
                return;
            }
            log_cast_start(u, ab, ctx);
            o.phase = 1;
            o.phase_left = ab.cast_intro;
            return;
        }
        const bool paid = pay_cast_cost(u, o);
        if (!paid) {
            u.orders.erase(u.orders.begin());
            return;
        }
        if (ab.cooldown.raw() > 0 && ability_cooldown_left(u.id, int32_t(abil_ix)).raw() <= 0)
            arm_cast_cooldown(u, abil_ix, cast_cooldown(u, int32_t(abil_ix), ab.cooldown));
        log_cast_start(u, ab, ctx);
        if (!kCastPhaseOld && ab.cast_intro.raw() > 0) {
            o.phase = 1;
            o.phase_left = ab.cast_intro;
            return;
        }
        u.orders.erase(u.orders.begin());
        const uint32_t caster = u.id;
        execute_effect(ab.root, ctx);
        ++units_[caster].cast_count;
        hold_cast_after(caster, abil_ix, ab, 2);
        return;
    }

    const uint32_t tid = o.target;
    if (tid == kNoTarget) {
        static const bool kPointWalkOld = std::getenv("OMC_CAST_TARGET_WALK_OLD") != nullptr;
        if (!kPointWalkOld && o.walk_in && ab.range.raw() > 0) {
            const Fixed reach = ab.range + u.radius;
            const Fixed ddx = o.tx - u.x, ddy = o.ty - u.y;
            if (ddx * ddx + ddy * ddy > sq(reach)) {
                move_unit_toward(u, o.tx, o.ty, move_step(u, dt));
                return;
            }
        }
        pay_cast_cost(u, o);
        u.orders.erase(u.orders.begin());
        return;
    }
    static const bool kPrepLossOld = std::getenv("OMC_PREP_LOSS_OLD") != nullptr;
    if (tid >= units_.size() || !units_[tid].alive) {
        if (!kPrepLossOld && u.cast_prep.raw() > 0 && u.cast_prep_ability == int32_t(o.ability)) cancel_cast_prep(u);
        u.orders.erase(u.orders.begin());
        return;
    }
    Unit& tgt = units_[tid];
    if (u.cast_prep.raw() > 0 && u.cast_prep_ability == int32_t(o.ability)) {
        if (ab.range.raw() > 0) {
            const Fixed slop_reach = ab.range + ab.range_slop + u.radius + tgt.radius;
            if (dist2(u, tgt) > sq(slop_reach)) {
                if (kPrepLossOld) {
                    u.cast_prep = Fixed();
                    u.cast_prep_ability = -1;
                } else {
                    cancel_cast_prep(u);
                }
                u.orders.erase(u.orders.begin());
                return;
            }
        }
        u.cast_prep = u.cast_prep - dt;
        if (u.cast_prep.raw() > 0) return;
        u.cast_prep = Fixed();
        u.cast_prep_ability = -1;
        if (kCostAtCast && ab.cast_intro.raw() > 0) {
            if (!cast_cost_payable(u, o)) {
                u.orders.erase(u.orders.begin());
                return;
            }
            o.phase = 1;
            o.phase_left = ab.cast_intro;
            return;
        }
        const bool paid = pay_cast_cost(u, o);
        if (!paid) {
            u.orders.erase(u.orders.begin());
            return;
        }
        if (ab.cooldown.raw() > 0 && ability_cooldown_left(u.id, int32_t(abil_ix)).raw() <= 0)
            arm_cast_cooldown(u, abil_ix, cast_cooldown(u, int32_t(abil_ix), ab.cooldown));
        if (!kCastPhaseOld && ab.cast_intro.raw() > 0) {
            o.phase = 1;
            o.phase_left = ab.cast_intro;
            return;
        }
        u.orders.erase(u.orders.begin());
        const uint32_t caster = u.id;
        execute_effect(ab.root, ctx);
        ++units_[caster].cast_count;
        hold_cast_after(caster, abil_ix, ab, 2);
        return;
    }
    if (ab.range.raw() > 0) {
        Fixed reach = ab.range + u.radius + tgt.radius;
        if (dist2(u, tgt) > sq(reach)) {
            move_unit_toward(u, tgt.x, tgt.y, move_step(u, dt));
            return;
        }
    }
    static const bool kCastFaceOld = std::getenv("OMC_CAST_FACE_OLD") != nullptr;
    if (!kCastFaceOld) {
        if (ab.face_arc.raw() >= 0) {
            if (o.target != u.id && !advance_turn(u, tgt.x, tgt.y, ab.face_arc.raw() > 0 ? ab.face_arc : Fixed::from_raw(1)))
                return;
        } else if (ab.prep_time.raw() > 0 && !advance_turn(u, tgt.x, tgt.y, Fixed())) {
            return;
        }
    }
    if (ab.prep_time.raw() > 0) {
        if (!o.pay.wait && !pay_cast_cost(u, o)) {
            u.orders.erase(u.orders.begin());
            return;
        }
        u.cast_prep = ab.prep_time;
        u.cast_prep_ability = int32_t(o.ability);
        log_cast_start(u, ab, ctx);
        ++u.cast_count;
        return;
    }

    if (kCostAtCast && ab.cast_intro.raw() > 0) {
        if (!cast_cost_payable(u, o)) {
            u.orders.erase(u.orders.begin());
            return;
        }
        log_cast_start(u, ab, ctx);
        o.phase = 1;
        o.phase_left = ab.cast_intro;
        return;
    }
    const bool paid = pay_cast_cost(u, o);
    if (!paid) {
        u.orders.erase(u.orders.begin());
        return;
    }
    if (ab.cooldown.raw() > 0) arm_cast_cooldown(u, abil_ix, cast_cooldown(u, int32_t(abil_ix), ab.cooldown));
    log_cast_start(u, ab, ctx);
    if (!kCastPhaseOld && ab.cast_intro.raw() > 0) {
        o.phase = 1;
        o.phase_left = ab.cast_intro;
        return;
    }
    u.orders.erase(u.orders.begin());
    const uint32_t caster = u.id;
    execute_effect(ab.root, ctx);
    ++units_[caster].cast_count;
    hold_cast_after(caster, abil_ix, ab, 2);
}

void World::release_deferred_cooldowns(Unit& u) {
    for (std::size_t i = 0; i < u.defer_cd.size();) {
        Unit::DeferredCooldown& d = u.defer_cd[i];
        if (d.wait > 0) {
            --d.wait;
            ++i;
            continue;
        }
        const bool casting = !u.orders.empty() && u.orders.front().type == OrderType::Cast &&
                             int32_t(u.orders.front().ability) == d.slot;
        if (casting || is_channelling(u.id)) {
            ++i;
            continue;
        }
        const int32_t slot = d.slot;
        const Fixed dur = d.duration;
        u.defer_cd.erase(u.defer_cd.begin() + long(i));
        arm_ability_cooldown(u.id, slot, dur);
    }
}

void World::hold_cast_after(uint32_t id, uint32_t abil_ix, const AbilityDef& ab, std::uint8_t from) {
    static const bool kCastPhaseOld = std::getenv("OMC_CAST_PHASE_OLD") != nullptr;
    if (kCastPhaseOld || id >= units_.size() || !units_[id].alive) return;
    Order hold;
    hold.type = OrderType::Cast;
    hold.ability = abil_ix;
    hold.tx = units_[id].x;
    hold.ty = units_[id].y;
    if (from <= 2 && ab.cast_outro.raw() > 0) {
        hold.phase = 2;
        hold.phase_left = ab.cast_outro;
    } else if (ab.cast_finish.raw() > 0 && !is_channelling(id)) {
        hold.phase = 3;
        hold.phase_left = ab.cast_finish;
    } else {
        return;
    }
    units_[id].orders.insert(units_[id].orders.begin(), hold);
}

bool World::teleport_unit(uint32_t id, Fixed tx, Fixed ty) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    if (!u.alive) return false;
    const Fixed jdx = tx - u.x, jdy = ty - u.y;
    const Fixed jump2 = jdx * jdx + jdy * jdy;
    u.x = tx;
    u.y = ty;
    grid_touch(u);
    u.path.clear();
    u.path_next = 0;
    static const bool kGuardOld = std::getenv("OMC_TELEPORT_GUARD_OLD") != nullptr;
    if (jump2.raw() > 0 && !kGuardOld) {
        u.guarding = false;
        u.guard_set = false;
    }
    if (jump2.raw() > 0) {
        for (Unit& a : units_) {
            if (!a.alive || a.target != id) continue;
            Fixed reset = Fixed::from_int(-1);
            if (a.wpn_teleport_reset.raw() >= 0) reset = a.wpn_teleport_reset;
            if (a.wpn2_teleport_reset.raw() >= 0 && (reset.raw() < 0 || a.wpn2_teleport_reset < reset))
                reset = a.wpn2_teleport_reset;
            if (reset.raw() < 0) continue;
            if (jump2 <= reset * reset) continue;
            a.target = kNoTarget;
            if (a.windup_target == id) {
                a.windup_timer = Fixed();
                a.windup_target = kNoTarget;
            }
        }
    }
    return true;
}

std::uint64_t World::log_presentation(std::uint32_t tag, bool stop, std::uint64_t instance, std::uint32_t source,
                                      std::uint32_t target, Fixed sx, Fixed sy, Fixed tx, Fixed ty, std::int32_t player) {
    PresentationEvent e;
    e.seq = ++presentation_seq_;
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
    if (presentation_events_.size() >= kPresentationLogCap)
        presentation_events_.erase(presentation_events_.begin(),
                                   presentation_events_.begin() + long(kPresentationLogCap / 4));
    presentation_events_.push_back(e);
    return e.seq;
}

std::uint64_t World::log_effect_edge(std::uint32_t tag, bool stop, std::uint64_t instance, const EffectContext& ctx) {
    const bool has_src = ctx.source < units_.size();
    return log_presentation(tag, stop, instance, ctx.source, ctx.target, has_src ? units_[ctx.source].x : ctx.sx,
                            has_src ? units_[ctx.source].y : ctx.sy, ctx.tx, ctx.ty, ctx.origin);
}

void World::log_cast_start(const Unit& u, const AbilityDef& ab, const EffectContext& ctx) {
    static const bool kOld = std::getenv("OMC_ABIL_CAST_EDGE_OLD") != nullptr;
    if (kOld || !presentation_log_ || ab.abil_tag == 0) return;
    log_presentation(ab.abil_tag, false, 0, u.id, ctx.target, u.x, u.y, ctx.tx, ctx.ty, u.player);
    presentation_events_.back().abil = true;
}

void World::execute_effect(EffectRef ref, const EffectContext& ctx_in, int depth) {
    if (depth > kMaxEffectDepth) return;
    if (ref < 0 || ref >= EffectRef(effects_.size())) return;
    const EffectNode& n = effects_[ref];
    EffectContext framed;
    if (n.frame_saved) {
        framed = ctx_in;
        framed.frames[1] = framed.frames[0];
        framed.frames[0].tag = n.frame_tag;
        framed.frames[0].unit = ctx_in.target;
        framed.frames[0].x = ctx_in.tx;
        framed.frames[0].y = ctx_in.ty;
        framed.frames[0].caster = ctx_in.source;
    }
    if (n.ctx_frame != 0) {
        if (!n.frame_saved) framed = ctx_in;
        for (const EffectFrame& fr : ctx_in.frames)
            if (fr.tag == n.ctx_frame) {
                framed.target = n.ctx_frame_caster ? fr.caster : fr.unit;
                if (framed.target < units_.size()) {
                    framed.tx = units_[framed.target].x;
                    framed.ty = units_[framed.target].y;
                }
            }
    }
    const EffectContext& ctx = (n.frame_saved || n.ctx_frame != 0) ? framed : ctx_in;
    if (n.kind == EffectKind::ApplyBehavior && n.beh_on_caster && ctx.target != ctx.source) {
        EffectContext self = ctx;
        self.target = ctx.source;
        execute_effect(ref, self, depth);
        return;
    }
    if (!n.gates.empty() && ctx.target < units_.size()) {
        const Unit& tgt = units_[ctx.target];
        for (const VitalGate& g : n.gates)
            if (!vital_gate_passes(g, tgt)) return;
    }
    for (const std::uint16_t r : n.validator_roots)
        if (!validator_passes(n.validators, r, ctx)) return;
    struct FxStop {
        World* w = nullptr;
        std::uint32_t tag = 0;
        std::uint64_t start = 0;
        const EffectContext* c = nullptr;
        ~FxStop() {
            if (w) w->log_effect_edge(tag, true, start, *c);
        }
    } fx_stop;
    if (presentation_log_ && n.fx_tag != 0 && n.kind != EffectKind::CreatePersistent) {
        fx_stop.start = log_effect_edge(n.fx_tag, false, 0, ctx);
        fx_stop.w = this;
        fx_stop.tag = n.fx_tag;
        fx_stop.c = &ctx;
    }
    switch (n.kind) {
        case EffectKind::Set:
            for (EffectRef c : n.children) execute_effect(c, ctx, depth + 1);
            return;
        case EffectKind::EnumArea: {
            if (n.children.empty()) return;
            const EffectRef child = n.children[0];
            Fixed cx = ctx.tx, cy = ctx.ty;
            const Fixed rad = effect_field(ctx.origin, n.frame_tag, 0, 0, n.radius);
            if (n.area_at_source) {
                if (ctx.source < units_.size()) { cx = units_[ctx.source].x; cy = units_[ctx.source].y; }
                else { cx = ctx.sx; cy = ctx.sy; }
            }
            const std::uint8_t affil = n.search_affiliation;
            const int32_t caster_team = ctx.origin >= 0 ? team_of(ctx.origin) : -1;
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
                std::uint8_t rel;
                if (u.id == ctx.source) rel = kAffilSelf;
                else if (is_neutral(u.player)) rel = kAffilNeutral;
                else if (u.player == ctx.origin) rel = kAffilPlayer;
                else if (caster_team >= 0 && team_of(u.player) == caster_team) rel = kAffilAlly;
                else rel = kAffilEnemy;
                if (!(affil & rel)) continue;
                const Fixed dx = u.x - cx, dy = u.y - cy, reach = rad + u.radius;
                if (dx * dx + dy * dy <= sq(reach) && search_sees(n.search_visible, ctx.origin, u)) ids.push_back(u.id);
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
            int32_t ridx = 0;
            for (uint32_t id : ids) {
                EffectContext cc = ctx;
                cc.target = id;
                cc.recall_index = ridx++;
                execute_effect(child, cc, depth + 1);
            }
            return;
        }
        case EffectKind::ModifyPlayer: {
            const int32_t pl = ctx.source < units_.size() ? units_[ctx.source].player : ctx.origin;
            if (pl < 0) return;
            player(pl).minerals += n.res_minerals;
            player(pl).gas += n.res_gas;
            return;
        }
        case EffectKind::RandomPointInCircle: {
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
            return;
        }
        case EffectKind::EnumTransport: {
            if (n.children.empty()) return;
            for (uint32_t id : passengers(ctx.target)) {
                EffectContext cc = ctx;
                cc.target = id;
                execute_effect(n.children[0], cc, depth + 1);
            }
            return;
        }
        case EffectKind::Switch: {
            const size_t ncase = n.switch_case_roots.size();
            for (size_t i = 0; i < ncase && i < n.children.size(); ++i)
                if (validator_passes(n.switch_ops, n.switch_case_roots[i], ctx, false)) {
                    execute_effect(n.children[i], ctx, depth + 1);
                    return;
                }
            if (n.children.size() > ncase) execute_effect(n.children[ncase], ctx, depth + 1);
            return;
        }
        case EffectKind::IssueOrder: {
            const uint32_t who = n.issue_on_source && ctx.holder < units_.size() ? ctx.holder
                                 : n.beh_on_caster                                ? ctx.source
                                                                                  : ctx.target;
            if (who >= units_.size() || !units_[who].alive) return;
            if (!n.issue_autocast.empty()) {
                if (order_autocast_) order_autocast_(who, n.issue_autocast, n.issue_autocast_on);
                return;
            }
            if (!n.issue_morph.empty()) {
                static const bool kPreemptOld = std::getenv("OMC_MORPH_PREEMPT_OLD") != nullptr;
                if (order_morph_ && !order_morph_(who, n.issue_morph)) ++order_morph_failures_;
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
            return;
        }
        case EffectKind::CreateHealer:
            if (start_heal(ctx.source, ctx.target, n.amount, n.heal_drain_factor, ctx.range, n.heal_vital))
                for (EffectRef c : n.children) execute_effect(c, ctx, depth + 1);
            return;
        case EffectKind::Teleport: {
            if (n.teleport_delay.raw() > 0 && !n.children.empty()) {
                PendingEffect pe;
                pe.impact = n.children[0];
                pe.ctx = ctx;
                pe.remaining = n.teleport_delay - Fixed::from_ratio(1, kTicksPerSecond);
                pending_effects_.push_back(pe);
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
            return;
        }
        case EffectKind::LaunchMissile: {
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
                for (Carrier& c : carriers_) {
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
            if (n.missile_launch != kNoEffect) pe.id = ++next_missile_id_;
            pending_effects_.push_back(pe);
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
            return;
        }
        case EffectKind::CreatePersistent: {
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
            apply_persistent_now_ = true;
            p.amount = n.amount;
            p.owner = ctx.origin;
            p.source = ctx.source;
            p.target = ctx.target;
            p.missile = ctx.missile;
            p.frames[0] = ctx.frames[0];
            p.frames[1] = ctx.frames[1];
            p.channeled = n.persist_channeled;
            if (!n.periodic_validator_roots.empty()) {
                p.pval = n.validators;
                p.pval_roots = n.periodic_validator_roots;
            }
            p.allies = n.persist_allies;
            p.affiliation = n.persist_affiliation;
            p.excludes_structure = n.persist_excludes_structure;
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
            p.period_seq = n.period_seq;
            p.marker = ctx.marker;
            if (!n.persist_offsets.empty()) {
                p.offsets = n.persist_offsets;
                const Fixed fx = ctx.tx - p.x, fy = ctx.ty - p.y;
                const Fixed len = isqrt(fx * fx + fy * fy);
                if (len.raw() > 0) {
                    p.face_x = fx / len;
                    p.face_y = fy / len;
                }
            }
            p.expire = n.expire;
            p.final_effect = n.final_effect;
            p.expire_delay = n.persist_expire_delay;
            p.src = n.persist_src;
            p.present_tag = n.persist_src != 0 ? n.persist_src : n.fx_tag;
            if (!n.persist_offsets.empty() && !n.period_seq.empty()) {
                p.timer = n.period_seq[0];
                p.count = period_count;
                apply_persistent_now_ = p.timer.raw() <= 0;
                if (n.initial >= 0) execute_effect(n.initial, ctx, depth + 1);
            } else if (n.persist_wait_first) {
                p.timer = n.period;
                p.count = period_count;
                apply_persistent_now_ = false;
            } else if (n.persist_initial_delay.raw() > 0) {
                p.timer = n.persist_initial_delay;
                p.count = period_count;
                p.initial_deferred = n.initial;
                apply_persistent_now_ = false;
            } else if (n.initial >= 0) {
                p.timer = n.period;
                p.count = period_count;
                apply_persistent_now_ = false;
                execute_effect(n.initial, ctx, depth + 1);
            }
            add_persistent(p);
            return;
        }
        case EffectKind::CreateUnit: {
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
                if (presentation_log_) {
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
                        presentation_delayed_.push_back(dp);
                    }
                    for (DelayedPresentation& dp : presentation_delayed_)
                        if (dp.e.instance == 0) dp.e.instance = inst;
                }
                if (n.spawn_delay.raw() > 0) {
                    ps.delay = n.spawn_delay;
                    delayed_spawns_.push_back(ps);
                } else {
                    pending_spawns_.push_back(ps);
                }
            }
            return;
        }
        case EffectKind::Reveal: {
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
                presentation_delayed_.push_back(dp);
                fx_stop.w = nullptr;
            }
            return;
        }
        case EffectKind::Force: {
            if (ctx.target >= units_.size() || !units_[ctx.target].alive) return;
            const Unit& t = units_[ctx.target];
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
            return;
        }
        case EffectKind::PhaseShift: {
            if (ctx.source >= units_.size() || !units_[ctx.source].alive) return;
            if (n.spawn_proto < 0 || n.spawn_proto >= int32_t(spawn_protos_.size())) return;
            if (n.duration.raw() <= 0) return;
            if (units_[ctx.source].phase_timer.raw() > 0) return;
            PendingSpawn ps{n.spawn_proto, 1, ctx.sx, ctx.sy, ctx.origin};
            ps.phase_link = ctx.source;
            ps.move_x = ctx.tx;
            ps.move_y = ctx.ty;
            pending_spawns_.push_back(ps);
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
            return;
        }
        case EffectKind::Inject: {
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
            return;
        }
        case EffectKind::Morph: {
            if (ctx.source >= units_.size()) return;
            static const bool kRepeatOld = std::getenv("OMC_MORPH_EFFECT_REPEAT_OLD") != nullptr;
            if (!kRepeatOld && (!units_[ctx.source].alive || units_[ctx.source].morph_proto >= 0)) return;
            if (n.spawn_proto >= 0 && n.spawn_proto < int32_t(spawn_protos_.size())) {
                Player& pl = player(ctx.origin);
                if (pl.minerals >= n.mineral_cost && pl.gas >= n.gas_cost) {
                    pl.minerals -= n.mineral_cost;
                    pl.gas -= n.gas_cost;
                    Unit& u = units_[ctx.source];
                    u.morph_proto = n.spawn_proto;
                    u.morph_timer = n.duration;
                    u.morph_heal_life_frac = n.morph_heal_life_frac;
                    u.morph_heal_shield_frac = n.morph_heal_shield_frac;
                }
            }
            return;
        }
        case EffectKind::Damage:
            if (n.damage_kill) {
                const std::uint32_t victim = n.kill_holder ? (ctx.holder < units_.size() ? ctx.holder : ctx.source)
                                             : n.kill_source ? ctx.source
                                                             : ctx.target;
                if (n.kill_source && victim >= units_.size() && ctx.missile != 0) {
                    for (std::size_t k = 0; k < pending_effects_.size(); ++k)
                        if (pending_effects_[k].id == ctx.missile) {
                            pending_effects_.erase(pending_effects_.begin() + long(k));
                            break;
                        }
                    return;
                }
                if (victim < units_.size() && units_[victim].alive) {
                    units_[victim].hp = Fixed();
                    units_[victim].alive = false;
                    if (n.kill_holder || (n.kill_source && n.death_code != 0)) units_[victim].death_code = n.death_code;
                }
                return;
            }
            if (n.area_ring_count > 0 && (ctx.target >= units_.size() || n.area_at_source)) {
                Fixed ax = ctx.tx, ay = ctx.ty;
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
                const int32_t caster_team = ctx.origin >= 0 ? team_of(ctx.origin) : -1;
                const int impact_level = n.area_same_cliff ? cliff_level_at(ax, ay) : -1;
                std::vector<std::pair<uint32_t, Fixed>> hits;
                for (size_t k_u = 0, n_u = scan_count(); k_u < n_u; ++k_u) {
                    const Unit& u = units_[scan_id(k_u)];
                    if (!u.alive || out_of_area(u)) continue;
                    if (impact_level >= 0 && !u.flying && cliff_level_at(u.x, u.y) != impact_level) continue;
                    std::uint8_t rel;
                    if (u.id == ctx.source) rel = kAffilSelf;
                    else if (is_neutral(u.player)) rel = kAffilNeutral;
                    else if (u.player == ctx.origin) rel = kAffilPlayer;
                    else if (caster_team >= 0 && team_of(u.player) == caster_team) rel = kAffilAlly;
                    else rel = kAffilEnemy;
                    if (n.area_affiliation != 0 && !(n.area_affiliation & rel)) continue;
                    const std::uint8_t plane = u.flying ? 2 : 1;
                    if ((n.search_req_plane != 0 && !(n.search_req_plane & plane)) || (n.search_exc_plane & plane)) continue;
                    if ((u.attributes & n.search_req_attr) != n.search_req_attr || (u.attributes & n.search_exc_attr)) continue;
                    const Fixed dx = u.x - ax, dy = u.y - ay, d2 = dx * dx + dy * dy;
                    const Fixed reach = widest + u.radius;
                    if (d2 > sq(reach)) continue;
                    if (!search_sees(n.search_visible, ctx.origin, u)) continue;
                    Fixed frac;
                    Fixed best_r = widest + Fixed::from_int(1);
                    for (std::uint8_t k = 0; k < n.area_ring_count; ++k) {
                        const Fixed rr = ring_r[k] + u.radius;
                        if (d2 <= sq(rr) && ring_r[k] < best_r) { best_r = ring_r[k]; frac = n.area_ring_frac[k]; }
                    }
                    if (frac.raw() <= 0) continue;
                    Fixed dmg = n.amount * frac;
                    if (n.wpn_bonus_attr != 0 && (u.attributes & n.wpn_bonus_attr) != 0) dmg = dmg + n.wpn_bonus_amount * frac;
                    hits.emplace_back(u.id, dmg);
                }
                for (const auto& h : hits)
                    apply_spell_damage(h.first, h.second, ctx.source, n.armor_reduction,
                                       !n.damage_hidden, n.damage_kind, n.death_code);
                return;
            }
            if (n.shield_bonus.raw() > 0 && ctx.target < units_.size()) {
                Unit& st = units_[ctx.target];
                if (st.alive && st.shields.raw() > 0) {
                    const Fixed strip = st.shields < n.shield_bonus ? st.shields : n.shield_bonus;
                    st.shields = st.shields - strip;
                    note_shield_hit(st, st.hp + st.shields + strip);
                }
            }
            {
                Fixed dmg = n.amount;
                std::uint32_t bonus_attr = n.wpn_bonus_attr;
                Fixed bonus_amount = n.wpn_bonus_amount;
                if (n.dmg_weapon_amount && ctx.source < units_.size() && units_[ctx.source].wpn_damage.raw() > 0) {
                    dmg = units_[ctx.source].wpn_damage;
                    bonus_attr = units_[ctx.source].wpn_bonus_attr;
                    bonus_amount = units_[ctx.source].wpn_bonus_amount;
                }
                if (ctx.target < units_.size()) {
                    const Unit& vt = units_[ctx.target];
                    dmg = dmg + vt.hp * n.dmg_frac_cur_life + vt.shields * n.dmg_frac_cur_shields +
                          vt.energy * n.dmg_frac_cur_energy;
                }
                if (bonus_attr != 0 && ctx.target < units_.size() && (units_[ctx.target].attributes & bonus_attr) != 0)
                    dmg = dmg + bonus_amount;
                apply_spell_damage(ctx.target, dmg, ctx.source, n.armor_reduction,
                                   !n.damage_hidden, n.damage_kind, n.death_code);
                if (n.adds_marker && ctx.marker != 0 && ctx.target < units_.size()) {
                    std::vector<std::uint32_t>& mk = units_[ctx.target].markers;
                    if (mk.size() >= 8) mk.erase(mk.begin());
                    mk.push_back(ctx.marker);
                }
            }
            return;
        case EffectKind::UseCalldown: {
            if (n.children.empty()) return;
            std::vector<uint32_t> stock;
            for (const Unit& u : units_)
                if (u.alive && u.player == ctx.origin && u.catalog_id == n.calldown_unit) stock.push_back(u.id);
            if (int32_t(stock.size()) < n.calldown_count) return;
            for (int32_t k = 0; k < n.calldown_count; ++k) {
                units_[stock[std::size_t(k)]].hp = Fixed();
                units_[stock[std::size_t(k)]].alive = false;
            }
            execute_effect(n.children[0], ctx, depth + 1);
            return;
        }
        case EffectKind::RedirectPassengers: {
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
                    break;
                }
            }
            return;
        }
        case EffectKind::WeaponCooldown: {
            const uint32_t who = n.beh_on_caster ? ctx.source : ctx.target;
            if (who >= units_.size() || !units_[who].alive) return;
            Unit& t = units_[who];
            const Fixed period = (!n.wpn_cd_weapon.empty() && t.wpn2_id == n.wpn_cd_weapon) ? t.wpn2_period : t.wpn_period;
            t.cooldown = period * n.wpn_cd_fraction;
            t.cd_carry = Fixed();
            return;
        }
        case EffectKind::ModifyVitals: {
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
                return;
            }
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
            return;
        }
        case EffectKind::DrainEnergy: {
            if (ctx.target >= units_.size()) return;
            Unit& et = units_[ctx.target];
            const Fixed drain = et.energy < n.amount ? et.energy : n.amount;
            et.energy = et.energy - drain;
            return;
        }
        case EffectKind::WeaponDamage: {
            const Fixed amt = ctx.has_weapon ? ctx.wpn_amount : n.amount;
            const std::uint32_t battr = ctx.has_weapon ? ctx.wpn_bonus_attr : n.wpn_bonus_attr;
            const Fixed bamt = ctx.has_weapon ? ctx.wpn_bonus_amount : n.wpn_bonus_amount;
            if (amt.raw() <= 0) return;
            const Fixed ar = ctx.has_weapon ? ctx.wpn_armor_reduction : Fixed::from_int(1);
            {
                const std::uint8_t sd = firing_death_;
                if (n.death_code != 0) firing_death_ = n.death_code;
                apply_weapon_hit(ctx.target, amt, battr, bamt, ctx.source, ar);
                firing_death_ = sd;
            }
            return;
        }
        case EffectKind::Heal:
            heal_unit(ctx.target, n.amount);
            return;
        case EffectKind::Buff: {
            if (ctx.target >= units_.size()) return;
            Unit& tgt = units_[ctx.target];
            if (tgt.buff_timer.raw() <= 0) {
                tgt.wpn_damage = tgt.wpn_damage + n.amount;
                tgt.buff_damage = n.amount;
            }
            tgt.buff_timer = n.duration;
            return;
        }
        case EffectKind::ApplyBehavior: {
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
                ctgt.player = units_[ctx.source].player;
            }
            b.caster = ctx.source;
            const bool fresh = add_behavior(ctx.target, b);
            for (int32_t k = 1; k < n.beh_apply_count; ++k) add_behavior(ctx.target, b);
            if (n.behavior_tag != 0 && ctx.target < units_.size() && units_[ctx.target].phase_timer.raw() > 0 &&
                units_[ctx.target].phase_cancel_tag == n.behavior_tag)
                phase_cancel(ctx.target);
            if (n.initial != kNoEffect && ctx.target < units_.size() && units_[ctx.target].alive) {
                EffectContext ic = ctx;
                ic.tx = units_[ctx.target].x;
                ic.ty = units_[ctx.target].y;
                execute_effect(n.initial, ic, depth + 1);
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
                presentation_delayed_.push_back(dp);
                fx_stop.w = nullptr;
            }
            return;
        }
        case EffectKind::DestroyPersistent: {
            const Fixed px = n.destroy_at_source ? ctx.sx : ctx.tx, py = n.destroy_at_source ? ctx.sy : ctx.ty;
            int32_t left = n.destroy_count > 0 ? n.destroy_count : INT32_MAX;
            const size_t count = persistents_.size();
            for (size_t i = 0; i < count && left > 0; ++i) {
                PersistentInstance& p = persistents_[i];
                if (p.count <= 0) continue;
                if (n.destroy_src != 0 && p.src != n.destroy_src) continue;
                if (n.destroy_own_only && p.owner != ctx.origin) continue;
                if (ctx.marker != 0 && p.marker != 0 && p.marker != ctx.marker) continue;
                if (n.radius.raw() > 0) {
                    const Fixed dx = p.x - px, dy = p.y - py;
                    if (dx * dx + dy * dy > sq(n.radius)) continue;
                }
                p.count = 0;
                p.expire_done = true;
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
            return;
        }
        case EffectKind::CancelOrder: {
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
            return;
        }
        case EffectKind::ModifyUnitFlags: {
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
                iu.player = to;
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
            return;
        }
        case EffectKind::TransferBehavior: {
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
            return;
        }
        case EffectKind::RemoveBehavior: {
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
            return;
        }
        case EffectKind::ModifyTurret: {
            if (ctx.source >= units_.size()) return;
            for (std::size_t i = 0; i < turret_aims_.size();) {
                if (turret_aims_[i].unit == ctx.source) turret_aims_.erase(turret_aims_.begin() + long(i));
                else ++i;
            }
            if (n.turret_clear || ctx.target >= units_.size()) return;
            TurretAim a;
            a.unit = ctx.source;
            a.target = ctx.target;
            a.complete = n.impact;
            a.ctx = ctx;
            a.seq = ++turret_aim_seq_;
            turret_aims_.push_back(a);
            return;
        }
        case EffectKind::ModifyEnergy: {
            if (ctx.target >= units_.size()) return;
            Unit& tgt = units_[ctx.target];
            const Fixed dmg = tgt.energy * n.energy_fraction;
            {
                Fixed e = tgt.energy + n.vit_energy + tgt.energy_max * n.vit_energy_frac;
                if (e.raw() < 0) e = Fixed();
                if (e > tgt.energy_max) e = tgt.energy_max;
                tgt.energy = e;
            }
            apply_spell_damage(ctx.target, dmg, ctx.source, n.armor_reduction);
            return;
        }
        case EffectKind::AddTrackedUnit: {
            if (ctx.source >= units_.size() || ctx.target >= units_.size()) return;
            auto& list = units_[ctx.source].tracked_units;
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
            return;
        }
        case EffectKind::EnumMagazine: {
            const uint32_t holder = n.mag_on_caster ? ctx.source : ctx.target;
            std::vector<std::pair<uint32_t, bool>> members;
            for (const Carrier& c : carriers_)
                if (c.carrier == holder)
                    for (uint32_t id : c.wing)
                        if (id < units_.size() && units_[id].alive) members.emplace_back(id, units_[id].loaded);
            int32_t left = n.search_max_count > 0 ? n.search_max_count : INT32_MAX;
            for (const auto& m : members) {
                if (left <= 0) break;
                const EffectRef fx = m.second ? n.initial : n.impact;
                if (fx == kNoEffect) continue;
                --left;
                EffectContext mc = ctx;
                mc.target = m.first;
                mc.tx = units_[m.first].x;
                mc.ty = units_[m.first].y;
                mc.has_cast_point = false;
                execute_effect(fx, mc, depth + 1);
            }
            return;
        }
        case EffectKind::ReleaseMagazine: {
            const uint32_t who = n.mag_on_caster ? ctx.source : ctx.target;
            for (Carrier& c : carriers_)
                c.wing.erase(std::remove(c.wing.begin(), c.wing.end(), who), c.wing.end());
            return;
        }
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
                const bool met = !requirement_gate_ || requirement_gate_(who, v.requirement);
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

void World::apply_spell_damage(uint32_t target, Fixed dmg, uint32_t caster, Fixed armor_reduction,
                               bool reveals_attacker, std::uint8_t damage_kind, std::uint8_t death_code) {
    if (target >= units_.size()) return;
    Unit& t = units_[target];
    if (!t.alive) return;
    note_combat(t.player);
    if (caster < units_.size()) note_combat(units_[caster].player);
    if (is_invulnerable(t)) return;
    if (damage_kind != kDamageKindSpell && dmg.raw() > 0) {
        const std::uint8_t sk = hit_kind_;
        hit_kind_ = damage_kind;
        const std::uint8_t sd = firing_death_;
        if (death_code != 0) firing_death_ = death_code;
        apply_weapon_hit(target, dmg, 0, Fixed(), caster, armor_reduction, reveals_attacker);
        firing_death_ = sd;
        hit_kind_ = sk;
        return;
    }
    const Fixed vitals_before = t.hp + t.shields;
    const bool barrier_was_up = t.barrier.raw() > 0;
    (void)armor_reduction;
    dmg = dmg * t.dmg_fraction;
    if (dmg.raw() > 0) dmg = response_clamp(t, dmg, damage_kind);
    if (dmg.raw() > 0 && dmg < min_damage()) dmg = min_damage();
    if (t.barrier.raw() > 0 && dmg.raw() > 0) {
        if (dmg <= t.barrier) {
            t.barrier = t.barrier - dmg;
            dmg = Fixed();
        } else {
            dmg = dmg - t.barrier;
            t.barrier = Fixed();
        }
    }
    if (t.shields.raw() > 0) {
        if (t.shields >= dmg) {
            t.shields = t.shields - dmg;
            dmg = Fixed();
        } else {
            dmg = dmg - t.shields;
            t.shields = Fixed();
        }
    }
    if (dmg.raw() > 0) t.hp = t.hp - dmg;
    if (t.hp.raw() > 0 && t.barrier_max.raw() > 0 && t.barrier_cd.raw() == 0 && !barrier_was_up &&
        (t.hp + t.shields) < vitals_before) {
        t.barrier = t.barrier_max;
        t.barrier_cd = t.barrier_cd_max;
        t.barrier_t = t.barrier_dur;
    }
    if (t.hp.raw() <= 0 && t.alive) {
        t.alive = false;
        if (death_code != 0) t.death_code = death_code;
        if (caster < units_.size() && units_[caster].alive) award_kill_xp(units_[caster], t.kill_xp);
        emit_death_reveal(t, caster);
    }
    note_shield_hit(t, vitals_before);
    record_flee_trigger(t, caster, vitals_before, reveals_attacker);
    on_unit_damaged(t, vitals_before);
}

void World::apply_weapon_hit(uint32_t target, Fixed base, uint32_t bonus_attr, Fixed bonus_amount,
                             uint32_t attacker, Fixed armor_reduction, bool reveals_attacker) {
    if (target >= units_.size()) return;
    Unit& t = units_[target];
    note_combat(t.player);
    if (attacker < units_.size()) note_combat(units_[attacker].player);
    if (!t.alive) return;
    if (is_invulnerable(t)) return;
    Fixed resp;
    for (const BehaviorInstance& bi : t.behaviors)
        if (bi.timer.raw() > 0 && (bi.resp_kinds & hit_kind_) && bi.resp_amount.raw() < 0 && -bi.resp_amount > resp &&
            (!bi.innate_full || innate_enabled(t, bi)))
            resp = -bi.resp_amount;
    const Fixed own_armor = (t.constructing && t.armor_disabled_constructing) ? Fixed() : t.armor;
    Defender d{t.hp, t.shields, own_armor + behavior_armor(t, false), t.damage_reduction + t.aura_reduction + resp};
    d.shield_armor = t.shield_armor + behavior_armor(t, true);
    d.attributes = t.attributes;
    d.dmg_fraction = t.dmg_fraction;
    static const bool kRespFractionOld = std::getenv("OMC_RESP_FRACTION_OLD") != nullptr;
    if (!kRespFractionOld)
        for (const BehaviorInstance& bi : t.behaviors)
            if (bi.resp_fraction.raw() != Fixed::from_int(1).raw() && (bi.resp_kinds & hit_kind_) &&
                (bi.permanent || bi.timer.raw() > 0) && (!(bi.innate || bi.innate_full) || innate_enabled(t, bi)))
                d.dmg_fraction = d.dmg_fraction * bi.resp_fraction;
    d.dmg_clamp_max = t.dmg_clamp_max;
    d.dmg_minimum = t.dmg_minimum;
    d.barrier = t.barrier;
    for (const BehaviorInstance& bi : t.behaviors)
        if ((bi.resp_clamp_min.raw() > 0 || bi.resp_clamp_max.raw() > 0) && (bi.resp_kinds & hit_kind_) &&
            (bi.permanent || bi.timer.raw() > 0) && (!bi.innate || innate_enabled(t, bi))) {
            d.resp_min = bi.resp_min;
            d.resp_clamp_min = bi.resp_clamp_min;
            d.resp_clamp_max = bi.resp_clamp_max;
            break;
        }
    const bool barrier_was_up = t.barrier.raw() > 0;
    const Fixed vitals_before = t.hp + t.shields;
    apply_hit(Weapon{base, Fixed(), bonus_attr, bonus_amount, armor_reduction}, d);
    t.hp = d.life;
    t.shields = d.shields;
    t.barrier = d.barrier;
    if (t.hp.raw() > 0 && t.barrier_max.raw() > 0 && t.barrier_cd.raw() == 0 && !barrier_was_up &&
        (t.hp + t.shields) < vitals_before) {
        t.barrier = t.barrier_max;
        t.barrier_cd = t.barrier_cd_max;
        t.barrier_t = t.barrier_dur;
    }
    if (t.hp.raw() <= 0 && t.alive) {
        t.alive = false;
        t.death_code = firing_death_;
        if (attacker < units_.size() && units_[attacker].alive) award_kill_xp(units_[attacker], t.kill_xp);
        emit_death_reveal(t, attacker);
    }
    note_shield_hit(t, vitals_before);
    record_flee_trigger(t, attacker, vitals_before, reveals_attacker);
    on_unit_damaged(t, vitals_before);
}

void World::record_flee_trigger(Unit& t, uint32_t attacker, Fixed vitals_before,
                                bool reveals_attacker) {
    if (t.alive && t.flees_when_attacked && (t.hp + t.shields) < vitals_before &&
        attacker < units_.size() && units_[attacker].alive && units_[attacker].player >= 0 &&
        units_[attacker].player != t.player)
        t.flee_from = attacker;
    if ((t.hp + t.shields) >= vitals_before || attacker >= units_.size()) return;
    Unit& a = units_[attacker];
    if (!a.alive || a.player < 0 || are_allied(a.player, t.player)) return;
    last_progress_tick_ = tick_;
    if (reveals_attacker && attack_reveal_time_.raw() > 0) {
        a.reveal_to = t.player;
        a.reveal_timer = attack_reveal_time_;
    }
    if (help_radius_.raw() > 0 && t.help_cd.raw() <= 0) {
        static const bool kAcquireLevelOld = std::getenv("OMC_ACQUIRE_LEVEL_OLD") != nullptr;
        t.help_cd = help_period_;
        const Fixed r2 = help_radius_ * help_radius_;
        for (size_t k_o = 0, n_o = scan_count(); k_o < n_o; ++k_o) {
            Unit& o = units_[scan_id(k_o)];
            if (!o.alive || o.id == t.id || o.id == attacker || !are_allied(o.player, t.player)) continue;
            if (!o.orders.empty() || o.target != kNoTarget || o.is_worker || o.flees_when_attacked ||
                (o.idle_hold && !kAcquireLevelOld))
                continue;
            if (hidden_from(o.player, a)) continue;
            if (o.wpn_range.raw() <= 0 || o.loaded) continue;
            const Fixed dx = o.x - t.x, dy = o.y - t.y;
            if (dx * dx + dy * dy > r2) continue;
            issue(o.id, Order{OrderType::Attack, Fixed(), Fixed(), attacker}, false,  false);
        }
    }
}

void World::apply_weapon_fire(uint32_t attacker, uint32_t target, Fixed w_dmg, uint32_t w_battr,
                              Fixed w_bamt, int hits, Fixed w_ar, std::uint8_t w_slot) {
    if (attacker >= units_.size() || target >= units_.size()) return;
    if (w_slot == 1 ? units_[attacker].wpn2_whole_tree : units_[attacker].wpn_whole_tree) {
        if (hit_log_.size() < 4096)
            hit_log_.push_back({attacker, target, w_slot, units_[target].x, units_[target].y, w_dmg,
                                units_[target].shields.raw() > 0});
        EffectContext ctx;
        ctx.source = units_[attacker].id;
        ctx.target = units_[target].id;
        ctx.origin = units_[attacker].player;
        ctx.sx = units_[attacker].x;
        ctx.sy = units_[attacker].y;
        ctx.tx = units_[target].x;
        ctx.ty = units_[target].y;
        ctx.marker = ++marker_seq_;
        execute_effect(w_slot == 1 ? units_[attacker].wpn2_side_fx : units_[attacker].wpn_side_fx, ctx);
        return;
    }
    const std::int16_t st = w_slot == 1 ? units_[attacker].wpn2_strikes : units_[attacker].wpn_strikes;
    const Fixed delay = w_slot == 1 ? units_[attacker].wpn2_delay : units_[attacker].wpn_delay;
    const bool table = st >= 0 && hits > 1 && std::size_t(st) < strike_tables_.size() &&
                       strike_tables_[std::size_t(st)].size() == std::size_t(hits);
    if (delay.raw() > 0) {
        if (table) {
            const std::vector<Fixed>& at = strike_tables_[std::size_t(st)];
            const Fixed per = w_dmg / Fixed::from_int(hits);
            for (int k = 0; k < hits; ++k)
                pending_strikes_.push_back({attacker, target, k == hits - 1 ? w_dmg - per * Fixed::from_int(hits - 1) : per,
                                            w_bamt, w_ar, delay + dt() + (k == 0 ? Fixed() : at[std::size_t(k)]), w_battr, w_slot, 1});
        } else {
            pending_strikes_.push_back({attacker, target, w_dmg, w_bamt, w_ar, delay + dt(), w_battr, w_slot, hits});
        }
    } else if (table) {
        const std::vector<Fixed>& at = strike_tables_[std::size_t(st)];
        const Fixed per = w_dmg / Fixed::from_int(hits);
        apply_weapon_fire_core(attacker, target, per, w_battr, w_bamt, 1, w_ar, w_slot);
        for (int k = 1; k < hits; ++k)
            pending_strikes_.push_back({attacker, target, k == hits - 1 ? w_dmg - per * Fixed::from_int(hits - 1) : per,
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

void World::apply_weapon_fire_core(uint32_t attacker, uint32_t target, Fixed w_dmg, uint32_t w_battr,
                             Fixed w_bamt, int hits, Fixed w_ar, std::uint8_t w_slot) {
    Unit& u = units_[attacker];
    struct DeathScope {
        std::uint8_t& slot;
        std::uint8_t saved;
        DeathScope(std::uint8_t& s, std::uint8_t v) : slot(s), saved(s) { slot = v; }
        ~DeathScope() { slot = saved; }
    } death_scope(firing_death_, w_slot == 1 ? u.wpn2_death : u.wpn_death);
    if (hit_log_.size() < 4096)
        hit_log_.push_back({attacker, target, w_slot, units_[target].x, units_[target].y, w_dmg,
                            units_[target].shields.raw() > 0});
    if (event_tap_ && tap_hits_.size() < 4096)
        tap_hits_.push_back({attacker, target, w_slot, units_[target].x, units_[target].y, w_dmg,
                             units_[target].shields.raw() > 0});
    if (u.deals_no_damage) return;
    struct KindScope {
        std::uint8_t& k; std::uint8_t saved;
        KindScope(std::uint8_t& ref, std::uint8_t v) : k(ref), saved(ref) { k = v; }
        ~KindScope() { k = saved; }
    } kind_scope(hit_kind_, w_slot == 1 ? u.wpn2_kind : u.wpn_kind);
    Unit& tgt = units_[target];
    const uint32_t atk = target;
    const Fixed primary_dmg =
        u.behaviors.empty() ? w_dmg : w_dmg + behavior_weapon_bonus(u, tgt.attributes);
    static const bool kSlotEffectOld = std::getenv("OMC_WEAPON_SLOT_AREA_OLD") != nullptr;
    if (u.wpn_effect >= 0 && (w_slot == 0 || kSlotEffectOld)) {
        const int n = (multi_hit_armor_ && hits > 1) ? hits : 1;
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
    } else if (multi_hit_armor_ && hits > 1) {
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
        pending_spawns_.push_back(
            {u.attack_spawn_proto, u.attack_spawn_count, tgt.x, tgt.y, u.player, kNoTarget, false});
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
            { const std::uint8_t sk = hit_kind_; hit_kind_ = kDamageKindSplash; apply_weapon_hit(o.id, w_dmg * frac, w_battr, w_btot * frac, u.id, w_ar); hit_kind_ = sk; }
        }
    }
    if (area.splash_line_count > 0) {
        const Fixed tx = tgt.x, ty = tgt.y;
        for (size_t k_o = 0, n_o = scan_count(); k_o < n_o; ++k_o) {
            Unit& o = units_[scan_id(k_o)];
            if (!o.alive || o.id == atk || !splash_hits(u, area, o) || off_level(o)) continue;
            if (o.loaded || o.burrowed || o.flying || o.in_gas_structure) continue;
            if (in_line_splash(u.x, u.y, tx, ty, area.splash_line_first, area.splash_line_step,
                               area.splash_line_count, area.splash_line_radius, o.x, o.y,
                               area.splash_line_from_source))
                { const std::uint8_t sk = hit_kind_; hit_kind_ = kDamageKindSplash; apply_weapon_hit(o.id, w_dmg, w_battr, w_btot, u.id, w_ar); hit_kind_ = sk; }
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
                { const std::uint8_t sk = hit_kind_; hit_kind_ = kDamageKindSplash; apply_weapon_hit(o.id, w_dmg * frac, w_battr, w_btot * frac, u.id, w_ar); hit_kind_ = sk; }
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
    if (!point_defense_enabled_ || pending_hits_.empty()) return;
    for (size_t k_d = 0, n_d = scan_count(); k_d < n_d; ++k_d) {
        const Unit& d = units_[scan_id(k_d)];
        if (!d.alive || d.point_defense_radius.raw() <= 0 || d.point_defense_max <= 0) continue;
        const std::int64_t r2 =
            std::int64_t(d.point_defense_radius.raw()) * std::int64_t(d.point_defense_radius.raw());
        std::vector<std::pair<std::int64_t, std::size_t>> cand;
        for (std::size_t i = 0; i < pending_hits_.size(); ++i) {
            PendingHit& p = pending_hits_[i];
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
            pending_hits_[c.second].life = Fixed();
            ++killed;
        }
    }
}

void World::step_landing(Fixed dt) {
    auto refund_addon = [this](Unit& u) {
        if (u.land_addon != 0) {
            player(u.player).minerals += u.land_addon_minerals;
            player(u.player).gas += u.land_addon_gas;
        }
        u.land_addon = 0;
    };
    for (Unit& u : units_) {
        if (u.land_wait) step_land_wait(u);
        if (!u.land_pending) continue;
        if (!u.alive || (!u.flying && !u.land_early)) {
            u.land_pending = false;
            u.land_early = false;
            refund_addon(u);
            continue;
        }
        if (u.land_timer.raw() < 0) {
            if (!u.orders.empty()) {
                const Order& o = u.orders.front();
                if (o.type != OrderType::Move || o.tx != u.land_x || o.ty != u.land_y) {
                    u.land_pending = false;
                    refund_addon(u);
                }
                continue;
            }
            const Fixed gx = u.land_x - u.x, gy = u.land_y - u.y;
            const Fixed d = isqrt(gx * gx + gy * gy);
            if (d.raw() > 0) {
                const Fixed st = (u.speed.raw() > 0 ? u.speed : u.speed_air) * dt;
                if (st.raw() <= 0 || st >= d) {
                    u.x = u.land_x;
                    u.y = u.land_y;
                } else {
                    u.x = u.x + gx * st / d;
                    u.y = u.y + gy * st / d;
                }
                grid_touch(u);
                continue;
            }
            u.land_timer = u.land_time;
            u.lift_lock = u.land_time;
            static const bool kLandFlagOld = std::getenv("OMC_LAND_FLAG_EARLY_OLD") != nullptr;
            if (!kLandFlagOld && land(u.id, u.land_x, u.land_y, false)) u.land_early = true;
        }
        u.land_timer = u.land_timer - dt;
        if (u.land_timer.raw() > 0) continue;
        u.land_pending = false;
        const bool early = u.land_early;
        u.land_early = false;
        if (early && u.alive) finish_land(u.id);
        const bool landed = early || land(u.id, u.land_x, u.land_y);
        if (landed && u.land_addon != 0 && build_addon(u.id, u.land_addon, u.land_addon_time)) {
            u.land_addon = 0;
            continue;
        }
        refund_addon(u);
    }
}

void World::step_windup(Fixed dt) {
    if (!attack_windup_) return;
    const std::uint32_t n = std::uint32_t(units_.size());
    for (std::uint32_t i = 0; i < n; ++i) {
        Unit& u = units_[i];
        if (u.windup_timer.raw() <= 0) continue;
        u.windup_timer = u.windup_timer - dt;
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
            if (dist2(u, units_[t]) > sq(reach)) {
                u.cooldown = Fixed();
                u.backswing_timer = Fixed();
                continue;
            }
        }
        if (u.alive && t < units_.size() && units_[t].alive) {
            if (projectile_travel_ && ps.raw() > 0)
                queue_projectile(i, u.x, u.y, t, ps, u.windup_dmg, u.windup_battr, u.windup_bamt, u.windup_ar,
                                 u.windup_hits, u.windup_slot);
            else
                apply_weapon_fire(i, t, u.windup_dmg, u.windup_battr, u.windup_bamt, u.windup_hits,
                                  u.windup_ar, u.windup_slot);
            if (backswing_ &&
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
    if (accelerating_movers_ && attacker < units_.size()) {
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
    pending_hits_.push_back({attacker, target, px, py, speed, dmg, battr, bamt, flife, ar, hits, slot, px, py, accel, vmax, tick_, pre});
}

void World::step_strikes(Fixed dt) {
    if (pending_strikes_.empty()) return;
    static const bool kFloor = std::getenv("OMC_STRIKE_FLOOR_OLD") == nullptr;
    std::vector<PendingStrike> due;
    std::size_t w = 0;
    for (std::size_t r = 0; r < pending_strikes_.size(); ++r) {
        PendingStrike p = pending_strikes_[r];
        if (p.attacker >= units_.size() || p.target >= units_.size() || !units_[p.target].alive) continue;
        p.wait = p.wait - dt;
        if (p.wait.raw() <= 0 || (kFloor && p.wait < dt)) due.push_back(p);
        else pending_strikes_[w++] = p;
    }
    pending_strikes_.resize(w);
    for (const PendingStrike& p : due)
        if (units_[p.target].alive) apply_weapon_fire_core(p.attacker, p.target, p.dmg, p.battr, p.bamt, p.hits, p.ar, p.slot);
}

void World::step_projectiles(Fixed dt) {
    if (pending_hits_.empty()) return;
    std::size_t w = 0;
    for (std::size_t r = 0; r < pending_hits_.size(); ++r) {
        PendingHit p = pending_hits_[r];
        if (p.attacker >= units_.size() || p.target >= units_.size() || !units_[p.target].alive)
            continue;
        static const bool kStartOld = std::getenv("OMC_MISSILE_START_OLD") != nullptr;
        if (!kStartOld && in_step_ && tick_ - p.born < 2) {
            pending_hits_[w++] = p;
            continue;
        }
        p.life = p.life - dt;
        if (p.life.raw() <= 0) continue;
        if (p.pre.raw() > 0) {
            p.pre = p.pre - dt;
            pending_hits_[w++] = p;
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
        pending_hits_[w++] = p;
    }
    pending_hits_.resize(w);
}

bool World::missile_flying(std::uint32_t id) const {
    for (const PendingEffect& p : pending_effects_)
        if (p.id == id) return true;
    return false;
}

void World::step_effect_missiles(Fixed dt) {
    if (pending_effects_.empty()) return;
    std::vector<PendingEffect> landing;
    std::size_t w = 0;
    for (std::size_t r = 0; r < pending_effects_.size(); ++r) {
        PendingEffect p = pending_effects_[r];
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
                pending_effects_[w++] = p;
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
            pending_effects_[w++] = p;
            continue;
        }
        landing.push_back(p);
    }
    pending_effects_.resize(w);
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

void World::carry_missile_to(uint32_t id, Fixed x, Fixed y) {
    Unit& u = units_[id];
    u.x = x;
    u.y = y;
    u.path.clear();
    u.path_next = 0;
    u.path_gx = INT32_MIN;
    u.path_gy = INT32_MIN;
}

Fixed World::heal_unit(uint32_t id, Fixed amount) {
    if (id >= units_.size() || amount.raw() <= 0) return Fixed();
    Unit& u = units_[id];
    if (!u.alive || u.hp >= u.hp_max) return Fixed();
    Fixed heal = amount;
    const Fixed missing = u.hp_max - u.hp;
    if (heal > missing) heal = missing;
    u.hp = u.hp + heal;
    return heal;
}

void World::emit_death_reveal(const Unit& victim, uint32_t killer) {
    if (!death_reveal_enabled_ || killer >= units_.size()) return;
    const int32_t p = units_[killer].player;
    if (p < 0) return;
    death_reveal_.drop(p, victim.x, victim.y, victim.death_reveal_radius,
                       Fixed::from_int(kDeathRevealDurationSec));
}

void World::award_kill_xp(Unit& killer, int64_t victim_xp) {
    if (killer.kills < 0x7fffffff) ++killer.kills;
    if (killer.vet_index < 0 || killer.vet_index >= int32_t(vet_defs_.size()) ||
        victim_xp <= 0)
        return;
    const VeterancyDef& d = vet_defs_[killer.vet_index];
    killer.xp += (victim_xp * d.xp_fraction.raw()) >> Fixed::kShift;
    while (killer.level < d.max_level() &&
           killer.xp >= d.xp_threshold[killer.level + 1]) {
        int from = killer.level, to = killer.level + 1;
        Fixed dlife = d.cum_life[to] - d.cum_life[from];
        Fixed ddmg = d.cum_damage[to] - d.cum_damage[from];
        killer.hp_max = killer.hp_max + dlife;
        killer.hp = killer.hp + dlife;
        killer.wpn_damage = killer.wpn_damage + ddmg;
        killer.level = to;
    }
}

bool World::queue_train(uint32_t producer, const Unit& proto, int32_t mineral_cost,
                        int32_t gas_cost, Fixed build_time, int32_t count) {
    if (producer >= units_.size()) return false;
    if (units_[producer].constructing || units_[producer].addon_building != 0) return false;
    if (production_disabled(units_[producer])) return false;
    if (units_[producer].land_early) {
        refuse(units_[producer].player, CmdError::TechRequirementsNotMet);
        return false;
    }
    if (!tech_requirements_met(units_[producer].player, proto.catalog_id)) return false;
    if (!unit_allowed(units_[producer].player, proto.catalog_id)) {
        refuse(units_[producer].player, CmdError::TechRequirementsNotMet);
        return false;
    }
    if (train_gate_ && !train_gate_(producer, proto.catalog_id, false)) return false;
    if (!techlab_gated_.empty() && techlab_gated_.count(proto.catalog_id) &&
        units_[producer].addon != kAddonTechLab)
        return false;
    const bool larva_morph = (units_[producer].train_morphs_self || units_[producer].spawner_proto >= 0) &&
                             proto.speed.raw() > 0 && !proto.hall_trained;
    if (const int32_t depth = queue_depth(producer); depth > 0 && !larva_morph)
        if (queue_count(producer) >= depth) return false;
    if (train_affordability_) {
        const int32_t pl_gate = units_[producer].player;
        const Player& pg = player(pl_gate);
        const int32_t n_gate = count > 1 ? count : 1;
        if (pg.minerals < mineral_cost * n_gate) { refuse(pl_gate, CmdError::NotEnoughMinerals); return false; }
        if (pg.gas < gas_cost * n_gate) { refuse(pl_gate, CmdError::NotEnoughVespene); return false; }
        if (!supply_room(pl_gate, proto.supply_uses, n_gate)) {
            refuse(pl_gate, CmdError::NotEnoughFood);
            return false;
        }
    }
    uint32_t consumed_larva = kNoTarget;
    uint32_t egg_id = kNoTarget;
    uint32_t larva_hall = kNoTarget;
    const bool self_morph = units_[producer].train_morphs_self;
    if (larva_morph) {
        uint32_t larva = kNoTarget;
        if (self_morph) {
            larva = producer;
        } else {
            for (uint32_t i = 0; i < units_.size(); ++i)
                if (units_[i].alive && units_[i].spawn_parent == producer) { larva = i; break; }
        }
        if (larva == kNoTarget) return false;
        larva_hall = units_[larva].spawn_parent;
        if (larva_egg_morph_ && egg_proto_ >= 0) {
            const Fixed lx = units_[larva].x, ly = units_[larva].y;
            Unit egg = spawn_protos_[egg_proto_];
            egg.id = units_[larva].id;
            egg.player = units_[larva].player;
            egg.x = lx;
            egg.y = ly;
            egg.spawn_parent = kNoTarget;
            units_[larva] = egg;
            grid_touch(units_[larva]);
            egg_id = larva;
        } else {
            units_[larva].alive = false;
            consumed_larva = larva;
        }
    }
    int32_t pl = units_[producer].player;
    Player& pp = player(pl);
    const int32_t n = count > 1 ? count : 1;
    pp.minerals -= mineral_cost * n;
    pp.gas -= gas_cost * n;
    Unit u = proto;
    u.player = pl;
    Pending pd{producer, u, build_time, build_time};
    pd.count = n;
    pd.mineral_cost = mineral_cost * n;
    pd.gas_cost = gas_cost * n;
    pd.consumed_larva = consumed_larva;
    pd.rally_from = larva_hall;
    if (egg_id != kNoTarget) {
        pd.egg = egg_id;
        pd.has_pos = true;
        pd.px = units_[egg_id].x;
        pd.py = units_[egg_id].y;
    }
    pending_.push_back(std::move(pd));
    if (reporting()) {
        Command cmd;
        cmd.kind = CommandKind::Train;
        cmd.proto = proto;
        cmd.mineral_cost = mineral_cost;
        cmd.gas_cost = gas_cost;
        cmd.build_time = build_time;
        cmd.count = count;
        report_command(producer, cmd);
    }
    return true;
}

int World::queued_count(uint32_t producer) const {
    int n = 0;
    for (const Pending& pd : pending_)
        if (pd.producer == producer) ++n;
    return n + hangar_queued(producer);
}

bool World::cancel_train(uint32_t producer) {
    return cancel_train_slot(producer, queued_count(producer) - 1);
}

bool World::cancel_train_slot(uint32_t producer, int slot) {
    if (slot < 0) return false;
    if (hangar_cancel_slot(producer, slot)) return true;
    int idx = -1, seen = 0;
    for (std::size_t i = 0; i < pending_.size(); ++i)
        if (pending_[i].producer == producer && seen++ == slot) { idx = int(i); break; }
    if (idx < 0) return false;
    return cancel_pending_at(std::size_t(idx));
}

bool World::cancel_egg(uint32_t egg) {
    if (egg == kNoTarget) return false;
    for (std::size_t i = 0; i < pending_.size(); ++i)
        if (pending_[i].egg == egg) return cancel_pending_at(i);
    return false;
}

bool World::cancel_pending_at(std::size_t idx) {
    if (idx >= pending_.size()) return false;
    const Pending& pd = pending_[idx];
    Player& pp = player(pd.proto.player);
    pp.minerals += pd.mineral_cost;
    pp.gas += pd.gas_cost;
    if (pd.egg != kNoTarget) {
        if (pd.egg < units_.size()) units_[pd.egg].alive = false;
    } else if (pd.consumed_larva < units_.size() && !units_[pd.consumed_larva].alive) {
        units_[pd.consumed_larva].alive = true;
        const auto at = std::lower_bound(scan_ids_.begin(), scan_ids_.end(), uint32_t(pd.consumed_larva));
        if (at == scan_ids_.end() || *at != pd.consumed_larva) scan_ids_.insert(at, uint32_t(pd.consumed_larva));
        grid_add(units_[pd.consumed_larva]);
    }
    if (train_sink_) train_sink_->on_train_cancel(tick_, pd.producer, pd.egg, pd.proto.catalog_id);
    pending_.erase(pending_.begin() + std::ptrdiff_t(idx));
    return true;
}

bool World::cancel_construction(uint32_t building, int32_t mineral_cost, int32_t gas_cost, Fixed refund) {
    if (building >= units_.size()) return false;
    Unit& u = units_[building];
    if (!u.alive || !u.constructing) return false;
    Player& pp = player(u.player);
    const int64_t one = Fixed::from_int(1).raw();
    const int64_t up = one - 1 - one / 8;
    pp.minerals += int32_t((int64_t(mineral_cost) * refund.raw() + up) / one);
    pp.gas += int32_t((int64_t(gas_cost) * refund.raw() + up) / one);
    const Fixed bx = u.x, by = u.y;
    const int32_t bplayer = u.player;
    u.alive = false;
    u.constructing = false;
    auto mf = morph_founder_.find(building);
    if (mf != morph_founder_.end()) {
        Unit drone = mf->second;
        morph_founder_.erase(mf);
        drone.player = bplayer;
        drone.x = bx;
        drone.y = by;
        drone.alive = true;
        drone.constructing = false;
        drone.hp = drone.hp_max;
        drone.shields = drone.shields_max;
        drone.cooldown = Fixed();
        drone.target = kNoTarget;
        drone.construct_target = kNoTarget;
        drone.orders.clear();
        add_unit(drone);
    }
    return true;
}

bool World::is_channelling(uint32_t id) const {
    for (const PersistentInstance& p : persistents_)
        if (p.channeled && p.source == id && p.count > 0 && !p.expire_done) return true;
    return false;
}

bool World::cancel_channel(uint32_t id) {
    bool any = false;
    for (std::size_t i = 0; i < persistents_.size(); ++i) {
        PersistentInstance& p = persistents_[i];
        if (!p.channeled || p.source != id || p.count <= 0 || p.expire_done) continue;
        p.count = 0;
        p.expire_done = true;
        any = true;
        if (p.final_effect < 0) continue;
        EffectContext ctx;
        ctx.source = p.source;
        ctx.target = p.target;
        ctx.origin = p.owner;
        ctx.sx = ctx.tx = p.x;
        ctx.sy = ctx.ty = p.y;
        ctx.cast_x = p.x;
        ctx.cast_y = p.y;
        ctx.has_cast_point = true;
        const EffectRef fi = p.final_effect;
        execute_effect(fi, ctx);
    }
    return any;
}

bool World::cancel_worker_build(uint32_t builder, int32_t mineral_cost, int32_t gas_cost) {
    for (size_t i = 0; i < worker_builds_.size(); ++i) {
        if (worker_builds_[i].builder != builder) continue;
        if (builder < units_.size()) {
            Player& pp = player(units_[builder].player);
            pp.minerals += mineral_cost;
            pp.gas += gas_cost;
            units_[builder].orders.clear();
        }
        worker_builds_.erase(worker_builds_.begin() + i);
        return true;
    }
    return false;
}

void World::set_tech_requirement(std::string unit_id, std::vector<std::string> prereqs) {
    tech_reqs_[std::move(unit_id)] = std::move(prereqs);
}

bool World::tech_requirements_met(int32_t player, const std::string& unit_id) const {
    auto it = tech_reqs_.find(unit_id);
    if (it == tech_reqs_.end()) return true;
    for (const std::string& need : it->second) {
        bool have = false;
        for (const Unit& u : units_)
            if (u.alive && !u.constructing && u.player == player && u.catalog_id == need) { have = true; break; }
        if (!have) return false;
    }
    return true;
}

bool World::can_place_past_hidden(const TerrainMap& t, int fx, int fy, int fw, int fh, bool ignore_buildable) const {
    if (t.can_place(fx, fy, fw, fh, ignore_buildable)) return true;
    static const bool kHiddenFootprintOld = std::getenv("OMC_HIDDEN_FOOTPRINT_OLD") != nullptr;
    if (kHiddenFootprintOld || ignore_buildable || !t.in_bounds(fx, fy) || !t.in_bounds(fx + fw - 1, fy + fh - 1)) return false;
    std::vector<std::pair<int, int>> freed;
    for (const Unit& u : units_) {
        if (!u.hidden || !u.alive || !hidden_footprint_free(u)) continue;
        int ucx, ucy;
        t.to_cell(u.x, u.y, ucx, ucy);
        if (ucx < fx - 16 || ucx > fx + fw + 16 || ucy < fy - 16 || ucy > fy + fh + 16) continue;
        for (const std::pair<int16_t, int16_t>& o : u.footprint_offsets) freed.emplace_back(ucx + o.first, ucy + o.second);
    }
    if (freed.empty()) return false;
    const std::uint8_t base = t.level(fx, fy);
    for (int y = fy; y < fy + fh; ++y)
        for (int x = fx; x < fx + fw; ++x) {
            if (t.level(x, y) != base) return false;
            if (!t.is_buildable(x, y) && std::find(freed.begin(), freed.end(), std::make_pair(x, y)) == freed.end()) return false;
        }
    return true;
}

bool World::repair_target_ok(uint32_t worker, uint32_t target) const {
    if (worker >= units_.size() || target >= units_.size() || worker == target) return false;
    const Unit& w = units_[worker];
    const Unit& t = units_[target];
    return t.alive && w.is_worker && t.repair_time.raw() > 0 && (t.attributes & kAttrMechanical) && t.hp < t.hp_max &&
           are_allied(t.player, w.player);
}

bool World::issue_worker_build(uint32_t builder, Fixed x, Fixed y, const Unit& proto,
                               int32_t mineral_cost, int32_t gas_cost, Fixed build_time,
                               Fixed arrive, BuildVerb verb) {
    if (builder >= units_.size() || !units_[builder].alive) return false;
    const int32_t bp = units_[builder].player;
    if (!unit_allowed(bp, proto.catalog_id)) {
        refuse(bp, CmdError::TechRequirementsNotMet);
        return false;
    }
    if (!creep_placement_ok(proto, x, y)) {
        refuse(bp, proto.requires_creep ? CmdError::CantBuildTooFarFromCreepSource : CmdError::CantBuildTooCloseToCreepSource);
        return false;
    }
    if (!resource_halo_ok(proto, x, y)) { refuse(bp, CmdError::CantBuildTooCloseToResources); return false; }
    if (placement_.configured()) {
        int cx = 0, cy = 0;
        placement_.to_cell(x, y, cx, cy);
        int minx = 0, maxx = 0, miny = 0, maxy = 0;
        for (const std::pair<int16_t, int16_t>& o : proto.footprint_offsets) {
            if (o.first < minx) minx = o.first;
            if (o.first > maxx) maxx = o.first;
            if (o.second < miny) miny = o.second;
            if (o.second > maxy) maxy = o.second;
        }
        const int fx = cx + minx, fy = cy + miny;
        const int fw = maxx - minx + 1, fh = maxy - miny + 1;
        if (!can_place_past_hidden(placement_, fx, fy, fw, fh, proto.requires_vespene))
            return false;
        if (!footprint_clear_of_blockers(*this, placement_, fx, fy, fw, fh, builder,
                                         proto.requires_vespene)) {
            refuse(bp, CmdError::CantBuildLocationBlocked);
            return false;
        }
    }
    if (!placement_.configured() && site_blocked(proto, x, y, builder)) { refuse(bp, CmdError::CantBuildLocationBlocked); return false; }
    if (site_reserved(proto, x, y, bp, builder)) { refuse(bp, CmdError::CantBuildLocationBlocked); return false; }
    if (proto.needs_power && !powered_at(x, y, units_[builder].player)) {
        refuse(bp, CmdError::CantBuildTooFarFromBuildPowerSource);
        return false;
    }
    if (proto.requires_vespene) {
        bool on_node = false;
        for (const Unit& n : units_) {
            if (!n.alive || !n.is_gas || n.resource_left <= 0) continue;
            const Fixed dx = n.x - x, dy = n.y - y;
            const Fixed rr = n.radius.raw() > 0 ? n.radius : Fixed::from_int(1);
            if (dx * dx + dy * dy <= rr * rr) {
                on_node = true;
                break;
            }
        }
        if (!on_node) return false;
    }
    Player& pp = player(units_[builder].player);
    pp.minerals -= mineral_cost;
    pp.gas -= gas_cost;
    Order o;
    o.type = OrderType::Move;
    o.tx = x;
    o.ty = y;
    if (proto.requires_vespene && !gas_arrive_old_) {
        const Fixed h = site_half_extent(proto);
        const Unit& bu = units_[builder];
        const Fixed ex = bu.x - x, ey = bu.y - y;
        const Fixed len = isqrt(ex * ex + ey * ey);
        if (h.raw() > 0 && len.raw() > 0) {
            const Fixed ux = ex / len, uy = ey / len;
            const Fixed mx = ux.raw() < 0 ? Fixed() - ux : ux, my = uy.raw() < 0 ? Fixed() - uy : uy;
            const Fixed edge = h / (mx > my ? mx : my);
            const Fixed stop = edge + bu.radius - kContactSlack;
            o.tx = x + ux * stop;
            o.ty = y + uy * stop;
            o.lone = true;
        }
    }
    const bool was_internal = in_step_;
    in_step_ = true;
    issue(builder, o, false);
    in_step_ = was_internal;
    worker_builds_.push_back(WorkerBuild{builder, x, y, proto, build_time, arrive, verb, mineral_cost, gas_cost});
    if (reporting()) {
        Command cmd;
        cmd.kind = CommandKind::WorkerBuild;
        cmd.proto = proto;
        cmd.x = x;
        cmd.y = y;
        cmd.mineral_cost = mineral_cost;
        cmd.gas_cost = gas_cost;
        cmd.build_time = build_time;
        cmd.arrive = arrive;
        cmd.verb = verb;
        report_command(builder, cmd);
    }
    return true;
}

void World::step_worker_builds() {
    if (builder_orphan_cancel_)
        for (Unit& w : units_)
            if (w.construct_target != kNoTarget && (w.construct_target >= units_.size() || !units_[w.construct_target].alive))
                w.construct_target = kNoTarget;
    for (size_t i = 0; i < worker_builds_.size();) {
        WorkerBuild& wb = worker_builds_[i];
        if (wb.builder >= units_.size() || !units_[wb.builder].alive) {
            worker_builds_.erase(worker_builds_.begin() + i);
            continue;
        }
        const Unit& b = units_[wb.builder];
        const Fixed dx = wb.x - b.x, dy = wb.y - b.y;
        Fixed threshold = wb.arrive;
        if (!wb.proto.requires_vespene && !wb.proto.footprint_offsets.empty()) {
            static const bool kArriveOld = std::getenv("OMC_BUILD_ARRIVE_OLD") != nullptr;
            static constexpr Fixed kFoundBase = Fixed::from_ratio_round(57, 100);
            static constexpr Fixed kFoundSlope = Fixed::from_ratio_round(73, 100);
            const Fixed h = site_half_extent(wb.proto);
            if (!kArriveOld && b.build_range_to_centre && !(b.orders.empty() && h.raw() > 0)) threshold = arrival_near(b);
            else if (kArriveOld && h.raw() > 0) threshold = Fixed::from_double(0.57) + h * Fixed::from_double(0.73);
            else if (h.raw() > 0) threshold = kFoundBase + h * kFoundSlope;
        }
        bool near_site = dx * dx + dy * dy <= threshold * threshold;
        if (wb.proto.requires_vespene && !gas_arrive_old_) {
            const Fixed h = site_half_extent(wb.proto);
            if (h.raw() > 0) {
                Fixed ax = (dx.raw() < 0 ? Fixed() - dx : dx) - h, ay = (dy.raw() < 0 ? Fixed() - dy : dy) - h;
                if (ax.raw() < 0) ax = Fixed();
                if (ay.raw() < 0) ay = Fixed();
                const Fixed reach = b.radius - kContactSlack + Fixed::from_ratio(1, 64);
                near_site = ax * ax + ay * ay <= reach * reach || (b.orders.empty() && near_site);
            }
        }
        if (!near_site) {
            if (builder_orphan_cancel_ && b.orders.empty() && b.speed.raw() > 0) {
                Player& rp = player(b.player);
                rp.minerals += wb.mineral_cost;
                rp.gas += wb.gas_cost;
                refuse(b.player, CmdError::CantBuildLocationBlocked);
                worker_builds_.erase(worker_builds_.begin() + i);
                continue;
            }
            ++i;
            continue;
        }
        if (!wb.proto.requires_vespene && site_blocked(wb.proto, wb.x, wb.y, wb.builder)) {
            Player& rp = player(units_[wb.builder].player);
            rp.minerals += wb.mineral_cost;
            rp.gas += wb.gas_cost;
            refuse(units_[wb.builder].player, CmdError::CantBuildLocationBlocked);
            Unit& idle = units_[wb.builder];
            idle.orders.clear();
            if (idle.is_worker) issue(wb.builder, Order{OrderType::Gather, Fixed(), Fixed(), kNoTarget}, false);
            worker_builds_.erase(worker_builds_.begin() + i);
            continue;
        }
        Unit u = wb.proto;
        u.x = wb.x;
        u.y = wb.y;
        u.speed = Fixed();
        u.power_managed = true;
        const uint32_t id = add_unit(u);
        Fixed start_hp = Fixed::from_raw(u.hp_max.raw() / 10);
        if (start_hp.raw() <= 0) start_hp = Fixed::from_int(1);
        Fixed bt = wb.build_time.raw() > 0 ? wb.build_time : Fixed::from_int(1);
        start_construction(id, bt, start_hp);
        evict_from_site(units_[id], wb.builder);
        if (wb.verb == BuildVerb::Warp) {
            units_[id].needs_builder = false;
            Unit& w = units_[wb.builder];
            w.construct_target = kNoTarget;
            w.orders.clear();
            if (w.speed.raw() > 0) {
                const Fixed out = site_half_extent(units_[id]) + Fixed::from_ratio(1, 4);
                Fixed bx = w.x - wb.x, by = w.y - wb.y;
                const Fixed bl = isqrt(bx * bx + by * by);
                Order back;
                back.type = OrderType::Move;
                if (bl.raw() > 0) {
                    back.tx = wb.x + bx * out / bl;
                    back.ty = wb.y + by * out / bl;
                } else {
                    back.tx = wb.x - out;
                    back.ty = wb.y;
                }
                issue(wb.builder, back, false, false);
            }
        } else if (wb.verb == BuildVerb::Morph) {
            units_[id].needs_builder = false;
            Unit& drone = units_[wb.builder];
            drone.construct_target = kNoTarget;
            drone.orders.clear();
            morph_founder_[id] = drone;
            drone.alive = false;
        } else {
            units_[id].needs_builder = true;
            units_[id].builder = wb.builder;
            units_[wb.builder].construct_target = id;
            units_[wb.builder].orders.clear();
        }
        worker_builds_.erase(worker_builds_.begin() + i);
    }
}

void World::train_exit_point(const Unit& pr, Fixed unit_radius, Fixed& ox, Fixed& oy) const {
    const Fixed h = site_half_extent(pr);
    Fixed dx, dy = Fixed() - Fixed::from_int(1);
    if (pr.has_rally) {
        const Fixed rx = pr.rally_x - pr.x, ry = pr.rally_y - pr.y;
        const Fixed len = isqrt(rx * rx + ry * ry);
        if (len.raw() > 0) {
            dx = rx / len;
            dy = ry / len;
        }
    }
    const Fixed ax = dx.raw() < 0 ? Fixed() - dx : dx, ay = dy.raw() < 0 ? Fixed() - dy : dy;
    const Fixed m = ax > ay ? ax : ay;
    Fixed d = m.raw() > 0 ? (h + unit_radius) / m : h + unit_radius;
    Fixed cut = h / Fixed::from_int(2) - Fixed::from_ratio(1, 2);
    if (cut.raw() < 0) cut = Fixed();
    const Fixed span = ax + ay;
    if (span.raw() > 0) {
        const Fixed cap = (h - cut) * Fixed::from_int(2) / span + unit_radius;
        if (cap < d) d = cap;
    }
    static const bool kExitRay = std::getenv("OMC_EXIT_RAY") != nullptr;
    if (!kExitRay) {
        const Fixed s = (h - cut) * Fixed::from_int(2);
        const Fixed rt2 = unit_radius * Fixed::from_ratio(5793, 4096);
        const Fixed f = h + unit_radius;
        const Fixed y0 = s + rt2 - f;
        if (y0.raw() > 0 && y0 < f) {
            const Fixed n = Fixed() - f, m = Fixed() - y0;
            const Fixed vx[8] = {f, f, y0, m, n, n, m, y0};
            const Fixed vy[8] = {m, y0, f, f, y0, m, n, n};
            Fixed best_x = dx * d, best_y = dy * d, best_cos = Fixed::from_int(-2);
            for (int e = 0; e < 8; ++e) {
                const int e2 = (e + 1) % 8;
                for (int k = 0; k < 8; ++k) {
                    const Fixed cx = vx[e] + (vx[e2] - vx[e]) * Fixed::from_int(k) / Fixed::from_int(8);
                    const Fixed cy = vy[e] + (vy[e2] - vy[e]) * Fixed::from_int(k) / Fixed::from_int(8);
                    const Fixed len = isqrt(cx * cx + cy * cy);
                    if (len.raw() <= 0) continue;
                    const Fixed c = (cx * dx + cy * dy) / len;
                    if (c > best_cos) {
                        best_cos = c;
                        best_x = cx;
                        best_y = cy;
                    }
                }
            }
            ox = pr.x + best_x;
            oy = pr.y + best_y;
            return;
        }
    }
    ox = pr.x + dx * d;
    oy = pr.y + dy * d;
}

bool World::body_overlaps_blocked(Fixed cx, Fixed cy, Fixed r) const {
    if (!nav_.configured() || !nav_.has_blocked()) return false;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    nav_.to_cell(cx - r, cy - r, x0, y0);
    nav_.to_cell(cx + r, cy + r, x1, y1);
    const Fixed half = nav_.cell_size() / Fixed::from_int(2);
    for (int gy = y0; gy <= y1; ++gy)
        for (int gx = x0; gx <= x1; ++gx) {
            if (!nav_.in_bounds(gx, gy)) return true;
            if (!nav_.is_blocked_cell(gx, gy)) continue;
            Fixed mx, my;
            nav_.cell_center(gx, gy, mx, my);
            const Fixed nx = cx < mx - half ? mx - half : (cx > mx + half ? mx + half : cx);
            const Fixed ny = cy < my - half ? my - half : (cy > my + half ? my + half : cy);
            const Fixed dx = nx - cx, dy = ny - cy;
            if (dx * dx + dy * dy < r * r) return true;
        }
    return false;
}

bool World::ground_nospawn_at(Fixed x, Fixed y) const {
    int cx = 0, cy = 0;
    nav_.to_cell(x, y, cx, cy);
    for (const Unit& s : units_) {
        if (!s.alive || s.flying || s.nospawn_offsets.empty()) continue;
        int ox = 0, oy = 0;
        nav_.to_cell(s.x, s.y, ox, oy);
        for (const std::pair<int16_t, int16_t>& o : s.nospawn_offsets)
            if (ox + o.first == cx && oy + o.second == cy) return true;
    }
    return false;
}

bool World::nearest_open_spot(Fixed& x, Fixed& y, Fixed r, bool avoid_nospawn) const {
    if (!nav_.configured() || !nav_.has_blocked()) return true;
    if (!body_overlaps_blocked(x, y, r) && !(avoid_nospawn && ground_nospawn_at(x, y))) return true;
    int ocx = 0, ocy = 0;
    nav_.to_cell(x, y, ocx, ocy);
    constexpr int kRing = 12;
    bool found = false;
    Fixed bx, by, bd;
    for (int ring = 0; ring <= kRing; ++ring) {
        for (int dy = -ring; dy <= ring; ++dy)
            for (int dx = -ring; dx <= ring; ++dx) {
                if (dx > -ring && dx < ring && dy > -ring && dy < ring) continue;
                const int cx = ocx + dx, cy = ocy + dy;
                if (!nav_.in_bounds(cx, cy) || nav_.is_blocked_cell(cx, cy)) continue;
                Fixed px, py;
                nav_.cell_center(cx, cy, px, py);
                if (body_overlaps_blocked(px, py, r)) continue;
                if (avoid_nospawn && ground_nospawn_at(px, py)) continue;
                const Fixed ex = px - x, ey = py - y, d = ex * ex + ey * ey;
                if (!found || d < bd) {
                    found = true;
                    bx = px;
                    by = py;
                    bd = d;
                }
            }
        if (found && ring > 0) {
            const Fixed reach = nav_.cell_size() * Fixed::from_int(ring - 1);
            if (bd <= reach * reach) break;
        }
    }
    if (!found) return false;
    x = bx;
    y = by;
    return true;
}

Fixed World::site_half_extent(const Unit& proto) const {
    if (proto.footprint_offsets.empty()) return proto.radius;
    int minx = 0, maxx = 0, miny = 0, maxy = 0;
    for (const std::pair<int16_t, int16_t>& o : proto.footprint_offsets) {
        if (o.first < minx) minx = o.first;
        if (o.first > maxx) maxx = o.first;
        if (o.second < miny) miny = o.second;
        if (o.second > maxy) maxy = o.second;
    }
    const int side = std::max(maxx - minx + 1, maxy - miny + 1);
    return Fixed::from_int(side) / Fixed::from_int(2);
}

bool World::site_blocked(const Unit& proto, Fixed x, Fixed y, uint32_t skip) const {
    if (placement_.configured()) {
        int cx = 0, cy = 0;
        placement_.to_cell(x, y, cx, cy);
        int minx = 0, maxx = 0, miny = 0, maxy = 0;
        for (const std::pair<int16_t, int16_t>& o : proto.footprint_offsets) {
            if (o.first < minx) minx = o.first;
            if (o.first > maxx) maxx = o.first;
            if (o.second < miny) miny = o.second;
            if (o.second > maxy) maxy = o.second;
        }
        const int fx = cx + minx, fy = cy + miny, fw = maxx - minx + 1, fh = maxy - miny + 1;
        if (!can_place_past_hidden(placement_, fx, fy, fw, fh, proto.requires_vespene)) return true;
        return !footprint_clear_of_blockers(*this, placement_, fx, fy, fw, fh, skip, proto.requires_vespene);
    }
    const Fixed h = site_half_extent(proto);
    for (const Unit& u : units_) {
        if (!u.alive || u.id == skip || u.flying || u.speed.raw() != 0) continue;
        if (proto.requires_vespene && u.is_gas && u.resource_left > 0) continue;
        const Fixed reach = h + site_half_extent(u);
        const Fixed dx = u.x > x ? u.x - x : x - u.x, dy = u.y > y ? u.y - y : y - u.y;
        if (dx < reach && dy < reach) return true;
    }
    return false;
}

bool World::site_reserved(const Unit& proto, Fixed x, Fixed y, int32_t pl, uint32_t skip_builder) const {
    const Fixed h = site_half_extent(proto);
    for (const WorkerBuild& wb : worker_builds_) {
        if (wb.builder == skip_builder || wb.builder >= units_.size() || units_[wb.builder].player != pl) continue;
        const Fixed reach = h + site_half_extent(wb.proto);
        const Fixed dx = wb.x > x ? wb.x - x : x - wb.x, dy = wb.y > y ? wb.y - y : y - wb.y;
        if (dx < reach && dy < reach) return true;
    }
    return false;
}

void World::evict_from_site(const Unit& structure, uint32_t builder) {
    static const double kR[6] = {0.375, 0.5, 0.5625, 0.875, 1.0, 1.375};
    static const double kD[6] = {4.07489, 4.07489, 4.1485, 4.9922, 4.4297, 5.26957};
    static const Fixed kRf[6] = {Fixed::parse("0.375"), Fixed::parse("0.5"), Fixed::parse("0.5625"),
                                 Fixed::parse("0.875"), Fixed::parse("1.0"), Fixed::parse("1.375")};
    static const Fixed kDf[6] = {Fixed::parse("4.07489"), Fixed::parse("4.07489"), Fixed::parse("4.1485"),
                                 Fixed::parse("4.9922"), Fixed::parse("4.4297"), Fixed::parse("5.26957")};
    static const Fixed kFootRise = Fixed::parse("1.405"), kFootRun = Fixed::parse("1.5");
    static const bool evict_double_old = std::getenv("OMC_EVICT_DOUBLE_OLD") != nullptr;
    const Fixed h = site_half_extent(structure);
    const double foot = (h.to_double() - 1.0) * (1.405 / 1.5);
    const Fixed footf = (h - Fixed::from_int(1)) * kFootRise / kFootRun;
    const std::size_t n = units_.size();
    for (std::size_t i = 0; i < n; ++i) {
        Unit& u = units_[i];
        if (!u.alive || u.id == structure.id || u.id == builder || u.flying || u.loaded) continue;
        if (u.speed.raw() == 0) continue;
        const Fixed dx = u.x - structure.x, dy = u.y - structure.y;
        const Fixed ax = dx.raw() < 0 ? Fixed() - dx : dx, ay = dy.raw() < 0 ? Fixed() - dy : dy;
        if (ax >= h || ay >= h) continue;
        Fixed D;
        if (evict_double_old) {
            const double r = u.radius.to_double();
            double d = kD[5];
            if (r <= kR[0]) d = kD[0];
            else
                for (int k = 0; k + 1 < 6; ++k)
                    if (r <= kR[k + 1]) {
                        d = kD[k] + (kD[k + 1] - kD[k]) * (r - kR[k]) / (kR[k + 1] - kR[k]);
                        break;
                    }
            D = Fixed::from_double(d + foot) + arrival_near(u);
        } else {
            const Fixed r = u.radius;
            Fixed d = kDf[5];
            if (r <= kRf[0]) d = kDf[0];
            else
                for (int k = 0; k + 1 < 6; ++k)
                    if (r <= kRf[k + 1]) {
                        d = kDf[k] + (kDf[k + 1] - kDf[k]) * (r - kRf[k]) / (kRf[k + 1] - kRf[k]);
                        break;
                    }
            D = d + footf + arrival_near(u);
        }
        const Fixed len = isqrt(dx * dx + dy * dy);
        Order mv;
        mv.type = OrderType::Move;
        static const bool kEvictStepped = std::getenv("OMC_EVICT_STEPPED_ARRIVAL") != nullptr;
        mv.exact_arrival = !kEvictStepped;
        mv.evict = true;
        if (len.raw() > 0) {
            mv.tx = structure.x + dx * D / len;
            mv.ty = structure.y + dy * D / len;
        } else {
            mv.tx = structure.x + D;
            mv.ty = structure.y;
        }
        u.orders.insert(u.orders.begin(), mv);
        u.path.clear();
        static const bool kEvictGuardOld = std::getenv("OMC_EVICT_GUARD_OLD") != nullptr;
        if (!kEvictGuardOld) {
            u.guarding = false;
            u.guard_set = false;
        }
    }
}

bool World::assign_builder(uint32_t worker, uint32_t building) {
    if (worker >= units_.size() || building >= units_.size()) return false;
    if (!units_[worker].alive) return false;
    Unit& b = units_[building];
    if (!b.constructing || !b.needs_builder) return false;
    if (b.builder < units_.size() && units_[b.builder].construct_target == building)
        units_[b.builder].construct_target = kNoTarget;
    Order o;
    o.type = OrderType::Move;
    o.tx = b.x;
    o.ty = b.y;
    issue(worker, o);
    b.builder = worker;
    units_[worker].construct_target = building;
    return true;
}

bool World::queue_train_at(uint32_t producer, const Unit& proto, int32_t mineral_cost,
                           int32_t gas_cost, Fixed build_time, Fixed x, Fixed y, int32_t count) {
    if (producer >= units_.size() || units_[producer].constructing) return false;
    if (units_[producer].land_early) {
        refuse(units_[producer].player, CmdError::TechRequirementsNotMet);
        return false;
    }
    if (!tech_requirements_met(units_[producer].player, proto.catalog_id)) return false;
    if (!unit_allowed(units_[producer].player, proto.catalog_id)) {
        refuse(units_[producer].player, CmdError::TechRequirementsNotMet);
        return false;
    }
    if (train_gate_ && !train_gate_(producer, proto.catalog_id, true)) return false;
    if (const int32_t depth = queue_depth(producer); depth > 0)
        if (queue_count(producer) >= depth) return false;
    int32_t pl = units_[producer].player;
    Player& pp = player(pl);
    const int32_t n = count > 1 ? count : 1;
    pp.minerals -= mineral_cost * n;
    pp.gas -= gas_cost * n;
    Unit u = proto;
    u.player = pl;
    Pending pd{producer, u, build_time, build_time};
    pd.has_pos = true;
    pd.px = x;
    pd.py = y;
    pd.count = n;
    pd.mineral_cost = mineral_cost * n;
    pd.gas_cost = gas_cost * n;
    pending_.push_back(std::move(pd));
    if (reporting()) {
        Command cmd;
        cmd.kind = CommandKind::TrainAt;
        cmd.proto = proto;
        cmd.mineral_cost = mineral_cost;
        cmd.gas_cost = gas_cost;
        cmd.build_time = build_time;
        cmd.x = x;
        cmd.y = y;
        cmd.count = count;
        report_command(producer, cmd);
    }
    return true;
}

void World::step_construction(Unit& u, Fixed dt) {
    if (u.needs_builder) {
        if (u.builder >= units_.size() || !units_[u.builder].alive ||
            units_[u.builder].construct_target != u.id) {
            u.builder = kNoTarget;
            return;
        }
        Unit& b = units_[u.builder];
        const Fixed dx = b.x - u.x, dy = b.y - u.y;
        const Fixed reach = u.radius + b.radius + Fixed::from_int(2);
        if (dx * dx + dy * dy > reach * reach) return;
        if (!b.orders.empty()) b.orders.clear();
        if (b.fidget_max.raw() <= 0 || u.requires_vespene) {
            const Fixed h = site_half_extent(u);
            Fixed ring = h - b.radius;
            if (ring.raw() < 0) ring = Fixed();
            Fixed sx = u.x, sy = u.y;
            if (h <= Fixed::from_int(1)) sx = u.x + ring;
            else if (h <= Fixed::from_ratio(3, 2)) sy = u.y - ring;
            else { sx = u.x + ring; sy = u.y - ring; }
            const Fixed gx = sx - b.x, gy = sy - b.y;
            const Fixed gd = isqrt(gx * gx + gy * gy);
            const Fixed stride = b.speed * dt;
            if (gd.raw() > 0 && stride.raw() > 0) {
                if (gd <= stride) { b.x = sx; b.y = sy; }
                else { b.x = b.x + gx * stride / gd; b.y = b.y + gy * stride / gd; }
            }
        }
    }

    if (u.build_time.raw() <= 0) {
        u.build_progress = Fixed::from_int(1);
        u.hp = u.hp_max;
        u.constructing = false;
        arm_spawner_on_completion(u);
        if (u.builder < units_.size() && units_[u.builder].construct_target == u.id)
            units_[u.builder].construct_target = kNoTarget;
        u.builder = kNoTarget;
        u.needs_builder = false;
        return;
    }
    Fixed dp = dt / u.build_time;
    if (exact_build_progress_) {
        u.build_elapsed = u.build_elapsed + dt;
        const Fixed p = u.build_elapsed >= u.build_time ? Fixed::from_int(1) : u.build_elapsed / u.build_time;
        dp = p - u.build_progress;
    }
    u.build_progress = u.build_progress + dp;
    const Fixed hp_step = (u.hp_max - u.build_hp0) * dp;
    u.hp = u.hp + hp_step;
    u.build_hp_acc = u.build_hp_acc + hp_step;
    if (u.build_sh_grows) {
        const Fixed sh_step = (u.shields_max - u.build_sh0) * dp;
        u.shields = u.shields + sh_step;
        u.build_sh_acc = u.build_sh_acc + sh_step;
        if (u.shields > u.shields_max) u.shields = u.shields_max;
    }
    if (u.build_progress >= Fixed::from_int(1)) {
        u.build_progress = Fixed::from_int(1);
        u.hp = u.hp + (u.hp_max - u.build_hp0 - u.build_hp_acc);
        if (u.hp > u.hp_max) u.hp = u.hp_max;
        if (u.build_sh_grows) {
            u.shields = u.shields + (u.shields_max - u.build_sh0 - u.build_sh_acc);
            if (u.shields > u.shields_max) u.shields = u.shields_max;
        }
        u.build_sh_grows = false;
        u.constructing = false;
        arm_spawner_on_completion(u);
        if (u.builder < units_.size() && units_[u.builder].construct_target == u.id) {
            units_[u.builder].construct_target = kNoTarget;
            Unit& w = units_[u.builder];
            if (w.alive && w.speed.raw() > 0 && w.orders.empty()) {
                const Fixed h = site_half_extent(u);
                const Fixed wx = w.x - u.x, wy = w.y - u.y;
                const Fixed ax = wx.raw() < 0 ? Fixed() - wx : wx, ay = wy.raw() < 0 ? Fixed() - wy : wy;
                if (ax < h && ay < h) {
                    const Fixed out = h + Fixed::from_ratio(1, 4) + arrival_near(w);
                    Order mv;
                    mv.type = OrderType::Move;
                    mv.tx = w.x;
                    mv.ty = w.y;
                    if (ax >= ay) mv.tx = u.x + (wx.raw() < 0 ? Fixed() - out : out);
                    else mv.ty = u.y + (wy.raw() < 0 ? Fixed() - out : out);
                    issue(u.builder, mv, false, false);
                }
            }
        }
        u.builder = kNoTarget;
        u.needs_builder = false;
    } else if (u.hp > u.hp_max) {
        u.hp = u.hp_max;
    }
}

void World::step_auras() {
    bool any = false;
    for (const uint32_t id : scan_ids_)
        if (const Unit& s = units_[id]; s.alive && s.aura_dmg_reduction.raw() > 0 && s.aura_radius.raw() > 0) { any = true; break; }
    if (!any) return;
    for (Unit& u : units_) u.aura_reduction = Fixed();
    for (const uint32_t sid : scan_ids_) {
        const Unit& s = units_[sid];
        if (!s.alive || s.aura_dmg_reduction.raw() <= 0 || s.aura_radius.raw() <= 0) continue;
        const Fixed r2 = sq(s.aura_radius);
        for (const uint32_t uid : scan_ids_) {
            Unit& u = units_[uid];
            if (!u.alive || !are_allied(u.player, s.player)) continue;
            const Fixed dx = u.x - s.x, dy = u.y - s.y;
            if (dx * dx + dy * dy > r2) continue;
            if (s.aura_dmg_reduction > u.aura_reduction) u.aura_reduction = s.aura_dmg_reduction;
        }
    }
}

void World::step_power() {
    bool any = false;
    for (const uint32_t id : scan_ids_)
        if (const Unit& u = units_[id]; u.alive && u.needs_power) { any = true; break; }
    if (!any) return;
    power_sources_.clear();
    for (const uint32_t id : scan_ids_)
        if (const Unit& s = units_[id]; s.alive && !s.constructing && s.power_radius.raw() > 0) power_sources_.push_back(s.id);
    for (const uint32_t id : scan_ids_) {
        Unit& u = units_[id];
        if (!u.alive || !u.needs_power) continue;
        bool on = false;
        for (const uint32_t sid : power_sources_) {
            const Unit& s = units_[sid];
            if (!are_allied(s.player, u.player)) continue;
            const Fixed dx = u.x - s.x, dy = u.y - s.y;
            if (dx * dx + dy * dy <= sq(s.power_radius)) { on = true; break; }
        }
        u.powered = on;
    }
}

void World::step_cloak_field() {
    bool any = false;
    for (const uint32_t id : scan_ids_)
        if (const Unit& s = units_[id]; s.alive && s.cloak_field_radius.raw() > 0) { any = true; break; }
    if (!any) return;
    for (Unit& u : units_) u.field_cloaked = false;
    for (const uint32_t sid : scan_ids_) {
        const Unit& s = units_[sid];
        if (!s.alive || s.cloak_field_radius.raw() <= 0) continue;
        const Fixed r2 = sq(s.cloak_field_radius);
        for (const uint32_t uid : scan_ids_) {
            Unit& u = units_[uid];
            if (!u.alive || !are_allied(u.player, s.player)) continue;
            if (u.id == s.id && !s.cloak_field_self) continue;
            const Fixed dx = u.x - s.x, dy = u.y - s.y;
            if (dx * dx + dy * dy <= r2) u.field_cloaked = true;
        }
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
            if (p.cooldown.raw() > 0) {
                p.cooldown = p.cooldown - dt;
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
            if (launch_log_.size() < 4096) launch_log_.push_back({pi, best, 0});
            p.cooldown = reload_after_shot(p, p.wpn_period, p.wpn_random_delay_min, p.wpn_random_delay_max);
        }
    }
}

void World::step_persistents(Fixed dt, size_t only) {
    ++persist_step_depth_;
    for (size_t i = (only == kAllPersistents ? 0 : only); i < persistents_.size();) {
        if (persist_step_depth_ == 1 && persistents_.capacity() < persistents_.size() + 16)
            persistents_.reserve(std::max(persistents_.size() + 16, persistents_.capacity() * 2));
        PersistentInstance& p = persistents_[i];
        if (p.count <= 0 && p.initial_deferred < 0) {
            if (!p.expire_done && (p.expire >= 0 || p.final_effect >= 0)) {
                p.expire_delay = p.expire_delay - dt;
                if (p.expire_delay.raw() > 0) {
                    if (only != kAllPersistents) break;
                    ++i;
                    continue;
                }
                p.expire_done = true;
                EffectContext ectx;
                ectx.frames[0] = p.frames[0];
                ectx.frames[1] = p.frames[1];
                ectx.source = p.source;
                ectx.target = p.target;
                ectx.missile = p.missile;
                ectx.cast_x = p.x;
                ectx.cast_y = p.y;
                ectx.has_cast_point = true;
                ectx.origin = p.owner;
                ectx.sx = ectx.tx = p.x;
                ectx.sy = ectx.ty = p.y;
                const EffectRef ex = p.expire, fi = p.final_effect;
                if (ex >= 0) execute_effect(ex, ectx);
                if (fi >= 0) execute_effect(fi, ectx);
            }
            if (presentation_log_ && persistents_[i].present_tag != 0) {
                const PersistentInstance& q = persistents_[i];
                const bool has_src = q.source < units_.size();
                log_presentation(q.present_tag, true, q.present_id, q.source, q.target, has_src ? units_[q.source].x : q.x,
                                 has_src ? units_[q.source].y : q.y, q.x, q.y, q.owner);
            }
            persistents_.erase(persistents_.begin() + i);
            if (only != kAllPersistents) break;
            continue;
        }
        p.timer = p.timer - dt;
        if (p.timer.raw() <= 0) {
            if (!p.period_seq.empty()) {
                const std::size_t nk = std::min(std::size_t(p.applied) + 1, p.period_seq.size() - 1);
                p.timer = p.timer + p.period_seq[nk];
            } else {
                p.timer = p.timer + p.period;
            }
            if (!p.periodic_seq.empty()) p.periodic = p.periodic_seq[std::min(std::size_t(p.applied), p.periodic_seq.size() - 1)];
            if (p.initial_deferred >= 0) {
                const EffectRef ini = p.initial_deferred;
                p.initial_deferred = kNoEffect;
                EffectContext ectx;
                ectx.frames[0] = p.frames[0];
                ectx.frames[1] = p.frames[1];
                ectx.source = p.source;
                ectx.target = p.target;
                ectx.missile = p.missile;
                ectx.cast_x = p.x;
                ectx.cast_y = p.y;
                ectx.has_cast_point = true;
                ectx.origin = p.owner;
                ectx.sx = ectx.tx = p.x;
                ectx.sy = ectx.ty = p.y;
                execute_effect(ini, ectx);
                if (only != kAllPersistents) break;
                continue;
            }
            if (p.missile != 0 && !missile_flying(p.missile)) {
                p.count = 0;
                p.expire_done = true;
                if (only != kAllPersistents) break;
                ++i;
                continue;
            }
            if (p.follow < units_.size()) {
                if (!units_[p.follow].alive) {
                    p.count = 0;
                    if (p.final_effect >= 0) {
                        EffectContext ectx;
                        ectx.frames[0] = p.frames[0];
                ectx.frames[1] = p.frames[1];
                ectx.source = p.source;
                ectx.target = p.target;
                ectx.missile = p.missile;
                ectx.cast_x = p.x;
                ectx.cast_y = p.y;
                ectx.has_cast_point = true;
                        ectx.origin = p.owner;
                        ectx.sx = ectx.tx = p.x;
                        ectx.sy = ectx.ty = p.y;
                        const EffectRef fi = p.final_effect;
                        execute_effect(fi, ectx);
                    }
                    if (only != kAllPersistents) break;
                    ++i;
                    continue;
                }
                p.x = units_[p.follow].x;
                p.y = units_[p.follow].y;
            }
            if (!p.pval_roots.empty()) {
                EffectContext vctx;
                vctx.source = p.source;
                vctx.target = p.target;
                vctx.missile = p.missile;
                vctx.origin = p.owner;
                vctx.sx = vctx.tx = p.x;
                vctx.sy = vctx.ty = p.y;
                static const bool kLockOnOld = std::getenv("OMC_LOCK_ON_OLD") != nullptr;
                if (!kLockOnOld && p.source < units_.size()) {
                    vctx.sx = units_[p.source].x;
                    vctx.sy = units_[p.source].y;
                }
                bool ok = true;
                for (const std::uint16_t r : p.pval_roots)
                    if (!validator_passes(p.pval, r, vctx)) { ok = false; break; }
                if (!ok) {
                    p.count = 0;
                    p.expire_done = true;
                    const EffectRef fi = p.final_effect;
                    if (fi >= 0) execute_effect(fi, vctx);
                    if (only != kAllPersistents) break;
                    ++i;
                    continue;
                }
            }
            Fixed cx = p.x, cy = p.y;
            if (!p.offsets.empty()) {
                const size_t k = size_t(p.applied) < p.offsets.size() ? size_t(p.applied)
                                                                      : p.offsets.size() - 1;
                const Fixed ox = p.offsets[k].first, oy = p.offsets[k].second;
                cx = p.x + ox * p.face_x - oy * p.face_y;
                cy = p.y + ox * p.face_y + oy * p.face_x;
            }
            const bool point_periodic = p.periodic >= 0 && p.radius.raw() <= 0;
            if (point_periodic) {
                EffectContext pctx;
                pctx.source = p.source;
                pctx.target = p.target;
                pctx.missile = p.missile;
                pctx.origin = p.owner;
                pctx.sx = pctx.tx = p.x;
                pctx.sy = pctx.ty = p.y;
                pctx.cast_x = p.x;
                pctx.cast_y = p.y;
                pctx.has_cast_point = true;
                pctx.marker = p.marker;
                if (!p.offsets.empty()) {
                    pctx.tx = pctx.cast_x = cx;
                    pctx.ty = pctx.cast_y = cy;
                    pctx.frames[0] = p.frames[0];
                    pctx.frames[1] = p.frames[1];
                }
                execute_effect(p.periodic, pctx);
            }
            for (size_t k_u = 0, n_u = scan_count(); k_u < n_u; ++k_u) {
                Unit& u = units_[scan_id(k_u)];
                if (point_periodic) break;
                if (!u.alive || out_of_area(u)) continue;
                if (p.affiliation != 0) {
                    std::uint8_t rel = 0;
                    if (u.player == p.owner) rel = 2;
                    else if (u.player < 0) rel = 16;
                    else if (are_allied(u.player, p.owner)) rel = 4;
                    else rel = 8;
                    if ((p.affiliation & rel) == 0) continue;
                    if (p.excludes_structure && (u.attributes & kAttrStructure)) continue;
                } else if (p.allies ? !are_allied(u.player, p.owner) : u.player == p.owner) {
                    continue;
                }
                const Fixed dx = u.x - cx, dy = u.y - cy;
                const Fixed reach = p.radius + u.radius;
                if (dx * dx + dy * dy > sq(reach)) continue;
                if (p.periodic >= 0) {
                    static const bool kPersistSourceOld = std::getenv("OMC_PERSIST_SOURCE_OLD") != nullptr;
                    EffectContext ctx;
                    ctx.source = kNoTarget;
                    ctx.target = u.id;
                    ctx.origin = p.owner;
                    if (!kPersistSourceOld) {
                        ctx.source = p.source;
                        ctx.frames[0] = p.frames[0];
                        ctx.frames[1] = p.frames[1];
                        ctx.sx = cx;
                        ctx.sy = cy;
                        ctx.tx = u.x;
                        ctx.ty = u.y;
                        ctx.cast_x = p.x;
                        ctx.cast_y = p.y;
                        ctx.has_cast_point = true;
                    }
                    execute_effect(p.periodic, ctx);
                } else if (p.amount.raw() > 0) {
                    Fixed dmg = p.amount;
                    note_shield_hit(u, u.hp + u.shields + Fixed::from_raw(1));
                    if (u.shields.raw() > 0) {
                        if (u.shields >= dmg) {
                            u.shields = u.shields - dmg;
                            dmg = Fixed();
                        } else {
                            dmg = dmg - u.shields;
                            u.shields = Fixed();
                        }
                    }
                    if (dmg.raw() > 0) u.hp = u.hp - dmg;
                    if (u.hp.raw() <= 0 && u.alive) {
                        u.alive = false;
                        static const bool kFlatSourceOld = std::getenv("OMC_PERSIST_SOURCE_OLD") != nullptr;
                        if (!kFlatSourceOld && p.source < units_.size() && p.source != u.id && units_[p.source].alive)
                            award_kill_xp(units_[p.source], u.kill_xp);
                    }
                }
                if (p.on_hit.timer.raw() > 0) add_behavior(u.id, p.on_hit);
            }
            p.count -= 1;
            p.applied += 1;
            if (p.count <= 0 && !p.expire_done && p.expire_delay.raw() <= 0 &&
                (p.expire >= 0 || p.final_effect >= 0)) {
                p.expire_done = true;
                EffectContext ectx;
                ectx.frames[0] = p.frames[0];
                ectx.frames[1] = p.frames[1];
                ectx.source = p.source;
                ectx.target = p.target;
                ectx.missile = p.missile;
                ectx.cast_x = p.x;
                ectx.cast_y = p.y;
                ectx.has_cast_point = true;
                ectx.origin = p.owner;
                ectx.sx = ectx.tx = p.x;
                ectx.sy = ectx.ty = p.y;
                const EffectRef ex = p.expire, fi = p.final_effect;
                if (ex >= 0) execute_effect(ex, ectx);
                if (fi >= 0) execute_effect(fi, ectx);
            }
        }
        if (only != kAllPersistents) break;
        ++i;
    }
    if (--persist_step_depth_ == 0 && !persist_overflow_.empty()) {
        std::vector<std::pair<PersistentInstance, bool>> late;
        late.swap(persist_overflow_);
        for (std::pair<PersistentInstance, bool>& e : late) {
            persistents_.push_back(std::move(e.first));
            if (e.second) step_persistents(Fixed(), persistents_.size() - 1);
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
    for (HealerInstance& h : healers_)
        if (h.caster == caster && h.target == target) {
            h.vital = vital;
            h.heal_rate = heal_rate;
            h.drain_factor = drain_factor;
            h.range = range;
            return true;
        }
    healers_.push_back(HealerInstance{caster, target, heal_rate, drain_factor, range, vital});
    return true;
}

bool World::stop_heal(std::uint32_t caster) {
    const std::size_t before = healers_.size();
    healers_.erase(std::remove_if(healers_.begin(), healers_.end(),
                                  [caster](const HealerInstance& h) { return h.caster == caster; }),
                   healers_.end());
    return healers_.size() != before;
}

bool World::is_healing(std::uint32_t caster) const {
    for (const HealerInstance& h : healers_)
        if (h.caster == caster) return true;
    return false;
}

void World::step_healers(Fixed dt) {
    for (size_t i = 0; i < healers_.size();) {
        HealerInstance& h = healers_[i];
        bool retire = h.caster >= units_.size() || h.target >= units_.size();
        if (!retire) {
            Unit& c = units_[h.caster];
            Unit& t = units_[h.target];
            const bool shields = h.vital == HealVital::Shields;
            if (!c.alive || !t.alive || (shields ? t.shields >= t.shields_max : t.hp >= t.hp_max))
                retire = true;
            else {
                const Fixed dx = t.x - c.x, dy = t.y - c.y;
                const Fixed reach = h.range + c.radius + t.radius;
                if (h.range.raw() > 0 && dx * dx + dy * dy > sq(reach)) {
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
            healers_.erase(healers_.begin() + i);
        else
            ++i;
    }
}

void World::step_production(Fixed dt) {
    prod_rank_.resize(pending_.size());
    prod_done_.assign(units_.size(), 0);
    for (size_t k = 0; k < pending_.size(); ++k) {
        const uint32_t pk = pending_[k].producer;
        prod_rank_[k] = pk < prod_done_.size() ? prod_done_[pk]++ : 0;
    }
    prod_done_.assign(units_.size(), 0);
    auto drop = [&](size_t at) {
        const uint32_t pk = pending_[at].producer;
        if (pk < prod_done_.size()) ++prod_done_[pk];
        pending_.erase(pending_.begin() + at);
        prod_rank_.erase(prod_rank_.begin() + at);
    };
    for (size_t i = 0; i < pending_.size();) {
        Pending& pd = pending_[i];
        if (pd.egg != kNoTarget && (pd.egg >= units_.size() || !units_[pd.egg].alive)) {
            drop(i);
            continue;
        }
        if (research_dies_with_host_ && pd.egg == kNoTarget &&
            (pd.producer >= units_.size() || !units_[pd.producer].alive)) {
            if (pd.producer < units_.size()) {
                Player& pl = player(units_[pd.producer].player);
                pl.minerals += pd.mineral_cost;
                pl.gas += pd.gas_cost;
            }
            drop(i);
            continue;
        }
        if (pd.producer < units_.size()) {
            const Unit& pr = units_[pd.producer];
            if (pr.needs_power && pr.power_managed && !pr.powered) { ++i; continue; }
            if (production_disabled(pr)) { ++i; continue; }
        }
        if (pd.producer < units_.size() && pd.egg == kNoTarget) {
            const int32_t slots = units_[pd.producer].train_slots;
            if (slots > 0) {
                const int ahead = prod_rank_[i] - (pd.producer < prod_done_.size() ? prod_done_[pd.producer] : 0);
                if (ahead >= slots) { ++i; continue; }
            }
        }
        Fixed adv = dt;
        if (pd.producer < units_.size() && units_[pd.producer].chrono_timer.raw() > 0)
            adv = adv * units_[pd.producer].chrono_mult;
        pd.timer = pd.timer - adv;
        if (pd.timer.raw() <= 0) {
            if (train_sink_) train_sink_->on_train_finish(tick_, pd.producer, pd.egg, pd.proto.catalog_id);
            if (pd.egg != kNoTarget && pd.egg < units_.size()) units_[pd.egg].alive = false;
            Unit u = pd.proto;
            bool rally = false;
            Fixed rx, ry;
            if (u.magazine_ammo && pd.producer < units_.size()) {
                const Unit& pr = units_[pd.producer];
                u.x = pr.x;
                u.y = pr.y;
                u.loaded = true;
                u.transport_id = pd.producer;
            } else if (pd.has_pos) {
                u.x = pd.px;
                u.y = pd.py;
                const uint32_t rally_owner = pd.rally_from != kNoTarget ? pd.rally_from : pd.producer;
                if (pd.egg != kNoTarget && rally_owner < units_.size() && units_[rally_owner].alive) {
                    const Unit& pr = units_[rally_owner];
                    if (pr.dual_rally) {
                        if (u.is_worker && pr.has_worker_rally) {
                            rally = true;
                            rx = pr.worker_rally_x;
                            ry = pr.worker_rally_y;
                        } else if (!u.is_worker && !u.rally_exempt && pr.has_rally) {
                            rally = true;
                            rx = pr.rally_x;
                            ry = pr.rally_y;
                        }
                    } else if (pr.has_rally) {
                        rally = true;
                        rx = pr.rally_x;
                        ry = pr.rally_y;
                    }
                }
            } else if (pd.producer < units_.size()) {
                const Unit& pr = units_[pd.producer];
                if (u.speed.raw() > 0) {
                    train_exit_point(pr, u.radius, u.x, u.y);
                    if (exit_open_spot_ && !u.flying) nearest_open_spot(u.x, u.y, u.radius, u.mover_avoids_nospawn);
                    Fixed fdx = Fixed(), fdy = Fixed() - Fixed::from_int(1);
                    if (pr.has_rally) {
                        const Fixed rx = pr.rally_x - pr.x, ry = pr.rally_y - pr.y;
                        if (rx.raw() != 0 || ry.raw() != 0) {
                            fdx = rx;
                            fdy = ry;
                        }
                    }
                    u.facing = fixed_atan2(fdy, fdx);
                    u.facing_random = false;
                } else {
                    u.x = pr.x + pr.radius + Fixed::from_int(1);
                    u.y = pr.y;
                }
                if (pr.dual_rally) {
                    if (u.is_worker && pr.has_worker_rally) {
                        rally = true;
                        rx = pr.worker_rally_x;
                        ry = pr.worker_rally_y;
                    } else if (!u.is_worker && !u.rally_exempt && pr.has_rally) {
                        rally = true;
                        rx = pr.rally_x;
                        ry = pr.rally_y;
                    }
                } else if (pr.has_rally) {
                    rally = true;
                    rx = pr.rally_x;
                    ry = pr.rally_y;
                }
            }
            uint32_t nid = add_unit(u);
            if (rally) {
                uint32_t node = kNoTarget;
                if (units_[nid].is_worker) {
                    Fixed best;
                    for (const Unit& o : units_) {
                        if (o.resource_left <= 0) continue;
                        const Fixed dx = o.x - rx, dy = o.y - ry, d = dx * dx + dy * dy;
                        const Fixed near = o.radius + Fixed::from_int(2);
                        if (d <= near * near && (node == kNoTarget || d < best)) {
                            node = o.id;
                            best = d;
                        }
                    }
                }
                if (node != kNoTarget) {
                    units_[nid].gather_target = node;
                    units_[nid].home_depot = pd.rally_from != kNoTarget ? pd.rally_from : pd.producer;
                    issue(nid, Order{OrderType::Gather, Fixed(), Fixed(), kNoTarget}, false);
                } else {
                    Order o;
                    o.type = OrderType::Move;
                    o.tx = rx;
                    o.ty = ry;
                    issue(nid, o, false);
                }
            }
            for (int32_t k = 1; k < pd.count; ++k) {
                static const int DXk[8] = {1, 1, 0, -1, -1, -1, 0, 1};
                static const int DYk[8] = {0, 1, 1, 1, 0, -1, -1, -1};
                Unit extra = pd.proto;
                extra.player = units_[nid].player;
                extra.x = units_[nid].x + Fixed::from_int(DXk[k & 7]);
                extra.y = units_[nid].y + Fixed::from_int(DYk[k & 7]);
                if (exit_open_spot_ && !extra.flying)
                    nearest_open_spot(extra.x, extra.y, extra.radius, extra.mover_avoids_nospawn);
                const uint32_t enid = add_unit(extra);
                if (rally) issue(enid, Order{OrderType::Move, rx, ry, kNoTarget}, false);
            }
            drop(i);
        } else {
            ++i;
        }
    }
}

std::uint32_t World::free_patch_near(const Unit& u, const Unit& m) const {
    const Fixed rr = u.acquire_radius;
    std::uint32_t best = kNoTarget;
    Fixed best_d2;
    for (const Unit& o : units_) {
        if (!o.alive || o.resource_left <= 0 || o.id == m.id || o.is_gas != m.is_gas) continue;
        const Fixed dx = o.x - m.x, dy = o.y - m.y;
        if (dx * dx + dy * dy > rr * rr) continue;
        int assigned = 0;
        bool busy = false;
        for (const Unit& w : units_) {
            if (!w.alive || w.id == u.id || w.saturation_exempt || w.gather_target != o.id) continue;
            if (w.orders.empty() || w.orders.front().type != OrderType::Gather) continue;
            ++assigned;
            if (w.mine_cd.raw() > 0) { busy = true; break; }
            if (w.carrying <= 0) {
                const Fixed reach = w.radius + o.radius + Fixed::from_int(1);
                const Fixed wx = w.x - o.x, wy = w.y - o.y;
                if (wx * wx + wy * wy <= reach * reach) { busy = true; break; }
            }
        }
        if (busy) continue;
        if (o.miners_max > 0 && assigned >= o.miners_max + 1) continue;
        const Fixed ux = o.x - u.x, uy = o.y - u.y, d2 = ux * ux + uy * uy;
        if (best == kNoTarget || d2 < best_d2) { best = o.id; best_d2 = d2; }
    }
    return best;
}

void World::step_gather(Unit& u, Fixed dt) {
    if (u.mine_cd.raw() > 0) {
        u.mine_cd = u.mine_cd - dt;
        if (u.mine_cd.raw() <= 0) {
            u.mine_cd = Fixed();
            u.in_gas_structure = false;
            if (u.gather_target < units_.size()) {
                Unit& m = units_[u.gather_target];
                int32_t amt = (u.carry_override && u.carry_amount > 0)
                                  ? u.carry_amount
                                  : (m.yield_amount > 0 ? m.yield_amount
                                                        : (u.carry_amount > 0 ? u.carry_amount : 5));
                if (m.resource_left < amt) amt = m.resource_left;
                u.carrying = amt;
                u.carry_source = u.gather_target;
                if (!u.carry_override && m.return_delay.raw() > 0) u.return_delay = m.return_delay;
                m.resource_left -= amt;
                if (m.resource_left <= 0 && resource_empty_log_.size() < 256)
                    resource_empty_log_.push_back(
                        ResourceEmptyEvent{u.player, m.id, m.x, m.y, m.is_gas});
                if (m.resource_left <= 0 && !m.is_gas) m.alive = false;
            }
        }
        return;
    }

    if (u.return_cd.raw() > 0) {
        u.return_cd = u.return_cd - dt;
        return;
    }

    const bool ordered_gas = gas_harvest_ordered_ && u.gathers_gas;
    if (ordered_gas && u.carrying <= 0 && u.gather_target != kNoTarget &&
        (u.gather_target >= units_.size() || !gas_node_harvestable(units_[u.gather_target], u.player))) {
        u.gather_target = kNoTarget;
        u.in_gas_structure = false;
        if (!u.orders.empty() && u.orders.front().type == OrderType::Gather) u.orders.erase(u.orders.begin());
        return;
    }
    if ((!ordered_gas || u.gather_target == kNoTarget) &&
        (u.gather_target == kNoTarget || u.gather_target >= units_.size() ||
         units_[u.gather_target].resource_left <= 0)) {
        static const bool kGatherIdleOld = std::getenv("OMC_GATHER_IDLE_OLD") != nullptr;
        const bool near_old = !kGatherIdleOld && u.acquire_radius.raw() > 0 && u.gather_target < units_.size();
        const Fixed ref_x = near_old ? units_[u.gather_target].x : Fixed();
        const Fixed ref_y = near_old ? units_[u.gather_target].y : Fixed();
        const Fixed rr = u.acquire_radius;
        uint32_t best = kNoTarget;
        Fixed bd;
        for (const Unit& o : units_) {
            if (o.resource_left <= 0) continue;
            if (o.is_gas != u.gathers_gas) continue;
            if (ordered_gas && !gas_node_harvestable(o, u.player)) continue;
            if (near_old) {
                const Fixed rx = o.x - ref_x, ry = o.y - ref_y;
                if (rx * rx + ry * ry > rr * rr) continue;
            }
            Fixed d = dist2(u, o);
            if (best == kNoTarget || d < bd) {
                best = o.id;
                bd = d;
            }
        }
        if (best != kNoTarget || !near_old) u.gather_target = best;
        if (best == kNoTarget && u.carrying <= 0 && !kGatherIdleOld) {
            u.in_gas_structure = false;
            u.gather_target = kNoTarget;
            if (!u.orders.empty() && u.orders.front().type == OrderType::Gather) u.orders.erase(u.orders.begin());
            return;
        }
    }

    if (u.carrying > 0) {
        {
            if (dropoffs_tick_ != tick_ || dropoffs_n_ != units_.size()) {
                dropoffs_.clear();
                for (const Unit& d : units_)
                    if ((d.drop_off_ground || d.drop_off_air) && !d.catalog_id.empty()) dropoffs_.push_back(d.id);
                dropoffs_tick_ = tick_;
                dropoffs_n_ = units_.size();
            }
            std::uint32_t best = kNoTarget;
            Fixed bd;
            for (const std::uint32_t di : dropoffs_) {
                const Unit& d = units_[di];
                if (!d.alive || d.player != u.player || d.id == u.id || d.catalog_id.empty() || d.constructing ||
                    d.speed.raw() != 0 || d.resource_left > 0 || d.is_worker)
                    continue;
                if (!(d.flying ? d.drop_off_air : d.drop_off_ground)) continue;
                if (d.land_early) continue;
                const Fixed ddx = d.x - u.x, ddy = d.y - u.y;
                const Fixed dd = ddx * ddx + ddy * ddy;
                if (best == kNoTarget || dd < bd) { best = d.id; bd = dd; }
            }
            if (best != kNoTarget) u.home_depot = best;
            else if (cargo_idle_without_dropoff_ &&
                     (u.home_depot >= units_.size() || !units_[u.home_depot].alive || units_[u.home_depot].player != u.player ||
                      units_[u.home_depot].constructing ||
                      !(units_[u.home_depot].flying ? units_[u.home_depot].drop_off_air : units_[u.home_depot].drop_off_ground))) {
                if (!u.orders.empty() && u.orders.front().type == OrderType::Gather) u.orders.erase(u.orders.begin());
                u.path.clear();
                return;
            }
        }
        if (u.home_depot >= units_.size() || !units_[u.home_depot].alive) return;
        Unit& d = units_[u.home_depot];
        if (!(d.flying ? d.drop_off_air : d.drop_off_ground) || d.land_early) return;
        Fixed reach = u.radius + d.radius + Fixed::from_ratio(1, 4);
        bool at_dropoff = dist2(u, d) <= reach * reach;
        if (!at_dropoff && return_dock_footprint_ && !d.footprint_offsets.empty() && nav_.configured()) {
            int ocx, ocy;
            nav_.to_cell(d.x, d.y, ocx, ocy);
            const Fixed half = Fixed::from_raw(nav_.cell_size().raw() / 2);
            const Fixed touch = u.radius + Fixed::from_ratio(1, 8);
            for (const auto& [ox, oy] : d.footprint_offsets) {
                Fixed cx, cy;
                nav_.cell_center(ocx + int(ox), ocy + int(oy), cx, cy);
                Fixed ex = u.x > cx ? u.x - cx : cx - u.x;
                Fixed ey = u.y > cy ? u.y - cy : cy - u.y;
                ex = ex > half ? ex - half : Fixed();
                ey = ey > half ? ey - half : Fixed();
                if (ex * ex + ey * ey <= touch * touch) { at_dropoff = true; break; }
            }
        }
        if (at_dropoff) {
            if (u.gathers_gas) player(u.player).gas += u.carrying;
            else player(u.player).minerals += u.carrying;
            u.carrying = 0;
            last_progress_tick_ = tick_;
            u.return_cd = u.return_delay;
        } else {
            const Fixed left = isqrt(dist2(u, d)) - reach;
            move_unit_toward(u, d.x, d.y, move_step(u, dt, harvest_brake(true) && left.raw() > 0 ? left : Fixed::from_raw(-1)));
        }
    } else if (u.gather_target < units_.size()) {
        Unit& m = units_[u.gather_target];
        Fixed reach = u.radius + m.radius + Fixed::from_ratio(1, 4);
        bool docked = dist2(u, m) <= reach * reach;
        bool gas_fp = false;
        Fixed fp_gap = Fixed::from_raw(-1);
        if (gas_worker_inside_ && m.is_gas && !m.footprint_offsets.empty()) {
            gas_fp = true;
            const bool grid = nav_.configured();
            int ocx = m.x.floor(), ocy = m.y.floor();
            if (grid) nav_.to_cell(m.x, m.y, ocx, ocy);
            const Fixed half = grid ? Fixed::from_raw(nav_.cell_size().raw() / 2) : Fixed::from_ratio(1, 2);
            Fixed best2;
            bool any = false;
            for (const auto& [ox, oy] : m.footprint_offsets) {
                Fixed cx = Fixed::from_int(ocx + int(ox)) + half, cy = Fixed::from_int(ocy + int(oy)) + half;
                if (grid) nav_.cell_center(ocx + int(ox), ocy + int(oy), cx, cy);
                Fixed ex = u.x > cx ? u.x - cx : cx - u.x;
                Fixed ey = u.y > cy ? u.y - cy : cy - u.y;
                ex = ex > half ? ex - half : Fixed();
                ey = ey > half ? ey - half : Fixed();
                const Fixed e2 = ex * ex + ey * ey;
                if (!any || e2 < best2) { best2 = e2; any = true; }
            }
            docked = any && best2 <= u.radius * u.radius;
            if (any) fp_gap = isqrt(best2) - u.radius;
        }
        if (!gas_fp && gather_dock_footprint_ && !m.footprint_offsets.empty() && nav_.configured()) {
            int ocx, ocy;
            nav_.to_cell(m.x, m.y, ocx, ocy);
            const Fixed half = Fixed::from_raw(nav_.cell_size().raw() / 2);
            const Fixed touch = u.radius + Fixed::from_ratio(1, 8);
            docked = false;
            for (const auto& [ox, oy] : m.footprint_offsets) {
                Fixed cx, cy;
                nav_.cell_center(ocx + int(ox), ocy + int(oy), cx, cy);
                Fixed ex = u.x > cx ? u.x - cx : cx - u.x;
                Fixed ey = u.y > cy ? u.y - cy : cy - u.y;
                ex = ex > half ? ex - half : Fixed();
                ey = ey > half ? ey - half : Fixed();
                if (ex * ex + ey * ey <= touch * touch) { docked = true; break; }
            }
        }
        if (docked) {
            if (gas_harvest_ordered_ && m.is_gas && m.constructing) return;
            if (gas_worker_inside_ && m.is_gas && m.miners_max <= 0 && !u.saturation_exempt) {
                for (const Unit& w : units_)
                    if (w.alive && w.id != u.id && w.in_gas_structure && w.gather_target == u.gather_target)
                        return;
            }
            if (m.miners_max > 0 && !u.saturation_exempt) {
                int active = 0;
                for (const Unit& w : units_)
                    if (w.alive && w.id != u.id && !w.saturation_exempt &&
                        w.gather_target == u.gather_target && w.mine_cd.raw() > 0 &&
                        (!gather_bounce_ || (!w.orders.empty() && w.orders.front().type == OrderType::Gather)))
                        ++active;
                if (active >= 1) {
                    auto assigned_to = [&](const Unit& o) {
                        int n = 0;
                        for (const Unit& w : units_)
                            if (w.alive && w.id != u.id && !w.saturation_exempt && w.gather_target == o.id &&
                                !w.orders.empty() && w.orders.front().type == OrderType::Gather)
                                ++n;
                        return n;
                    };
                    auto assign_cap = [](const Unit& o) { return o.is_gas ? o.miners_max : o.miners_max + 1; };
                    if (gather_bounce_ && u.acquire_radius.raw() > 0 && !m.is_gas) {
                        const std::uint32_t free_node = free_patch_near(u, m);
                        if (free_node != kNoTarget) {
                            u.gather_target = free_node;
                            return;
                        }
                    }
                    if (gather_even_ && u.acquire_radius.raw() > 0 && !m.is_gas) {
                        std::uint32_t best = kNoTarget;
                        auto approaching = [&](const Unit& o) {
                            int n = 0;
                            for (const Unit& w : units_)
                                if (w.alive && w.id != u.id && !w.saturation_exempt && w.gather_target == o.id && w.carrying <= 0 &&
                                    !w.orders.empty() && w.orders.front().type == OrderType::Gather)
                                    ++n;
                            return n;
                        };
                        int best_n = approaching(m) - 1;
                        Fixed best_d2;
                        const Fixed rr = u.acquire_radius;
                        for (const Unit& o : units_) {
                            if (!o.alive || o.resource_left <= 0 || o.id == u.gather_target || o.is_gas) continue;
                            const Fixed dx = o.x - m.x, dy = o.y - m.y;
                            const Fixed d2 = dx * dx + dy * dy;
                            if (d2 > rr * rr) continue;
                            const int n = approaching(o);
                            if (n < best_n || (n == best_n && best != kNoTarget && d2 < best_d2)) {
                                best = o.id;
                                best_n = n;
                                best_d2 = d2;
                            }
                        }
                        if (best != kNoTarget) {
                            u.gather_target = best;
                            return;
                        }
                    } else if (u.acquire_radius.raw() > 0) {
                        std::uint32_t best = kNoTarget;
                        Fixed best_d2;
                        const Fixed rr = u.acquire_radius;
                        const bool under_max_here = assigned_to(m) < assign_cap(m);
                        for (int pass = 0; pass < 2 && best == kNoTarget; ++pass) {
                          if (pass == 1 && under_max_here) break;
                          for (const Unit& o : units_) {
                            if (!o.alive || o.resource_left <= 0 || o.id == u.gather_target) continue;
                            if (o.is_gas != m.is_gas) continue;
                            if (gas_harvest_ordered_ && o.is_gas) continue;
                            const Fixed dx = o.x - m.x, dy = o.y - m.y;
                            const Fixed d2 = dx * dx + dy * dy;
                            if (d2 > rr * rr) continue;
                            if (o.miners_max > 0) {
                                const int assigned = assigned_to(o);
                                if (assigned >= (pass == 0 ? o.miners_max : assign_cap(o))) continue;
                            }
                            if (best == kNoTarget || d2 < best_d2) { best = o.id; best_d2 = d2; }
                          }
                        }
                        if (best != kNoTarget) {
                            u.gather_target = best;
                            return;
                        }
                    }
                    return;
                }
            }
            u.mine_cd = m.harvest_time.raw() > 0
                            ? m.harvest_time
                            : (u.mine_time.raw() > 0 ? u.mine_time
                                                     : Fixed::parse(m.is_gas ? "1.981" : "2.786"));
            if (u.mine_time_mult.raw() > 0) u.mine_cd = u.mine_cd * u.mine_time_mult;
            if (gas_worker_inside_ && m.is_gas && u.mine_cd.raw() > 0) u.in_gas_structure = true;
        } else {
            const Fixed bx = u.x, by = u.y;
            const Fixed left = gas_fp ? fp_gap : isqrt(dist2(u, m)) - reach;
            Fixed step = move_step(u, dt, harvest_brake(false) && left.raw() > 0 ? left : Fixed::from_raw(-1));
            if (gas_fp) {
                const Fixed cap = (fp_gap.raw() > 0 ? fp_gap : Fixed()) + Fixed::from_ratio(1, 64);
                if (step > cap) step = cap;
            }
            move_unit_toward(u, m.x, m.y, step);
            if (u.x == bx && u.y == by) {
                if (++u.gather_stall_ticks >= kTicksPerSecond && u.acquire_radius.raw() > 0) {
                    u.gather_stall_ticks = 0;
                    uint32_t best = kNoTarget;
                    Fixed best_d2;
                    const Fixed rr = u.acquire_radius;
                    for (const Unit& o : units_) {
                        if (!o.alive || o.resource_left <= 0 || o.id == u.gather_target || o.is_gas != m.is_gas) continue;
                        if (gas_harvest_ordered_ && o.is_gas) continue;
                        const Fixed dx = o.x - u.x, dy = o.y - u.y, d2 = dx * dx + dy * dy;
                        if (d2 > rr * rr) continue;
                        if (best == kNoTarget || d2 < best_d2) { best = o.id; best_d2 = d2; }
                    }
                    if (best != kNoTarget) u.gather_target = best;
                }
            } else {
                u.gather_stall_ticks = 0;
            }
        }
    }
}

void World::step_interceptors(Fixed dt) {
    if (carriers_.empty()) return;
    const std::size_t carrier_n = carriers_.size();
    for (std::size_t ci = 0; ci < carrier_n; ++ci) {
        Carrier& c = carriers_[ci];
        if (c.carrier >= units_.size()) continue;
        if (!units_[c.carrier].alive) {
            for (uint32_t id : c.wing)
                if (id < units_.size()) units_[id].alive = false;
            continue;
        }
        if (c.queue_size > 0) {
            step_hangar(c, dt);
        } else if (c.count < c.count_max && c.build_time.raw() > 0) {
            c.build_timer = c.build_timer - dt;
            if (c.build_timer.raw() <= 0) {
                ++c.count;
                c.build_timer = c.build_time;
            }
        }
        if (!c.ext_angles.empty()) {
            step_escorts(c);
            continue;
        }
        const Unit host = units_[c.carrier];

        uint32_t target = kNoTarget;
        if (!host.orders.empty() && host.orders.front().type == OrderType::Attack) {
            const uint32_t tgt = host.orders.front().target;
            if (tgt < units_.size() && units_[tgt].alive) {
                const Fixed dx = units_[tgt].x - host.x, dy = units_[tgt].y - host.y;
                if (c.leash.raw() <= 0 || dx * dx + dy * dy <= sq(c.leash)) target = tgt;
            }
        }

        static const bool kLaunchOld = std::getenv("OMC_CARRIER_LAUNCH_OLD") != nullptr;
        if (!kLaunchOld && !c.launch_periods.empty()) {
            step_staggered_launch(c, host, target, dt);
            continue;
        }
        if (target != kNoTarget) {
            while (int32_t(c.wing.size()) < c.count && c.proto_idx >= 0 &&
                   c.proto_idx < int32_t(spawn_protos_.size())) {
                Unit ic = spawn_protos_[c.proto_idx];
                ic.player = host.player;
                ic.x = host.x;
                ic.y = host.y;
                ic.loaded = true;
                ic.alive = true;
                ic.orders.clear();
                ic.target = kNoTarget;
                c.wing.push_back(add_unit(ic));
            }
            for (uint32_t id : c.wing) {
                if (id >= units_.size()) continue;
                Unit& ic = units_[id];
                if (!ic.alive) continue;
                if (ic.loaded) {
                    ic.loaded = false;
                    ic.x = host.x;
                    ic.y = host.y;
                    grid_touch(ic);
                }
                ic.orders.clear();
                ic.orders.push_back(Order{OrderType::Attack, Fixed(), Fixed(), target});
                ic.ever_ordered = true;
            }
        } else {
            for (uint32_t id : c.wing) {
                if (id >= units_.size()) continue;
                Unit& ic = units_[id];
                if (!ic.alive) continue;
                ic.loaded = true;
                ic.orders.clear();
                ic.target = kNoTarget;
            }
        }
    }
}

void World::step_staggered_launch(Carrier& c, const Unit& host, uint32_t target, Fixed dt) {
    while (int32_t(c.wing.size()) < c.count && c.proto_idx >= 0 && c.proto_idx < int32_t(spawn_protos_.size())) {
        Unit ic = spawn_protos_[c.proto_idx];
        ic.player = host.player;
        ic.x = host.x;
        ic.y = host.y;
        ic.loaded = true;
        ic.alive = true;
        ic.orders.clear();
        ic.target = kNoTarget;
        c.wing.push_back(add_unit(ic));
    }
    if (target == kNoTarget) {
        for (uint32_t id : c.wing) {
            if (id >= units_.size()) continue;
            Unit& ic = units_[id];
            if (!ic.alive) continue;
            ic.loaded = true;
            ic.orders.clear();
            ic.target = kNoTarget;
        }
        c.launch_idx = 0;
        c.launch_timer = Fixed();
        return;
    }
    uint32_t next = kNoTarget;
    for (uint32_t id : c.wing)
        if (id < units_.size() && units_[id].alive && units_[id].loaded) { next = id; break; }
    for (uint32_t id : c.wing) {
        if (id >= units_.size()) continue;
        Unit& ic = units_[id];
        if (!ic.alive || ic.loaded) continue;
        if (ic.orders.empty() || ic.orders.front().type != OrderType::Attack || ic.orders.front().target != target) {
            ic.orders.clear();
            ic.orders.push_back(Order{OrderType::Attack, Fixed(), Fixed(), target});
            ic.ever_ordered = true;
        }
    }
    if (next == kNoTarget) {
        c.launch_idx = 0;
        c.launch_timer = Fixed();
        return;
    }
    const std::vector<Fixed>& periods =
        !c.launch_up.empty() && !c.launch_periods_up.empty() && has_upgrade(host.player, c.launch_up)
            ? c.launch_periods_up : c.launch_periods;
    if (c.launch_timer.raw() <= 0) {
        const std::size_t i = std::size_t(c.launch_idx) < periods.size() ? std::size_t(c.launch_idx) : periods.size() - 1;
        c.launch_timer = periods[i];
    }
    c.launch_timer = c.launch_timer - dt;
    if (c.launch_timer.raw() > 0) return;
    c.launch_timer = Fixed();
    Unit& ic = units_[next];
    ic.loaded = false;
    ic.x = host.x;
    ic.y = host.y;
    grid_touch(ic);
    ic.orders.clear();
    ic.orders.push_back(Order{OrderType::Attack, Fixed(), Fixed(), target});
    ic.ever_ordered = true;
    ++c.launch_idx;
    if (c.launch_count > 0 && c.launch_idx >= c.launch_count) c.launch_idx = 0;
}

void World::step_escorts(Carrier& c) {
    for (std::size_t i = 0; i < c.wing.size();) {
        const uint32_t id = c.wing[i];
        if (id < units_.size() && units_[id].alive) {
            ++i;
            continue;
        }
        c.wing.erase(c.wing.begin() + std::ptrdiff_t(i));
        if (c.count > 0) --c.count;
    }
    const Unit host = units_[c.carrier];
    while (int32_t(c.wing.size()) < c.count && c.proto_idx >= 0 && c.proto_idx < int32_t(spawn_protos_.size())) {
        Unit ic = spawn_protos_[c.proto_idx];
        ic.player = host.player;
        ic.x = host.x;
        ic.y = host.y;
        ic.facing = host.facing;
        ic.loaded = false;
        ic.alive = true;
        ic.orders.clear();
        ic.target = kNoTarget;
        c.wing.push_back(add_unit(ic));
    }
    uint32_t target = kNoTarget;
    uint32_t tgt = host.target;
    if (!host.orders.empty() && host.orders.front().type == OrderType::Attack && host.orders.front().target != kNoTarget)
        tgt = host.orders.front().target;
    if (tgt < units_.size() && units_[tgt].alive && !are_allied(units_[tgt].player, host.player)) {
        const Fixed dx = units_[tgt].x - host.x, dy = units_[tgt].y - host.y;
        if (c.leash.raw() <= 0 || dx * dx + dy * dy <= sq(c.leash)) target = tgt;
    }
    for (std::size_t k = 0; k < c.wing.size(); ++k) {
        Unit& ic = units_[c.wing[k]];
        Fixed cs, sn;
        fixed_sincos(host.facing + c.ext_angles[k % c.ext_angles.size()], cs, sn);
        const Fixed hover = host.radius + ic.radius;
        carry_missile_to(c.wing[k], host.x + hover * cs, host.y + hover * sn);
        if (target != kNoTarget) {
            if (ic.orders.empty() || ic.orders.front().target != target) {
                ic.orders.clear();
                ic.orders.push_back(Order{OrderType::Attack, Fixed(), Fixed(), target});
                ic.ever_ordered = true;
            }
        } else {
            ic.facing = host.facing;
            ic.orders.clear();
            ic.target = kNoTarget;
        }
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
    if (nova_launch_reg_.empty() || caster >= units_.size() || !units_[caster].alive) return false;
    auto it = nova_launch_reg_.find(units_[caster].catalog_id);
    if (it == nova_launch_reg_.end()) return false;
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
    novas_.push_back(n);
    if (a.cooldown.raw() > 0) arm_ability_cooldown(caster, kNovaCooldownSlot, a.cooldown);
    return true;
}

std::vector<World::NovaBody> World::nova_bodies() const {
    std::vector<NovaBody> out;
    for (const Nova& n : novas_) {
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
    if (novas_.empty()) return;
    for (Nova& n : novas_) {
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

void World::begin_research(int32_t player, const std::string& id, Fixed delay, uint32_t producer, int32_t minerals,
                           int32_t gas) {
    if (has_upgrade(player, id)) return;
    for (const PendingResearch& p : research_pending_)
        if (p.player == player && p.id == id) return;
    research_pending_.push_back(PendingResearch{player, id, delay, delay, producer, minerals, gas});
    if (reporting()) {
        Command cmd;
        cmd.kind = CommandKind::Research;
        cmd.player = player;
        cmd.research_id = id;
        cmd.build_time = delay;
        cmd.producer = producer;
        cmd.mineral_cost = minerals;
        cmd.gas_cost = gas;
        report_command(kNoTarget, cmd);
    }
}

void World::grant_upgrade(int32_t player, const std::string& id) {
    if (!has_upgrade(player, id)) researched_[player].push_back(id);
}

const std::vector<std::string>& World::researched(int32_t player) const {
    static const std::vector<std::string> kNone;
    auto it = researched_.find(player);
    return it == researched_.end() ? kNone : it->second;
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

bool World::has_upgrade(int32_t player, const std::string& id) const {
    const std::vector<std::string>& v = researched(player);
    return std::find(v.begin(), v.end(), id) != v.end();
}

bool World::research_pending(int32_t player, const std::string& id) const {
    for (const PendingResearch& p : research_pending_)
        if (p.player == player && p.id == id) return true;
    return false;
}

std::vector<std::pair<int32_t, std::string>> World::take_completed_research() {
    std::vector<std::pair<int32_t, std::string>> out;
    out.swap(research_done_);
    return out;
}

void World::step_research(Fixed dt) {
    if (research_pending_.empty()) return;
    std::vector<uint32_t> busy;
    for (std::size_t i = 0; i < research_pending_.size();) {
        if (research_dies_with_host_ && research_pending_[i].producer != kNoTarget) {
            const uint32_t pr = research_pending_[i].producer;
            if (pr >= units_.size() || !units_[pr].alive) {
                research_lost_.push_back(
                    LostResearch{research_pending_[i].player, research_pending_[i].id, pr});
                Player& pl = player(research_pending_[i].player);
                pl.minerals += research_pending_[i].minerals;
                pl.gas += research_pending_[i].gas;
                research_pending_.erase(research_pending_.begin() + std::ptrdiff_t(i));
                continue;
            }
        }
        if (research_pending_[i].producer != kNoTarget && research_pending_[i].producer < units_.size() &&
            units_[research_pending_[i].producer].alive && research_disabled(units_[research_pending_[i].producer])) {
            ++i;
            continue;
        }
        if (research_queue_ && research_pending_[i].producer != kNoTarget) {
            const uint32_t pr = research_pending_[i].producer;
            const bool host_gone = pr >= units_.size() || !units_[pr].alive;
            if (!host_gone && std::find(busy.begin(), busy.end(), pr) != busy.end()) {
                ++i;
                continue;
            }
            busy.push_back(pr);
        }
        research_pending_[i].timer = research_pending_[i].timer - dt;
        if (research_pending_[i].timer.raw() <= 0) {
            if (!has_upgrade(research_pending_[i].player, research_pending_[i].id)) {
                research_done_.emplace_back(research_pending_[i].player, research_pending_[i].id);
                grant_upgrade(research_pending_[i].player, research_pending_[i].id);
            }
            research_pending_.erase(research_pending_.begin() + std::ptrdiff_t(i));
        } else {
            ++i;
        }
    }
}

void World::step() {
    const Fixed dt = World::dt();
    for (std::size_t k = 0; k < presentation_delayed_.size();) {
        DelayedPresentation& dp = presentation_delayed_[k];
        dp.left = dp.left - dt;
        if (dp.left.raw() > 0) {
            ++k;
            continue;
        }
        if (presentation_log_)
            log_presentation(dp.e.fx_tag, dp.e.stop, dp.e.instance, dp.e.source, dp.e.target, dp.e.src_x, dp.e.src_y,
                             dp.e.tx, dp.e.ty, dp.e.player);
        presentation_delayed_.erase(presentation_delayed_.begin() + long(k));
    }
    in_step_ = true;
    scan_ids_.clear();
    bool dead_carry = !conjoined_.empty(), dead_creep = dead_carry;
    for (Unit& u : units_) {
        u.prev_moved = u.loco_moved;
        u.loco_moved = Fixed();
        if (u.alive) {
            scan_ids_.push_back(u.id);
        } else {
            dead_carry = dead_carry || u.carrying > 0;
            dead_creep = dead_creep || u.creep_source_idx >= 0;
        }
    }
    update_conjoined();
    if (dead_carry) return_dead_carry();
    update_destructibles();
    if (dead_creep) release_dead_creep_sources();
    step_research(dt);
    creep_.tick();
    death_reveal_.advance(dt);
    scan_sweep_.advance(dt);
    follow_scans();
    update_toggled_creep();
    step_power();
    step_production(dt);
    step_worker_builds();
    step_persistents(dt);
    step_healers(dt);
    if (charge_paused_mask_)
        for (ChargePool& p : charge_pools_)
            if (p.next_tick >= 0 && charges_paused(p.player)) ++p.next_tick;
    step_charge();
    for (size_t i = 0; i < stat_mods_.size();) {
        StatModInstance& m = stat_mods_[i];
        m.timer = m.timer - dt;
        if (m.timer.raw() > 0) { ++i; continue; }
        if (m.target < units_.size()) apply_stat_delta(units_[m.target], m.stat, Fixed() - m.delta);
        stat_mods_.erase(stat_mods_.begin() + i);
    }
    for (Unit& u : units_) {
        if (!u.defer_cd.empty()) release_deferred_cooldowns(u);
        if (u.ability_cd.empty()) continue;
        const Fixed cd_dt = chrono_dt(u, dt);
        for (size_t i = 0; i < u.ability_cd.size();) {
            if (cooldowns_paused(u.player)) {
                ++i;
                continue;
            }
            u.ability_cd[i].second = u.ability_cd[i].second - cd_dt;
            if (u.ability_cd[i].second.raw() <= 0) u.ability_cd.erase(u.ability_cd.begin() + i);
            else ++i;
        }
    }
    for (size_t i = 0; i < knockbacks_.size();) {
        KnockImpulse& im = knockbacks_[i];
        if (im.target >= units_.size() || !units_[im.target].alive) {
            knockbacks_.erase(knockbacks_.begin() + i);
            continue;
        }
        Fixed step = im.speed * dt;
        if (step >= im.remaining) step = im.remaining;
        Unit& u = units_[im.target];
        u.x = u.x + im.dx * step;
        u.y = u.y + im.dy * step;
        grid_touch(u);
        u.path.clear();
        u.path_next = 0;
        u.path_gx = INT32_MIN;
        u.path_gy = INT32_MIN;
        static const bool kKnockGuardOld = std::getenv("OMC_KD8_PUSH_OLD") != nullptr;
        if (!kKnockGuardOld) {
            u.guard_x = u.x;
            u.guard_y = u.y;
        }
        im.remaining = im.remaining - step;
        if (im.remaining.raw() <= 0) knockbacks_.erase(knockbacks_.begin() + i);
        else ++i;
    }
    for (size_t i = 0; i < force_fields_.size();) {
        ForceFieldInstance& ff = force_fields_[i];
        ff.timer = ff.timer - dt;
        bool crushed = false;
        if (ff.radius.raw() > 0) {
            const Fixed r2 = ff.radius * ff.radius;
            for (const Unit& u : units_) {
                if (!u.alive || !u.crushes_ff || u.flying || u.loaded || u.burrowed) continue;
                const Fixed dx = u.x - ff.x, dy = u.y - ff.y;
                if (dx * dx + dy * dy <= r2) { crushed = true; break; }
            }
        }
        if (crushed || ff.timer.raw() <= 0) {
            for (const auto& c : ff.cells)
                if (release_nav_cell(c.first, c.second)) nav_.mark_ff(c.first, c.second, false);
            if (ff.unit_tag != 0) {
                const Fixed eps = Fixed::from_ratio(1, 8);
                for (Unit& b : units_) {
                    if (!b.alive || b.catalog_id.empty() || type_identity(b.catalog_id) != ff.unit_tag) continue;
                    if (b.x < ff.x - eps || b.x > ff.x + eps || b.y < ff.y - eps || b.y > ff.y + eps) continue;
                    b.hp = Fixed();
                    b.alive = false;
                }
            }
            force_fields_.erase(force_fields_.begin() + i);
        } else {
            ++i;
        }
    }
    step_auras();
    step_cloak_field();
    step_windup(dt);
    step_landing(dt);
    step_point_defense(dt);
    step_strikes(dt);
    step_projectiles(dt);
    step_effect_missiles(dt);
    step_turret_aims();
    step_interceptors(dt);
    step_nova(dt);
    update_watchtowers();
    grid_live_ = false;
    if (grid_on_) {
        grid_build();
        grid_live_ = true;
    }
    for (Unit& u : units_) {
        if (!u.alive) { u.in_gas_structure = false; continue; }

        if (!unit_timers_old()) step_unit_timers(u, dt);

        if (u.in_gas_structure) {
            const bool stay = !u.orders.empty() && u.orders.front().type == OrderType::Gather &&
                              u.mine_cd.raw() > 0 && u.gather_target < units_.size() &&
                              units_[u.gather_target].alive && units_[u.gather_target].is_gas;
            if (!stay) u.in_gas_structure = false;
        }
        if (gather_bounce_ && u.mine_cd.raw() > 0 && (u.orders.empty() || u.orders.front().type != OrderType::Gather))
            u.mine_cd = Fixed();

        const Fixed regen = (u.burrowed && u.burrow_regen.raw() > 0) ? u.burrow_regen : u.life_regen;
        bool regen_held = false;
        if (u.life_regen_delay.raw() > 0) {
            if (u.hp < u.life_last_hp) u.life_since_hit = Fixed();
            if (u.life_since_hit < u.life_regen_delay) {
                u.life_since_hit = u.life_since_hit + dt;
                regen_held = true;
            }
        }
        if (u.constructing) regen_held = true;
        if (!regen_held && regen.raw() > 0 && u.hp.raw() > 0 && u.hp < u.hp_max && !regen_off(u, &BehaviorInstance::no_life_regen)) {
            u.hp = u.hp + regen * dt;
            if (u.hp > u.hp_max) u.hp = u.hp_max;
        }
        if (u.life_regen_delay.raw() > 0) u.life_last_hp = u.hp;
        if (u.shield_regen_rate.raw() > 0 && u.shields_max.raw() > 0) {
            const Fixed total = u.hp + u.shields;
            if (shield_delay_any_drop() && total < u.shield_last_total) u.shield_since_hit = Fixed();
            if (u.shield_since_hit < u.shield_regen_delay) {
                u.shield_since_hit = u.shield_since_hit + dt;
            } else if (u.shields < u.shields_max && !u.build_sh_grows && !regen_off(u, &BehaviorInstance::no_shield_regen)) {
                u.shields = u.shields + u.shield_regen_rate * dt;
                if (u.shields > u.shields_max) u.shields = u.shields_max;
            }
            u.shield_last_total = u.hp + u.shields;
        }
        if (u.barrier_t.raw() > 0) {
            static const bool kBarrierExpireOld = std::getenv("OMC_BARRIER_EXPIRE_OLD") != nullptr;
            if (!kBarrierExpireOld) {
                u.barrier_t = u.barrier_t - dt;
                if (u.barrier_t.raw() <= 0) {
                    u.barrier_t = Fixed();
                    u.barrier = Fixed();
                }
            }
        }
        if (u.barrier.raw() == 0 && u.barrier_t.raw() > 0) u.barrier_t = Fixed();
        if (u.barrier_cd.raw() > 0) {
            u.barrier_cd = u.barrier_cd - dt;
            if (u.barrier_cd.raw() < 0) u.barrier_cd = Fixed();
        }
        if (u.time_life.raw() > 0) {
            u.time_life = u.time_life - dt;
            if (u.time_life.raw() <= 0) {
                u.time_life = Fixed();
                u.alive = false;
                continue;
            }
        }
        if (building_burndown_enabled_ && u.burns_down && u.hp.raw() > 0) {
            bool burning = u.hp * Fixed::from_int(3) < u.hp_max;
            {
                const BehaviorInstance* fire = nullptr;
                for (const BehaviorInstance& b : u.behaviors)
                    if (b.innate && b.src == u.burn_src) { fire = &b; break; }
                burning = fire && !fire->dis_roots.empty() ? innate_enabled(u, *fire) : burning && !u.constructing;
            }
            if (burning) {
                u.burn_timer = u.burn_timer + dt;
                if (u.burn_timer >= u.burn_period) {
                    u.burn_timer = u.burn_timer - u.burn_period;
                    u.hp = u.hp - u.burn_amount;
                    if (u.hp.raw() <= 0) { u.hp = Fixed(); u.alive = false; continue; }
                }
            } else {
                u.burn_timer = Fixed();
            }
        }
        if (u.phase_timer.raw() > 0) {
            u.phase_timer = u.phase_timer - dt;
            if (u.phase_timer.raw() <= 0) {
                if (u.phase_shade < units_.size() && units_[u.phase_shade].alive) {
                    static const bool kSwapOld = std::getenv("OMC_SHADE_SWAP_OLD") != nullptr;
                    if (kSwapOld) {
                        u.x = units_[u.phase_shade].x;
                        u.y = units_[u.phase_shade].y;
                        grid_touch(u);
                    } else {
                        teleport_unit(uint32_t(&u - units_.data()), units_[u.phase_shade].x, units_[u.phase_shade].y);
                    }
                    units_[u.phase_shade].alive = false;
                }
                end_phase(u);
            }
        }
        if (u.chrono_timer.raw() > 0) {
            u.chrono_timer = u.chrono_timer - dt;
            if (u.chrono_timer.raw() < 0) u.chrono_timer = Fixed();
        }
        if (u.warp_cd.raw() > 0 && !cooldowns_paused(u.player)) {
            u.warp_cd = u.warp_cd - chrono_dt(u, dt);
            if (u.warp_cd.raw() < 0) u.warp_cd = Fixed();
        }
        if (u.cloaked && u.cloak_drain.raw() > 0) {
            u.energy = u.energy - u.cloak_drain * dt;
            if (u.energy.raw() <= 0) {
                u.energy = Fixed();
                u.cloaked = false;
            }
        }
        if (u.toggle_wpn_on && u.toggle_wpn_drain.raw() > 0) {
            u.energy = u.energy - u.toggle_wpn_drain * dt;
            if (u.energy.raw() <= 0) {
                u.energy = Fixed();
                u.swap_weapon_block(u.toggle_wpn);
                u.toggle_wpn_on = false;
            }
        }

        if (u.salvage_timer.raw() > 0) {
            u.salvage_timer = u.salvage_timer - dt;
            if (u.salvage_timer.raw() <= 0) {
                u.salvage_timer = Fixed();
                if (u.player >= 0) {
                    Player& p = player(u.player);
                    p.minerals += u.salvage_minerals;
                    p.gas += u.salvage_gas;
                }
                u.alive = false;
                continue;
            }
        }
        if (u.depot_timer.raw() > 0) {
            if (u.depot_flag_in.raw() > 0) {
                u.depot_flag_in = u.depot_flag_in - dt;
                if (u.depot_flag_in.raw() <= 0) {
                    u.depot_flag_in = Fixed();
                    if (u.depot_to) lower(u.id);
                    else raise(u.id);
                }
            }
            u.depot_timer = u.depot_timer - dt;
            if (u.depot_timer.raw() <= 0) {
                u.depot_timer = Fixed();
                if (u.depot_queued) {
                    u.depot_queued = false;
                    const bool to = u.depot_queued_to;
                    const Fixed qf = u.depot_queued_flag, qt = u.depot_queued_total;
                    const uint32_t uid = u.id;
                    begin_depot_morph(uid, to, qf, qt);
                }
            }
        }
        if (u.burrow_timer.raw() > 0) {
            if (u.burrow_flag_in.raw() > 0) {
                u.burrow_flag_in = u.burrow_flag_in - dt;
                if (u.burrow_flag_in.raw() <= 0) {
                    u.burrow_flag_in = Fixed();
                    set_burrowed(*this, u.id, u.burrow_to);
                }
            }
            u.burrow_timer = u.burrow_timer - dt;
            if (u.burrow_timer.raw() <= 0) {
                u.burrow_timer = Fixed();
                u.burrow_total = Fixed();
                if (u.last_target_pending) {
                    u.last_target_pending = false;
                    const Order& o = u.last_target_order;
                    if (u.has_last_target && o.target != kNoTarget && (o.target >= units_.size() || !units_[o.target].alive))
                        u.has_last_target = false;
                    const bool moves = o.type == OrderType::Move;
                    if (u.has_last_target && (!u.burrowed || (moves ? u.can_burrow_move : u.can_burrow_attack)))
                        u.orders.assign(1, o);
                }
            }
            continue;
        }
        if (u.morph_proto >= 0) {
            if (!u.behaviors.empty()) {
                refresh_morph_behaviors(u);
                for (BehaviorInstance& b : u.behaviors) {
                    if (b.permanent || (b.disabled && !b.update_disabled) || b.ctrl_orig_owner != -2) continue;
                    if (b.stamped == tick_ && b.timer.raw() > 1) continue;
                    b.timer = b.timer - dt;
                    if (b.timer.raw() > 0) continue;
                    if (b.atk_speed_mult.raw() > 0 && b.atk_speed_mult.raw() != Fixed::from_int(1).raw()) {
                        u.atk_speed_mult = u.atk_speed_mult / b.atk_speed_mult;
                        b.atk_speed_mult = Fixed::from_int(1);
                    }
                    if (b.lift && u.alive) lift_expired(u, b);
                    if (b.fx_expire != kNoEffect)
                        behavior_fx_.push_back({b.fx_expire, u.id, b.fx_caster, b.fx_origin, b.fx_px, b.fx_py, b.fx_has_point});
                    behavior_stats_end(u, b);
                    queue_behavior_final(u, b);
                }
                u.behaviors.erase(std::remove_if(u.behaviors.begin(), u.behaviors.end(),
                                                 [](const BehaviorInstance& b) {
                                                     return !b.permanent && b.timer.raw() <= 0 && b.ctrl_orig_owner == -2;
                                                 }),
                                  u.behaviors.end());
            }
            Fixed run = chrono_dt(u, dt);
            if (u.morph_delay.raw() > 0) {
                if (u.morph_delay >= dt) {
                    u.morph_delay = u.morph_delay - dt;
                    if (!u.morph_delay_loops || u.morph_delay.raw() > 0) continue;
                    u.morph_delay = Fixed();
                    u.morph_delay_loops = false;
                    run = Fixed();
                } else {
                    run = dt - u.morph_delay;
                    u.morph_delay = Fixed();
                }
            }
            u.morph_timer = u.morph_timer - run;
            const bool done = u.morph_timer.raw() <= 0;
            const Fixed elapsed = u.morph_total - u.morph_timer;
            while (!u.morph_steps.empty() && (done || u.morph_steps.front().at <= elapsed)) {
                const MorphStep s = u.morph_steps.front();
                u.morph_steps.erase(u.morph_steps.begin());
                if (s.type && morph_origin_.find(u.id) == morph_origin_.end()) morph_origin_.emplace(u.id, u);
                if (s.type) morph_become(u, s.proto, s.vitals);
                else if (s.vitals) morph_vitals(u, s.proto);
            }
            if (done && u.morph_proto < int32_t(spawn_protos_.size())) morph_finish(u);
            continue;
        }

        if (u.loaded && u.transport_id != kNoTarget) {
            const uint32_t t = u.transport_id;
            if (t >= units_.size() || !units_[t].alive) {
                static const bool kCargoDeathOld = std::getenv("OMC_CARGO_AT_DEATH_OLD") != nullptr;
                if (!kCargoDeathOld && t < units_.size()) units_[t].cargo_at_death += u.cargo_size;
                if ((t < units_.size() && units_[t].cargo_death) || u.magazine_ammo) u.alive = false;
                else {
                    static const bool kSpotOld = std::getenv("OMC_CARGO_SURVIVOR_SPOT_OLD") != nullptr;
                    if (!kSpotOld && t < units_.size()) {
                        u.x = units_[t].x;
                        u.y = units_[t].y;
                        grid_touch(u);
                    }
                    u.loaded = false;
                    u.transport_id = kNoTarget;
                }
                continue;
            }
        }

        if (u.loaded) continue;
        if (u.burrowed) {
            static const bool kBurrowCastOld = std::getenv("OMC_BURROW_CAST_OLD") != nullptr;
            if (!kBurrowCastOld && !u.can_burrow_attack && u.energy_max.raw() > 0 && u.energy < u.energy_max && !regen_off(u, &BehaviorInstance::no_energy_regen)) {
                u.energy = u.energy + u.energy_regen * dt;
                if (u.energy > u.energy_max) u.energy = u.energy_max;
            }
            if (!kBurrowCastOld && !u.orders.empty() && u.orders.front().type == OrderType::Cast) {
                step_cast(u, dt);
                continue;
            }
            if (u.can_burrow_move && !u.orders.empty() && u.orders.front().type == OrderType::Move &&
                !behavior_rooted(u)) {
                const Order o = u.orders.front();
                const Fixed step = u.burrow_speed.raw() > 0 ? u.burrow_speed * dt : move_step(u, dt);
                if (move_unit_toward(u, o.tx, o.ty, step))
                    u.orders.erase(u.orders.begin());
                continue;
            }
            if (!u.can_burrow_attack) continue;
        }

        if (u.constructing) {
            step_construction(u, dt);
            refresh_innate_disabled(u);
            continue;
        }

        if (u.addon_body != kNoTarget && (u.addon_body >= units_.size() || !units_[u.addon_body].alive || !u.alive)) {
            if (u.addon_body < units_.size()) units_[u.addon_body].addon_host = kNoTarget;
            u.addon_body = kNoTarget;
            u.addon = kAddonNone;
            u.train_slots = 1;
            if (u.addon_building != 0) {
                u.addon_building = 0;
                u.addon_build_left = Fixed();
            }
        }
        if (u.addon_building != 0) {
            u.addon_build_left = u.addon_build_left - dt;
            if (u.addon_build_left.raw() <= 0) {
                attach_addon(u.id, u.addon_building);
                u.addon_building = 0;
                u.addon_build_left = Fixed();
            }
        }

        if (u.energy_max.raw() > 0 && u.energy < u.energy_max && !regen_off(u, &BehaviorInstance::no_energy_regen)) {
            u.energy = u.energy + u.energy_regen * dt;
            if (u.energy > u.energy_max) u.energy = u.energy_max;
        }

        if (u.spawner_proto >= 0 && u.spawner_cap > 0 && u.spawner_period.raw() > 0 && !spawner_disabled(u)) {
            int natural = 0, total = 0;
            brood_counts(u.id, natural, total);
            const bool under_hard = u.spawner_hard_cap <= 0 || total < u.spawner_hard_cap;
            if (natural < u.spawner_cap && under_hard) {
                u.spawner_timer = u.spawner_timer - chrono_dt(u, dt);
                if (u.spawner_timer.raw() <= 0) {
                    pending_spawns_.push_back(
                        {u.spawner_proto, 1, u.x, u.y, u.player, u.id, false});
                    u.spawner_timer = u.spawner_period;
                }
            }
        }

        if (u.inject_proto >= 0 && u.inject_count > 0) {
            u.inject_timer = u.inject_timer - chrono_dt(u, dt);
            if (u.inject_timer.raw() <= 0) {
                int n = u.inject_count;
                if (u.spawner_hard_cap > 0) {
                    const int room = u.spawner_hard_cap - larva_total(u.id);
                    n = room < n ? room : n;
                }
                if (n > 0 && inject_release_.raw() > 0) {
                    for (int i = 0; i < n; ++i) {
                        PendingSpawn ps{u.inject_proto, 1, u.x, u.y, u.player, u.id, true};
                        ps.delay = inject_release_ * Fixed::from_int(i + 1) + kLarvaReleaseFlight + dt;
                        delayed_spawns_.push_back(ps);
                    }
                } else if (n > 0)
                    pending_spawns_.push_back(
                        {u.inject_proto, n, u.x, u.y, u.player, u.id, true});
                if (u.inject_stack > 0 && u.spawner_proto >= 0) {
                    --u.inject_stack;
                    u.inject_proto = u.spawner_proto;
                    u.inject_count = u.inject_stack_count;
                    u.inject_timer = u.inject_timer + u.inject_stack_period;
                } else {
                    u.inject_proto = -1;
                    u.inject_count = 0;
                }
            }
        }

        if (!u.behaviors.empty()) {
            for (BehaviorInstance& b : u.behaviors) {
                if (b.innate && !b.innate_full) continue;
                const bool skip_duration = b.stamped == tick_ && !b.permanent && b.timer.raw() > 1;
                const bool skip_periodic = b.born == tick_ && !b.permanent && b.timer.raw() > 1;
                if (!b.dis_roots.empty()) {
                    EffectContext dctx;
                    dctx.source = b.fx_caster;
                    dctx.target = u.id;
                    dctx.holder = u.id;
                    dctx.origin = b.fx_origin;
                    dctx.sx = dctx.tx = u.x;
                    dctx.sy = dctx.ty = u.y;
                    b.disabled = false;
                    for (const std::uint16_t r : b.dis_roots)
                        if (!validator_passes(b.dis_ops, r, dctx)) b.disabled = true;
                }
                if (!b.permanent && !(b.disabled && !b.update_disabled) && !skip_duration) b.timer = b.timer - dt;
                if (b.ctrl_orig_owner != -2) {
                    if (b.ctrl_caster >= units_.size() || !units_[b.ctrl_caster].alive) b.timer = Fixed();
                    if (b.timer.raw() <= 0 && u.alive) u.player = b.ctrl_orig_owner;
                }
                if (b.lift && b.timer.raw() <= 0 && u.alive) lift_expired(u, b);
                if (!b.permanent && b.timer.raw() <= 0 && b.atk_speed_mult.raw() > 0 &&
                    b.atk_speed_mult.raw() != Fixed::from_int(1).raw()) {
                    u.atk_speed_mult = u.atk_speed_mult / b.atk_speed_mult;
                    b.atk_speed_mult = Fixed::from_int(1);
                }
                if (!b.permanent && b.timer.raw() <= 0) behavior_stats_end(u, b);
                if (b.dmg_per_tick.raw() > 0 && b.dmg_period.raw() > 0 && u.alive && b.fx_periodic == kNoEffect && !skip_periodic) {
                    b.dmg_timer = b.dmg_timer - dt;
                    if (b.dmg_timer.raw() <= 0) {
                        b.dmg_timer = b.dmg_period;
                        apply_spell_damage(u.id, b.dmg_per_tick, kNoTarget, Fixed::from_int(1));
                    }
                }
                const bool expiry_tick = !b.permanent && b.ctrl_orig_owner == -2;
                static const bool kBlindTickOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
                if (!b.disabled && b.fx_periodic != kNoEffect && b.fx_period.raw() > 0 && u.alive && !skip_periodic &&
                    (b.timer.raw() > 0 || expiry_tick || (b.permanent && !kBlindTickOld))) {
                    b.fx_timer = b.fx_timer - dt;
                    if (b.fx_timer.raw() <= 0) {
                        b.fx_timer = b.fx_timer + b.fx_period;
                        behavior_fx_.push_back({b.fx_periodic, u.id, b.fx_caster, b.fx_origin, b.fx_px, b.fx_py, b.fx_has_point, b.fx_frame_tag, false});
                    }
                }
                if (!b.rv_roots.empty() && (b.permanent || b.timer.raw() > 0)) {
                    EffectContext rctx;
                    rctx.source = b.fx_caster;
                    rctx.target = u.id;
                    rctx.origin = b.fx_origin;
                    rctx.sx = rctx.tx = u.x;
                    rctx.sy = rctx.ty = u.y;
                    rctx.frames[0] = b.rv_frames[0];
                    rctx.frames[1] = b.rv_frames[1];
                    for (const std::uint16_t r : b.rv_roots)
                        if (!validator_passes(b.rv_ops, r, rctx)) {
                            b.timer = Fixed();
                            b.permanent = false;
                            b.stripped = true;
                            static const bool kStripOld = std::getenv("OMC_REMOVE_VALIDATOR_END_OLD") != nullptr;
                            if (!kStripOld) end_behavior(u, b);
                            break;
                        }
                }
                if (!b.permanent && b.timer.raw() <= 0 && !b.stripped && b.fx_expire != kNoEffect)
                    behavior_fx_.push_back({b.fx_expire, u.id, b.fx_caster, b.fx_origin, b.fx_px, b.fx_py, b.fx_has_point});
                if (!b.permanent && b.timer.raw() <= 0) behavior_stats_end(u, b);
                if (!b.permanent && b.timer.raw() <= 0) queue_behavior_final(u, b);
            }
            u.behaviors.erase(
                std::remove_if(u.behaviors.begin(), u.behaviors.end(),
                               [](const BehaviorInstance& b) {
                                   return !b.permanent && b.timer.raw() <= 0;
                               }),
                u.behaviors.end());
            sync_innate_stats(u);
        }

        if (u.buff_timer.raw() > 0) {
            u.buff_timer = u.buff_timer - dt;
            if (u.buff_timer.raw() <= 0) {
                u.buff_timer = Fixed();
                u.wpn_damage = u.wpn_damage - u.buff_damage;
                u.buff_damage = Fixed();
            }
        }

        if (u.lift_h.raw() > 0) {
            bool held = false;
            for (const BehaviorInstance& lb : u.behaviors)
                if (lb.lift && lb.timer.raw() > 0) held = true;
            u.lift_held = held && u.alive;
            if (held && u.alive) {
                u.lift_hold_t = u.lift_hold_t + dt;
                if (u.lift_up.raw() > 0) {
                    u.lift_ramp = u.lift_ramp + dt / u.lift_up;
                    if (u.lift_ramp > Fixed::from_int(1)) u.lift_ramp = Fixed::from_int(1);
                } else {
                    u.lift_ramp = Fixed::from_int(1);
                }
            } else if (u.lift_ramp.raw() > 0 && u.lift_down.raw() > 0) {
                u.lift_ramp = u.lift_ramp - dt / u.lift_down;
                if (u.lift_ramp.raw() < 0) u.lift_ramp = Fixed();
            } else {
                u.lift_ramp = Fixed();
            }
            if (u.lift_ramp.raw() <= 0 && !held) u.lift_h = Fixed();
        }

        if (behavior_stunned(u) || u.script_paused) continue;

        if (!u.orders.empty() && u.orders.front().type == OrderType::Deferred) {
            deferred_fired_.emplace_back(u.id, u.orders.front());
            u.orders.erase(u.orders.begin());
            continue;
        }

        if (!u.orders.empty() && u.orders.front().type == OrderType::Gather) {
            const Order& go = u.orders.front();
            const bool own_target_ok = u.gather_target < units_.size() &&
                                       units_[u.gather_target].alive &&
                                       units_[u.gather_target].resource_left > 0;
            if (!own_target_ok && go.target < units_.size() && units_[go.target].resource_left > 0)
                u.gather_target = go.target;
            step_gather(u, dt);
            continue;
        }

        if (!u.orders.empty() && u.orders.front().type == OrderType::Cast) {
            step_cast(u, dt);
            continue;
        }

        if (!u.orders.empty() && u.orders.front().type == OrderType::Unload) {
            if (u.speed.raw() > 0 && u.unload_ring < 0) {
                const Order& uo = u.orders.front();
                const Fixed ux = uo.tx - u.x, uy = uo.ty - u.y;
                if (ux * ux + uy * uy > Fixed::from_ratio(1, 64) && !move_unit_toward(u, uo.tx, uo.ty, move_step(u, dt)))
                    continue;
            }
            if (u.unload_period.raw() <= 0) {
                unload_all(u.id);
                u.orders.erase(u.orders.begin());
                continue;
            }
            if (u.unload_ring < 0) {
                u.unload_ring = 0;
                u.unload_timer = u.unload_initial_delay + dt;
            }
            u.unload_timer = u.unload_timer - dt;
            if (u.unload_timer.raw() <= 0) {
                if (unload_next(u.id, u.unload_ring) != kNoTarget) {
                    ++u.unload_ring;
                    u.unload_timer = u.unload_timer + u.unload_period;
                }
                if (cargo_used(u.id) <= 0) {
                    u.unload_ring = -1;
                    u.unload_timer = Fixed();
                    u.orders.erase(u.orders.begin());
                }
            }
            continue;
        }
        if (u.unload_ring >= 0) {
            u.unload_ring = -1;
            u.unload_timer = Fixed();
        }

        if (!u.orders.empty() && u.orders.front().type == OrderType::Load) {
            static const bool kLoadGuardOld = std::getenv("OMC_LOAD_GUARD_OLD") != nullptr;
            static const bool kLoadBrakeOld = std::getenv("OMC_LOAD_BRAKE_OLD") != nullptr;
            if (leash_ && !kLoadGuardOld) u.guarding = false;
            const uint32_t tid = u.orders.front().target;
            if (u.cargo_space > 0 && tid < units_.size() && units_[tid].alive && units_[tid].cargo_space <= 0) {
                Unit& p = units_[tid];
                const Fixed reach = u.radius + p.radius + u.load_range;
                if (p.loaded || p.cargo_size <= 0) {
                    u.orders.erase(u.orders.begin());
                } else if (dist2(u, p) <= reach * reach) {
                    load_unit(u.id, tid);
                    if (p.loaded) p.orders.clear();
                    u.orders.erase(u.orders.begin());
                } else {
                    Fixed brake = Fixed::from_raw(-1);
                    if (!kLoadBrakeOld) {
                        const Fixed gap = isqrt(dist2(u, p)) - reach;
                        brake = gap.raw() > 0 ? gap : Fixed();
                    }
                    move_unit_toward(u, p.x, p.y, move_step(u, dt, brake));
                }
                continue;
            }
            if (tid >= units_.size() || !units_[tid].alive || units_[tid].cargo_space <= 0) {
                u.orders.erase(u.orders.begin());
                continue;
            }
            const Unit& t = units_[tid];
            const Fixed reach = u.radius + t.radius + t.load_range;
            if (dist2(u, t) <= reach * reach) {
                load_unit(tid, u.id);
                u.orders.erase(u.orders.begin());
            } else {
                move_unit_toward(u, t.x, t.y, move_step(u, dt));
            }
            continue;
        }

        if (!u.orders.empty() && u.orders.front().type == OrderType::Repair) {
            const uint32_t tid = u.orders.front().target;
            const bool valid = repair_target_ok(u.id, tid);
            if (!valid) {
                u.orders.erase(u.orders.begin());
                u.repair_life = Fixed();
                u.repair_paid_m = u.repair_paid_g = 0;
                continue;
            }
            Unit& t = units_[tid];
            const Fixed reach = u.radius + t.radius + Fixed::from_ratio(1, 4);
            if (dist2(u, t) > reach * reach) {
                move_unit_toward(u, t.x, t.y, move_step(u, dt));
                continue;
            }
            Fixed heal = (t.hp_max / t.repair_time) * dt;
            if (heal > t.hp_max - t.hp) heal = t.hp_max - t.hp;
            const Fixed life = u.repair_life + heal;
            auto owed = [&](int32_t cost) {
                const int64_t num = int64_t(life.raw()) * cost, den = int64_t(t.hp_max.raw()) * 4;
                return den > 0 ? int32_t((num + den - 1) / den) : 0;
            };
            const int32_t need_m = owed(t.cost_minerals) - u.repair_paid_m, need_g = owed(t.cost_gas) - u.repair_paid_g;
            Player& pl = player(u.player);
            if (need_m > pl.minerals || need_g > pl.gas) continue;
            pl.minerals -= need_m;
            pl.gas -= need_g;
            u.repair_paid_m += need_m;
            u.repair_paid_g += need_g;
            u.repair_life = life;
            last_progress_tick_ = tick_;
            t.hp = t.hp + heal;
            if (t.hp >= t.hp_max) {
                t.hp = t.hp_max;
                u.orders.erase(u.orders.begin());
                u.repair_life = Fixed();
                u.repair_paid_m = u.repair_paid_g = 0;
            }
            continue;
        }

        if (unit_timers_old()) step_unit_timers(u, dt);
        if (u.death_off_creep.raw() >= 0 && u.alive && creep_.has_sources() &&
            !creep_.creep_near(u.x, u.y, u.death_off_creep)) {
            u.hp = Fixed();
            u.alive = false;
        }
        if (u.lift_lock.raw() > 0) {
            u.lift_lock = u.lift_lock - dt;
            if (u.lift_lock.raw() < 0) u.lift_lock = Fixed();
        }
        if (u.relocate_addon != 0) step_relocate_addon(u);
        if (u.lift_t < u.lift_rise_delay + u.lift_rise) u.lift_t = u.lift_t + dt;
        if (u.wander_range.raw() > 0 && u.alive && u.orders.empty() && !u.constructing) {
            const bool conjoined = u.spawn_parent != kNoTarget && u.spawn_parent < units_.size() &&
                                   units_[u.spawn_parent].alive;
            if (!conjoined) {
                if (u.wander_timer.raw() > 0) {
                    u.wander_timer = u.wander_timer - dt;
                } else {
                    if (!u.wander_home_set || !u.wander_leash) {
                        u.wander_ox = u.x;
                        u.wander_oy = u.y;
                        u.wander_home_set = true;
                    }
                    Fixed dx, dy;
                    for (int tries = 0; tries < 8; ++tries) {
                        dx = u.wander_range * Fixed::from_ratio(int(rng_.below(2001)) - 1000, 1000);
                        dy = u.wander_range * Fixed::from_ratio(int(rng_.below(2001)) - 1000, 1000);
                        if (dx * dx + dy * dy <= u.wander_range * u.wander_range) break;
                        if (tries == 7) { dx = dx * Fixed::from_ratio(7, 10); dy = dy * Fixed::from_ratio(7, 10); }
                    }
                    if (!u.mover_requires_creep || !creep_.has_sources() ||
                        creep_.is_creep(u.wander_ox + dx, u.wander_oy + dy))
                        issue(u.id, Order{OrderType::Move, u.wander_ox + dx, u.wander_oy + dy}, false, false);
                    u.wander_timer = u.wander_delay;
                }
            }
        }
        if (u.offcreep_period.raw() > 0 && u.alive && !u.constructing && creep_.has_sources()) {
            if (creep_.creep_near(u.x, u.y, u.radius)) {
                u.offcreep_timer = u.offcreep_period;
            } else if ((u.offcreep_timer = u.offcreep_timer - dt).raw() <= 0) {
                u.offcreep_timer = u.offcreep_timer + u.offcreep_period;
                u.hp = u.hp - u.offcreep_amount;
                if (u.hp.raw() <= 0) {
                    u.hp = Fixed();
                    u.alive = false;
                }
            }
        }
        u.from_rest = u.cur_speed.raw() == 0;
        if (u.cooldown.raw() > 0) {
            u.cooldown = u.cooldown - dt;
            u.cd_carry = Fixed();
            if (u.cooldown.raw() < 0) {
                u.cd_carry = Fixed() - u.cooldown;
                u.cooldown = Fixed();
            }
        } else {
            u.cd_carry = Fixed();
        }
        if (u.backswing_timer.raw() > 0) {
            u.backswing_timer = u.backswing_timer - dt;
            if (u.backswing_timer.raw() < 0) u.backswing_timer = Fixed();
        }

        while (!u.orders.empty()) {
            Order& o = u.orders.front();
            bool done = false;
            if (o.type == OrderType::Attack)
                done = (o.target >= units_.size() || !units_[o.target].alive);
            else if (o.type == OrderType::Move || o.type == OrderType::AttackMove) {
                Fixed dx = o.tx - u.x, dy = o.ty - u.y;
                const bool lone = !o.on_point && o.lone && o.type == OrderType::Move && !o.contact;
                const Fixed near = arrival_near(u);
                done = o.on_point ? (dx * dx + dy * dy) <= Fixed::from_ratio(1, 64) * Fixed::from_ratio(1, 64)
                       : lone ? (dx.raw() == 0 && dy.raw() == 0) : (dx * dx + dy * dy) <= near * near;
                static const bool kExactUnderflowOld = std::getenv("OMC_EXACT_ARRIVAL_UNDERFLOW_OLD") != nullptr;
                if (!done && !kExactUnderflowOld && o.exact_arrival && !o.on_point && !lone)
                    done = isqrt(dx * dx + dy * dy) - near < Fixed::from_raw(3);
                if (lone && !done && separation_ && !u.flying && !u.burrowed && dx * dx + dy * dy <= near * near) {
                    static const bool kLoneCrowdOld = std::getenv("OMC_LONE_CROWD_OLD") != nullptr;
                    if (!kLoneCrowdOld)
                        for (const Unit& r : units_) {
                            if (r.id == u.id || !r.alive || r.flying || r.burrowed || r.orders.empty()) continue;
                            if (!are_allied(r.player, u.player)) continue;
                            const Order& ro = r.orders.front();
                            if (ro.type != o.type || !(ro.tx == o.tx) || !(ro.ty == o.ty)) continue;
                            const Fixed cx = r.x - u.x, cy = r.y - u.y, touch = u.radius + r.radius + Fixed::from_ratio(4, 64);
                            if (cx * cx + cy * cy <= touch * touch) { done = true; break; }
                        }
                }
                if (lone && !done) {
                    const Fixed d = isqrt(dx * dx + dy * dy);
                    if (d > near) {
                        u.lone_ticks = 0;
                    } else if (u.lone_ticks == 0 || d + Fixed::from_ratio(1, 64) < u.lone_best) {
                        u.lone_best = d;
                        u.lone_ticks = 1;
                    } else {
                        if (u.lone_ticks < 0xFFFF) ++u.lone_ticks;
                        if (u.lone_ticks >= 8) done = true;
                    }
                }
                if (o.contact && o.type == OrderType::Move)
                    done = done || o.target >= units_.size() || !units_[o.target].alive ||
                           ((!smart_lowered_open_ || !units_[o.target].lowered) &&
                            footprint_gap(units_[o.target], u.x, u.y) <= u.radius);
                static const bool kStallAnyGrid = std::getenv("OMC_STALL_ANY_GRID_OLD") != nullptr;
                int ocx = 0, ocy = 0;
                if (stall_path_progress_) nav_.to_cell(o.tx, o.ty, ocx, ocy);
                const bool planned = u.path_rev == nav_.revision() && u.path_gx == ocx && u.path_gy == ocy;
                const bool engaged = stall_engaged_hold_ && o.type == OrderType::AttackMove &&
                                     (u.target != kNoTarget || u.cooldown.raw() > 0 || u.backswing_timer.raw() > 0);
                if (engaged) u.stall_ticks = 0;
                if (!done && !engaged && nav_.configured() && (kStallAnyGrid || nav_.has_blocked()) && (!stall_path_progress_ || planned)) {
                    Fixed d = isqrt(dx * dx + dy * dy);
                    if (stall_path_progress_ && u.path_next < u.path.size()) {
                        Fixed px = u.x, py = u.y, left;
                        for (std::size_t k = u.path_next; k < u.path.size(); ++k) {
                            const Fixed sx = u.path[k].x - px, sy = u.path[k].y - py;
                            left = left + isqrt(sx * sx + sy * sy);
                            px = u.path[k].x;
                            py = u.path[k].y;
                        }
                        d = left;
                    }
                    if (u.stall_ticks == 0 || u.stall_gx != o.tx || u.stall_gy != o.ty) {
                        u.stall_gx = o.tx;
                        u.stall_gy = o.ty;
                        u.stall_dist = d;
                        u.stall_ticks = 1;
                    } else if (d + Fixed::from_ratio(1, 64) < u.stall_dist) {
                        u.stall_dist = d;
                        u.stall_ticks = 1;
                    } else {
                        if (u.stall_ticks < 0xFFFF) ++u.stall_ticks;
                        if (u.stall_ticks >= 16 && (nav_.is_blocked(o.tx, o.ty) || (stall_unreachable_ && u.path_partial))) done = true;
                    }
                }
                bool chain = false;
                const Fixed my_d2 = dx * dx + dy * dy;
                if (!done && separation_ && !u.flying && !u.burrowed) {
                    if (crowd_max_tick_ != tick_) {
                        crowd_max_radius_ = Fixed();
                        for (const Unit& r : units_)
                            if (r.alive && !r.flying && r.radius > crowd_max_radius_) crowd_max_radius_ = r.radius;
                        crowd_max_tick_ = tick_;
                    }
                    const Fixed pair = u.radius + crowd_max_radius_;
                    const Fixed reach = pair * Fixed::from_int(5) + Fixed::from_ratio(8, 64);
                    if (my_d2 <= reach * reach)
                    for (const Unit& r : units_) {
                        if (r.id == u.id || !r.alive || r.flying || r.burrowed || r.speed.raw() == 0) continue;
                        if (!r.orders.empty() || r.moved_this_tick || !are_allied(r.player, u.player)) continue;
                        if (rest_push_collide_ && u.collide_flags != 0 && r.collide_flags != 0 && (u.collide_flags & r.collide_flags) == 0) continue;
                        if (!r.arrived || !(r.arrive_x == o.tx) || !(r.arrive_y == o.ty)) continue;
                        const Fixed rx = o.tx - r.x, ry = o.ty - r.y;
                        if (rx * rx + ry * ry >= my_d2) continue;
                        const Fixed blob = (u.radius + r.radius) * Fixed::from_int(4);
                        if (rx * rx + ry * ry > blob * blob) continue;
                        const Fixed cx = r.x - u.x, cy = r.y - u.y;
                        const Fixed touch = u.radius + r.radius + Fixed::from_ratio(4, 64);
                        if (cx * cx + cy * cy <= touch * touch) { chain = true; break; }
                    }
                }
                if (!chain) {
                    u.chain_ticks = 0;
                } else {
                    bool tight = crowd_chain_wait_ > 0 && nav_.configured() && nav_.has_blocked();
                    if (tight) {
                        int qx = 0, qy = 0;
                        nav_.to_cell(u.x, u.y, qx, qy);
                        tight = nav_.clearance(qx, qy) < u.radius * Fixed::from_int(2) + Fixed::from_int(1);
                    }
                    if (!tight) done = true;
                }
                if (chain && !done) {
                    const Fixed d = isqrt(my_d2);
                    if (u.chain_ticks == 0 || d + Fixed::from_ratio(1, 64) < u.chain_best) {
                        u.chain_best = d;
                        u.chain_ticks = 1;
                    } else if (u.chain_ticks < 0xFFFF) {
                        ++u.chain_ticks;
                    }
                    if (u.chain_ticks >= crowd_chain_wait_) done = true;
                }
                static const bool kGoalPressStop = std::getenv("OMC_SEP_NO_GOAL_PRESS") == nullptr;
                if (kGoalPressStop && !done && separation_ && !u.flying && !u.burrowed && !collision_suppressed(u)) {
                    const Fixed left = isqrt(dx * dx + dy * dy) - u.speed * dt;
                    if (left <= arrival_near(u))
                        for (const Unit& r : units_) {
                            if (r.id == u.id || !r.alive || r.flying || r.burrowed || r.speed.raw() == 0) continue;
                            if (!r.orders.empty() || !are_allied(r.player, u.player) || collision_suppressed(r)) continue;
                            if (rest_push_collide_ && u.collide_flags != 0 && r.collide_flags != 0 && (u.collide_flags & r.collide_flags) == 0) continue;
                            if (r.arrived && r.arrive_x == o.tx && r.arrive_y == o.ty) continue;
                            const Fixed reach = u.radius + r.radius - kContactSlack;
                            const Fixed gx = o.tx - r.x, gy = o.ty - r.y;
                            if (gx * gx + gy * gy >= reach * reach) continue;
                            const Fixed cx = r.x - u.x, cy = r.y - u.y, touch = u.radius + r.radius + Fixed::from_ratio(4, 64);
                            if (cx * cx + cy * cy <= touch * touch) { done = true; break; }
                        }
                }
            }
            if (!done) break;
            u.stall_ticks = 0;
            u.chain_ticks = 0;
            u.lone_ticks = 0;
            if (o.type == OrderType::Move || o.type == OrderType::AttackMove) {
                u.arrived = true;
                u.arrive_x = o.tx;
                u.arrive_y = o.ty;
            }
            u.orders.erase(u.orders.begin());
        }

        if (flee_response_enabled_ && u.flees_when_attacked && u.flee_from != kNoTarget &&
            u.orders.empty() && u.hp.raw() > 0 && !u.burrowed && !u.loaded) {
            bool threat_ok = false;
            if (u.flee_from < units_.size()) {
                const Unit& e = units_[u.flee_from];
                if (e.alive && e.player >= 0 && e.player != u.player && e.hp.raw() > 0 && !e.loaded &&
                    !e.burrowed && !e.cloaked_effective() &&
                    (u.sight.raw() <= 0 || dist2(u, e) <= sq(u.sight)))
                    threat_ok = true;
            }
            if (threat_ok) {
                const Unit& e = units_[u.flee_from];
                Fixed away_x = u.x - e.x, away_y = u.y - e.y;
                if (away_x.raw() == 0 && away_y.raw() == 0) away_x = Fixed::from_int(1);
                u.orders.push_back(Order{OrderType::Move, u.x + away_x, u.y + away_y, kNoTarget});
                u.ever_ordered = true;
            } else {
                u.flee_from = kNoTarget;
            }
        }

        OrderType mode =
            u.orders.empty() ? OrderType::Idle : u.orders.front().type;

        uint32_t atk = kNoTarget;
        bool can_move = true, has_dest = false;
        Fixed dx_dest, dy_dest;

        switch (mode) {
            case OrderType::Move:
                can_move = true;
                has_dest = true;
                dx_dest = u.orders.front().tx;
                dy_dest = u.orders.front().ty;
                break;
            case OrderType::Attack:
                atk = u.orders.front().target;
                break;
            case OrderType::HoldPosition:
                can_move = false;
                atk = acquire_target(u, u.acquire_range);
                break;
            case OrderType::AttackMove:
                atk = acquire_target(u, u.acquire_range);
                if (atk == kNoTarget || (fwm_ && u.fire_while_moving)) {
                    has_dest = true;
                    dx_dest = u.orders.front().tx;
                    dy_dest = u.orders.front().ty;
                }
                break;
            case OrderType::Patrol: {
                atk = acquire_target(u, u.acquire_range);
                if (atk == kNoTarget) {
                    Order& o = u.orders.front();
                    const Fixed ddx = o.tx - u.x, ddy = o.ty - u.y;
                    const bool lone_turn = o.lone;
                    Fixed near = lone_turn ? Fixed::from_raw(Fixed::kOne / 64) : u.radius + Fixed::from_ratio(1, 8);
                    bool skip = false;
                    static const bool kPatrolSkipOld = std::getenv("OMC_PATROL_SKIP_OLD") != nullptr;
                    if (lone_turn && !kPatrolSkipOld) {
                        Fixed v = top_speed(u);
                        if (acceleration_ && u.accel.raw() > 0 && u.cur_speed + u.accel * dt < v) v = u.cur_speed + u.accel * dt;
                        const Fixed reach = v * dt;
                        if (reach > near) {
                            near = reach;
                            skip = true;
                        }
                    }
                    if (skip ? ddx * ddx + ddy * ddy < near * near : ddx * ddx + ddy * ddy <= near * near) {
                        const Fixed sx = o.tx, sy = o.ty;
                        o.tx = o.px; o.ty = o.py;
                        o.px = sx; o.py = sy;
                        if (skip && (o.tx != u.x || o.ty != u.y)) u.facing = fixed_atan2(o.ty - u.y, o.tx - u.x);
                    }
                    has_dest = true;
                    dx_dest = o.tx;
                    dy_dest = o.ty;
                }
                break;
            }
            case OrderType::Idle:
            default:
                static const bool kAcquireLevelOld = std::getenv("OMC_ACQUIRE_LEVEL_OLD") != nullptr;
                if (u.is_worker || u.flees_when_attacked || (u.idle_hold && !kAcquireLevelOld)) break;
                {
                    static const bool kIdleWakeOld = std::getenv("OMC_IDLE_WAKE_OLD") != nullptr;
                    const bool woke = !kIdleWakeOld && u.idle_seen != tick_ - 1;
                    u.idle_seen = tick_;
                    atk = u.target == kNoTarget && !woke && !scan_due(u.id, tick_) ? kNoTarget : acquire_target(u, u.acquire_range);
                }
                if (atk != kNoTarget && autocast_first_ && autocast_first_(u.id)) atk = kNoTarget;
                if (leash_) {
                    if (!u.guarding) {
                        bool keep = false;
                        if (u.guard_set && leash_reset_.raw() > 0) {
                            const Fixed kx = u.x - u.guard_x, ky = u.y - u.guard_y;
                            keep = kx * kx + ky * ky <= leash_reset_ * leash_reset_;
                        }
                        if (!keep) { u.guard_x = u.x; u.guard_y = u.y; }
                        u.guard_set = true;
                        u.guarding = true;
                    }
                    if (u.stop_slide && u.cur_speed.raw() > 0 && !glide_guard_old()) {
                        u.guard_x = u.x;
                        u.guard_y = u.y;
                    }
                    if (atk != kNoTarget) {
                        const Fixed lx = units_[atk].x - u.guard_x, ly = units_[atk].y - u.guard_y;
                        const Fixed lr = leash_radius_.raw() > 0 ? leash_radius_ : u.acquire_range;
                        if (lx * lx + ly * ly > lr * lr)
                            atk = kNoTarget;
                    }
                    if (atk == kNoTarget) {
                        const Fixed hx = u.guard_x - u.x, hy = u.guard_y - u.y;
                        const Fixed slack = u.radius + Fixed::from_ratio(1, 8);
                        if (hx * hx + hy * hy > slack * slack) {
                            has_dest = true;
                            dx_dest = u.guard_x;
                            dy_dest = u.guard_y;
                        }
                    }
                }
                break;
        }
        if (leash_ && !u.orders.empty()) u.guarding = false;

        if (u.hold_fire) atk = kNoTarget;
        if (u.channel_lock.raw() > 0) atk = kNoTarget;

        if (behavior_rooted(u)) can_move = false;
        if (backswing_ && u.backswing_timer.raw() > 0) can_move = false;
        if (backswing_ && u.windup_timer.raw() > 0 && !(fwm_ && u.fire_while_moving)) can_move = false;
        if (u.burrowed) can_move = false;

        u.target = atk;

        if (atk != kNoTarget && atk < units_.size() && units_[atk].alive && !untargetable(units_[atk]) &&
            !hidden_from(u.player, units_[atk])) {
            Unit& tgt = units_[atk];
            Fixed w_dmg = u.wpn_damage, w_per = u.wpn_period, w_rng = u.wpn_range;
            const Fixed w_rng_bonus = weapon_range_bonus(u);
            Fixed w_min = u.wpn_min_range;
            uint32_t w_battr = u.wpn_bonus_attr;
            Fixed w_bamt = u.wpn_bonus_amount;
            Fixed w_dp = u.wpn_damage_point;
            Fixed w_bs = u.wpn_backswing;
            Fixed w_ps = u.wpn_projectile_speed;
            int w_hits = u.wpn_hits;
            Fixed w_ar = u.wpn_armor_reduction;
            Fixed w_arc = u.wpn_fire_arc;
            Fixed w_rd0 = u.wpn_random_delay_min, w_rd1 = u.wpn_random_delay_max;
            std::uint8_t w_slot = 0;
            const uint32_t plane_bit = tgt.flying ? 2u : 1u;
            const bool w1_cov = !weapon_disabled(u, u.wpn_tag) && (u.wpn_target_filter & plane_bit) != 0;
            const bool w2_cov = !weapon_disabled(u, u.wpn2_tag) && u.wpn2_damage.raw() > 0 &&
                                (u.wpn2_target_filter & plane_bit) != 0;
            if (w2_cov && (!w1_cov || u.wpn2_range > u.wpn_range)) {
                w_dmg = u.wpn2_damage;
                w_per = u.wpn2_period;
                w_rng = u.wpn2_range;
                w_min = u.wpn2_min_range;
                w_battr = u.wpn2_bonus_attr;
                w_bamt = u.wpn2_bonus_amount;
                w_dp = u.wpn2_damage_point;
                w_bs = u.wpn2_backswing;
                w_ps = u.wpn2_projectile_speed;
                w_hits = u.wpn2_hits;
                w_ar = u.wpn2_armor_reduction;
                w_arc = u.wpn2_fire_arc;
                w_rd0 = u.wpn2_random_delay_min;
                w_rd1 = u.wpn2_random_delay_max;
                w_slot = 1;
            }
            const bool can_hit_plane = w1_cov || w2_cov;
            const bool w_melee = w_slot == 1 ? u.wpn2_melee : u.wpn_melee;
            Fixed eff_rng = w_rng + w_rng_bonus + (w_melee ? Fixed() : ranged_range_bonus(u));
            if (eff_rng.raw() < 0) eff_rng = Fixed();
            Fixed reach = eff_rng + u.radius + tgt.radius;
            const Fixed d2 = dist2(u, tgt);
            const bool zone_ok =
                u.zone_radius.raw() <= 0 ||
                (!tgt.flying && (tgt.x - u.zone_x) * (tgt.x - u.zone_x) +
                                        (tgt.y - u.zone_y) * (tgt.y - u.zone_y) <=
                                    u.zone_radius * u.zone_radius);
            const Fixed w_min_reach = w_min + u.radius + tgt.radius;
            const bool min_ok = w_min.raw() <= 0 ||
                                (min_range_by_footprint(tgt) ? footprint_gap(tgt, u.x, u.y) >= w_min + u.radius
                                                             : d2 >= w_min_reach * w_min_reach);
            bool in_range = can_hit_plane && d2 <= sq(reach) && min_ok && zone_ok;
            if (w_slot == 1 && u.wpn2_close_range.raw() > 0 && d2 < u.wpn2_close_range * u.wpn2_close_range) w_ps = Fixed();
            if (in_range) {
                static const bool kAimHoldOld = std::getenv("OMC_AIM_HOLD_OLD") != nullptr;
                const bool aim_hold = !kAimHoldOld && turret_aim_pending(u.id);
                const bool facing_ok = aim_hold ? false
                                       : (turret_aim_ && turn_limit_ && u.turret_rate.raw() > 0) ? advance_turret(u, tgt.x, tgt.y, w_arc)
                                                                                                  : advance_turn(u, tgt.x, tgt.y, w_arc);
                if (facing_ok && u.cooldown.raw() == 0 && w_dmg.raw() > 0 && !power_disabled(u) &&
                    !attack_suppressed(u) && weapon_tree_ready(u, tgt.id, w_slot)) {
                    for (size_t bi = 0; bi < u.behaviors.size();) {
                        if (!u.behaviors[bi].remove_when_firing) {
                            ++bi;
                            continue;
                        }
                        static const bool kFinalOld = std::getenv("OMC_FIRING_FINAL_OLD") != nullptr;
                        if (!kFinalOld) {
                            end_behavior(u, u.behaviors[bi]);
                            queue_behavior_final(u, u.behaviors[bi]);
                        }
                        u.behaviors.erase(u.behaviors.begin() + long(bi));
                    }
                    if (attack_windup_ && w_dp.raw() > 0) {
                        u.windup_timer = w_dp;
                        u.windup_total = w_dp;
                        u.windup_target = tgt.id;
                        u.windup_dmg = w_dmg;
                        u.windup_bs = w_bs;
                        u.windup_slot = w_slot;
                        {
                            const Fixed slop = w_slot == 1 ? u.wpn2_range_slop : u.wpn_range_slop;
                            u.windup_reach = (slop.raw() >= 0 && w_rng.raw() > 0) ? w_rng + slop : Fixed();
                        }
                        u.windup_ar = w_ar;
                        u.windup_hits = w_hits;
                        u.windup_battr = w_battr;
                        u.windup_bamt = w_bamt;
                        u.windup_ps = projectile_travel_ ? w_ps : Fixed();
                    } else if (projectile_travel_ && w_ps.raw() > 0) {
                        queue_projectile(u.id, u.x, u.y, tgt.id, w_ps, w_dmg, w_battr, w_bamt, w_ar, w_hits,
                                         w_slot);
                    } else {
                        apply_weapon_fire(u.id, tgt.id, w_dmg, w_battr, w_bamt, w_hits, w_ar, w_slot);
                    }
                    if (launch_log_.size() < 4096) launch_log_.push_back({u.id, tgt.id, w_slot});
                    u.cooldown = reload_after_shot(u, w_per, w_rd0, w_rd1) - u.cd_carry;
                    if (u.cooldown.raw() < 0) u.cooldown = Fixed();
                    u.cd_carry = Fixed();
                    const bool shot_pending = attack_windup_ && w_dp.raw() > 0;
                    if (backswing_ && !shot_pending) u.backswing_timer = w_bs;
                }
                if (fwm_ && u.fire_while_moving && has_dest && can_move)
                    move_unit_toward(u, dx_dest, dy_dest, move_step(u, dt));
            } else if (can_move) {
                if (fwm_ && u.fire_while_moving && has_dest)
                    move_unit_toward(u, dx_dest, dy_dest, move_step(u, dt));
                else
                    move_unit_toward(u, tgt.x, tgt.y, move_step(u, dt));
            }
        } else if (has_dest && can_move) {
            const Fixed bx = dx_dest - u.x, by = dy_dest - u.y;
            const bool on_point = !u.orders.empty() && u.orders.front().on_point;
            const bool lone_goal = !u.orders.empty() && u.orders.front().lone &&
                                   (u.orders.front().type == OrderType::Move ||
                                    u.orders.front().type == OrderType::Patrol) &&
                                   !u.orders.front().contact && dx_dest == u.orders.front().tx &&
                                   dy_dest == u.orders.front().ty;
            const Fixed left = isqrt(bx * bx + by * by) - ((lone_goal || on_point) ? Fixed() : arrival_near(u));
            static const bool kPatrolBrakeOld = std::getenv("OMC_PATROL_BRAKE_OLD") != nullptr;
            const bool patrol_leg = !kPatrolBrakeOld && !u.orders.empty() && u.orders.front().type == OrderType::Patrol;
            Fixed st = move_step(u, dt, patrol_leg ? Fixed::from_raw(-1) : (left.raw() > 0 ? left : Fixed()));
            static const bool kExactArrival = std::getenv("OMC_MOVE_EXACT_ARRIVAL") != nullptr;
            const bool exact = kExactArrival || on_point || (lone_goal && patrol_leg) || (!u.orders.empty() && u.orders.front().exact_arrival);
            if (exact && left.raw() > 0 && st > left) st = left;
            move_unit_toward(u, dx_dest, dy_dest, st);
        }
    }
    grid_live_ = false;
    step_bunker_fire(dt);

    static const bool kBlindOld = std::getenv("OMC_BLIND_EFFECTS_OLD") != nullptr;
    if (!kBlindOld)
        for (Unit& dead : units_) {
            if (dead.alive || dead.death_finals_fired || dead.behaviors.empty()) continue;
            dead.death_finals_fired = true;
            for (const BehaviorInstance& bi : dead.behaviors) {
                if (bi.permanent || bi.timer.raw() > 0) queue_behavior_final(dead, bi);
                if (bi.innate && bi.fx_death != kNoEffect && dead.death_code < 16 &&
                    !(bi.death_off & (1u << dead.death_code)) && innate_enabled(dead, bi))
                    behavior_fx_.push_back({bi.fx_death, dead.id, bi.fx_caster, bi.fx_origin, Fixed(), Fixed(), false, 0, true});
            }
        }
    for (int round = 0; round < 8 && !behavior_fx_.empty(); ++round) {
        std::vector<BehaviorFx> fx;
        fx.swap(behavior_fx_);
        for (const BehaviorFx& f : fx) {
            if (f.holder >= units_.size() || (!units_[f.holder].alive && !f.holder_dead)) continue;
            EffectContext c;
            c.source = f.caster;
            c.target = f.holder;
            c.holder = f.holder;
            static const bool kFinalFramesOld = std::getenv("OMC_ORDER_FRAME_OLD") != nullptr;
            if (!kFinalFramesOld) {
                c.frames[0] = f.f0;
                c.frames[1] = f.f1;
            }
            if (f.frame_tag != 0) {
                if (!kFinalFramesOld) c.frames[1] = c.frames[0];
                c.frames[0].tag = f.frame_tag;
                c.frames[0].unit = f.holder;
                c.frames[0].x = units_[f.holder].x;
                c.frames[0].y = units_[f.holder].y;
            }
            c.origin = f.origin;
            c.sx = c.tx = units_[f.holder].x;
            c.sy = c.ty = units_[f.holder].y;
            c.cast_x = f.px;
            c.cast_y = f.py;
            c.has_cast_point = f.has_point;
            execute_effect(f.ref, c);
        }
    }
    for (std::size_t k = 0; k < delayed_spawns_.size();) {
        delayed_spawns_[k].delay = delayed_spawns_[k].delay - dt;
        if (delayed_spawns_[k].delay.raw() > 0) {
            ++k;
            continue;
        }
        pending_spawns_.push_back(delayed_spawns_[k]);
        delayed_spawns_.erase(delayed_spawns_.begin() + long(k));
    }
    if (!pending_spawns_.empty()) {
        static const int DX[8] = {1, 1, 0, -1, -1, -1, 0, 1};
        static const int DY[8] = {0, 1, 1, 1, 0, -1, -1, -1};
        std::vector<PendingSpawn> spawn_batch;
        spawn_batch.swap(pending_spawns_);
        struct SpawnFx { EffectRef fx; uint32_t source, unit; int32_t origin; Fixed cx, cy; bool has_point; EffectFrame f0, f1; };
        std::vector<SpawnFx> spawn_fx;
        for (const PendingSpawn& ps : spawn_batch) {
            if (ps.proto < 0 || size_t(ps.proto) >= spawn_protos_.size()) continue;
            for (int i = 0; i < ps.count; ++i) {
                Unit s = spawn_protos_[ps.proto];
                s.player = ps.owner;
                s.spawn_parent = ps.parent;
                s.larva_injected = ps.injected;
                const bool is_shade = ps.phase_link != kNoTarget;
                const bool exact = is_shade || ps.gather_node != kNoTarget || ps.exact_point;
                const std::vector<std::pair<Fixed, Fixed>>* table =
                    (!exact && ps.proto >= 0 && ps.proto < int32_t(spawn_offsets_.size()) &&
                     !spawn_offsets_[std::size_t(ps.proto)].empty())
                        ? &spawn_offsets_[std::size_t(ps.proto)]
                        : nullptr;
                if (table) {
                    int slot = i;
                    if (ps.parent != kNoTarget) {
                        std::vector<bool> used(table->size(), false);
                        for (const Unit& c : units_)
                            if (c.alive && c.spawn_parent == ps.parent && c.spawn_slot >= 0 &&
                                std::size_t(c.spawn_slot) < used.size())
                                used[std::size_t(c.spawn_slot)] = true;
                        slot = 0;
                        while (std::size_t(slot) < used.size() && used[std::size_t(slot)]) ++slot;
                    }
                    s.spawn_slot = int32_t(std::size_t(slot) % table->size());
                    const std::pair<Fixed, Fixed>& o = (*table)[std::size_t(s.spawn_slot)];
                    s.x = ps.x + o.first;
                    s.y = ps.y + o.second;
                    if (spawn_open_spot_ && !s.flying)
                        nearest_open_spot(s.x, s.y, s.inner_radius.raw() > 0 ? s.inner_radius : s.radius);
                } else if (!exact && ps.range.raw() > 0) {
                    Fixed dx, dy;
                    for (int tries = 0; tries < 8; ++tries) {
                        dx = ps.range * Fixed::from_ratio(int(rng_.below(2001)) - 1000, 1000);
                        dy = ps.range * Fixed::from_ratio(int(rng_.below(2001)) - 1000, 1000);
                        if (dx * dx + dy * dy <= ps.range * ps.range) break;
                        if (tries == 7) { dx = dx * Fixed::from_ratio(7, 10); dy = dy * Fixed::from_ratio(7, 10); }
                    }
                    s.x = ps.x + dx;
                    s.y = ps.y + dy;
                } else {
                    s.x = exact ? ps.x : ps.x + Fixed::from_int(DX[i & 7]);
                    s.y = exact ? ps.y : ps.y + Fixed::from_int(DY[i & 7]);
                }
                s.alive = true;
                if (ps.face_source) {
                    s.facing = ps.facing;
                    static const bool kSetFacingOld = std::getenv("OMC_SET_FACING_OLD") != nullptr;
                    if (!kSetFacingOld) s.facing_random = false;
                }
                if (ps.gather_node != kNoTarget) {
                    s.gather_target = ps.gather_node;
                    s.home_depot = ps.depot;
                }
                const uint32_t sid = add_unit(s);
                if (ps.select_from != kNoTarget) selection_handoffs_.push_back({ps.select_from, sid, ps.select_groups});
                if (ps.gather_node != kNoTarget) issue(sid, Order{OrderType::Gather});
                if (ps.fx != kNoEffect)
                    spawn_fx.push_back({ps.fx, ps.fx_source, sid, ps.owner, ps.cast_x, ps.cast_y, ps.has_cast_point, ps.frame0, ps.frame1});
                if (is_shade && ps.phase_link < units_.size()) {
                    units_[ps.phase_link].phase_shade = sid;
                    Order shade_move{OrderType::Move, ps.move_x, ps.move_y};
                    static const bool kShadePointOld = std::getenv("OMC_ISSUE_POINT_OLD") != nullptr;
                    shade_move.on_point = !kShadePointOld;
                    issue(sid, shade_move);
                }
            }
        }
        for (const SpawnFx& f : spawn_fx) {
            if (f.unit >= units_.size() || !units_[f.unit].alive) continue;
            EffectContext c;
            c.source = f.source;
            c.target = f.unit;
            c.frames[0] = f.f0;
            c.frames[1] = f.f1;
            c.origin = f.source < units_.size() ? units_[f.source].player : f.origin;
            c.tx = units_[f.unit].x;
            c.ty = units_[f.unit].y;
            if (f.source < units_.size()) { c.sx = units_[f.source].x; c.sy = units_[f.source].y; }
            else { c.sx = c.tx; c.sy = c.ty; }
            c.cast_x = f.cx;
            c.cast_y = f.cy;
            c.has_cast_point = f.has_point;
            execute_effect(f.fx, c);
        }
    }
    if (!pending_addon_bodies_.empty()) {
        std::vector<uint32_t> hosts;
        hosts.swap(pending_addon_bodies_);
        for (uint32_t b : hosts) spawn_addon_body(b);
    }

    if (acceleration_) {
        static const bool kStopGlideOld = std::getenv("OMC_STOP_GLIDE_OLD") != nullptr;
        for (Unit& u : units_) {
            const bool holds = !hold_glide_old() && !u.orders.empty() && u.orders.size() == 1 &&
                               u.orders.front().type == OrderType::HoldPosition;
            if (u.alive && !u.moving_now && u.cur_speed.raw() > 0) {
                Fixed d = u.decel.raw() > 0 ? u.decel : u.accel;
                if (!u.behaviors.empty()) d = d * behavior_decel_mult(u);
                u.cur_speed = u.cur_speed - d * dt;
                if (u.cur_speed.raw() < 0) u.cur_speed = Fixed();
                if (!kStopGlideOld && u.stop_slide && (u.orders.empty() || holds) && !u.burrowed && !u.loaded &&
                    u.cur_speed.raw() > 0)
                    glide_idle(u, u.cur_speed * dt);
            }
            if (u.moving_now || u.cur_speed.raw() == 0 || (!u.orders.empty() && !holds)) u.stop_slide = false;
            u.moving_now = false;
        }
    }
    step_builder_fidget(dt);
    release_after_build();
    apply_separation();
    if (unstick_bodies_) unstick_bodies();
    in_step_ = false;
    ++tick_;
}

void World::unstick_bodies() {
    if (!nav_.configured() || !nav_.has_blocked()) return;
    static const bool kUprootOld = std::getenv("OMC_UPROOT_RELEASE_OLD") != nullptr;
    for (Unit& u : units_) {
        if (!u.alive || u.flying || u.loaded || u.in_gas_structure || u.burrowed || u.walks_cliffs || u.train_morphs_self ||
            u.speed.raw() <= 0 || u.construct_target != kNoTarget || (!kUprootOld && is_morphing(u.id))) {
            u.block_ticks = 0;
            continue;
        }
        int cx = 0, cy = 0;
        nav_.to_cell(u.x, u.y, cx, cy);
        bool blocked = nav_.in_bounds(cx, cy) && nav_.is_blocked_cell(cx, cy);
        if (blocked && u.crushes_ff && nav_.has_ff() && nav_.is_ff_cell(cx, cy)) blocked = false;
        if (blocked && cliff_leap_ && u.can_jump && nav_.is_cliff_cell(cx, cy)) blocked = false;
        if (blocked && nav_.has_cuts() && nav_.in_wide_cut_open(cx, cy, u.x, u.y)) blocked = false;
        if (!blocked) {
            u.block_ticks = 0;
            continue;
        }
        if (++u.block_ticks < kTicksPerSecond) continue;
        u.block_ticks = 0;
        Fixed x = u.x, y = u.y;
        if (!nearest_open_spot(x, y, wall_fit_radius_old() ? (u.inner_radius.raw() > 0 ? u.inner_radius : u.radius) : wall_fit_radius(u))) continue;
        u.x = x;
        u.y = y;
        grid_touch(u);
        u.path.clear();
        u.path_next = 0;
    }
}

bool World::state_hash_wide_old() {
    static const bool kOld = std::getenv("OMC_STATE_HASH_WIDE_OLD") != nullptr;
    return kOld;
}

uint64_t World::state_hash() const { return state_hash_marked(nullptr); }

std::vector<HashMark> World::state_hash_sections() const {
    std::vector<HashMark> marks;
    state_hash_marked(&marks);
    return marks;
}

uint64_t World::state_hash_marked(std::vector<HashMark>* marks) const {
    auto mix = [](uint64_t h, uint64_t v) {
        h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
        return h;
    };
    uint64_t h = 1469598103934665603ull;
    auto mark = [&](uint32_t section, uint32_t unit) {
        if (marks) marks->push_back(HashMark{section, unit, h});
    };
    h = mix(h, uint64_t(tick_));
    h = mix(h, rng_.state());
    if (fog_acquire_) h = mix(h, 0xF06Au);
    mark(kHashSectionHeader, kNoTarget);
    for (const StatModInstance& m : stat_mods_) {
        h = mix(h, m.target);
        h = mix(h, uint32_t(m.stat));
        h = mix(h, uint32_t(m.delta.raw()));
        h = mix(h, uint32_t(m.timer.raw()));
    }
    for (const KnockImpulse& im : knockbacks_) {
        h = mix(h, im.target);
        h = mix(h, uint32_t(im.remaining.raw()));
    }
    for (const ForceFieldInstance& ff : force_fields_) {
        h = mix(h, uint32_t(ff.x.raw()));
        h = mix(h, uint32_t(ff.y.raw()));
        h = mix(h, uint32_t(ff.timer.raw()));
    }
    for (const ChargePool& p : charge_pools_) {
        h = mix(h, uint32_t(p.player));
        h = mix(h, uint32_t(p.count));
        h = mix(h, uint32_t(p.next_tick));
        for (char ch : p.link) h = mix(h, uint32_t(static_cast<unsigned char>(ch)));
    }
    mark(kHashSectionEffects, kNoTarget);
    if (cooldown_paused_mask_) h = mix(h, cooldown_paused_mask_);
    if (restrictions_off_mask_) h = mix(h, restrictions_off_mask_ ^ 0x85ebca6bu);
    if (charge_paused_mask_) h = mix(h, charge_paused_mask_ ^ 0x9e3779b9u);
    if (!script_revealers_.empty()) {
        h = mix(h, uint32_t(script_revealers_.size()));
        for (const ScriptRevealer& r : script_revealers_) {
            h = mix(h, uint32_t(r.player));
            h = mix(h, uint32_t((r.enabled ? 1u : 0u) | (r.removed ? 2u : 0u)));
        }
    }
    if (!unit_disallowed_.empty()) {
        std::vector<std::string> keys(unit_disallowed_.begin(), unit_disallowed_.end());
        std::sort(keys.begin(), keys.end());
        for (const std::string& k : keys) {
            for (char ch : k) h = mix(h, uint32_t(static_cast<unsigned char>(ch)));
            h = mix(h, 0x7cu);
        }
    }
    mark(kHashSectionScript, kNoTarget);
    for (const Carrier& c : carriers_) {
        h = mix(h, c.carrier);
        h = mix(h, uint32_t(c.count));
        h = mix(h, uint32_t(c.count_max));
        h = mix(h, uint32_t(c.build_timer.raw()));
        h = mix(h, uint32_t(c.queued));
        for (uint32_t id : c.wing) h = mix(h, id);
    }
    for (const Nova& n : novas_) {
        if (!n.active) continue;
        h = mix(h, uint32_t(n.x.raw()));
        h = mix(h, uint32_t(n.y.raw()));
        h = mix(h, uint32_t(n.remaining.raw()));
        h = mix(h, uint32_t(n.damage.raw()));
        h = mix(h, uint32_t(n.owner));
    }
    mark(kHashSectionCarriers, kNoTarget);
    if (!researched_.empty()) {
        std::vector<int32_t> players;
        players.reserve(researched_.size());
        for (const auto& kv : researched_) players.push_back(kv.first);
        std::sort(players.begin(), players.end());
        for (int32_t p : players) {
            h = mix(h, 0xE5EAu);
            h = mix(h, uint32_t(p));
            for (const std::string& id : researched_.at(p)) h = mix(h, type_identity(id));
        }
    }
    for (const PendingResearch& p : research_pending_) {
        h = mix(h, 0xE5EBu);
        h = mix(h, uint32_t(p.player));
        h = mix(h, type_identity(p.id));
        h = mix(h, uint32_t(p.timer.raw()));
    }
    mark(kHashSectionResearch, kNoTarget);
    auto mix_order_queue = [&](uint64_t& to, const Order& o) {
        if (o.walk_in) to = mix(to, 0x3A1Cu);
        if (o.pay_due && (o.pay.charge_use != 0 || o.pay.wait))
            to = mix(to, 0xC4A6u ^ (uint32_t(o.pay.charge_use) << 1) ^ (o.pay.wait ? 1u : 0u));
        if (o.type == OrderType::Deferred && o.ability < deferred_cmds_.size())
            for (char ch : deferred_cmds_[o.ability]) to = mix(to, uint32_t(static_cast<unsigned char>(ch)));
    };
    for (const Unit& u : units_) {
        h = mix(h, u.id);
        h = mix(h, uint32_t(u.player));
        h = mix(h, uint32_t(u.x.raw()));
        h = mix(h, uint32_t(u.y.raw()));
        h = mix(h, uint32_t(u.push_release));
        h = mix(h, uint32_t(u.has_anchor));
        h = mix(h, uint32_t(u.anchor_x.raw()));
        h = mix(h, uint32_t(u.anchor_y.raw()));
        h = mix(h, uint32_t(u.push_dir_x.raw()));
        h = mix(h, uint32_t(u.push_dir_y.raw()));
        h = mix(h, uint32_t(u.ever_ordered));
        if (u.fly_hdg_set) {
            h = mix(h, 0xF1D6u);
            h = mix(h, uint32_t(u.fly_hdg.raw()));
        }
        for (const Order& o : u.orders) {
            h = mix(h, uint32_t(o.type));
            h = mix(h, uint32_t(o.tx.raw()));
            h = mix(h, uint32_t(o.ty.raw()));
            h = mix(h, o.target);
            h = mix(h, o.ability);
            h = mix(h, uint32_t(o.px.raw()));
            h = mix(h, uint32_t(o.py.raw()));
            if (o.phase != 0) {
                h = mix(h, 0xFA5Eu ^ o.phase);
                h = mix(h, uint32_t(o.phase_left.raw()));
            }
            if (o.pay_due) {
                h = mix(h, 0xCA57u);
                h = mix(h, uint32_t(o.pay.energy.raw()));
                h = mix(h, uint32_t(o.pay.life.raw()));
                h = mix(h, uint32_t(o.pay.cooldown.raw()));
                h = mix(h, uint32_t(o.pay.charge));
            }
            if (!state_hash_wide_old()) mix_order_queue(h, o);
        }
        if (!u.after_build.empty() && !state_hash_wide_old()) {
            h = mix(h, 0xAF7Bu ^ uint32_t(u.after_build.size()));
            for (const Order& o : u.after_build) {
                h = mix(h, uint32_t(o.type));
                h = mix(h, uint32_t(o.tx.raw()));
                h = mix(h, uint32_t(o.ty.raw()));
                h = mix(h, o.target);
                h = mix(h, o.ability);
                h = mix(h, uint32_t(o.px.raw()));
                h = mix(h, uint32_t(o.py.raw()));
                mix_order_queue(h, o);
            }
        }
        if (u.orders_held && !state_hash_wide_old() && !queue_behind_land_old()) h = mix(h, 0x401Du);
        if (u.land_wait && !state_hash_wide_old()) {
            h = mix(h, 0x1A4Eu);
            h = mix(h, uint32_t(u.land_x.raw()));
            h = mix(h, uint32_t(u.land_y.raw()));
            if (u.land_addon != 0) h = mix(h, 0xADD0u + uint32_t(u.land_addon));
        }
        if (!u.catalog_id.empty()) h = mix(h, type_identity(u.catalog_id));
        if (u.type_id != 0) h = mix(h, uint32_t(u.type_id));
        if (u.addon != kAddonNone) h = mix(h, uint32_t(u.addon) ^ 0xADD0u);
        if (u.addon_body != kNoTarget) h = mix(h, u.addon_body ^ 0xADDB0D1Eu);
        if (u.addon_body_kind != 0) h = mix(h, u.addon_host ^ (uint32_t(u.addon_body_kind) << 28));
        if (u.has_rally) {
            h = mix(h, uint32_t(u.rally_x.raw()));
            h = mix(h, uint32_t(u.rally_y.raw()));
        }
        if (u.has_worker_rally) {
            h = mix(h, 0xA17Au ^ uint32_t(u.worker_rally_x.raw()));
            h = mix(h, uint32_t(u.worker_rally_y.raw()));
        }
        if (u.air_expand) { h = mix(h, 0xA13Eu); h = mix(h, uint32_t(u.air_expand)); }
        h = mix(h, uint32_t(u.hp.raw()));
        h = mix(h, uint32_t(u.shields.raw()));
        h = mix(h, uint32_t(u.cooldown.raw()));
        h = mix(h, u.target);
        h = mix(h, u.alive ? 1u : 0u);
        h = mix(h, u.flying ? 2u : 0u);
        if (u.lowered) h = mix(h, 0x10ED0u);
        if (u.land_pending) {
            h = mix(h, 0x1A4Du);
            h = mix(h, uint32_t(u.land_x.raw()));
            h = mix(h, uint32_t(u.land_y.raw()));
            h = mix(h, uint32_t(u.land_timer.raw()));
            if (u.land_addon != 0) h = mix(h, 0xADD0u + uint32_t(u.land_addon));
        }
        h = mix(h, uint32_t(u.resource_left));
        h = mix(h, uint32_t(u.carrying));
        h = mix(h, uint32_t(u.mine_cd.raw()));
        if (u.return_cd.raw() != 0) h = mix(h, uint32_t(u.return_cd.raw()));
        h = mix(h, u.gather_target);
        if (u.is_gas) h = mix(h, 0x6A5Eu);
        if (u.gathers_gas) h = mix(h, 0x6A5Fu);
        if (u.supply_uses.raw() != 0) h = mix(h, uint32_t(u.supply_uses.raw()) ^ 0x50F1u);
        if (u.supply_provides.raw() != 0) h = mix(h, uint32_t(u.supply_provides.raw()) ^ 0x50F2u);
        h = mix(h, uint64_t(u.xp));
        h = mix(h, uint32_t(u.level));
        h = mix(h, uint32_t(u.hp_max.raw()));
        if (u.barrier_max.raw() > 0) {
            h = mix(h, uint32_t(u.barrier.raw()));
            h = mix(h, uint32_t(u.barrier_cd.raw()));
            if (u.barrier_t.raw() > 0) h = mix(h, uint32_t(u.barrier_t.raw()) ^ 0xBA11u);
        }
        if (u.buff_timer.raw() != 0) {
            h = mix(h, uint32_t(u.buff_timer.raw()));
            h = mix(h, uint32_t(u.buff_damage.raw()));
        }
        if (turn_limit_) h = mix(h, uint32_t(u.facing.raw()));
        if (acceleration_) h = mix(h, uint32_t(u.cur_speed.raw()));
        if (leash_) {
            h = mix(h, uint32_t(u.guard_x.raw()));
            h = mix(h, uint32_t(u.guard_y.raw()));
            h = mix(h, u.guarding ? 1u : 0u);
            if (u.guard_set) h = mix(h, 2u);
        }
        if (u.reveal_timer.raw() > 0) {
            h = mix(h, uint32_t(u.reveal_timer.raw()));
            h = mix(h, uint32_t(u.reveal_to));
        }
        if (u.help_cd.raw() > 0) h = mix(h, uint32_t(u.help_cd.raw()));
        if (u.repair_life.raw() > 0) {
            h = mix(h, uint32_t(u.repair_life.raw()));
            h = mix(h, uint32_t(u.repair_paid_m));
            h = mix(h, uint32_t(u.repair_paid_g));
        }
        if (u.unload_ring >= 0) {
            h = mix(h, uint32_t(u.unload_ring));
            h = mix(h, uint32_t(u.unload_timer.raw()));
        }
        if (u.cast_prep.raw() > 0) {
            h = mix(h, uint32_t(u.cast_prep.raw()));
            h = mix(h, uint32_t(u.cast_prep_ability));
        }
        for (const Unit::DeferredCooldown& d : u.defer_cd) {
            h = mix(h, 0xDEFC0DEu);
            h = mix(h, uint32_t(d.slot));
            h = mix(h, uint32_t(d.duration.raw()));
        }
        if (u.windup_timer.raw() > 0) {
            h = mix(h, uint32_t(u.windup_timer.raw()));
            h = mix(h, u.windup_target);
            h = mix(h, uint32_t(u.windup_dmg.raw()));
            h = mix(h, u.windup_battr);
            h = mix(h, uint32_t(u.windup_bamt.raw()));
            h = mix(h, uint32_t(u.windup_ps.raw()));
            h = mix(h, uint32_t(u.windup_ar.raw()));
            h = mix(h, uint32_t(u.windup_hits));
        }
        if (u.backswing_timer.raw() > 0) h = mix(h, uint32_t(u.backswing_timer.raw()));
        if (turret_aim_ && u.turret_set) h = mix(h, uint32_t(u.turret_facing.raw()));
        for (const BehaviorInstance& b : u.behaviors)
            if (b.scan_bonus.raw() != 0) h = mix(h, uint32_t(b.scan_bonus.raw()));
        if (u.constructing) {
            h = mix(h, uint32_t(u.build_progress.raw()));
            h = mix(h, uint32_t(u.build_time.raw()));
            if (exact_build_progress_) h = mix(h, uint32_t(u.build_elapsed.raw()));
            if (u.needs_builder) h = mix(h, u.builder);
        }
        if (u.construct_target != kNoTarget) h = mix(h, u.construct_target);
        if (u.addon_building != 0) {
            h = mix(h, uint32_t(u.addon_building));
            h = mix(h, uint32_t(u.addon_build_left.raw()));
        }
        if (u.flee_from != kNoTarget) h = mix(h, u.flee_from);
        if (u.energy_max.raw() != 0) h = mix(h, uint32_t(u.energy.raw()));
        for (const auto& cd : u.ability_cd) {
            h = mix(h, uint32_t(cd.first));
            h = mix(h, uint32_t(cd.second.raw()));
        }
        if (u.cloaked) h = mix(h, 0xC10Au);
        if (u.hold_fire) h = mix(h, 0x40F1u);
        if (u.channel_lock.raw() > 0) h = mix(h, uint32_t(u.channel_lock.raw()) ^ 0x6C0Cu);
        if (u.chrono_timer.raw() != 0) h = mix(h, uint32_t(u.chrono_timer.raw()));
        if (u.shields_max.raw() != 0) h = mix(h, uint32_t(u.shields_max.raw()));
        if (u.shield_regen_rate.raw() > 0 && u.shields_max.raw() > 0)
            h = mix(h, uint32_t(u.shield_since_hit.raw()));
        if (u.life_regen_delay.raw() > 0) h = mix(h, uint32_t(u.life_since_hit.raw()));
        if (u.stall_ticks != 0) h = mix(h, 0x7033u ^ (uint32_t(u.stall_ticks) << 16) ^ uint32_t(u.stall_dist.raw()));
        if (u.chain_ticks != 0) h = mix(h, 0x7034u ^ (uint32_t(u.chain_ticks) << 16) ^ uint32_t(u.chain_best.raw()));
        if (u.leg_ticks != 0) h = mix(h, 0x7035u ^ (uint32_t(u.leg_ticks) << 16) ^ uint32_t(u.leg_best.raw()));
        if (u.atk_speed_mult.raw() != Fixed::from_int(1).raw())
            h = mix(h, uint32_t(u.atk_speed_mult.raw()));
        if (u.damage_reduction.raw() != 0) h = mix(h, uint32_t(u.damage_reduction.raw()));
        if (u.armor.raw() != 0) { h = mix(h, 0xA401u); h = mix(h, uint32_t(u.armor.raw())); }
        if (u.shield_armor.raw() != 0) { h = mix(h, 0xA402u); h = mix(h, uint32_t(u.shield_armor.raw())); }
        if (u.speed.raw() != 0) { h = mix(h, 0xA403u); h = mix(h, uint32_t(u.speed.raw())); }
        if (u.wpn_damage.raw() != 0) { h = mix(h, 0xA404u); h = mix(h, uint32_t(u.wpn_damage.raw())); }
        if (u.wpn_range.raw() != 0) { h = mix(h, 0xA405u); h = mix(h, uint32_t(u.wpn_range.raw())); }
        if (u.wpn_period.raw() != 0) { h = mix(h, 0xA406u); h = mix(h, uint32_t(u.wpn_period.raw())); }
        if (u.wpn2_damage.raw() != 0) { h = mix(h, 0xA407u); h = mix(h, uint32_t(u.wpn2_damage.raw())); }
        if (u.wpn2_range.raw() != 0) { h = mix(h, 0xA408u); h = mix(h, uint32_t(u.wpn2_range.raw())); }
        if (u.wpn2_period.raw() != 0) { h = mix(h, 0xA409u); h = mix(h, uint32_t(u.wpn2_period.raw())); }
        if (u.energy_max.raw() != 0) { h = mix(h, 0xA40Au); h = mix(h, uint32_t(u.energy_max.raw())); }
        if (u.wpn_bonus_attr != 0) { h = mix(h, 0xA40Bu); h = mix(h, uint32_t(u.wpn_bonus_attr)); }
        if (u.wpn_bonus_amount.raw() != 0) { h = mix(h, 0xA40Cu); h = mix(h, uint32_t(u.wpn_bonus_amount.raw())); }
        if (u.dmg_fraction.raw() != Fixed::from_int(1).raw()) h = mix(h, uint32_t(u.dmg_fraction.raw()));
        if (u.kills != 0) h = mix(h, uint32_t(u.kills) ^ 0x4B11u);
        if (u.deals_no_damage) h = mix(h, 0x11A11Fu);
        if (u.dmg_clamp_max.raw() != 0) h = mix(h, uint32_t(u.dmg_clamp_max.raw()));
        if (u.dmg_minimum.raw() != 0) h = mix(h, uint32_t(u.dmg_minimum.raw()));
        if (u.aura_reduction.raw() != 0) h = mix(h, uint32_t(u.aura_reduction.raw()));
        if (u.needs_power) h = mix(h, u.powered ? 0x50E1u : 0x50E0u);
        if (u.burns_down && u.burn_timer.raw() > 0) h = mix(h, uint32_t(u.burn_timer.raw()));
        if (u.loaded) { h = mix(h, 0x10ADu); h = mix(h, u.transport_id); }
        if (u.burrowed) h = mix(h, 0xB020u);
        if (u.in_gas_structure) h = mix(h, 0x6A51u);
        if (u.burrowed_wpn_on) h = mix(h, 0xB021u);
        if (u.field_cloaked) h = mix(h, 0xC10Bu);
        if (u.time_life.raw() > 0) h = mix(h, uint32_t(u.time_life.raw()));
        if (u.phase_timer.raw() > 0) h = mix(h, uint32_t(u.phase_timer.raw()) ^ 0xADE7u);
        if (u.build_charges >= 0)
            h = mix(h, (uint32_t(u.build_charges) << 24) ^ uint32_t(u.build_cd.raw()) ^ 0xC4A6u);
        if (u.salvage_timer.raw() > 0) {
            h = mix(h, uint32_t(u.salvage_timer.raw()) ^ 0x5A17u);
            h = mix(h, uint32_t(u.salvage_minerals));
            h = mix(h, uint32_t(u.salvage_gas));
        }
        if (u.burrow_timer.raw() > 0) {
            h = mix(h, uint32_t(u.burrow_timer.raw()) ^ 0xB0E0u);
            h = mix(h, uint32_t(u.burrow_flag_in.raw()));
            h = mix(h, u.burrow_to ? 1u : 0u);
        }
        if (u.depot_timer.raw() > 0) {
            h = mix(h, uint32_t(u.depot_timer.raw()) ^ 0xD0E0u);
            h = mix(h, uint32_t(u.depot_flag_in.raw()));
            if (u.depot_queued) h = mix(h, 0xD0E1u ^ (uint32_t(u.depot_queued_to) << 1) ^ uint32_t(u.depot_queued_total.raw()));
            h = mix(h, u.depot_to ? 1u : 0u);
        }
        if (u.morph_proto >= 0) {
            h = mix(h, uint32_t(u.morph_timer.raw()));
            h = mix(h, uint32_t(u.morph_proto));
            h = mix(h, uint32_t(u.morph_heal_life_frac.raw()));
            h = mix(h, uint32_t(u.morph_heal_shield_frac.raw()));
            if (u.morph_pair) h = mix(h, 0x9A17u);
            if (u.morph_delay.raw() > 0) h = mix(h, uint32_t(u.morph_delay.raw()) ^ 0xDE1Au);
            for (uint32_t t : u.morph_beh_off) h = mix(h, t ^ 0xB0FFu);
            for (const MorphStep& s : u.morph_steps) {
                h = mix(h, uint32_t(s.at.raw()));
                h = mix(h, uint32_t(s.proto));
                h = mix(h, uint32_t(s.type) | (uint32_t(s.vitals) << 1));
            }
        }
        if (u.zone_radius.raw() > 0) {
            h = mix(h, uint32_t(u.zone_x.raw()));
            h = mix(h, uint32_t(u.zone_y.raw()));
            h = mix(h, uint32_t(u.zone_radius.raw()) ^ 0x71B3u);
        }
        if (u.spawner_proto >= 0) {
            h = mix(h, uint32_t(u.spawner_timer.raw()));
            h = mix(h, uint32_t(u.spawner_cap));
        }
        if (u.spawn_parent != kNoTarget) {
            h = mix(h, u.spawn_parent);
            if (u.larva_injected) h = mix(h, 0x1A79Au);
        }
        if (u.inject_proto >= 0) {
            h = mix(h, uint32_t(u.inject_timer.raw()));
            h = mix(h, uint32_t(u.inject_count));
            if (u.inject_stack > 0) h = mix(h, uint32_t(u.inject_stack) ^ 0x1B5Cu);
        }
        if (u.warp_cd.raw() > 0) h = mix(h, uint32_t(u.warp_cd.raw()));
        for (const BehaviorInstance& b : u.behaviors) {
            if (b.innate) continue;
            h = mix(h, b.kind);
            h = mix(h, uint32_t(b.timer.raw()));
            if (b.permanent) h = mix(h, b.src);
            h = mix(h, uint32_t(b.speed_mult.raw()));
            h = mix(h, uint32_t((b.root ? 1u : 0u) | (b.stun ? 2u : 0u) | (b.lift ? 4u : 0u)));
        }
        mark(kHashSectionUnit, u.id);
    }
    for (const Player& p : players_) {
        h = mix(h, uint32_t(p.minerals));
        h = mix(h, uint32_t(p.gas));
        if (p.team != -1) h = mix(h, uint32_t(p.team));
    }
    mark(kHashSectionPlayers, kNoTarget);
    for (const Pending& pd : pending_) {
        h = mix(h, pd.producer);
        h = mix(h, uint32_t(pd.timer.raw()));
        if (!pd.proto.catalog_id.empty()) h = mix(h, type_identity(pd.proto.catalog_id));
        if (pd.proto.type_id != 0) h = mix(h, uint32_t(pd.proto.type_id));
        if (pd.count != 1) h = mix(h, uint32_t(pd.count));
        if (pd.has_pos) {
            h = mix(h, uint32_t(pd.px.raw()));
            h = mix(h, uint32_t(pd.py.raw()));
        }
    }
    for (const WorkerBuild& wb : worker_builds_) {
        h = mix(h, wb.builder);
        h = mix(h, uint32_t(wb.x.raw()));
        h = mix(h, uint32_t(wb.y.raw()));
        if (!wb.proto.catalog_id.empty()) h = mix(h, type_identity(wb.proto.catalog_id));
        if (wb.proto.type_id != 0) h = mix(h, uint32_t(wb.proto.type_id));
        h = mix(h, uint32_t(wb.build_time.raw()));
        h = mix(h, uint32_t(wb.arrive.raw()));
        if (wb.verb != BuildVerb::Committed) h = mix(h, uint32_t(wb.verb) ^ 0xB1DEu);
    }
    mark(kHashSectionProduction, kNoTarget);
    for (const PersistentInstance& p : persistents_) {
        h = mix(h, uint32_t(p.x.raw()));
        h = mix(h, uint32_t(p.y.raw()));
        h = mix(h, uint32_t(p.timer.raw()));
        h = mix(h, uint32_t(p.count));
    }
    for (const HealerInstance& hb : healers_) {
        h = mix(h, hb.caster);
        h = mix(h, hb.target);
        if (hb.vital != HealVital::Life) h = mix(h, uint32_t(hb.vital));
    }
    mark(kHashSectionPersistents, kNoTarget);
    for (const PendingHit& p : pending_hits_) {
        h = mix(h, p.attacker);
        h = mix(h, p.target);
        h = mix(h, uint32_t(p.px.raw()));
        h = mix(h, uint32_t(p.py.raw()));
        h = mix(h, uint32_t(p.speed.raw()));
        h = mix(h, uint32_t(p.dmg.raw()));
        h = mix(h, p.battr);
        h = mix(h, uint32_t(p.bamt.raw()));
        h = mix(h, uint32_t(p.life.raw()));
        h = mix(h, uint32_t(p.ar.raw()));
        h = mix(h, uint32_t(p.hits));
        if (accelerating_movers_) {
            h = mix(h, uint32_t(p.accel.raw()));
            h = mix(h, uint32_t(p.vmax.raw()));
        }
        if (p.pre.raw() > 0) h = mix(h, uint32_t(p.pre.raw()));
    }
    mark(kHashSectionShots, kNoTarget);
    if (!state_hash_wide_old()) {
        for (const TurretAim& a : turret_aims_) {
            h = mix(h, 0x7A12u);
            h = mix(h, a.unit);
            h = mix(h, a.target);
            h = mix(h, uint32_t(a.complete) ^ (a.done ? 0x80000000u : 0u));
        }
        for (const PendingEffect& e : pending_effects_) {
            h = mix(h, 0xEFF0u);
            h = mix(h, e.id);
            h = mix(h, uint32_t(e.remaining.raw()));
            h = mix(h, uint32_t(e.impact));
            h = mix(h, uint32_t(e.interrupt));
            h = mix(h, e.carry);
            h = mix(h, uint32_t((e.hold ? 1u : 0u) | (e.home ? 2u : 0u)));
        }
        for (const PendingStrike& s : pending_strikes_) {
            h = mix(h, 0x57A1u);
            h = mix(h, s.attacker);
            h = mix(h, s.target);
            h = mix(h, uint32_t(s.wait.raw()));
            h = mix(h, uint32_t(s.dmg.raw()));
            h = mix(h, uint32_t(s.hits));
        }
        for (const std::vector<PendingSpawn>* list : {&pending_spawns_, &delayed_spawns_})
            for (const PendingSpawn& s : *list) {
                h = mix(h, 0x5BA7u);
                h = mix(h, uint32_t(s.proto));
                h = mix(h, uint32_t(s.count));
                h = mix(h, uint32_t(s.x.raw()));
                h = mix(h, uint32_t(s.y.raw()));
                h = mix(h, uint32_t(s.owner));
                h = mix(h, uint32_t(s.delay.raw()));
            }
        if (next_missile_id_ != 0) h = mix(h, next_missile_id_ ^ 0x3155u);
        for (const Unit& u : units_)
            for (const BehaviorInstance& b : u.behaviors) {
                if (!b.disabled && b.fx_timer.raw() == 0 && b.dmg_timer.raw() == 0) continue;
                h = mix(h, u.id ^ 0xB4D0u);
                h = mix(h, uint32_t(b.kind) | (b.disabled ? 0x10000u : 0u));
                h = mix(h, uint32_t(b.fx_timer.raw()));
                h = mix(h, uint32_t(b.dmg_timer.raw()));
            }
        h = state_hash_state(h);
    }
    mark(kHashSectionPendingWork, kNoTarget);
    h = mix(h, creep_.checksum());
    mark(kHashSectionCreep, kNoTarget);
    return h;
}

std::vector<World::ShotView> World::shots_in_flight() const {
    std::vector<ShotView> out;
    out.reserve(pending_hits_.size());
    for (const PendingHit& p : pending_hits_) {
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

bool World::begin_burrow(uint32_t id, bool down, Fixed flag_at, Fixed total) {
    return begin_burrow(id, down, flag_at, total, Fixed(), Fixed());
}

bool World::begin_burrow(uint32_t id, bool down, Fixed flag_at, Fixed total, Fixed delay_min, Fixed delay_max) {
    if (id >= units_.size() || !units_[id].alive || units_[id].burrow_timer.raw() > 0) return false;
    Unit& u = units_[id];
    u.orders.clear();
    static const bool kBurrowDelayOld = std::getenv("OMC_BURROW_DELAY_OLD") != nullptr;
    Fixed delay;
    if (!kBurrowDelayOld && delay_max > delay_min && flag_at.raw() > 0) {
        Rng own(seed_ ^ ((uint64_t(id) + 1) * 0x9E3779B97F4A7C15ull) ^ ((uint64_t(tick_) + 1) * 0xC2B2AE3D27D4EB4Full));
        const Fixed u01 = Fixed::from_ratio(int(own.below(4096)), 4096);
        const Fixed drawn = delay_min + (delay_max - delay_min) * u01;
        if (drawn.raw() >= 0) delay = Fixed::from_ratio((drawn * Fixed::from_int(kTicksPerSecond)).floor() + 1, kTicksPerSecond);
    }
    if (flag_at.raw() <= 0) set_burrowed(*this, id, down);
    if (total.raw() <= 0 || total < flag_at) total = flag_at;
    if (delay.raw() > 0) {
        const Fixed tick = Fixed::from_ratio(1, kTicksPerSecond);
        flag_at = delay + flag_at - tick;
        total = delay + total;
    }
    if (total.raw() <= 0) return true;
    u.burrow_to = down;
    u.burrow_flag_in = flag_at.raw() > 0 ? flag_at : Fixed();
    u.burrow_timer = total;
    u.burrow_total = total;
    return true;
}

void World::morph_become(Unit& u, int32_t proto, bool vitals) {
    if (proto < 0 || proto >= int32_t(spawn_protos_.size())) return;
    const uint32_t keep_id = u.id;
    const int32_t keep_player = u.player;
    const Fixed keep_x = u.x, keep_y = u.y;
    const Fixed keep_hp = u.hp, keep_shields = u.shields;
    const Fixed keep_hp_max = u.hp_max, keep_shields_max = u.shields_max;
    const Fixed keep_innate_life = held_life(u, true);
    const int32_t keep_sp = u.spawner_proto, keep_scap = u.spawner_cap;
    const int32_t keep_shard = u.spawner_hard_cap;
    const Fixed keep_sper = u.spawner_period, keep_stimer = u.spawner_timer;
    const int32_t keep_ip = u.inject_proto, keep_icnt = u.inject_count;
    const Fixed keep_itimer = u.inject_timer;
    const int32_t keep_istack = u.inject_stack, keep_istack_cnt = u.inject_stack_count;
    const Fixed keep_istack_per = u.inject_stack_period;
    const Fixed keep_zx = u.zone_x, keep_zy = u.zone_y, keep_zr = u.zone_radius;
    const Fixed keep_mtimer = u.morph_timer, keep_mtotal = u.morph_total;
    const Fixed keep_heal_life = u.morph_heal_life_frac, keep_heal_shield = u.morph_heal_shield_frac;
    const uint32_t keep_fin = u.morph_finish_beh;
    const int32_t keep_mproto = u.morph_proto;
    const bool keep_pair = u.morph_pair, keep_staged = u.morph_staged;
    std::vector<MorphStep> keep_steps = std::move(u.morph_steps);
    std::vector<uint32_t> keep_beh_off = std::move(u.morph_beh_off);
    std::vector<BehaviorInstance> keep_perm;
    Fixed keep_food, keep_life;
    for (const BehaviorInstance& b : u.behaviors)
        if ((morph_keep_behaviors_ || b.permanent) && !b.innate) {
            keep_perm.push_back(b);
            keep_food = keep_food + b.food;
            keep_life = keep_life + b.life_max;
        }
    const Fixed keep_atk = u.atk_speed_mult;
    const Fixed keep_chrono = u.chrono_timer, keep_chrono_mult = u.chrono_mult;
    const CreepHold creep_was = creep_hold(u);
    const LiftPose keep_lift = lift_pose(u);
    const bool keep_orders_flag = u.morph_keep_orders;
    std::vector<Order> keep_orders;
    if (keep_orders_flag) keep_orders = std::move(u.orders);
    std::vector<Order> keep_parked;
    if (!queue_behind_land_old()) keep_parked = std::move(u.after_build);
    u = spawn_protos_[size_t(proto)];
    u.after_build = std::move(keep_parked);
    if (keep_orders_flag) {
        u.orders = std::move(keep_orders);
        u.morph_keep_orders = true;
    }
    if (morph_keep_behaviors_) {
        u.atk_speed_mult = keep_atk;
        u.chrono_timer = keep_chrono;
        u.chrono_mult = keep_chrono_mult;
        u.supply_provides = u.supply_provides + keep_food;
        if (vitals) u.hp_max = u.hp_max + keep_life;
    }
    u.id = keep_id;
    u.player = keep_player;
    u.x = keep_x;
    u.y = keep_y;
    creep_follow_type(u, creep_was);
    if (keep_sp >= 0) {
        u.spawner_proto = keep_sp;
        u.spawner_cap = keep_scap;
        u.spawner_hard_cap = keep_shard;
        u.spawner_period = keep_sper;
        u.spawner_timer = keep_stimer;
    }
    if (keep_ip >= 0) {
        u.inject_proto = keep_ip;
        u.inject_count = keep_icnt;
        u.inject_timer = keep_itimer;
        u.inject_stack = keep_istack;
        u.inject_stack_count = keep_istack_cnt;
        u.inject_stack_period = keep_istack_per;
    }
    if (keep_zr.raw() > 0) {
        u.zone_x = keep_zx;
        u.zone_y = keep_zy;
        u.zone_radius = keep_zr;
    }
    u.behaviors.insert(u.behaviors.end(), keep_perm.begin(), keep_perm.end());
    static const bool kLiftOld = std::getenv("OMC_MORPH_LIFT_OLD") != nullptr;
    if (!kLiftOld) carry_lift(u, keep_lift);
    if (!innate_behaviors_.empty()) apply_innate_behaviors(u);
    if (!weapon_side_fx_.empty() || !strike_index_.empty() || !weapon_delay_.empty()) assign_weapon_side_fx(u);
    if (keep_mproto >= 0) u.morph_beh_off = std::move(keep_beh_off);
    if (keep_staged) {
        u.morph_timer = keep_mtimer;
        u.morph_total = keep_mtotal;
        u.morph_heal_life_frac = keep_heal_life;
        u.morph_heal_shield_frac = keep_heal_shield;
        u.morph_finish_beh = keep_fin;
        u.morph_proto = keep_mproto;
        u.morph_pair = keep_pair;
        u.morph_staged = true;
        u.morph_steps = std::move(keep_steps);
    }
    if (!vitals) {
        u.hp = keep_hp;
        u.hp_max = keep_hp_max - keep_innate_life + held_life(u, true);
        if (u.hp > u.hp_max) u.hp = u.hp_max;
        u.shields = keep_shields;
        u.shields_max = keep_shields_max;
        const Fixed hp = u.hp, hp_max = u.hp_max;
        if (unit_refold_) unit_refold_(u);
        static const bool kUpgradeOld = std::getenv("OMC_MORPH_VITALS_UPGRADE_OLD") != nullptr;
        if (!kUpgradeOld) {
            u.hp = hp;
            u.hp_max = hp_max;
            u.shields = keep_shields;
            u.shields_max = keep_shields_max;
        }
        grid_touch(u);
        return;
    }
    if (unit_refold_) unit_refold_(u);
    u.hp = keep_hp < u.hp_max ? keep_hp : u.hp_max;
    u.shields = keep_shields < u.shields_max ? keep_shields : u.shields_max;
    if (morph_vital_fraction_) {
        if (keep_hp_max.raw() > 0 && u.hp_max.raw() > 0 && keep_hp_max != u.hp_max)
            u.hp = Fixed::from_raw(int32_t(int64_t(keep_hp.raw()) * u.hp_max.raw() / keep_hp_max.raw()));
        if (keep_shields_max.raw() > 0 && u.shields_max.raw() > 0 && keep_shields_max != u.shields_max)
            u.shields = Fixed::from_raw(int32_t(int64_t(keep_shields.raw()) * u.shields_max.raw() / keep_shields_max.raw()));
        if (u.hp > u.hp_max) u.hp = u.hp_max;
        if (u.shields > u.shields_max) u.shields = u.shields_max;
    }
    grid_touch(u);
}

void World::morph_vitals(Unit& u, int32_t proto) {
    if (proto < 0 || proto >= int32_t(spawn_protos_.size())) return;
    static const bool kUpgradeOld = std::getenv("OMC_MORPH_VITALS_UPGRADE_OLD") != nullptr;
    Unit p = spawn_protos_[size_t(proto)];
    if (!kUpgradeOld && unit_refold_) {
        p.player = u.player;
        unit_refold_(p);
    }
    const Fixed keep_hp = u.hp, keep_shields = u.shields;
    const Fixed keep_hp_max = u.hp_max, keep_shields_max = u.shields_max;
    u.hp_max = p.hp_max + held_life(u, false);
    u.shields_max = p.shields_max;
    u.hp = keep_hp < u.hp_max ? keep_hp : u.hp_max;
    u.shields = keep_shields < u.shields_max ? keep_shields : u.shields_max;
    if (morph_vital_fraction_) {
        if (keep_hp_max.raw() > 0 && u.hp_max.raw() > 0 && keep_hp_max != u.hp_max)
            u.hp = Fixed::from_raw(int32_t(int64_t(keep_hp.raw()) * u.hp_max.raw() / keep_hp_max.raw()));
        if (keep_shields_max.raw() > 0 && u.shields_max.raw() > 0 && keep_shields_max != u.shields_max)
            u.shields = Fixed::from_raw(int32_t(int64_t(keep_shields.raw()) * u.shields_max.raw() / keep_shields_max.raw()));
        if (u.hp > u.hp_max) u.hp = u.hp_max;
        if (u.shields > u.shields_max) u.shields = u.shields_max;
    }
}

void World::morph_finish(Unit& u) {
    const Fixed heal_life = u.morph_heal_life_frac, heal_shield = u.morph_heal_shield_frac;
    const bool morph_pair = u.morph_pair;
    const int32_t morph_target = u.morph_proto;
    const uint32_t finish_beh = u.morph_finish_beh;
    if (!u.morph_staged) morph_become(u, u.morph_proto, true);
    grid_touch(u);
    drop_morph_behaviors(u);
    morph_origin_.erase(u.id);
    u.morph_keep_orders = false;
    u.morph_proto = -1;
    u.morph_timer = Fixed();
    u.morph_total = Fixed();
    u.morph_finish_beh = 0;
    u.morph_staged = false;
    u.morph_steps.clear();
    u.morph_heal_life_frac = spawn_protos_[size_t(morph_target)].morph_heal_life_frac;
    u.morph_heal_shield_frac = spawn_protos_[size_t(morph_target)].morph_heal_shield_frac;
    u.morph_pair = spawn_protos_[size_t(morph_target)].morph_pair;
    if (finish_beh != 0) {
        bool already = false;
        for (const BehaviorInstance& b : u.behaviors)
            if (b.permanent && b.src == finish_beh) already = true;
        if (!already) {
            BehaviorInstance perm;
            perm.src = finish_beh;
            perm.permanent = true;
            u.behaviors.push_back(perm);
        }
    }
    if (heal_life.raw() > 0) {
        u.hp = u.hp + u.hp_max * heal_life;
        if (u.hp > u.hp_max) u.hp = u.hp_max;
    }
    if (heal_shield.raw() > 0) {
        u.shields = u.shields + u.shields_max * heal_shield;
        if (u.shields > u.shields_max) u.shields = u.shields_max;
    }
    if (morph_pair) pending_spawns_.push_back({morph_target, 1, u.x, u.y, u.player, kNoTarget, false});
    static const bool kUprootOld = std::getenv("OMC_UPROOT_RELEASE_OLD") != nullptr;
    if (!kUprootOld && u.alive && !u.flying && u.speed.raw() == 0 && !u.footprint_offsets.empty() &&
        (u.attributes & kAttrStructure) != 0) {
        bool held = false;
        for (const Destructible& d : destructibles_)
            if (d.id == u.id && !d.cleared) held = true;
        if (!held) register_footprint_block(u.id);
    }
}

bool World::cancel_morph(uint32_t id) {
    if (id >= units_.size() || units_[id].morph_proto < 0) return false;
    Unit& u = units_[id];
    if (auto it = morph_origin_.find(id); it != morph_origin_.end()) {
        Unit o = it->second;
        morph_origin_.erase(it);
        const Fixed hp = u.hp, hp_max = u.hp_max, sh = u.shields, sh_max = u.shields_max;
        o.id = u.id;
        o.player = u.player;
        o.x = u.x;
        o.y = u.y;
        if (morph_keep_behaviors_) {
            Fixed was_food, was_life, now_food, now_life;
            for (const BehaviorInstance& b : o.behaviors) {
                was_food = was_food + b.food;
                was_life = was_life + b.life_max;
            }
            static const bool kInnateOld = std::getenv("OMC_CANCEL_MORPH_INNATE_OLD") != nullptr;
            std::vector<BehaviorInstance> kept;
            for (const BehaviorInstance& b : u.behaviors)
                if (kInnateOld || !b.innate) kept.push_back(b);
            if (!kInnateOld)
                for (const BehaviorInstance& b : o.behaviors)
                    if (b.innate) kept.push_back(b);
            for (const BehaviorInstance& b : kept) {
                now_food = now_food + b.food;
                now_life = now_life + b.life_max;
            }
            o.behaviors = std::move(kept);
            static const bool kLiftOld = std::getenv("OMC_CANCEL_MORPH_LIFT_OLD") != nullptr;
            if (!kLiftOld && o.lift_raised && !other_lift(o, nullptr)) set_down(o);
            static const bool kNewLiftOld = std::getenv("OMC_CANCEL_MORPH_NEW_LIFT_OLD") != nullptr;
            if (!kNewLiftOld && carry_lift(o, lift_pose(u))) o.orders.clear();
            o.morph_beh_off = u.morph_beh_off;
            o.supply_provides = o.supply_provides + now_food - was_food;
            o.hp_max = o.hp_max + now_life - was_life;
            o.atk_speed_mult = u.atk_speed_mult;
            o.chrono_timer = u.chrono_timer;
            o.chrono_mult = u.chrono_mult;
        }
        o.hp = hp_max.raw() > 0 ? Fixed::from_raw(int32_t(int64_t(hp.raw()) * o.hp_max.raw() / hp_max.raw())) : o.hp;
        o.shields = sh_max.raw() > 0 ? Fixed::from_raw(int32_t(int64_t(sh.raw()) * o.shields_max.raw() / sh_max.raw())) : o.shields;
        if (o.hp > o.hp_max) o.hp = o.hp_max;
        if (o.shields > o.shields_max) o.shields = o.shields_max;
        const CreepHold creep_was = creep_hold(u);
        u = std::move(o);
        creep_follow_type(u, creep_was);
    }
    drop_morph_behaviors(u);
    u.morph_delay = Fixed();
    u.morph_keep_orders = false;
    u.morph_proto = -1;
    u.morph_timer = Fixed();
    u.morph_total = Fixed();
    u.morph_finish_beh = 0;
    u.morph_staged = false;
    u.morph_steps.clear();
    return true;
}

bool World::cancel_depot_morph(uint32_t id) {
    if (id >= units_.size() || !units_[id].alive || units_[id].depot_timer.raw() <= 0) return false;
    Unit& u = units_[id];
    u.depot_timer = Fixed();
    u.depot_flag_in = Fixed();
    u.depot_queued = false;
    return true;
}

bool World::queue_depot_morph(uint32_t id, bool down, Fixed flag_at, Fixed total) {
    if (id >= units_.size() || !units_[id].alive || units_[id].depot_timer.raw() <= 0) return false;
    Unit& u = units_[id];
    if (u.depot_to == down) return false;
    u.depot_queued = true;
    u.depot_queued_to = down;
    u.depot_queued_flag = flag_at;
    u.depot_queued_total = total;
    return true;
}

bool World::begin_depot_morph(uint32_t id, bool down, Fixed flag_at, Fixed total) {
    if (id >= units_.size() || !units_[id].alive || units_[id].depot_timer.raw() > 0) return false;
    if (units_[id].lowered == down) return false;
    if (flag_at.raw() <= 0 && !(down ? lower(id) : raise(id))) return false;
    Unit& u = units_[id];
    if (total < flag_at) total = flag_at;
    if (total.raw() <= 0) return true;
    u.depot_to = down;
    u.depot_flag_in = flag_at.raw() > 0 ? flag_at : Fixed();
    u.depot_timer = total;
    return true;
}

}
