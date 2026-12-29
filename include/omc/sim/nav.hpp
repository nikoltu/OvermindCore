#pragma once

#include <cstdint>
#include <limits>
#include <queue>
#include <vector>

#include "omc/core/nav_grid.hpp"

namespace omc::sim {

inline constexpr int32_t kNavJumpCost = 40;

inline constexpr int32_t kNavFFCost = 30;

struct PathFinder {
    struct Cand { int x, y; int64_t dg, ds; };
    struct QN {
        int32_t f, h;
        int idx;
    };
    struct Worse {
        bool operator()(const QN& a, const QN& b) const {
            if (a.f != b.f) return a.f > b.f;
            if (a.h != b.h) return a.h > b.h;
            return a.idx > b.idx;
        }
    };

    static constexpr int kMaxRing = 8;
    static constexpr int32_t kInf = std::numeric_limits<int32_t>::max();
    static constexpr int DX[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
    static constexpr int DY[8] = {-1, -1, -1, 0, 0, 1, 1, 1};

    const NavGrid& g;
    int sx, sy, gx, gy;
    std::vector<NavCell>& out;
    const bool can_jump, crush_ff, can_walk_cliffs;
    const Fixed radius;
    const int leap_cells;
    const bool nearest_fallback;
    std::vector<uint8_t>* reached;
    const int W = g.width();
    int goal = 0, best_idx = -1;
    std::vector<int32_t> gscore{}, came{};
    std::vector<uint8_t> closed{};
    std::priority_queue<QN, std::vector<QN>, Worse> open{};

    bool nearest_free(int& cx, int& cy) const {
        for (int r = 1; r <= kMaxRing; ++r)
            for (int dy = -r; dy <= r; ++dy)
                for (int dx = -r; dx <= r; ++dx) {
                    if (dx > -r && dx < r && dy > -r && dy < r) continue;
                    const int nx = cx + dx, ny = cy + dy;
                    if (!g.in_bounds(nx, ny) || g.is_blocked_cell(nx, ny)) continue;
                    cx = nx;
                    cy = ny;
                    return true;
                }
        return false;
    }

    std::vector<Cand> free_cells_near_goal(int64_t gpx, int64_t gpy) const {
        std::vector<Cand> cands;
        const int64_t half = g.cell_size().raw() / 2;
        for (int dy = -kMaxRing; dy <= kMaxRing; ++dy)
            for (int dx = -kMaxRing; dx <= kMaxRing; ++dx) {
                const int nx = gx + dx, ny = gy + dy;
                if (!g.in_bounds(nx, ny) || g.is_blocked_cell(nx, ny)) continue;
                if (!g.admits(nx, ny, radius)) continue;
                Fixed ccx, ccy;
                g.cell_center(nx, ny, ccx, ccy);
                const int64_t x0 = int64_t(ccx.raw()) - half, x1 = int64_t(ccx.raw()) + half;
                const int64_t y0 = int64_t(ccy.raw()) - half, y1 = int64_t(ccy.raw()) + half;
                const int64_t qx = gpx < x0 ? x0 - gpx : (gpx > x1 ? gpx - x1 : 0);
                const int64_t qy = gpy < y0 ? y0 - gpy : (gpy > y1 ? gpy - y1 : 0);
                const int64_t ddx = nx - sx, ddy = ny - sy;
                cands.push_back(Cand{nx, ny, qx * qx + qy * qy, ddx * ddx + ddy * ddy});
            }
        std::stable_sort(cands.begin(), cands.end(), [](const Cand& a, const Cand& b) {
            return a.dg != b.dg ? a.dg < b.dg : a.ds < b.ds;
        });
        return cands;
    }

    void path_to(const Cand& c, bool fallback, std::vector<uint8_t>* reach) const {
        out.clear();
        PathFinder{g, sx, sy, c.x, c.y, out, can_jump, crush_ff, can_walk_cliffs, radius, leap_cells, fallback, reach}.search();
    }

    void go_near_goal(const std::vector<Cand>& cands) const {
        constexpr std::size_t kMaxCandidates = 8;
        std::vector<uint8_t> reach;
        path_to(cands[0], false, &reach);
        if (!out.empty()) return;
        for (std::size_t c = 1; c < cands.size() && c < kMaxCandidates && !reach.empty(); ++c) {
            if (!reach[std::size_t(cands[c].y) * std::size_t(g.width()) + std::size_t(cands[c].x)]) continue;
            path_to(cands[c], false, nullptr);
            if (!out.empty()) return;
        }
        if (nearest_fallback) path_to(cands[0], true, nullptr);
    }

    int index(int x, int y) const { return y * W + x; }

    int32_t heur(int x, int y) const {
        int dx = x > gx ? x - gx : gx - x;
        int dy = y > gy ? y - gy : gy - y;
        int mn = dx < dy ? dx : dy;
        int mx = dx < dy ? dy : dx;
        return int32_t(10 * mx + 4 * mn);
    }

    void reach_cell(int ni, int nx, int ny, int from, int32_t tentative) {
        if (tentative >= gscore[size_t(ni)]) return;
        gscore[size_t(ni)] = tentative;
        came[size_t(ni)] = from;
        const int32_t hh = heur(nx, ny);
        open.push(QN{tentative + hh, hh, ni});
    }

    void walk(int from, int cx, int cy) {
        const int32_t base = gscore[size_t(from)];
        for (int k = 0; k < 8; ++k) {
            const int nx = cx + DX[k], ny = cy + DY[k];
            if (!g.in_bounds(nx, ny)) continue;
            bool via_ff = false;
            if (g.is_blocked_cell(nx, ny)) {
                if (crush_ff && g.has_ff() && g.is_ff_cell(nx, ny)) via_ff = true;
                else continue;
            }
            if (!via_ff && goal != index(nx, ny) && !g.admits(nx, ny, radius) && !g.corner_flank(nx, ny, radius)) continue;
            const bool diag = (DX[k] != 0 && DY[k] != 0);
            if (diag) {
                const bool ba = g.is_blocked_cell(cx + DX[k], cy), bb = g.is_blocked_cell(cx, cy + DY[k]);
                if ((ba || bb) && !(ba && bb && g.corner_open(cx, cy, DX[k], DY[k], radius))) continue;
            }
            const int ni = index(nx, ny);
            if (closed[size_t(ni)]) continue;
            int32_t step_cost = (diag ? 14 : 10) + (via_ff ? kNavFFCost : 0);
            if (!g.can_traverse(cx, cy, nx, ny, can_jump, can_walk_cliffs)) continue;
            if (g.is_leap_edge(cx, cy, nx, ny, can_walk_cliffs))
                step_cost += kNavJumpCost;
            reach_cell(ni, nx, ny, from, base + step_cost);
        }
    }

    void leap_far(int from, int cx, int cy) {
        const int32_t base = gscore[size_t(from)];
        for (int k = 0; k < 8; ++k) {
            int run = 0, lx = cx, ly = cy;
            for (;;) {
                lx += DX[k];
                ly += DY[k];
                if (!g.in_bounds(lx, ly) || !g.is_cliff_cell(lx, ly)) break;
                if (++run > leap_cells) break;
            }
            if (run < 1 || run > leap_cells) continue;
            if (!g.in_bounds(lx, ly) || g.is_blocked_cell(lx, ly)) continue;
            if (!g.jump_allowed(cx, cy, lx, ly)) continue;
            if (!g.admits(lx, ly, radius) && index(lx, ly) != goal) continue;
            const int li = index(lx, ly);
            if (closed[size_t(li)]) continue;
            const bool diag = DX[k] != 0 && DY[k] != 0;
            reach_cell(li, lx, ly, from, base + (diag ? 14 : 10) * (run + 1) + kNavJumpCost);
        }
    }

    void leap_near(int from, int cx, int cy) {
        const int32_t base = gscore[size_t(from)];
        static const int JX[4] = {0, -1, 1, 0};
        static const int JY[4] = {-1, 0, 0, 1};
        for (int k = 0; k < 4; ++k) {
            const int wx = cx + JX[k], wy = cy + JY[k];
            const int lx = cx + 2 * JX[k], ly = cy + 2 * JY[k];
            if (!g.is_cliff_cell(wx, wy)) continue;
            if (!g.in_bounds(lx, ly) || g.is_blocked_cell(lx, ly)) continue;
            if (!g.jump_allowed(cx, cy, lx, ly)) continue;
            const int li = index(lx, ly);
            if (closed[size_t(li)]) continue;
            reach_cell(li, lx, ly, from, base + 20 + kNavJumpCost);
        }
    }

    bool reach_goal() {
        int32_t best_h = kInf, best_g = kInf;
        while (!open.empty()) {
            const QN cur = open.top();
            open.pop();
            if (closed[size_t(cur.idx)]) continue;
            closed[size_t(cur.idx)] = 1;
            if (cur.h < best_h || (cur.h == best_h && gscore[size_t(cur.idx)] < best_g)) {
                best_h = cur.h;
                best_g = gscore[size_t(cur.idx)];
                best_idx = cur.idx;
            }
            if (cur.idx == goal) return true;
            const int cx = cur.idx % W, cy = cur.idx / W;
            walk(cur.idx, cx, cy);
            if (can_jump && g.has_cliffs()) {
                if (leap_cells > 1) leap_far(cur.idx, cx, cy);
                else leap_near(cur.idx, cx, cy);
            }
        }
        return false;
    }

    void search() {
        const size_t cells = size_t(W * g.height());
        gscore.assign(cells, kInf);
        came.assign(cells, -1);
        closed.assign(cells, 0);
        goal = index(gx, gy);
        gscore[size_t(index(sx, sy))] = 0;
        const int32_t hs = heur(sx, sy);
        open.push(QN{hs, hs, index(sx, sy)});
        int end = goal;
        if (!reach_goal()) {
            if (reached) reached->swap(closed);
            if (!nearest_fallback || best_idx < 0) return;
            end = best_idx;
        }
        std::vector<NavCell> rev;
        for (int at = end; at != -1; at = came[size_t(at)])
            rev.push_back(NavCell{at % W, at / W});
        for (size_t i = rev.size(); i-- > 0;) out.push_back(rev[i]);
    }

    void run(const Fixed* goal_point_x, const Fixed* goal_point_y) {
        out.clear();
        if (!g.in_bounds(sx, sy) || !g.in_bounds(gx, gy)) return;
        if (g.is_blocked_cell(sx, sy) && !nearest_free(sx, sy)) return;
        if (g.is_blocked_cell(gx, gy)) {
            Fixed ccx, ccy;
            g.cell_center(gx, gy, ccx, ccy);
            const std::vector<Cand> cands = free_cells_near_goal((goal_point_x ? *goal_point_x : ccx).raw(), (goal_point_y ? *goal_point_y : ccy).raw());
            if (!cands.empty()) return go_near_goal(cands);
            if (!nearest_fallback) return;
        }
        search();
    }
};

inline void find_path(const NavGrid& g, int sx, int sy, int gx, int gy,
                      std::vector<NavCell>& out, bool can_jump = false, bool crush_ff = false,
                      bool can_walk_cliffs = false, const Fixed* goal_point_x = nullptr,
                      const Fixed* goal_point_y = nullptr, Fixed radius = Fixed(), int leap_cells = 1,
                      bool nearest_fallback = false, std::vector<uint8_t>* reached = nullptr) {
    PathFinder{g, sx, sy, gx, gy, out, can_jump, crush_ff, can_walk_cliffs, radius, leap_cells, nearest_fallback, reached}
        .run(goal_point_x, goal_point_y);
}

inline std::vector<int32_t> ground_regions(const NavGrid& g, const std::vector<std::uint16_t>& claims) {
    const int W = g.width(), H = g.height();
    std::vector<int32_t> region(size_t(W) * size_t(H), -1);
    if (W <= 0 || H <= 0) return region;
    const bool use_claims = claims.size() == region.size();
    auto terrain_blocked = [&](int x, int y) {
        if (!g.is_blocked_cell(x, y)) return false;
        return !use_claims || claims[size_t(y) * size_t(W) + size_t(x)] == 0;
    };
    static const int DX[8] = {-1, 0, 1, -1, 1, -1, 0, 1};
    static const int DY[8] = {-1, -1, -1, 0, 0, 1, 1, 1};
    std::vector<int> stack;
    int32_t next = 0;
    for (int y0 = 0; y0 < H; ++y0)
        for (int x0 = 0; x0 < W; ++x0) {
            const size_t i0 = size_t(y0) * size_t(W) + size_t(x0);
            if (region[i0] >= 0 || terrain_blocked(x0, y0)) continue;
            region[i0] = next;
            stack.assign(1, int(i0));
            while (!stack.empty()) {
                const int cur = stack.back();
                stack.pop_back();
                const int cx = cur % W, cy = cur / W;
                for (int k = 0; k < 8; ++k) {
                    const int nx = cx + DX[k], ny = cy + DY[k];
                    if (!g.in_bounds(nx, ny)) continue;
                    const size_t ni = size_t(ny) * size_t(W) + size_t(nx);
                    if (region[ni] >= 0 || terrain_blocked(nx, ny)) continue;
                    if (DX[k] != 0 && DY[k] != 0 && terrain_blocked(cx + DX[k], cy) && terrain_blocked(cx, cy + DY[k]) &&
                        !g.corner_open(cx, cy, DX[k], DY[k], Fixed::from_ratio(3, 8)))
                        continue;
                    if (!g.can_traverse(cx, cy, nx, ny)) continue;
                    region[ni] = next;
                    stack.push_back(int(ni));
                }
            }
            ++next;
        }
    return region;
}

}
