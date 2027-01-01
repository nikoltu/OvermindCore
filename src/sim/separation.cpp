#include "omc/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/sim/weapon.hpp"
#include "world_internal.hpp"

namespace omc::sim {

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
    scratch_.sep_grid.reset(lo_x, lo_y, hi_x, hi_y, units_.size());
    for (const uint32_t j : ids) {
        scratch_.sep_grid.insert(j, px[j], py[j]);
        if (units_[j].radius > max_r) max_r = units_[j].radius;
    }
}

void World::sep_grid_near(const Unit& m, Fixed half, Fixed& qx, Fixed& qy, bool after, uint32_t last) {
    qx = m.x;
    qy = m.y;
    scratch_.sep_grid.query_sorted(qx - half, qy - half, qx + half, qy + half, scratch_.sep_cands);
    if (after) scratch_.sep_cands.erase(scratch_.sep_cands.begin(), std::upper_bound(scratch_.sep_cands.begin(), scratch_.sep_cands.end(), last));
}

static bool led_by_script(const Unit& m) {
    return m.turn_before_move && m.alive && !m.flying && !m.burrowed && !m.script_paused && !m.orders.empty() && m.orders.front().insists;
}

static bool goal_crowd_old() {
    static const bool old = std::getenv("OMC_GOAL_CROWD_OLD") != nullptr;
    return old;
}

static bool walks_home(const Unit& u) {
    return u.has_anchor && u.orders.size() == 1 && u.orders.front().type == OrderType::Move && u.orders.front().tx == u.anchor_x &&
           u.orders.front().ty == u.anchor_y;
}

static bool lets_pass(const Unit& u, const Unit& m) {
    return u.radius < m.radius && (u.orders.empty() || walks_home(u)) && u.target == kNoTarget && u.windup_timer.raw() <= 0 &&
           !u.script_paused && !u.constructing && !u.script_state(kScriptMoveSuppressed);
}

static bool waits_for_leader(const World& world, const std::vector<uint32_t>& ids, const Unit& u) {
    for (const uint32_t id : ids) {
        const Unit& m = world.units()[id];
        if (id == u.id || !led_by_script(m) || u.radius >= m.radius || !world.are_allied(m.player, u.player)) continue;
        const Fixed reach = m.radius + u.radius + Fixed::from_int(1);
        const Fixed ax = m.x - u.anchor_x, ay = m.y - u.anchor_y, bx = m.x - u.x, by = m.y - u.y;
        if (ax * ax + ay * ay < reach * reach || bx * bx + by * by < reach * reach) return true;
    }
    return false;
}

