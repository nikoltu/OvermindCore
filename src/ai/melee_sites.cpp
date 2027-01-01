#include "omc/ai/melee_ai.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>
#include <vector>

#include "omc/sim/world.hpp"

namespace omc::ai {

using sim::Fixed;
using sim::Unit;

static bool site_seals_pocket(const sim::World& w, const Unit& proto, Fixed x, Fixed y) {
    const sim::NavGrid& nav = w.nav();
    if (!nav.configured()) return false;
    std::vector<std::pair<int, int>> fp;
    int ocx = 0, ocy = 0;
    nav.to_cell(x, y, ocx, ocy);
    if (!proto.footprint_offsets.empty()) {
        for (const auto& [dx, dy] : proto.footprint_offsets) fp.emplace_back(ocx + int(dx), ocy + int(dy));
    } else if (proto.radius.raw() > 0) {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        nav.to_cell(x - proto.radius, y - proto.radius, x0, y0);
        nav.to_cell(x + proto.radius, y + proto.radius, x1, y1);
        for (int cy = y0; cy <= y1; ++cy)
            for (int cx = x0; cx <= x1; ++cx) fp.emplace_back(cx, cy);
    }
    if (fp.empty()) return false;
    int bx0 = fp[0].first, by0 = fp[0].second, bx1 = bx0, by1 = by0;
    for (const auto& [cx, cy] : fp) {
        bx0 = std::min(bx0, cx);
        by0 = std::min(by0, cy);
        bx1 = std::max(bx1, cx);
        by1 = std::max(by1, cy);
    }
    constexpr int kPad = 8;
    const int wx0 = bx0 - kPad, wy0 = by0 - kPad, W = bx1 - bx0 + 1 + 2 * kPad, H = by1 - by0 + 1 + 2 * kPad;
    std::vector<std::uint8_t> cell(std::size_t(W) * std::size_t(H), 0);
    auto at = [&](int gx, int gy) -> std::uint8_t& { return cell[std::size_t(gy - wy0) * std::size_t(W) + std::size_t(gx - wx0)]; };
    for (int gy = wy0; gy < wy0 + H; ++gy)
        for (int gx = wx0; gx < wx0 + W; ++gx)
            if (!nav.in_bounds(gx, gy) || nav.is_blocked_cell(gx, gy)) at(gx, gy) = 1;
    static const bool kPendingOld = std::getenv("OMC_AI_SEAL_PENDING_OLD") != nullptr;
    if (!kPendingOld)
        w.for_each_pending_build([&](const Unit& pp, Fixed px, Fixed py) {
            if (pp.footprint_offsets.empty() || pp.flying) return;
            int pcx = 0, pcy = 0;
            nav.to_cell(px, py, pcx, pcy);
            for (const auto& [dx, dy] : pp.footprint_offsets) {
                const int gx = pcx + int(dx), gy = pcy + int(dy);
                if (gx >= wx0 && gy >= wy0 && gx < wx0 + W && gy < wy0 + H) at(gx, gy) = 1;
            }
        });
    for (const auto& [cx, cy] : fp)
        if (cx >= wx0 && cy >= wy0 && cx < wx0 + W && cy < wy0 + H && at(cx, cy) == 0) at(cx, cy) = 2;
    std::vector<std::pair<int, int>> ring;
    for (const auto& [cx, cy] : fp)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dx = -1; dx <= 1; ++dx) {
                const int nx = cx + dx, ny = cy + dy;
                if (at(nx, ny) == 0) ring.emplace_back(nx, ny);
            }
    if (ring.empty()) return false;
    std::vector<int> label(cell.size(), -1);
    auto flood = [&](int sx, int sy, bool through_fp, int id) {
        bool open = false;
        std::vector<std::pair<int, int>> stack{{sx, sy}};
        label[std::size_t(sy - wy0) * std::size_t(W) + std::size_t(sx - wx0)] = id;
        auto passable = [&](int gx, int gy) {
            if (gx < wx0 || gy < wy0 || gx >= wx0 + W || gy >= wy0 + H) return false;
            const std::uint8_t c = at(gx, gy);
            return c == 0 || (through_fp && c == 2);
        };
        while (!stack.empty()) {
            const auto [cx, cy] = stack.back();
            stack.pop_back();
            if (cx == wx0 || cy == wy0 || cx == wx0 + W - 1 || cy == wy0 + H - 1) open = true;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    const int nx = cx + dx, ny = cy + dy;
                    if (!passable(nx, ny)) continue;
                    if (dx != 0 && dy != 0 && (!passable(cx + dx, cy) || !passable(cx, cy + dy))) continue;
                    int& l = label[std::size_t(ny - wy0) * std::size_t(W) + std::size_t(nx - wx0)];
                    if (l == id) continue;
                    l = id;
                    stack.emplace_back(nx, ny);
                }
        }
        return open;
    };
    if (!flood(ring[0].first, ring[0].second, true, 0)) return false;
    int next = 1;
    for (const auto& [rx, ry] : ring) {
        if (label[std::size_t(ry - wy0) * std::size_t(W) + std::size_t(rx - wx0)] >= 1) continue;
        if (!flood(rx, ry, false, next++)) return true;
    }
    return false;
}

