#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <limits>
#include <vector>

#include "omc/core/nav_grid.hpp"

namespace omc::sim {

inline constexpr int32_t kNavJumpCost = 40;

inline constexpr int32_t kNavFFCost = 30;

class NavSeen {
public:
    void begin(int w, int h) {
        wide_ = (w + 3) / 4;
        tall_ = (h + 3) / 4;
        bits_.assign((std::size_t(wide_) * std::size_t(tall_) + 63) / 64, 0);
    }
    void mark(int x, int y) {
        const std::size_t at = std::size_t(y / 4) * std::size_t(wide_) + std::size_t(x / 4);
        bits_[at / 64] |= std::uint64_t(1) << (at % 64);
    }
    void mark_box(int x, int y, int r) {
        for (int by = std::max(0, y - r) / 4; by < tall_ && by * 4 <= y + r; ++by)
            for (int bx = std::max(0, x - r) / 4; bx < wide_ && bx * 4 <= x + r; ++bx) mark(bx * 4, by * 4);
    }
    bool near(int x, int y, int r) const {
        for (int by = std::max(0, y - r) / 4; by < tall_ && by * 4 <= y + r; ++by)
            for (int bx = std::max(0, x - r) / 4; bx < wide_ && bx * 4 <= x + r; ++bx) {
                const std::size_t at = std::size_t(by) * std::size_t(wide_) + std::size_t(bx);
                if (bits_[at / 64] >> (at % 64) & 1u) return true;
            }
        return false;
    }

private:
    int wide_ = 0, tall_ = 0;
    std::vector<std::uint64_t> bits_;
};

class NavQueue {
public:
    void put(std::int32_t f, std::int32_t h, int idx) {
        const std::int32_t low = count_ ? std::min(low_, f) : f, high = count_ ? std::max(high_, f) : f;
        if (std::size_t(high - low) >= rows_.size()) widen(std::size_t(high - low) + 1);
        low_ = low;
        high_ = high;
        std::vector<std::uint64_t>& row = rows_[at(f)];
        row.push_back(std::uint64_t(std::uint32_t(h)) << 32 | std::uint32_t(idx));
        std::push_heap(row.begin(), row.end(), std::greater<>());
        ++count_;
    }

    bool take(std::int32_t& h, int& idx) {
        if (!count_) return false;
        while (rows_[at(low_)].empty()) ++low_;
        std::vector<std::uint64_t>& row = rows_[at(low_)];
        std::pop_heap(row.begin(), row.end(), std::greater<>());
        h = std::int32_t(row.back() >> 32);
        idx = int(std::uint32_t(row.back()));
        row.pop_back();
        --count_;
        return true;
    }

    void clear() {
        for (std::int32_t f = low_; count_ && f <= high_; ++f) rows_[at(f)].clear();
        count_ = 0;
    }

private:
    std::size_t at(std::int32_t f) const { return std::size_t(f) & (rows_.size() - 1); }

    void widen(std::size_t need) {
        std::size_t size = std::max<std::size_t>(rows_.size(), 128);
        while (size < need) size *= 2;
        std::vector<std::vector<std::uint64_t>> wider(size);
        for (std::int32_t f = low_; count_ && f <= high_; ++f) wider[std::size_t(f) & (size - 1)].swap(rows_[at(f)]);
        rows_.swap(wider);
    }

    std::vector<std::vector<std::uint64_t>> rows_;
    std::size_t count_ = 0;
    std::int32_t low_ = 0, high_ = 0;
};

struct NavSteps {
    std::uint64_t shape = 0;
    std::int32_t radius = -1, slack = 0;
    bool cliffs = false;
    std::vector<std::uint8_t> known, open;

    bool fits(const NavGrid& g, Fixed r, bool walks_cliffs) const {
        return shape == g.shape() && radius == r.raw() && slack == g.gap_slack().raw() && cliffs == walks_cliffs && known.size() == std::size_t(g.width()) * std::size_t(g.height());
    }

