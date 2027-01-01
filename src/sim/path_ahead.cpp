#include "omc/sim/path_ahead.hpp"

#include <algorithm>
#include <atomic>
#include <cstdlib>

#include "omc/core/par_rows.hpp"
#include "omc/sim/world.hpp"

namespace omc::sim {

static bool drop_all() {
    static const bool old = std::getenv("OMC_PATHS_AHEAD_DROP_OLD") != nullptr;
    return old;
}

void PathsAhead::clear() {
    for (std::size_t k = 0; k < count_; ++k) {
        const Row& r = rows_[k];
        if (r.used) continue;
        if (unused_.size() <= r.unit) unused_.resize(std::size_t(r.unit) + 1);
        unused_[r.unit] = r.ask;
    }
    count_ = 0;
    rounds_ = 0;
    for (PathFinder::Kept& lane : lanes_) lane.forget_steps();
}

void PathsAhead::add(std::uint32_t unit, const PathAsk& ask) {
    if (ask.window) return;
    if (unit < unused_.size() && unused_[unit] == ask) return;
    if (rows_.size() <= count_) rows_.emplace_back();
    Row& r = rows_[count_++];
    r.unit = unit;
    r.ask = ask;
    r.used = false;
}

void PathsAhead::solve(const NavGrid& g) {
    if (count_ < kFewest) {
        count_ = 0;
        return;
    }
    todo_.resize(count_);
    for (std::size_t k = 0; k < count_; ++k) todo_[k] = k;
    solve_rows(g);
}

void PathsAhead::solve_rows(const NavGrid& g) {
    g.clearance(0, 0);
    core::RowPool& pool = core::RowPool::instance();
    const int lanes = pool.workers() + 1;
    if (lanes_.size() < std::size_t(lanes)) lanes_.resize(std::size_t(lanes));
    std::atomic<std::size_t> next{0};
    pool.run(0, lanes, 1, [&](int from, int to) {
        for (int lane = from; lane < to; ++lane)
            for (std::size_t k = next.fetch_add(1); k < todo_.size(); k = next.fetch_add(1)) {
                Row& r = rows_[todo_[k]];
                r.judged = g.noted().size();
                r.broken = PathFinder::kScratchOld || drop_all();
                if (!r.broken) {
                    r.seen.begin(g.width(), g.height());
                    r.seen.mark_box(r.ask.sx, r.ask.sy, g.is_blocked_cell(r.ask.sx, r.ask.sy) ? PathFinder::kMaxRing : 0);
                    r.seen.mark_box(r.ask.gx, r.ask.gy, g.is_blocked_cell(r.ask.gx, r.ask.gy) ? PathFinder::kMaxRing : 0);
                }
                PathFinder::Kept& kept = lanes_[std::size_t(lane)];
                kept.seen = r.broken ? nullptr : &r.seen;
                r.ask.solve(g, r.cells, &kept);
                kept.seen = nullptr;
            }
    });
    solved_ += static_cast<long long>(todo_.size());
}

bool PathsAhead::holds(Row& r, const NavGrid& g) {
    if (r.broken || g.lost_count()) return false;
    const int reach = r.ask.reach(g);
    for (; r.judged < g.noted().size() && !r.broken; ++r.judged) r.broken = r.seen.near(g.noted()[r.judged].x, g.noted()[r.judged].y, reach);
    return !r.broken;
}

void PathsAhead::solve_again(const NavGrid& g, std::size_t from) {
    if (rounds_ == kMostRounds || drop_all() || g.lost_count()) return;
    todo_.clear();
    for (std::size_t k = from; k < count_; ++k)
        if (!rows_[k].used && rows_[k].ask.shape != g.shape() && !holds(rows_[k], g)) todo_.push_back(k);
    if (todo_.size() < kFewest) return;
    ++rounds_;
    for (const std::size_t k : todo_) rows_[k].ask.shape = g.shape();
    solve_rows(g);
}

const std::vector<NavCell>* PathsAhead::find(const NavGrid& g, std::uint32_t unit, const PathAsk& ask) {
    const auto end = rows_.begin() + std::ptrdiff_t(count_);
    const auto at = std::lower_bound(rows_.begin(), end, unit, [](const Row& r, std::uint32_t id) { return r.unit < id; });
    if (at == end || at->unit != unit) return nullptr;
    PathAsk same = ask;
    same.shape = at->ask.shape;
    if (!(at->ask == same)) return nullptr;
    if (at->ask.shape != ask.shape && !holds(*at, g)) {
        solve_again(g, std::size_t(at - rows_.begin()));
        if (at->ask.shape != ask.shape) return nullptr;
    }
    held_ += at->ask.shape != ask.shape;
    at->used = true;
    return &at->cells;
}

PathAsk World::path_ask(const Unit& u, Fixed gx, Fixed gy) const {
    PathAsk a;
    nav_.to_cell(u.x, u.y, a.sx, a.sy);
    nav_.to_cell(gx, gy, a.gx, a.gy);
    a.px = gx;
    a.py = gy;
    a.radius = wall_fit_radius(u);
    a.slack = wall_gap_slack();
    a.can_jump = u.can_jump;
    a.crush_ff = u.crushes_ff;
    a.cliffs = u.walks_cliffs;
    a.nearest = rules_.path_nearest_fallback;
    if (rules_.cliff_leap && u.can_jump && u.jump_range.raw() > 0 && nav_.cell_size().raw() > 0)
        a.leap = std::max(1, int(u.jump_range.raw() / nav_.cell_size().raw()));
    static const bool kJumpDataOld = std::getenv("OMC_REAPER_JUMP_DATA_OLD") != nullptr;
    a.window = !kJumpDataOld && u.can_jump && u.jump_dh_max.raw() > 0 && !level_heights_.empty();
    a.shape = nav_.shape();
    return a;
}

void World::solve_paths_ahead() {
    PathsAhead& ahead = scratch_.ahead;
    ahead.clear();
    scratch_.path.forget_steps();
    nav_.watch(false);
    static const bool kOld = std::getenv("OMC_PATHS_AHEAD_OLD") != nullptr;
    if (kOld || !nav_.has_blocked() || core::RowPool::instance().workers() == 0) return;
    for (const Unit& u : units_) {
        if (!u.alive || u.flying || u.glides || u.loaded || (u.burrowed && !u.can_burrow_move) || u.orders.empty()) continue;
        const Order& o = u.orders.front();
        if (o.type != OrderType::Move && o.type != OrderType::AttackMove) continue;
        int gcx = 0, gcy = 0;
        nav_.to_cell(o.tx, o.ty, gcx, gcy);
        if (u.path_next < u.path.size() && u.path_gx == gcx && u.path_gy == gcy && u.path_rev == nav_.revision()) continue;
        ahead.add(u.id, path_ask(u, o.tx, o.ty));
    }
    nav_.set_gap_slack(wall_gap_slack());
    nav_.watch(true);
    ahead.solve(nav_);
    nav_.set_gap_slack(Fixed());
}

}