bool MeleeAI::site_seals_pocket(const sim::World& w, const Unit& proto, Fixed x, Fixed y) {
    return ::omc::ai::site_seals_pocket(w, proto, x, y);
}

void MeleeAI::prune_site_builds(const sim::World& w) {
    for (std::size_t i = 0; i < site_builds_.size();) {
        const uint32_t b = site_builds_[i].builder;
        const bool live = b < w.units().size() && w.units()[b].alive && w.worker_committed(b) &&
                          w.units()[b].construct_target == sim::kNoTarget;
        if (live) ++i;
        else site_builds_.erase(site_builds_.begin() + long(i));
    }
}

bool MeleeAI::place_structure(sim::World& w, const BuildItem& item) {
    const std::size_t U = w.units().size();
    if (base_.depot >= U || !w.unit(base_.depot).alive) return false;
    const Fixed hx = w.unit(base_.depot).x, hy = w.unit(base_.depot).y;
    auto nearest_builder = [&](Fixed x, Fixed y) {
        uint32_t best = sim::kNoTarget;
        Fixed best_d2;
        for (uint32_t id = 0; id < U; ++id) {
            const Unit& u = w.unit(id);
            if (!u.alive || u.player != player_ || !u.is_worker || u.loaded || id == scout_) continue;
            if (w.worker_committed(id)) continue;
            const Fixed dx = u.x - x, dy = u.y - y;
            const Fixed d2 = dx * dx + dy * dy;
            if (best == sim::kNoTarget || d2 < best_d2) { best = id; best_d2 = d2; }
        }
        return best;
    };
    if (item.proto.requires_vespene) {
        uint32_t node = sim::kNoTarget;
        Fixed node_d2;
        std::vector<uint32_t> anchors{base_.depot};
        if (multi_expand_)
            for (uint32_t h : own_halls(w, false))
                if (h != base_.depot) anchors.push_back(h);
        for (std::size_t a = 0; a < anchors.size() && node == sim::kNoTarget; ++a) {
            const Fixed ax = w.unit(anchors[a]).x, ay = w.unit(anchors[a]).y;
            for (uint32_t id = 0; id < U; ++id) {
                const Unit& g = w.unit(id);
                if (!g.alive || !g.is_gas || g.resource_left <= 0 || g.player >= 0) continue;
                const Fixed dx = g.x - ax, dy = g.y - ay;
                const Fixed d2 = dx * dx + dy * dy;
                if (d2 > Fixed::from_int(14 * 14)) continue;
                if (node == sim::kNoTarget || d2 < node_d2) { node = id; node_d2 = d2; }
            }
        }
        if (node == sim::kNoTarget) return false;
        const Fixed gx = w.unit(node).x, gy = w.unit(node).y;
        const uint32_t builder = nearest_builder(gx, gy);
        if (builder == sim::kNoTarget) return false;
        Unit proto = item.proto;
        proto.player = player_;
        proto.is_gas = true;
        proto.resource_left = w.unit(node).resource_left;
        if (!w.issue_worker_build(builder, gx, gy, proto, item.minerals, item.gas, item.build_time,
                                  Fixed::from_int(2), w.unit(builder).build_verb))
            return false;
        w.unit(node).resource_left = 0;
        site_builds_.push_back({item.proto.catalog_id, builder});
        return true;
    }
    if (item.proto.needs_power && cfg_.has_supply && cfg_.supply_unit.proto.power_radius.raw() > 0 &&
        !std::getenv("OMC_AI_NO_POWER_FIRST")) {
        bool own_field = false;
        for (const Unit& o : w.units())
            if (o.alive && o.player == player_ && o.power_radius.raw() > 0) { own_field = true; break; }
        if (!own_field) {
            const bool placed = afford(w, cfg_.supply_unit) && place_structure(w, cfg_.supply_unit);
            if (std::getenv("OMC_AI_TRACE"))
                std::fprintf(stderr, "[ai] p%d tick %d %s needs power: no field - supply first %s\n", int(player_), int(w.tick()),
                             item.proto.catalog_id.c_str(), placed ? "PLACED" : "not placed");
            return false;
        }
    }
    Fixed mx, my;
    bool has_mineral = false;
    if (base_.mineral < U && w.unit(base_.mineral).alive) {
        mx = w.unit(base_.mineral).x - hx;
        my = w.unit(base_.mineral).y - hy;
        has_mineral = true;
    }
    const uint32_t builder = nearest_builder(hx, hy);
    if (builder == sim::kNoTarget) return false;
    Unit proto = item.proto;
    proto.player = player_;
    const Fixed item_h = item.proto.footprint_offsets.empty() ? item.proto.radius : w.site_half_extent(item.proto);
    auto boxes_meet = [](Fixed ax, Fixed ay, Fixed ah, Fixed bx, Fixed by, Fixed bh) {
        const Fixed dx = ax > bx ? ax - bx : bx - ax, dy = ay > by ? ay - by : by - ay;
        return dx < ah + bh && dy < ah + bh;
    };
    auto slot_conflict = [&](Fixed x, Fixed y) {
        const Fixed one = Fixed::from_int(1);
        for (const Unit& o : w.units()) {
            if (!o.alive || o.speed.raw() != 0 || o.flying) continue;
            if (o.player == player_ && o.addon_slot_host) {
                Fixed sx, sy;
                sim::World::addon_slot(o, o.x, o.y, sx, sy);
                if (boxes_meet(x, y, item_h, sx, sy, one)) return true;
            }
            if (item.proto.addon_slot_host) {
                Fixed sx, sy;
                sim::World::addon_slot(item.proto, x, y, sx, sy);
                if (boxes_meet(sx, sy, one, o.x, o.y, w.site_half_extent(o))) return true;
            }
        }
        return false;
    };
    static const bool kAnyLevel = std::getenv("OMC_AI_ANY_LEVEL_SITE") != nullptr;
    const sim::NavGrid& nav = w.nav();
    int hall_level = -1;
    if (!kAnyLevel && nav.configured() && nav.has_levels()) {
        int cx = 0, cy = 0;
        nav.to_cell(hx, hy, cx, cy);
        hall_level = nav.level_cell(cx, cy);
    }
    // A site sits on its footprint grid: an even footprint side centres on a cell edge, an odd one on a cell centre,
    // as the human placement snaps it. Offsets from a hall (odd footprint) put a 2x2 depot half a cell off its own
    // footprint cells, and its round body then stood half a cell into the open lane beside it (workers penned behind
    // a depot pair). OMC_AI_SITE_PHASE_OLD / set_site_phase(false) keeps the unsnapped site.
    bool phase_x_half = false, phase_y_half = false;
    const bool snap_site = site_phase_ && !item.proto.footprint_offsets.empty();
    if (snap_site) {
        int minx = 0, maxx = 0, miny = 0, maxy = 0;
        for (const auto& o : item.proto.footprint_offsets) {
            minx = std::min(minx, int(o.first));
            maxx = std::max(maxx, int(o.first));
            miny = std::min(miny, int(o.second));
            maxy = std::max(maxy, int(o.second));
        }
        phase_x_half = ((maxx - minx + 1) & 1) != 0;
        phase_y_half = ((maxy - miny + 1) & 1) != 0;
    }
    // Off-phase by half a cell, the site moves half a cell away from the hall, never towards it or its mineral line.
    auto snap_axis = [](Fixed v, bool half, int away) {
        const Fixed h = Fixed::from_ratio(1, 2);
        const Fixed frac = v - Fixed::from_int(v.floor());
        const bool on_phase = half ? frac == h : frac.raw() == 0;
        if (on_phase) return v;
        const Fixed lo = half ? Fixed::from_int(v.floor()) - h : Fixed::from_int(v.floor());
        const Fixed below = lo + (half && frac > h ? Fixed::from_int(1) : Fixed());
        return away < 0 ? below : below + Fixed::from_int(1);
    };
    bool only_power_missing = false;
    static const bool kLastSiteOld = std::getenv("OMC_AI_POWER_LAST_SITE_OLD") != nullptr;
    const int r0 = int((w.unit(base_.depot).radius + item.proto.radius).to_double()) + 2;
    for (int r = r0; r <= r0 + 14; ++r) {
        for (int dy = -r; dy <= r; ++dy)
            for (int dx = -r; dx <= r; ++dx) {
                if (dx != -r && dx != r && dy != -r && dy != r) continue;
                if ((dx & 1) || (dy & 1)) continue;
                if (has_mineral && (Fixed::from_int(dx) * mx + Fixed::from_int(dy) * my).raw() > 0) continue;
                Fixed x = hx + Fixed::from_int(dx), y = hy + Fixed::from_int(dy);
                if (snap_site) {
                    x = snap_axis(x, phase_x_half, dx);
                    y = snap_axis(y, phase_y_half, dy);
                }
                if (x.raw() <= 0 || y.raw() <= 0) continue;
                if (hall_level >= 0) {
                    int cx = 0, cy = 0;
                    nav.to_cell(x, y, cx, cy);
                    if (nav.level_cell(cx, cy) != hall_level) continue;
                }
                if (slot_conflict(x, y)) continue;
                if (seal_guard_ && site_seals_pocket(w, proto, x, y)) continue;
                if (w.issue_worker_build(builder, x, y, proto, item.minerals, item.gas, item.build_time,
                                         Fixed::from_int(2), w.unit(builder).build_verb)) {
                    site_builds_.push_back({item.proto.catalog_id, builder});
                    return true;
                }
                sim::CmdError why = sim::CmdError::None;
                if (!kLastSiteOld && item.proto.needs_power && !only_power_missing && !w.build_site_fits(builder, x, y, proto, why))
                    only_power_missing = why == sim::CmdError::CantBuildTooFarFromBuildPowerSource;
            }
    }
    if (kLastSiteOld) only_power_missing = item.proto.needs_power && w.last_error() == sim::CmdError::CantBuildTooFarFromBuildPowerSource;
    if (only_power_missing && cfg_.has_supply &&
        cfg_.supply_unit.proto.power_radius.raw() > 0 && !std::getenv("OMC_AI_NO_POWER_FIRST")) {
        bool rising = false;
        for (const Unit& o : w.units())
            if (o.alive && o.player == player_ && o.power_radius.raw() > 0 && o.constructing) { rising = true; break; }
        if (!rising && afford(w, cfg_.supply_unit)) place_structure(w, cfg_.supply_unit);
    }
    if (std::getenv("OMC_AI_TRACE"))
        std::fprintf(stderr, "[ai] p%d tick %d %s: no site accepted (last refusal %s, minerals %d)\n", int(player_), int(w.tick()),
                     item.proto.catalog_id.c_str(), sim::cmd_error_key(w.last_error()), int(w.player(player_).minerals));
    return false;
}

}
