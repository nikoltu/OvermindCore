#include "omc/sim/behavior_senses.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/sim/build.hpp"
#include "omc/sim/weapon.hpp"
#include "world_internal.hpp"

namespace omc::sim {

Fixed World::top_speed(const Unit& u) const {
    Fixed speed = (u.flying && u.speed_air.raw() > 0) ? u.speed_air : u.speed;
    if (!u.behaviors.empty()) {
        speed = speed + behavior_speed_bonus(u, 0);
        if (speed.raw() < 0) speed = Fixed();
    }
    if (creep_.is_creep(u.x, u.y)) speed = speed * u.speed_mult_creep;
    if (!u.behaviors.empty()) speed = speed * behavior_speed_mult(u);
    if (!u.behaviors.empty()) {
        speed = floored_speed(u, speed);
        const Fixed cap = behavior_speed_cap(u);
        if (cap.raw() >= 0 && speed > cap) speed = cap;
    }
    return speed;
}

static constexpr int kCrawlScale = 256;

static bool crawls(const Unit& u) {
    static const bool kOld = std::getenv("OMC_CRAWL_STEP_OLD") != nullptr;
    const Fixed base = (u.flying && u.speed_air.raw() > 0) ? u.speed_air : u.speed;
    return !kOld && base.raw() > 0 && base <= Fixed::from_ratio(2, 5);
}

static Fixed crawl_step(Unit& u, Fixed speed, Fixed dt) {
    if (!crawls(u)) return speed * dt;
    u.crawl_due = std::int32_t(std::int64_t(speed.raw()) * dt.raw() * kCrawlScale / Fixed::kOne) + u.crawl_lag;
    return Fixed::from_raw(u.crawl_due / kCrawlScale);
}

static void settle_crawl(Unit& u, Fixed dx, Fixed dy) {
    if (u.crawl_due == 0) return;
    const std::int64_t q = (std::int64_t(dx.raw()) * dx.raw() + std::int64_t(dy.raw()) * dy.raw()) * kCrawlScale * kCrawlScale;
    std::int64_t lo = 0, hi = 0x7FFFFFFF;
    while (lo < hi) {
        const std::int64_t mid = lo + ((hi - lo + 1) >> 1);
        if (mid * mid <= q) lo = mid;
        else hi = mid - 1;
    }
    u.crawl_lag = std::int32_t(std::clamp<std::int64_t>(u.crawl_due - lo, 0, 4 * kCrawlScale));
    u.crawl_due = 0;
}

Fixed World::move_step(Unit& u, Fixed dt, Fixed brake_dist) {
    static const bool kBurrowCastOld = std::getenv("OMC_BURROW_CAST_OLD") != nullptr;
    if (!kBurrowCastOld && u.burrowed) {
        if (!u.can_burrow_move) return Fixed();
        if (u.burrow_speed.raw() > 0) return u.burrow_speed * dt;
    }
    Fixed speed = top_speed(u);
    if (!rules_.acceleration || u.accel.raw() <= 0) return crawl_step(u, speed, dt);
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
    return crawl_step(u, u.cur_speed, dt);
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
    const Fixed budget = (u.turret_rate * unit_dt(u, World::dt())) * Fixed::from_raw(kPi) / Fixed::from_int(180);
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
    if (!rules_.turn_limit) return true;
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
    if (u.script_state(kScriptTurnSuppressed)) {
        const int32_t off = err.raw() >= 0 ? err.raw() : -err.raw();
        return off <= (fire_arc_deg.raw() > 0 ? int32_t(std::int64_t(kPi) * fire_arc_deg.raw() / (std::int64_t(180) * Fixed::from_int(1).raw()))
                                              : kPi / 16);
    }
    if (rules_.arc_movement && rules_.acceleration && !u.from_rest && u.cur_speed.raw() > 0 && u.lateral_accel.raw() > 0) {
        Fixed budget = (u.lateral_accel * unit_dt(u, World::dt())) / u.cur_speed;
        if (u.turn_rate.raw() > 0) {
            const Fixed rate_budget = (u.turn_rate * unit_dt(u, World::dt())) * Fixed::from_raw(kPi) / Fixed::from_int(180);
            if (rate_budget.raw() > 0 && rate_budget < budget) budget = rate_budget;
        }
        if (budget.raw() > 0) {
            const int32_t mag = err.raw() >= 0 ? err.raw() : -err.raw();
            u.facing = (mag <= budget.raw()) ? desired
                                             : wrap(u.facing + (err.raw() >= 0 ? budget : Fixed() - budget));
        }
        return true;
    }
    const Fixed rate = (rules_.acceleration && u.from_rest) ? u.stationary_turn_rate : u.turn_rate;
    if (rate.raw() <= 0) return true;
    const Fixed budget = (rate * unit_dt(u, World::dt())) * Fixed::from_raw(kPi) / Fixed::from_int(180);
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

void World::displace_from_force_field(const ForceFieldInstance& ff) {
    if (ff.radius.raw() <= 0) return;
    for (Unit& u : units_) {
        if (!u.alive || u.flying || u.crushes_ff || u.loaded || u.in_gas_structure || (u.attributes & kAttrStructure) ||
            u.script_state(kScriptMoveSuppressed))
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
    if (u.script_state(kScriptMoveSuppressed)) {
        u.cur_speed = Fixed();
        return;
    }
    Fixed c, s;
    fixed_sincos(u.facing, c, s);
    const Fixed nx = u.x + c * step, ny = u.y + s * step;
    if (!u.flying && !u.glides && nav_.has_blocked() && !nav_.segment_walkable(u.x, u.y, nx, ny, u.walks_cliffs, u.radius)) {
        u.cur_speed = Fixed();
        return;
    }
    u.x = nx;
    u.y = ny;
    grid_touch(u);
}

void World::step_builder_fidget(Fixed dt) {
    static const int8_t kOx[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
    static const int8_t kOy[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
    for (size_t k_u = 0, n_u = scan_count(); k_u < n_u; ++k_u) {
        Unit& u = units_[scan_id(k_u)];
        if (!u.alive || u.fidget_max.raw() <= 0 || u.speed.raw() <= 0 || u.in_gas_structure || u.script_state(kScriptMoveSuppressed)) continue;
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
    if (u.script_state(kScriptMoveSuppressed)) {
        u.cur_speed = Fixed();
        return false;
    }
    const Fixed from_x = u.x, from_y = u.y;
    if (u.loco_moved.raw() == 0) {
        u.loco_x0 = from_x;
        u.loco_y0 = from_y;
        u.arrived = false;
    }
    const bool done = move_unit_toward_impl(u, gx, gy, step);
    grid_touch(u);
    settle_crawl(u, u.x - from_x, u.y - from_y);
    u.loco_moved = u.loco_moved + raw_length(u.x - from_x, u.y - from_y);
    return done;
}

bool World::move_unit_direct(Unit& u, Fixed gx, Fixed gy, Fixed step) {
    u.move_target_x = gx;
    u.move_target_y = gy;
    static const bool kFlyerTurnOld = std::getenv("OMC_FLYER_TURN_MOVE_OLD") != nullptr;
    const bool fly_rule = !kFlyerTurnOld && u.flying && !u.turn_before_move && rules_.acceleration && rules_.turn_limit;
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
    if (rules_.arc_movement && rules_.acceleration && !u.from_rest && u.cur_speed.raw() > 0 && u.lateral_accel.raw() > 0 &&
        !u.script_state(kScriptTurnSuppressed)) {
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

void World::plan_unit_path(Unit& u, Fixed gx, Fixed gy, int gcx, int gcy) {
    std::vector<NavCell> cells;
    nav_.set_gap_slack(wall_gap_slack());
    const PathAsk ask = path_ask(u, gx, gy);
    if (const std::vector<NavCell>* ready = scratch_.ahead.find(nav_, u.id, ask)) cells = *ready;
    else {
        if (ask.window) nav_.set_jump_window(u.jump_dh_min, u.jump_dh_max, &level_heights_);
        ask.solve(nav_, cells, &scratch_.path);
        nav_.set_jump_window(Fixed(), Fixed(), nullptr);
    }
    ++scratch_.nav_plans;
    if (cells.empty()) ++scratch_.nav_plan_failures;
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
        if (!nav_.admits(cells[k].x, cells[k].y, wall_fit_radius(u)) && !nav_.corner_flank(cells[k].x, cells[k].y, wall_fit_radius(u)))
            nav_.fits_off_centre(cells[k].x, cells[k].y, wall_fit_radius(u), wx, wy);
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
                if (rules_.cliff_leap && u.can_jump && nav_.is_cliff_cell(qx, qy)) return false;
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
        const Fixed pull_r = rules_.pull_with_radius ? wall_fit_radius(u) : Fixed();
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

struct World::WallGuard {
    World& world;
    Unit& u;
    const Fixed goal_x, goal_y;
    const Waypoint& wp;
    const int fcx, fcy;
    const Fixed prev_x, prev_y;
    const Fixed fit_r = world.wall_fit_radius(u);
    Fixed body_r{}, gap_s{}, fit_tol{};
    int tcx = 0, tcy = 0;

    bool leg_stale() {
        static const bool kPartialLegOld = std::getenv("OMC_PARTIAL_LEG_REPLAN_OLD") != nullptr;
        if (u.path_partial && (kPartialLegOld || (wp.x == goal_x && wp.y == goal_y) || world.nav_.is_blocked(wp.x, wp.y))) return false;
        if (world.nav_.segment_walkable(u.x, u.y, wp.x, wp.y, u.walks_cliffs)) return false;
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
    }

    void drop_path() {
        u.path.clear();
        u.path_next = 0;
    }

    void drop_stale_leg() {
        if (world.rules_.closed_step_replan && !u.can_jump && leg_stale()) drop_path();
    }

    void replan_once() {
        u.wall_replanned = true;
        drop_path();
    }

    bool traverse(int ax, int ay, int bx, int by) {
        static const bool kJumpDataGuardOld = std::getenv("OMC_REAPER_JUMP_DATA_OLD") != nullptr;
        if (kJumpDataGuardOld || !u.can_jump || u.jump_dh_max.raw() <= 0 || world.level_heights_.empty())
            return world.nav_.can_traverse(ax, ay, bx, by, u.can_jump, u.walks_cliffs);
        world.nav_.set_jump_window(u.jump_dh_min, u.jump_dh_max, &world.level_heights_);
        const bool ok = world.nav_.can_traverse(ax, ay, bx, by, u.can_jump, u.walks_cliffs);
        world.nav_.set_jump_window(Fixed(), Fixed(), nullptr);
        return ok;
    }

    bool closed_step(int ax, int ay, int bx, int by) {
        if (world.nav_.is_blocked_cell(bx, by)) return true;
        if (!world.rules_.level_guard || (ax == bx && ay == by)) return false;
        if (!traverse(ax, ay, bx, by)) return true;
        if (ax != bx && ay != by) {
            if (world.nav_.has_cuts() && world.nav_.corner_open(ax, ay, bx - ax, by - ay, fit_r)) return false;
            if (world.nav_.is_blocked_cell(bx, ay) || !traverse(ax, ay, bx, ay)) return true;
            if (world.nav_.is_blocked_cell(ax, by) || !traverse(ax, ay, ax, by)) return true;
        }
        return false;
    }

    void stay_in_cell() {
        tcx = fcx;
        tcy = fcy;
    }

    void cross_corner() {
        const Fixed mdx = u.x - prev_x, mdy = u.y - prev_y;
        const Fixed one = Fixed::from_raw(1);
        int bcx = 0, bcy = 0;
        world.nav_.to_cell(u.x + (mdx.raw() < 0 ? -one : (mdx.raw() > 0 ? one : Fixed())),
                     u.y + (mdy.raw() < 0 ? -one : (mdy.raw() > 0 ? one : Fixed())), bcx, bcy);
        if (!world.nav_.is_blocked_cell(bcx, bcy) && (bcx != fcx || bcy != fcy) && !closed_step(fcx, fcy, bcx, bcy)) {
            tcx = bcx;
            tcy = bcy;
        }
    }

    void fit_to_neighbour() {
        int lx = 0, ly = 0;
        world.nav_.to_cell(u.x - Fixed::from_raw(1), u.y - Fixed::from_raw(1), lx, ly);
        const int cand[3][2] = {{lx, tcy}, {tcx, ly}, {lx, ly}};
        for (const auto& c : cand) {
            if ((c[0] == tcx && c[1] == tcy) || world.nav_.is_blocked_cell(c[0], c[1])) continue;
            if ((c[0] != fcx || c[1] != fcy) && closed_step(fcx, fcy, c[0], c[1])) continue;
            tcx = c[0];
            tcy = c[1];
            break;
        }
    }

    void leave_corner_gap() {
        int wcx = 0, wcy = 0;
        world.nav_.to_cell(wp.x, wp.y, wcx, wcy);
        if (wcx != tcx || wcy != tcy) return;
        Fixed mx, my;
        world.nav_.cell_center(tcx, tcy, mx, my);
        const Fixed cs = world.nav_.cell_size();
        const Fixed x0 = mx - cs / Fixed::from_int(2), y0 = my - cs / Fixed::from_int(2);
        for (int k = 0; k < 4; ++k) {
            const bool right = (k & 1) != 0, top = (k & 2) != 0;
            const Fixed c = world.nav_.corner_cut(tcx, tcy, right, top);
            if (c.raw() <= 0) continue;
            const Fixed a = right ? x0 + cs - u.x : u.x - x0;
            const Fixed b = top ? y0 + cs - u.y : u.y - y0;
            const Fixed wa = right ? x0 + cs - wp.x : wp.x - x0;
            const Fixed wb = top ? y0 + cs - wp.y : wp.y - y0;
            if (a + b < c && wa + wb < c) {
                stay_in_cell();
                break;
            }
        }
    }

    void settle_cell() {
        if (world.nav_.has_cuts() && world.nav_.is_blocked_cell(tcx, tcy)) cross_corner();
        if (world.rules_.wall_fit_tol && world.nav_.has_cuts() && world.nav_.is_blocked_cell(tcx, tcy)) fit_to_neighbour();
        if (world.nav_.has_cuts() && world.nav_.is_blocked_cell(tcx, tcy) && world.nav_.in_wide_cut_open(tcx, tcy, u.x, u.y)) stay_in_cell();
        static const bool kCutGapOld = std::getenv("OMC_CORNER_GAP_ENTER_OLD") != nullptr;
        if (!kCutGapOld && world.nav_.has_cuts() && world.nav_.is_blocked_cell(tcx, tcy)) leave_corner_gap();
    }

    bool free_at(Fixed nx, Fixed ny) {
        int qx = 0, qy = 0;
        world.nav_.to_cell(nx, ny, qx, qy);
        return !closed_step(fcx, fcy, qx, qy);
    }

    void hold_cell() {
        const Fixed full_x = u.x, full_y = u.y;
        u.x = prev_x;
        u.y = prev_y;
        if (full_x.raw() != prev_x.raw() && free_at(full_x, prev_y)) {
            u.x = full_x;
        } else if (full_y.raw() != prev_y.raw() && free_at(prev_x, full_y)) {
            u.y = full_y;
        } else if (world.rules_.closed_step_replan && !u.wall_replanned) {
            replan_once();
        }
        if (world.rules_.closed_step_replan && (u.x.raw() != prev_x.raw() || u.y.raw() != prev_y.raw())) u.wall_replanned = false;
        drop_stale_leg();
    }

    bool open_for_unit(int gx, int gy) const {
        if (!world.nav_.is_blocked_cell(gx, gy)) return true;
        if (u.crushes_ff && world.nav_.has_ff() && world.nav_.is_ff_cell(gx, gy)) return true;
        return world.rules_.cliff_leap && u.can_jump && world.nav_.is_cliff_cell(gx, gy);
    }

    bool disc_overlaps(Fixed cx, Fixed cy) const {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        world.nav_.to_cell(cx - body_r, cy - body_r, x0, y0);
        world.nav_.to_cell(cx + body_r, cy + body_r, x1, y1);
        const Fixed half = world.nav_.cell_size() / Fixed::from_int(2);
        for (int gy = y0; gy <= y1; ++gy)
            for (int gx = x0; gx <= x1; ++gx) {
                if (open_for_unit(gx, gy)) continue;
                Fixed mx, my;
                world.nav_.cell_center(gx, gy, mx, my);
                Fixed nx = cx < mx - half ? mx - half : (cx > mx + half ? mx + half : cx);
                Fixed ny = cy < my - half ? my - half : (cy > my + half ? my + half : cy);
                Fixed reach = body_r - gap_s;
                bool cut_line = false;
                if (world.nav_.has_cuts() && world.nav_.nearest_solid(gx, gy, cx, cy, nx, ny)) {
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
    }

    void push_out(Fixed& sx, Fixed& sy) const {
        const Fixed half = world.nav_.cell_size() / Fixed::from_int(2);
        const Fixed eps = Fixed::from_raw(2);
        for (int pass = 0; pass < 2; ++pass) {
            int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            world.nav_.to_cell(sx - body_r, sy - body_r, x0, y0);
            world.nav_.to_cell(sx + body_r, sy + body_r, x1, y1);
            for (int gy = y0; gy <= y1; ++gy)
                for (int gx = x0; gx <= x1; ++gx) {
                    if (open_for_unit(gx, gy)) continue;
                    Fixed mx, my;
                    world.nav_.cell_center(gx, gy, mx, my);
                    Fixed nx = sx < mx - half ? mx - half : (sx > mx + half ? mx + half : sx);
                    Fixed ny = sy < my - half ? my - half : (sy > my + half ? my + half : sy);
                    Fixed reach = body_r - gap_s;
                    if (world.nav_.has_cuts() && world.nav_.nearest_solid(gx, gy, sx, sy, nx, ny)) reach = body_r - kContactSlack;
                    const Fixed dx = sx - nx, dy = sy - ny;
                    const Fixed d = isqrt(dx * dx + dy * dy);
                    if (d.raw() <= 0 || d >= reach) continue;
                    const Fixed push = reach - d + eps;
                    sx = sx + dx * push / d;
                    sy = sy + dy * push / d;
                }
        }
    }

    bool slide_sideways(Fixed full_x, Fixed full_y, Fixed mvx, Fixed mvy, Fixed mvl) {
        const Fixed ox = wp.x - prev_x, oy = wp.y - prev_y;
        const Fixed inc = Fixed::from_ratio(1, 64);
        for (int n = 1; inc * Fixed::from_int(n) <= body_r; ++n)
            for (int side = 0; side < 2; ++side) {
                const Fixed t = inc * Fixed::from_int(side == 0 ? n : -n);
                const Fixed cx = full_x - mvy * t / mvl, cy = full_y + mvx * t / mvl;
                int lx = 0, ly = 0;
                world.nav_.to_cell(cx, cy, lx, ly);
                if (world.nav_.is_blocked_cell(lx, ly) || closed_step(fcx, fcy, lx, ly) || disc_overlaps(cx, cy)) continue;
                const Fixed ex = wp.x - cx, ey = wp.y - cy;
                if (ex * ex + ey * ey >= ox * ox + oy * oy) continue;
                u.x = cx;
                u.y = cy;
                return true;
            }
        return false;
    }

    void slide_disc(Fixed full_x, Fixed full_y) {
        Fixed sx = full_x, sy = full_y;
        push_out(sx, sy);
        const Fixed ox = wp.x - prev_x, oy = wp.y - prev_y, nx = wp.x - sx, ny = wp.y - sy;
        int qx = 0, qy = 0;
        world.nav_.to_cell(sx, sy, qx, qy);
        static const bool kEdgeGoalOld = std::getenv("OMC_WALL_EDGE_GOAL_OLD") != nullptr;
        const Fixed mvx = full_x - prev_x, mvy = full_y - prev_y;
        const Fixed mvl = raw_length(mvx, mvy);
        const bool side_slid = !kEdgeGoalOld && u.wall_replanned && mvl.raw() > 0 &&
                               (disc_overlaps(sx, sy) || world.nav_.is_blocked_cell(qx, qy) || nx * nx + ny * ny >= ox * ox + oy * oy) &&
                               slide_sideways(full_x, full_y, mvx, mvy, mvl);
        if (!side_slid && !disc_overlaps(sx, sy) && !world.nav_.is_blocked_cell(qx, qy) && nx * nx + ny * ny < ox * ox + oy * oy) {
            u.x = sx;
            u.y = sy;
        } else if (!u.wall_replanned) {
            replan_once();
        }
    }

    void slide_along() {
        const Fixed full_x = u.x, full_y = u.y;
        u.x = prev_x;
        u.y = prev_y;
        const Fixed adx = full_x > prev_x ? full_x - prev_x : prev_x - full_x;
        const Fixed ady = full_y > prev_y ? full_y - prev_y : prev_y - full_y;
        const bool x_ok = full_x.raw() != prev_x.raw() && !disc_overlaps(full_x, prev_y) &&
                          (!world.rules_.wall_minor_slide || !world.rules_.disc_slide || adx + adx >= ady);
        const bool y_ok = !x_ok && full_y.raw() != prev_y.raw() && !disc_overlaps(prev_x, full_y) &&
                          (!world.rules_.wall_minor_slide || !world.rules_.disc_slide || ady + ady >= adx);
        if (x_ok) {
            u.x = full_x;
        } else if (y_ok) {
            u.y = full_y;
        } else if (world.rules_.disc_slide) {
            slide_disc(full_x, full_y);
        }
        static const bool kMinorFallbackOld = std::getenv("OMC_WALL_MINOR_FALLBACK_OLD") != nullptr;
        if (!kMinorFallbackOld && world.rules_.wall_minor_slide && world.rules_.disc_slide && u.x.raw() == prev_x.raw() && u.y.raw() == prev_y.raw()) {
            if (full_x.raw() != prev_x.raw() && !disc_overlaps(full_x, prev_y)) u.x = full_x;
            else if (full_y.raw() != prev_y.raw() && !disc_overlaps(prev_x, full_y)) u.y = full_y;
        }
        if (u.x.raw() != prev_x.raw() || u.y.raw() != prev_y.raw()) u.wall_replanned = false;
        drop_stale_leg();
    }

    bool run() {
        world.nav_.to_cell(u.x, u.y, tcx, tcy);
        const bool crushable_here =
            (u.crushes_ff && world.nav_.has_ff() && world.nav_.is_ff_cell(tcx, tcy)) ||
            (world.rules_.cliff_leap && u.can_jump && world.nav_.is_cliff_cell(tcx, tcy));
        settle_cell();
        if ((tcx != fcx || tcy != fcy) && !crushable_here && closed_step(fcx, fcy, tcx, tcy)) {
            hold_cell();
            return true;
        }
        body_r = world.wall_fit_radius_old() ? (u.inner_radius.raw() > 0 ? u.inner_radius : u.radius) : fit_r;
        gap_s = world.wall_gap_slack();
        fit_tol = world.rules_.wall_fit_tol ? Fixed::from_raw(8) : Fixed();
        if (body_r.raw() <= 0 || disc_overlaps(prev_x, prev_y) || !disc_overlaps(u.x, u.y)) return false;
        slide_along();
        return true;
    }
};

bool World::move_unit_toward_impl(Unit& u, Fixed gx, Fixed gy, Fixed step) {
    u.moved_this_tick = true;
    if (u.glides) {
        u.move_target_x = gx;
        u.move_target_y = gy;
        advance_turn(u, gx, gy);
        return move_toward(u, gx, gy, step);
    }
    if (!nav_.has_blocked() || u.flying) return move_unit_direct(u, gx, gy, step);

    int gcx, gcy;
    nav_.to_cell(gx, gy, gcx, gcy);

    const bool need_plan = u.path.empty() || u.path_next >= u.path.size() ||
                           u.path_gx != gcx || u.path_gy != gcy || u.path_rev != nav_.revision();
    if (need_plan) plan_unit_path(u, gx, gy, gcx, gcy);
    static const bool kSameCellOld = std::getenv("OMC_SAME_CELL_GOAL_OLD") != nullptr;
    if (!need_plan && !kSameCellOld && !u.path_partial && !u.orders.empty() && u.orders.front().type == OrderType::Move && u.orders.front().lone &&
        u.orders.front().tx == gx && u.orders.front().ty == gy) {
        int ex = 0, ey = 0;
        nav_.to_cell(u.path.back().x, u.path.back().y, ex, ey);
        if (ex == gcx && ey == gcy) u.path.back() = Waypoint{gx, gy};
    }

    if (rules_.path_lookahead) {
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
        if (guard_cells && !nav_.is_blocked_cell(fcx, fcy) &&
            WallGuard{*this, u, gx, gy, wp, fcx, fcy, prev_x, prev_y}.run())
            return false;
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

void World::step_turret_aims() {
    static const bool kSkipOld = std::getenv("OMC_TURRET_AIM_SKIP_OLD") != nullptr;
    const std::uint64_t last = combat_.turret_aim_seq;
    for (std::size_t i = 0; i < combat_.turret_aims.size();) {
        TurretAim& a = combat_.turret_aims[i];
        if (!kSkipOld && a.seq > last) break;
        if (a.unit >= units_.size() || a.target >= units_.size() || !units_[a.unit].alive || !units_[a.target].alive) {
            combat_.turret_aims.erase(combat_.turret_aims.begin() + long(i));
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
        while (i < combat_.turret_aims.size() && combat_.turret_aims[i].seq <= seq) ++i;
    }
}

bool World::teleport_unit(uint32_t id, Fixed tx, Fixed ty) {
    if (id >= units_.size()) return false;
    Unit& u = units_[id];
    if (!u.alive) return false;
    const Fixed jdx = tx - u.x, jdy = ty - u.y;
    const Fixed jump2 = jdx * jdx + jdy * jdy;
    const bool held = ScriptAccess::leave_ground_to_move(*this, id);
    u.x = tx;
    u.y = ty;
    if (held) register_footprint_block(id);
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
            if (a.free_shot.target == id) a.free_shot = FreeShot{};
            if (a.windup_target == id) {
                a.windup_timer = Fixed();
                a.windup_target = kNoTarget;
            }
        }
    }
    return true;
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

}
