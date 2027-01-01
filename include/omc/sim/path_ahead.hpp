#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "omc/sim/nav.hpp"

namespace omc::sim {

struct PathAsk {
    int sx = 0, sy = 0, gx = 0, gy = 0, leap = 1;
    Fixed px, py, radius, slack;
    bool can_jump = false, crush_ff = false, cliffs = false, nearest = false, window = false;
    std::uint64_t shape = 0;

    bool operator==(const PathAsk& o) const {
        return sx == o.sx && sy == o.sy && gx == o.gx && gy == o.gy && leap == o.leap && px == o.px && py == o.py && radius == o.radius &&
               slack == o.slack && can_jump == o.can_jump && crush_ff == o.crush_ff && cliffs == o.cliffs && nearest == o.nearest &&
               window == o.window && shape == o.shape;
    }

    int reach(const NavGrid& g) const {
        const int body = g.cell_size().raw() > 0 && radius.raw() > 0 ? (radius / g.cell_size()).floor() + 2 : 0;
        return std::max(4, body) + 2 + (can_jump ? std::max(1, leap) + 1 : 0);
    }

    void solve(const NavGrid& g, std::vector<NavCell>& out, PathFinder::Kept* kept) const {
        find_path(g, sx, sy, gx, gy, out, can_jump, crush_ff, cliffs, &px, &py, radius, leap, nearest, nullptr, kept);
    }
};

class PathsAhead {
public:
    static constexpr std::size_t kFewest = 8;

    void clear();
    void add(std::uint32_t unit, const PathAsk& ask);
    void solve(const NavGrid& g);
    const std::vector<NavCell>* find(const NavGrid& g, std::uint32_t unit, const PathAsk& ask);
    long long solved() const { return solved_; }
    long long held() const { return held_; }

private:
    struct Row {
        std::uint32_t unit = 0;
        PathAsk ask;
        std::vector<NavCell> cells;
        bool used = false, broken = false;
        NavSeen seen;
        std::size_t judged = 0;
    };

    static constexpr int kMostRounds = 3;
    static bool holds(Row& r, const NavGrid& g);
    void solve_rows(const NavGrid& g);
    void solve_again(const NavGrid& g, std::size_t from);

    std::vector<Row> rows_;
    std::vector<std::size_t> todo_;
    std::size_t count_ = 0;
    int rounds_ = 0;
    std::vector<PathAsk> unused_;
    std::vector<PathFinder::Kept> lanes_;
    long long solved_ = 0, held_ = 0;
};

}
