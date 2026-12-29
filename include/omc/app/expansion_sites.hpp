#pragma once

#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "omc/core/fixed.hpp"
#include "omc/sim/fixed_math.hpp"

namespace omc::app {

inline int whole_or_lowest(double v) {
    return v > -2147483649.0 && v < 2147483648.0 ? int(v) : -2147483647 - 1;
}

using FixedPoint = std::pair<sim::Fixed, sim::Fixed>;

struct MineralCluster {
    std::int64_t sum_x = 0, sum_y = 0, count = 0;

    bool holds(const FixedPoint& p) const {
        const std::int64_t reach = 10 * std::int64_t(sim::Fixed::kOne) * count;
        const std::int64_t dx = p.first.raw() * count - sum_x, dy = p.second.raw() * count - sum_y;
        return dx <= reach && dx >= -reach && dy <= reach && dy >= -reach;
    }
    void add(const FixedPoint& p) {
        sum_x += p.first.raw();
        sum_y += p.second.raw();
        ++count;
    }
};

inline std::int64_t floor_div(std::int64_t num, std::int64_t den) {
    return num / den - (num % den < 0 ? 1 : 0);
}

inline sim::Fixed mean_fixed(std::int64_t sum, std::int64_t count) {
    return sim::Fixed::from_raw(std::int32_t(floor_div(2 * sum + count, 2 * count)));
}

inline sim::Fixed expansion_stand(const FixedPoint& start, const std::vector<FixedPoint>& minerals) {
    const sim::Fixed usual = sim::Fixed::from_int(6);
    if (minerals.empty()) return usual;
    MineralCluster all;
    for (const FixedPoint& m : minerals) all.add(m);
    const sim::Fixed d = sim::fixed_length(start.first - mean_fixed(all.sum_x, all.count),
                                           start.second - mean_fixed(all.sum_y, all.count));
    return d >= sim::Fixed::from_int(3) && d <= sim::Fixed::from_int(12) ? d : usual;
}

inline std::int32_t expansion_cell(std::int64_t sum, std::int64_t count, std::int32_t turn_q30, sim::Fixed stand) {
    const std::int64_t whole = floor_div(sum, count), rest = sum - whole * count;
    constexpr std::int64_t kTurn = std::int64_t(1) << 30;
    const std::int64_t q42 = whole * kTurn + rest * kTurn / count + std::int64_t(turn_q30) * stand.raw();
    return std::int32_t(floor_div(q42, std::int64_t(1) << 42));
}

template <class Blocked>
std::vector<FixedPoint> expansion_sites(const std::vector<FixedPoint>& minerals, sim::Fixed stand, Blocked&& blocked) {
    using sim::Fixed;
    std::vector<MineralCluster> clusters;
    for (const FixedPoint& m : minerals) {
        std::size_t c = 0;
        while (c < clusters.size() && !clusters[c].holds(m)) ++c;
        if (c == clusters.size()) clusters.emplace_back();
        clusters[c].add(m);
    }
    std::vector<std::vector<FixedPoint>> members(clusters.size());
    for (const FixedPoint& m : minerals)
        for (std::size_t c = 0; c < clusters.size(); ++c)
            if (clusters[c].holds(m)) {
                members[c].push_back(m);
                break;
            }
    std::vector<FixedPoint> sites;
    constexpr std::int64_t kOne = Fixed::kOne;
    for (std::size_t c = 0; c < clusters.size(); ++c) {
        const MineralCluster& at = clusters[c];
        if (at.count < 4) continue;
        std::int64_t best = -1;
        FixedPoint site;
        for (std::uint32_t k = 0; k < 16; ++k) {
            const sim::SinCosQ30 turn = sim::sincos_turn(k << 28);
            const std::int32_t cx = expansion_cell(at.sum_x, at.count, turn.cos, stand);
            const std::int32_t cy = expansion_cell(at.sum_y, at.count, turn.sin, stand);
            const Fixed hx = Fixed::from_int(cx) + Fixed::from_ratio(1, 2), hy = Fixed::from_int(cy) + Fixed::from_ratio(1, 2);
            std::int64_t nearest = std::int64_t(1000000) * kOne * kOne;
            for (const FixedPoint& m : members[c]) {
                const std::int64_t dx = (m.first - hx).raw(), dy = (m.second - hy).raw();
                nearest = dx * dx + dy * dy < nearest ? dx * dx + dy * dy : nearest;
            }
            if (nearest < 9 * kOne * kOne || nearest <= best) continue;
            bool open = true;
            for (int oy = -2; oy <= 2 && open; ++oy)
                for (int ox = -2; ox <= 2 && open; ++ox) open = !blocked(hx + Fixed::from_int(ox), hy + Fixed::from_int(oy));
            if (!open) continue;
            best = nearest;
            site = {hx, hy};
        }
        if (best >= 0) sites.push_back(site);
    }
    return sites;
}

}