    void begin(const NavGrid& g, Fixed r, bool walks_cliffs) {
        shape = g.shape();
        radius = r.raw();
        slack = g.gap_slack().raw();
        cliffs = walks_cliffs;
        known.assign(std::size_t(g.width()) * std::size_t(g.height()), 0);
        open.assign(known.size(), 0);
    }
};

struct PathFinder {
    struct Cand { int x, y; int64_t dg, ds; };
    static constexpr int kIndexBits = 20, kHeurBits = 18;
    static constexpr bool packs(int w, int h) {
        const std::int64_t far = std::max(w, h), near = std::min(w, h);
        return far * near <= std::int64_t(1) << kIndexBits && 10 * far + 4 * near < std::int64_t(1) << kHeurBits;
    }
    struct Far {
        int32_t f, h;
        int idx;
        bool operator>(const Far& o) const { return f != o.f ? f > o.f : h != o.h ? h > o.h : idx > o.idx; }
    };
    struct Kept {
        std::vector<int32_t> gscore, came;
        std::vector<uint8_t> closed;
        std::vector<int> touched;
        std::vector<std::uint64_t> open;
        std::vector<Far> open_far;
        NavQueue queue;
        NavSeen* seen = nullptr;
        std::array<NavSteps, 4> steps;
        std::size_t next_steps = 0;

        void forget_steps() {
            for (NavSteps& s : steps) s.radius = -1;
        }

        NavSteps* steps_for(const NavGrid& g, Fixed radius, bool cliffs) {
            for (NavSteps& s : steps)
                if (s.fits(g, radius, cliffs)) return &s;
            NavSteps& s = steps[next_steps++ % steps.size()];
            s.begin(g, radius, cliffs);
            return &s;
        }
    };
    static std::uint64_t packed(int32_t f, int32_t h, int idx) {
        return (std::uint64_t(f) << (kIndexBits + kHeurBits)) | (std::uint64_t(h) << kIndexBits) | std::uint64_t(idx);
    }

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
    Kept* kept;
    const int W = g.width();
    const bool wide = !packs(W, g.height());
    int goal = 0, best_idx = -1;
    std::vector<int32_t> gscore{}, came{};
    std::vector<uint8_t> closed{};
    std::vector<int> touched{};
    std::vector<std::uint64_t> open{};
    std::vector<Far> open_far{};
    NavQueue queue{};
    NavSteps* steps = nullptr;
    const bool rows = kept && !kQueueOld && !kScratchOld;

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
        PathFinder{g, sx, sy, c.x, c.y, out, can_jump, crush_ff, can_walk_cliffs, radius, leap_cells, fallback, reach, kept}.search();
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

    void put(int32_t f, int32_t h, int idx) {
        if (rows) return queue.put(f, h, idx);
        if (wide) {
            open_far.push_back({f, h, idx});
            std::push_heap(open_far.begin(), open_far.end(), std::greater<>());
            return;
        }
        open.push_back(packed(f, h, idx));
        std::push_heap(open.begin(), open.end(), std::greater<>());
    }

    bool take(int32_t& h, int& idx) {
        if (rows) return queue.take(h, idx);
        if (wide) {
            if (open_far.empty()) return false;
            std::pop_heap(open_far.begin(), open_far.end(), std::greater<>());
            h = open_far.back().h;
            idx = open_far.back().idx;
            open_far.pop_back();
            return true;
        }
        if (open.empty()) return false;
        std::pop_heap(open.begin(), open.end(), std::greater<>());
        idx = int(open.back() & ((1u << kIndexBits) - 1));
        h = int32_t((open.back() >> kIndexBits) & ((1u << kHeurBits) - 1));
        open.pop_back();
        return true;
    }

    void reach_cell(int ni, int nx, int ny, int from, int32_t tentative) {
        if (tentative >= gscore[size_t(ni)]) return;
        if (gscore[size_t(ni)] == kInf) touched.push_back(ni);
        gscore[size_t(ni)] = tentative;
        came[size_t(ni)] = from;
        const int32_t hh = heur(nx, ny);
        put(tentative + hh, hh, ni);
    }

    bool step_open(int cx, int cy, int k, bool to_goal) const {
        const int nx = cx + DX[k], ny = cy + DY[k];
        if (!g.in_bounds(nx, ny) || g.is_blocked_cell(nx, ny)) return false;
        if (DX[k] != 0 && DY[k] != 0) {
            const bool ba = g.is_blocked_cell(nx, cy), bb = g.is_blocked_cell(cx, ny);
            if ((ba || bb) && !(ba && bb && g.corner_open(cx, cy, DX[k], DY[k], radius))) return false;
        }
        return g.can_traverse(cx, cy, nx, ny, false, can_walk_cliffs) && (to_goal || g.body_slides(cx, cy, nx, ny, radius));
    }