void World::separate_anchors(bool by_grid) {
    const size_t n = units_.size();
    bool anchor_grid = false;
    Fixed anchor_max_r;
    for (const uint32_t i : scratch_.sep_all) {
        Unit& u = units_[i];
        if (!u.alive || !u.has_anchor) continue;
        if (u.flying) continue;
        const bool own_walk_home =
            u.orders.size() == 1 && u.orders.front().type == OrderType::Move &&
            u.orders.front().tx.raw() == u.anchor_x.raw() &&
            u.orders.front().ty.raw() == u.anchor_y.raw();
        if (!u.orders.empty() && !own_walk_home) { u.has_anchor = false; continue; }
        if (own_walk_home && waits_for_leader(*this, scratch_.sep_all, u)) {
            u.orders.clear();
            u.moved_this_tick = false;
            continue;
        }
        if (u.push_release != 0) continue;
        bool occupied = false;
        if (by_grid) {
            if (!anchor_grid) {
                anchor_grid = true;
                scratch_.sep_ids.clear();
                scratch_.sep_ax.resize(n);
                scratch_.sep_ay.resize(n);
                for (const uint32_t j : scratch_.sep_all) {
                    const Unit& o = units_[j];
                    scratch_.sep_ax[j] = o.x;
                    scratch_.sep_ay[j] = o.y;
                    if (o.alive && !o.flying && !o.burrowed) scratch_.sep_ids.push_back(j);
                }
                sep_grid_fill(scratch_.sep_ids, scratch_.sep_ax, scratch_.sep_ay, anchor_max_r);
            }
            const Fixed half = u.radius + anchor_max_r + Fixed::from_int(1);
            const std::vector<Unit>& all = units_;
            occupied = scratch_.sep_grid.any_in(u.anchor_x - half, u.anchor_y - half, u.anchor_x + half, u.anchor_y + half,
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
            occupied = anchor_zone_occupied(units_, scratch_.sep_all, u);
        }
        if (occupied) {
            u.has_anchor = false;
            if (own_walk_home) {
                u.orders.clear();
                u.moved_this_tick = false;
            }
        }
    }
}

static bool in_passage(const NavGrid& nav, const Unit& u) {
    constexpr Fixed kPassageWidth = Fixed::from_int(6);
    if (!nav.configured() || !nav.has_blocked()) return false;
    static const int kAcross[4][2] = {{1, 0}, {0, 1}, {1, 1}, {1, -1}};
    int cx = 0, cy = 0;
    nav.to_cell(u.x, u.y, cx, cy);
    for (const auto& a : kAcross) {
        const Fixed step = a[0] != 0 && a[1] != 0 ? nav.cell_size() * Fixed::from_ratio(181, 128) : nav.cell_size();
        Fixed width = step;
        for (int side = -1; side <= 1; side += 2)
            for (int k = side; width <= kPassageWidth && !nav.is_blocked_cell(cx + a[0] * k, cy + a[1] * k); k += side) width = width + step;
        if (width <= kPassageWidth) return true;
    }
    return false;
}

static bool closes_in(const Unit& u) {
    return u.target != kNoTarget && u.wpn_melee && !u.orders.empty() && u.orders.front().type == OrderType::AttackMove;
}

static bool rests_free(const Unit& u) {
    return u.orders.empty() && !u.moved_this_tick && u.target == kNoTarget && u.windup_timer.raw() <= 0 &&
           !u.script_paused && !u.constructing && !u.script_state(kScriptMoveSuppressed);
}

void World::separate_walkers(std::vector<uint32_t>& sep_list, std::vector<Fixed>& sep_px, std::vector<Fixed>& sep_py, std::vector<Fixed>& sep_pr, bool by_grid) {
    constexpr Fixed kSlack = kContactSlack;
    std::vector<Fixed>& budget = scratch_.sep_budget;
    Fixed sep_max_r;
    if (by_grid) sep_grid_fill(sep_list, sep_px, sep_py, sep_max_r);
    for (const uint32_t i : scratch_.sep_all) {
        Unit& m = units_[i];
        if (!m.alive || m.burrowed || m.flying || !m.moved_this_tick) continue;
        if (collision_suppressed(m)) continue;
        if (m.speed.raw() == 0) continue;
        Fixed tdx = m.move_target_x - m.x, tdy = m.move_target_y - m.y;
        Fixed t2 = tdx * tdx + tdy * tdy;
        if (t2.raw() <= 0 && rules_.turn_limit) {
            fixed_sincos(m.facing, tdx, tdy);
            t2 = tdx * tdx + tdy * tdy;
        }
        if (t2.raw() <= 0) continue;
        const Fixed tlen = raw_length(tdx, tdy);
        if (tlen.raw() <= 0) continue;
        const Fixed ux = tdx / tlen, uy = tdy / tlen;
        const Fixed lx = Fixed() - uy, ly = ux;
        static const bool kCrowdPressOld = std::getenv("OMC_CROWD_PRESS_OLD") != nullptr;
        const bool closing = !kCrowdPressOld && closes_in(m);
        int passage = -1;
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
                            scratch_.sep_grid.move(i, m.x, m.y);
                            scratch_.sep_grid.move(uint32_t(j), b.x, b.y);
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
            bool swinging = false;
            if (closing && closes_in(b) && are_allied(m.player, b.player)) {
                static const bool kPressOpen = std::getenv("OMC_CROWD_PRESS_OPEN") != nullptr;
                if (passage < 0) passage = kPressOpen || in_passage(nav_, m) ? 1 : 0;
                if (passage == 1 && b.moved_this_tick) return;
                swinging = passage == 1 && (b.windup_timer.raw() > 0 || b.backswing_timer.raw() > 0);
            }
            const Fixed need = sum - lat;
            bool m_stiff = m.allied_push_priority >= 1;
            bool b_stiff = b.allied_push_priority >= 1;
            static const bool kEnemyPushOld = std::getenv("OMC_SEP_ENEMY_PUSH_OLD") != nullptr;
            if (!kEnemyPushOld && !are_allied(m.player, b.player)) {
                m_stiff = false;
                b_stiff = true;
            } else if (rules_.sep_push_rules) {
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
            if (swinging) {
                m_stiff = false;
                b_stiff = true;
            }
            static const bool kStepAsideOld = std::getenv("OMC_STEP_ASIDE_OLD") != nullptr;
            if (!kStepAsideOld && b_stiff && !m_stiff && b.allied_push_priority < 1 && rests_free(b) && are_allied(m.player, b.player) && !behavior_rooted(b))
                b_stiff = false;
            if (led_by_script(m) && lets_pass(b, m) && are_allied(m.player, b.player) && !behavior_rooted(b)) {
                m_stiff = true;
                b_stiff = false;
            }
            Fixed share_m, share_b;
            if (m_stiff == b_stiff) {
                share_m = need / Fixed::from_int(2);
                share_b = need - share_m;
            } else if (m_stiff) {
                share_m = Fixed(); share_b = need;
            } else {
                share_m = need; share_b = Fixed();
                scratch_.sep_held[j] = 1;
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
                scratch_.sep_grid.move(i, m.x, m.y);
                scratch_.sep_grid.move(uint32_t(j), b.x, b.y);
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
            for (size_t k = 0; k < scratch_.sep_cands.size();) {
                if (k > 0 && sep_drifted(m, qx, qy)) {
                    sep_grid_near(m, half, qx, qy, true, scratch_.sep_cands[k - 1]);
                    k = 0;
                    continue;
                }
                press(scratch_.sep_cands[k++]);
            }
        } else {
            for (const uint32_t jl : sep_list) press(jl);
        }
    }
}

void World::separate_arrivals(std::vector<uint32_t>& sep_list, bool by_grid) {
    const size_t n = units_.size();
    constexpr Fixed kSlack = kContactSlack;
    sep_list.clear();
    for (const uint32_t j : scratch_.sep_all) {
        const Unit& b = units_[j];
        if (!b.alive || b.burrowed || b.flying || b.speed.raw() == 0) continue;
        if (!b.orders.empty() || b.moved_this_tick || b.pushed_this_tick || !b.arrived) continue;
        sep_list.push_back(j);
    }
    Fixed arrive_max_r;
    bool arrive_grid = false;
    for (const uint32_t i : scratch_.sep_all) {
        Unit& m = units_[i];
        if (!m.alive || m.burrowed || m.flying || !m.moved_this_tick || m.loco_moved.raw() <= 0) continue;
        if (m.orders.empty()) continue;
        const Order& mo = m.orders.front();
        if (mo.type != OrderType::Move && mo.type != OrderType::AttackMove) continue;
        auto settle = [&](const size_t j) {
            if (j == i) return;
            const Unit& b = units_[j];
            if (!(b.arrive_x == mo.tx) || !(b.arrive_y == mo.ty)) return;
            if (!are_allied(b.player, m.player) || (mo.insists && b.radius < m.radius && !goal_crowd_old())) return;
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
                scratch_.sep_ax.resize(n);
                scratch_.sep_ay.resize(n);
                for (const uint32_t j : sep_list) {
                    scratch_.sep_ax[j] = units_[j].x;
                    scratch_.sep_ay[j] = units_[j].y;
                }
                sep_grid_fill(sep_list, scratch_.sep_ax, scratch_.sep_ay, arrive_max_r);
            }
            const Fixed half = m.radius + arrive_max_r + Fixed::from_int(2);
            Fixed qx, qy;
            sep_grid_near(m, half, qx, qy, false, 0);
            for (size_t k = 0; k < scratch_.sep_cands.size();) {
                if (k > 0 && sep_drifted(m, qx, qy)) {
                    sep_grid_near(m, half, qx, qy, true, scratch_.sep_cands[k - 1]);
                    k = 0;
                    continue;
                }
                settle(scratch_.sep_cands[k++]);
            }
        } else {
            for (const uint32_t jl : sep_list) settle(jl);
        }
    }
}

void World::release_pushed() {
    for (const uint32_t i : scratch_.sep_all) {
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
                if (anchor_zone_occupied(units_, scratch_.sep_all, u)) {
                    u.has_anchor = false;
                } else if (!waits_for_leader(*this, scratch_.sep_all, u)) {
                    issue(u.id, Order{OrderType::Move, u.anchor_x, u.anchor_y, kNoTarget}, false,
                          false);
                }
            }
            continue;
        }
        if (u.has_anchor && u.orders.empty() && !waits_for_leader(*this, scratch_.sep_all, u)) {
            if (move_toward(u, u.anchor_x, u.anchor_y, u.speed * dt()))
                u.has_anchor = false;
        }
    }
}

