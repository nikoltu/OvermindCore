#include "omc/ai/hunt_sweep.hpp"

#include <algorithm>

#include "omc/ai/assess.hpp"
#include "omc/ai/hunt_gather.hpp"
#include "omc/sim/nav.hpp"
#include "omc/core/terrain_map.hpp"

namespace omc::ai {

using sim::Fixed;
using sim::Order;
using sim::OrderType;
using sim::Unit;

namespace {

std::int64_t raw_d2(Fixed ax, Fixed ay, Fixed bx, Fixed by) {
    const std::int64_t dx = std::int64_t(ax.raw()) - bx.raw(), dy = std::int64_t(ay.raw()) - by.raw();
    return dx * dx + dy * dy;
}

bool crosses_terrain(const Unit& u) { return u.flying || u.walks_cliffs || u.can_jump; }

std::int32_t region_of(const sim::NavGrid& g, const std::vector<std::int32_t>& regions, Fixed x, Fixed y) {
    int cx = 0, cy = 0;
    g.to_cell(x, y, cx, cy);
    if (!g.in_bounds(cx, cy)) return -1;
    const std::size_t i = std::size_t(cy) * std::size_t(g.width()) + std::size_t(cx);
    return i < regions.size() ? regions[i] : -1;
}

int walk_ticks(const sim::World& w, const Unit& u, Fixed x, Fixed y) {
    std::int64_t length = sim::isqrt((x - u.x) * (x - u.x) + (y - u.y) * (y - u.y)).raw();
    const sim::NavGrid& g = w.nav();
    if (g.configured() && !u.flying) {
        int sx = 0, sy = 0, gx = 0, gy = 0;
        g.to_cell(u.x, u.y, sx, sy);
        g.to_cell(x, y, gx, gy);
        if (g.in_bounds(sx, sy) && g.in_bounds(gx, gy)) {
            std::vector<sim::NavCell> path;
            sim::find_path(g, sx, sy, gx, gy, path);
            std::int64_t walked = 0;
            for (std::size_t i = 1; i < path.size(); ++i) {
                const Fixed dx = Fixed::from_int(path[i].x - path[i - 1].x), dy = Fixed::from_int(path[i].y - path[i - 1].y);
                walked += (sim::isqrt(dx * dx + dy * dy) * g.cell_size()).raw();
            }
            length = std::max(length, walked);
        }
    }
    const std::int64_t speed = std::max<std::int64_t>(1, u.speed.raw());
    return int(length * sim::World::kTicksPerSecond / speed);
}

}

bool issue_unless_same(sim::World& w, std::uint32_t id, const Order& o) {
    const Unit& u = w.unit(id);
    if (!u.orders.empty() && u.orders.front().type == o.type) {
        const Order& f = u.orders.front();
        if (o.type == OrderType::Attack && f.target == o.target) return false;
        if (o.type == OrderType::AttackMove) {
            const Fixed dx = f.tx - o.tx, dy = f.ty - o.ty;
            if (dx * dx + dy * dy <= Fixed::from_int(1)) return false;
        }
    }
    w.issue(id, o);
    return true;
}

void HuntSweep::configure(const std::vector<std::pair<Fixed, Fixed>>& sites, const sim::Bounds* bounds) {
    configured_ = true;
    sites_.clear();
    for (const auto& s : sites) sites_.push_back(Site{s.first, s.second});
    w_ = h_ = 0;
    if (bounds) {
        bounds_ = *bounds;
        w_ = std::max(0, (bounds_.max_x - bounds_.min_x).floor());
        h_ = std::max(0, (bounds_.max_y - bounds_.min_y).floor());
    }
    covered_.assign(std::size_t(w_) * std::size_t(h_), 0);
    squads_.clear();
}

void HuntSweep::restart(const sim::World& w) {
    for (Site& s : sites_) s.done = false;
    std::fill(covered_.begin(), covered_.end(), std::uint8_t(0));
    for (Squad& s : squads_) s.has_goal = false;
    ++rounds_;
    observe(w, player_);
}

bool HuntSweep::covered_at(Fixed x, Fixed y) const {
    const int cx = (x - bounds_.min_x).floor(), cy = (y - bounds_.min_y).floor();
    if (cx < 0 || cy < 0 || cx >= w_ || cy >= h_) return true;
    return covered_[std::size_t(cy) * std::size_t(w_) + std::size_t(cx)] != 0;
}

void HuntSweep::cover(Fixed x, Fixed y, Fixed radius) {
    const Fixed half = Fixed::from_ratio(1, 2);
    const std::int64_t r2 = std::int64_t(radius.raw()) * radius.raw();
    const int x0 = std::max(0, (x - radius - bounds_.min_x).floor()), x1 = std::min(w_ - 1, (x + radius - bounds_.min_x).floor());
    const int y0 = std::max(0, (y - radius - bounds_.min_y).floor()), y1 = std::min(h_ - 1, (y + radius - bounds_.min_y).floor());
    for (int cy = y0; cy <= y1; ++cy)
        for (int cx = x0; cx <= x1; ++cx)
            if (raw_d2(bounds_.min_x + Fixed::from_int(cx) + half, bounds_.min_y + Fixed::from_int(cy) + half, x, y) <= r2)
                covered_[std::size_t(cy) * std::size_t(w_) + std::size_t(cx)] = 1;
}

void HuntSweep::observe(const sim::World& w, int32_t player) {
    player_ = player;
    for (Site& s : sites_)
        if (!s.done && w.point_visible_to(player, s.x, s.y)) s.done = true;
    if (covered_.empty()) return;
    const Fixed half = Fixed::from_ratio(1, 2), one = Fixed::from_int(1);
    const sim::TerrainMap& terrain = w.placement();
    for (const Unit& u : w.units()) {
        if (!u.alive || aboard(u) || u.sight <= one || u.player < 0 || !w.are_allied(u.player, player)) continue;
        const Fixed r = u.sight - one;
        if (!terrain.configured()) {
            cover(u.x, u.y, r);
            continue;
        }
        const bool sees_over = u.flying || u.vision_height >= Fixed::from_int(15);
        const std::uint8_t level = sees_over ? std::uint8_t(0xFF) : terrain.level_at(u.x, u.y);
        const std::int64_t r2 = std::int64_t(r.raw()) * r.raw();
        const int x0 = std::max(0, (u.x - r - bounds_.min_x).floor()), x1 = std::min(w_ - 1, (u.x + r - bounds_.min_x).floor());
        const int y0 = std::max(0, (u.y - r - bounds_.min_y).floor()), y1 = std::min(h_ - 1, (u.y + r - bounds_.min_y).floor());
        for (int cy = y0; cy <= y1; ++cy)
            for (int cx = x0; cx <= x1; ++cx) {
                std::uint8_t& cell = covered_[std::size_t(cy) * std::size_t(w_) + std::size_t(cx)];
                if (cell) continue;
                const Fixed x = bounds_.min_x + Fixed::from_int(cx) + half, y = bounds_.min_y + Fixed::from_int(cy) + half;
                if (raw_d2(x, y, u.x, u.y) > r2) continue;
                int tx = 0, ty = 0;
                terrain.to_cell(x, y, tx, ty);
                if (terrain.vision_reaches(level, tx, ty)) cell = 1;
            }
    }
}

void HuntSweep::enlist(const std::vector<std::uint32_t>& units) {
    const std::size_t count = std::min<std::size_t>(4, std::max<std::size_t>(1, units.size() / 3));
    squads_.resize(count);
    std::vector<std::uint32_t> known;
    for (Squad& s : squads_) {
        std::vector<std::uint32_t> kept;
        for (std::uint32_t id : s.units)
            if (std::binary_search(units.begin(), units.end(), id)) kept.push_back(id);
        s.units = std::move(kept);
        known.insert(known.end(), s.units.begin(), s.units.end());
    }
    std::sort(known.begin(), known.end());
    for (std::uint32_t id : units) {
        if (std::binary_search(known.begin(), known.end(), id)) continue;
        std::size_t least = 0;
        for (std::size_t k = 1; k < squads_.size(); ++k)
            if (squads_[k].units.size() < squads_[least].units.size()) least = k;
        squads_[least].units.push_back(id);
    }
    for (Squad& s : squads_)
        if (s.units.empty()) s.has_goal = false;
}

bool HuntSweep::goal_open(const Squad& s) const {
    if (!s.has_goal) return false;
    if (s.site >= 0) return !sites_[std::size_t(s.site)].done;
    return !covered_at(s.x, s.y);
}

bool HuntSweep::pick_goal(const sim::World& w, std::size_t squad, const std::vector<std::int32_t>& regions,
                          const HuntGather* gather, bool& put_off) {
    Squad& s = squads_[squad];
    auto barred = [&](Fixed x, Fixed y) {
        const bool b = gather && gather->barred(x, y);
        put_off = put_off || b;
        return b;
    };
    const sim::NavGrid& nav = w.nav();
    std::uint32_t lead = s.units.front();
    std::int32_t region = -1;
    bool bound = false;
    if (nav.configured() && !regions.empty()) {
        std::vector<std::pair<std::int32_t, std::uint32_t>> at;
        for (std::uint32_t id : s.units) {
            const Unit& u = w.units()[id];
            if (crosses_terrain(u)) continue;
            const std::int32_t r = region_of(nav, regions, u.x, u.y);
            if (r >= 0) at.push_back({r, id});
        }
        std::sort(at.begin(), at.end());
        std::size_t most = 0;
        for (std::size_t i = 0; i < at.size();) {
            std::size_t j = i;
            while (j < at.size() && at[j].first == at[i].first) ++j;
            if (j - i > most) {
                most = j - i;
                region = at[i].first;
                lead = at[i].second;
                bound = true;
            }
            i = j;
        }
    }
    const Unit& u = w.units()[lead];
    for (int pass = 0; pass < 2; ++pass) {
        auto shared = [&](Fixed x, Fixed y) {
            if (pass > 0) return false;
            for (std::size_t k = 0; k < squads_.size(); ++k) {
                const Squad& o = squads_[k];
                if (k == squad || !o.has_goal) continue;
                if (raw_d2(x, y, o.x, o.y) <= std::int64_t(o.reach.raw()) * o.reach.raw()) return true;
            }
            return false;
        };
        std::int64_t best = -1;
        for (std::size_t i = 0; i < sites_.size(); ++i) {
            const Site& p = sites_[i];
            if (p.done || shared(p.x, p.y)) continue;
            if (bound) {
                const std::int32_t r = region_of(nav, regions, p.x, p.y);
                if (r >= 0 && r != region) continue;
            }
            const std::int64_t d2 = raw_d2(p.x, p.y, u.x, u.y);
            if (best >= 0 && d2 >= best) continue;
            if (barred(p.x, p.y)) continue;
            best = d2;
            s.site = int(i);
            s.x = p.x;
            s.y = p.y;
        }
        if (best < 0) {
            const Fixed half = Fixed::from_ratio(1, 2);
            for (int cy = 0; cy < h_; ++cy)
                for (int cx = 0; cx < w_; ++cx) {
                    if (covered_[std::size_t(cy) * std::size_t(w_) + std::size_t(cx)]) continue;
                    const Fixed x = bounds_.min_x + Fixed::from_int(cx) + half, y = bounds_.min_y + Fixed::from_int(cy) + half;
                    const std::int64_t d2 = raw_d2(x, y, u.x, u.y);
                    if (best >= 0 && d2 >= best) continue;
                    if (bound && region_of(nav, regions, x, y) != region) continue;
                    if (shared(x, y) || barred(x, y)) continue;
                    best = d2;
                    s.site = -1;
                    s.x = x;
                    s.y = y;
                }
        }
        if (best < 0) continue;
        s.has_goal = true;
        s.reach = u.sight;
        s.deadline = w.tick() + 2 * walk_ticks(w, u, s.x, s.y) + 2 * sim::World::kTicksPerSecond;
        return true;
    }
    return false;
}

void HuntSweep::command(sim::World& w, const std::vector<std::uint32_t>& units, const std::vector<std::int32_t>& regions,
                        const HuntGather* gather) {
    if (units.empty()) return;
    enlist(units);
    auto busy = [&](const Squad& s) {
        return gather && std::all_of(s.units.begin(), s.units.end(), [&](std::uint32_t id) { return gather->held(id); });
    };
    if (gather && std::all_of(squads_.begin(), squads_.end(), busy)) return;
    for (Squad& s : squads_) {
        if (s.has_goal && gather && (busy(s) || gather->barred(s.x, s.y))) s.has_goal = false;
        if (s.has_goal && goal_open(s) && w.tick() >= s.deadline) {
            if (s.site >= 0) sites_[std::size_t(s.site)].done = true;
            if (!covered_.empty()) cover(s.x, s.y, std::max(s.reach, Fixed::from_int(1)));
        }
        if (!goal_open(s)) s.has_goal = false;
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool any = false, put_off = false;
        for (std::size_t k = 0; k < squads_.size(); ++k) {
            if (squads_[k].units.empty() || busy(squads_[k])) continue;
            if (squads_[k].has_goal || pick_goal(w, k, regions, gather, put_off)) any = true;
        }
        if (any || put_off) break;
        if (attempt == 0) restart(w);
    }
    for (const Squad& s : squads_)
        if (s.has_goal)
            for (std::uint32_t id : s.units)
                if (!gather || !gather->held(id)) issue_unless_same(w, id, Order{OrderType::AttackMove, s.x, s.y, sim::kNoTarget});
}

}