    void walk_known(int from, int cx, int cy) {
        const int32_t base = gscore[size_t(from)];
        std::uint8_t &known = steps->known[size_t(from)], &open_to = steps->open[size_t(from)];
        const bool rim = cx == 0 || cy == 0 || cx == W - 1 || cy == g.height() - 1;
        for (int k = 0; k < 8; ++k) {
            if (rim && !g.in_bounds(cx + DX[k], cy + DY[k])) continue;
            const int ni = from + DY[k] * W + DX[k];
            const int32_t cost = base + (DX[k] != 0 && DY[k] != 0 ? 14 : 10);
            const std::uint8_t bit = std::uint8_t(1u << k);
            if (ni == goal) {
                if (closed[size_t(ni)] || gscore[size_t(ni)] <= cost || !step_open(cx, cy, k, true)) continue;
            } else {
                if ((known & bit) && !(open_to & bit)) continue;
                if (closed[size_t(ni)] || gscore[size_t(ni)] <= cost) continue;
                if (!(known & bit)) {
                    known = std::uint8_t(known | bit);
                    if (!step_open(cx, cy, k, false)) continue;
                    open_to = std::uint8_t(open_to | bit);
                }
            }
            reach_cell(ni, cx + DX[k], cy + DY[k], from, cost);
        }
    }

    void walk(int from, int cx, int cy) {
        if (steps) return walk_known(from, cx, cy);
        const int32_t base = gscore[size_t(from)];
        for (int k = 0; k < 8; ++k) {
            const int nx = cx + DX[k], ny = cy + DY[k];
            if (!g.in_bounds(nx, ny)) continue;
            bool via_ff = false;
            if (g.is_blocked_cell(nx, ny)) {
                if (crush_ff && g.has_ff() && g.is_ff_cell(nx, ny)) via_ff = true;
                else continue;
            }
            if (closed[size_t(index(nx, ny))]) continue;
            if (!kScratchOld && gscore[size_t(index(nx, ny))] <= base + (DX[k] != 0 && DY[k] != 0 ? 14 : 10)) continue;
            if (!via_ff && goal != index(nx, ny) && !g.body_slides(cx, cy, nx, ny, radius)) continue;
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
        int32_t left = 0;
        for (int at = 0; take(left, at);) {
            if (closed[size_t(at)]) continue;
            closed[size_t(at)] = 1;
            if (left < best_h || (left == best_h && gscore[size_t(at)] < best_g)) {
                best_h = left;
                best_g = gscore[size_t(at)];
                best_idx = at;
            }
            if (at == goal) return true;
            const int cx = at % W, cy = at / W;
            walk(at, cx, cy);
            if (can_jump && g.has_cliffs()) {
                if (leap_cells > 1) leap_far(at, cx, cy);
                else leap_near(at, cx, cy);
            }
        }
        return false;
    }

    inline static const bool kQueueOld = std::getenv("OMC_PATH_QUEUE_OLD") != nullptr;
    inline static const bool kStepsOld = std::getenv("OMC_PATH_STEPS_OLD") != nullptr;
    inline static const bool kScratchOld = std::getenv("OMC_PATH_SCRATCH_OLD") != nullptr;

    void trade(Kept& kept) {
        gscore.swap(kept.gscore);
        came.swap(kept.came);
        closed.swap(kept.closed);
        touched.swap(kept.touched);
        open.swap(kept.open);
        open_far.swap(kept.open_far);
        std::swap(queue, kept.queue);
    }

    void search() {
        const size_t cells = size_t(W * g.height());
        if (kScratchOld || !kept) {
            fill(cells);
            return find();
        }
        trade(*kept);
        if (gscore.size() != cells) fill(cells);
        if (!kStepsOld && !can_jump && !(crush_ff && g.has_ff())) steps = kept->steps_for(g, radius, can_walk_cliffs);
        find();
        for (const int at : touched) {
            gscore[size_t(at)] = kInf;
            closed[size_t(at)] = 0;
        }
        if (kept->seen)
            for (const int at : touched) kept->seen->mark(at % W, at / W);
        touched.clear();
        queue.clear();
        open.clear();
        open_far.clear();
        trade(*kept);
    }

    void fill(size_t cells) {
        gscore.assign(cells, kInf);
        came.assign(cells, -1);
        closed.assign(cells, 0);
    }

    void find() {
        goal = index(gx, gy);
        touched.push_back(index(sx, sy));
        gscore[size_t(index(sx, sy))] = 0;
        came[size_t(index(sx, sy))] = -1;
        const int32_t hs = heur(sx, sy);
        put(hs, hs, index(sx, sy));
        int end = goal;
        if (!reach_goal()) {
            if (reached) *reached = closed;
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
                      bool nearest_fallback = false, std::vector<uint8_t>* reached = nullptr,
                      PathFinder::Kept* kept = nullptr) {
    PathFinder{g, sx, sy, gx, gy, out, can_jump, crush_ff, can_walk_cliffs, radius, leap_cells, nearest_fallback, reached, kept}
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