void World::separate_idle(std::vector<uint32_t>& sep_list, bool by_grid) {
    const size_t n = units_.size();
    sep_list.clear();
    for (const uint32_t j : scratch_.sep_all) {
        const Unit& b = units_[j];
        if (!b.alive || b.flying || b.burrowed || b.speed.raw() == 0) continue;
        if (!b.orders.empty() || !b.arrived || b.moved_this_tick) continue;
        sep_list.push_back(j);
    }
    Fixed idle_max_r;
    const bool idle_grid = by_grid && sep_list.size() > 1;
    if (idle_grid) {
        scratch_.sep_ax.resize(n);
        scratch_.sep_ay.resize(n);
        for (const uint32_t j : sep_list) {
            scratch_.sep_ax[j] = units_[j].x;
            scratch_.sep_ay[j] = units_[j].y;
        }
        sep_grid_fill(sep_list, scratch_.sep_ax, scratch_.sep_ay, idle_max_r);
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
                scratch_.sep_grid.move(a.id, a.x, a.y);
                scratch_.sep_grid.move(b.id, b.x, b.y);
            }
        };
        if (idle_grid) {
            const Fixed half = a.radius + idle_max_r + Fixed::from_int(2);
            Fixed qx, qy;
            sep_grid_near(a, half, qx, qy, true, a.id);
            for (size_t k = 0; k < scratch_.sep_cands.size();) {
                if (k > 0 && sep_drifted(a, qx, qy)) {
                    sep_grid_near(a, half, qx, qy, true, scratch_.sep_cands[k - 1]);
                    k = 0;
                    continue;
                }
                part(units_[scratch_.sep_cands[k++]]);
            }
        } else {
            for (size_t jb = ia + 1; jb < sep_list.size(); ++jb) part(units_[sep_list[jb]]);
        }
    }
}

void World::separate_flyers(std::vector<uint32_t>& sep_list) {
    constexpr Fixed kSlack = kContactSlack;
    static constexpr std::uint8_t kAirPartnerFlag = 0x80;
    static constexpr std::int32_t kAirPeakMax = 7;
    auto air_quantum = [](const Unit& u) { return u.speed.raw() / 256; };
    static constexpr std::int32_t kAirOnsetPeriod = 8;
    static const bool kPairsOld = std::getenv("OMC_FLYER_PAIRS_OLD") != nullptr;
    if ((tick_ + 1) % kAirOnsetPeriod == 0) {
        sep_list.clear();
        for (const uint32_t j : scratch_.sep_all) {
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
                if (!kPairsOld && (std::abs(std::int64_t(dx.raw())) >= sum.raw() || std::abs(std::int64_t(dy.raw())) >= sum.raw())) continue;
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
    for (const uint32_t i : scratch_.sep_all) {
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
}

void World::separate_from_idle(std::vector<uint32_t>& sep_list, std::vector<Fixed>& sep_px, std::vector<Fixed>& sep_py, std::vector<Fixed>& sep_pr) {
    const std::vector<Fixed>& pass_x0 = scratch_.sep_x0;
    const std::vector<Fixed>& pass_y0 = scratch_.sep_y0;
    static const bool kHoldsPushed = std::getenv("OMC_R701B_HOLDS_PUSHED") != nullptr;
    sep_list.clear();
    sep_px.clear();
    sep_py.clear();
    sep_pr.clear();
    for (const uint32_t j : scratch_.sep_all) {
        const Unit& r = units_[j];
        if (!r.alive || r.flying || r.burrowed || r.speed.raw() == 0 || r.moved_this_tick) continue;
        if (collision_suppressed(r)) continue;
        if (!kHoldsPushed && r.pushed_this_tick) continue;
        sep_list.push_back(j);
        sep_px.push_back(r.x);
        sep_py.push_back(r.y);
        sep_pr.push_back(sep_of(r));
    }
    for (const uint32_t i : scratch_.sep_all) {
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
            if (rules_.rest_push_collide && m.collide_flags != 0 && r.collide_flags != 0 &&
                (m.collide_flags & r.collide_flags) == 0)
                continue;
            {
                static const bool kHeldInside = std::getenv("OMC_SEP_NO_HELD_INSIDE") == nullptr;
                const size_t ri = rl;
                if (kHeldInside && ri < scratch_.sep_held.size() && scratch_.sep_held[ri]) {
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
}

void World::limit_separation() {
    const std::vector<Fixed>& allowance = scratch_.sep_allowance;
    const std::vector<Fixed>& pass_x0 = scratch_.sep_x0;
    const std::vector<Fixed>& pass_y0 = scratch_.sep_y0;
    for (const uint32_t i : scratch_.sep_all) {
        Unit& u = units_[i];
        if (!u.alive || u.speed.raw() == 0) continue;
        const Fixed allow = allowance[i];
        const Fixed dx = u.x - pass_x0[i], dy = u.y - pass_y0[i];
        const Fixed travelled = raw_length(dx, dy);
        if (travelled <= allow || travelled.raw() <= 0) continue;
        u.x = pass_x0[i] + (dx / travelled) * allow;
        u.y = pass_y0[i] + (dy / travelled) * allow;
    }
    if (rules_.sep_respects_nav && nav_.configured() && nav_.has_blocked()) {
        auto blocked = [&](Fixed x, Fixed y) {
            int cx = 0, cy = 0;
            nav_.to_cell(x, y, cx, cy);
            return !nav_.in_bounds(cx, cy) || nav_.is_blocked_cell(cx, cy);
        };
        static const bool kSepLevelOld = std::getenv("OMC_SEP_LEVEL_OLD") != nullptr;
        for (const uint32_t i : scratch_.sep_all) {
            Unit& u = units_[i];
            if (!u.alive || u.speed.raw() == 0 || u.flying || u.loaded || u.walks_cliffs || u.glides || collision_suppressed(u)) continue;
            const Fixed ix = scratch_.sep_in_x[i], iy = scratch_.sep_in_y[i];
            if (u.x == ix && u.y == iy) continue;
            if (blocked(ix, iy)) continue;
            auto closed = [&](Fixed x, Fixed y) {
                if (blocked(x, y)) return true;
                if (kSepLevelOld || !rules_.level_guard) return false;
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
        for (const uint32_t i : scratch_.sep_all) {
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
}

void World::apply_separation() {
    if (!rules_.separation) return;
    const size_t n = units_.size();
    scratch_.sep_all.clear();
    for (size_t i = 0; i < n; ++i) {
        const Unit& u = units_[i];
        if (u.alive || u.air_expand != 0 || u.moved_this_tick || u.pushed_this_tick) scratch_.sep_all.push_back(uint32_t(i));
    }
    struct Pin { uint32_t id; Fixed x, y; };
    std::vector<Pin> pinned;
    for (const uint32_t i : scratch_.sep_all)
        if (units_[i].script_state(kScriptMoveSuppressed)) pinned.push_back({i, units_[i].x, units_[i].y});
    const bool by_grid = grid_on_;
    separate_anchors(by_grid);
    scratch_.sep_budget.resize(n);
    scratch_.sep_allowance.resize(n);
    scratch_.sep_x0.resize(n);
    scratch_.sep_y0.resize(n);
    scratch_.sep_held.assign(n, 0);
    if (rules_.sep_respects_nav) {
        scratch_.sep_in_x.resize(n);
        scratch_.sep_in_y.resize(n);
        for (const uint32_t i : scratch_.sep_all) {
            scratch_.sep_in_x[i] = units_[i].x;
            scratch_.sep_in_y[i] = units_[i].y;
        }
    }
    std::vector<Fixed>& budget = scratch_.sep_budget;
    std::vector<Fixed>& allowance = scratch_.sep_allowance;
    std::vector<Fixed>& pass_x0 = scratch_.sep_x0;
    std::vector<Fixed>& pass_y0 = scratch_.sep_y0;
    static const bool kCrawlOld = std::getenv("OMC_CRAWL_SPACING_OLD") != nullptr;
    for (const uint32_t i : scratch_.sep_all) {
        const Unit& u = units_[i];
        const Fixed step = u.speed * dt();
        allowance[i] = u.speed.raw() == 0 ? step : top_speed(u) * dt();
        budget[i] = step;
        const bool walked = u.loco_moved.raw() > 0;
        if (!kCrawlOld && walked && u.loco_moved > allowance[i] && u.speed <= Fixed::from_ratio(2, 5)) allowance[i] = u.loco_moved;
        pass_x0[i] = walked ? u.loco_x0 : u.x;
        pass_y0[i] = walked ? u.loco_y0 : u.y;
    }
    std::vector<uint32_t>& sep_list = scratch_.sep_list;
    std::vector<Fixed>& sep_px = scratch_.sep_px;
    std::vector<Fixed>& sep_py = scratch_.sep_py;
    std::vector<Fixed>& sep_pr = scratch_.sep_pr;
    sep_px.resize(n);
    sep_py.resize(n);
    sep_pr.resize(n);
    sep_list.clear();
    for (const uint32_t j : scratch_.sep_all) {
        const Unit& b = units_[j];
        sep_px[j] = b.x;
        sep_py[j] = b.y;
        sep_pr[j] = b.radius;
        if (!b.alive || b.burrowed || b.flying || b.speed.raw() == 0) continue;
        if (collision_suppressed(b) || b.construct_target != kNoTarget) continue;
        sep_list.push_back(j);
    }
    separate_walkers(sep_list, sep_px, sep_py, sep_pr, by_grid);
    separate_arrivals(sep_list, by_grid);
    release_pushed();
    separate_idle(sep_list, by_grid);
    separate_flyers(sep_list);
    separate_from_idle(sep_list, sep_px, sep_py, sep_pr);
    limit_separation();
    for (const Pin& p : pinned) {
        units_[p.id].x = p.x;
        units_[p.id].y = p.y;
    }
    for (const uint32_t i : scratch_.sep_all) {
        Unit& u = units_[i];
        u.moved_this_tick = false;
        u.pushed_this_tick = false;
    }
}

}
