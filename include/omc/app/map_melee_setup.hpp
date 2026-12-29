#pragma once

#include <cmath>
#include <array>
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <utility>

#include <cstdio>
#include <string>
#include <vector>

#include "omc/rules/ability.hpp"
#include "omc/app/melee.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/data/economy.hpp"
#include "omc/data/production.hpp"
#include "omc/data/upgrades.hpp"
#include "omc/formats/map_archive.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {

struct MapMeleeStarts {
    std::vector<std::pair<int, int>> cells;
    int cx = 0, cy = 0;
    int s0x() const { return cells[0].first; }
    int s0y() const { return cells[0].second; }
    int s1x() const { return cells[1].first; }
    int s1y() const { return cells[1].second; }
};

inline MapMeleeStarts map_two_starts(int s0x, int s0y, int s1x, int s1y, int cx, int cy) {
    MapMeleeStarts st;
    st.cells = {{s0x, s0y}, {s1x, s1y}};
    st.cx = cx;
    st.cy = cy;
    return st;
}

inline std::pair<int, int> map_nearest_walkable(const formats::LoadedMap& map, int tx, int ty) {
    const int W = int(map.width), H = int(map.height);
    tx = std::clamp(tx, 0, W - 1);
    ty = std::clamp(ty, 0, H - 1);
    const int rmax = std::max(W, H);
    for (int r = 0; r <= rmax; ++r)
        for (int dy = -r; dy <= r; ++dy)
            for (int dx = -r; dx <= r; ++dx) {
                if (std::max(std::abs(dx), std::abs(dy)) != r) continue;
                int x = tx + dx, y = ty + dy;
                if (x < 0 || y < 0 || x >= W || y >= H) continue;
                if (map.terrain.walkable(std::uint32_t(x), std::uint32_t(y))) return {x, y};
            }
    return {tx, ty};
}

inline MapMeleeStarts map_melee_starts_corner_layout(const formats::LoadedMap& map) {
    const int W = int(map.width), H = int(map.height);
    int minx = W, miny = H, maxx = -1, maxy = -1;
    for (std::uint32_t y = 0; y < map.height; ++y)
        for (std::uint32_t x = 0; x < map.width; ++x)
            if (map.terrain.walkable(x, y)) {
                minx = std::min(minx, int(x));
                maxx = std::max(maxx, int(x));
                miny = std::min(miny, int(y));
                maxy = std::max(maxy, int(y));
            }
    if (maxx < 0) { minx = 0; miny = 0; maxx = W - 1; maxy = H - 1; }

    const int insetx = std::max(4, (maxx - minx) / 6);
    const int insety = std::max(4, (maxy - miny) / 6);

    auto nearest_walkable = [&](int tx, int ty) -> std::pair<int, int> { return map_nearest_walkable(map, tx, ty); };

    {
        const auto& sl = map.objects.start_locations;
        if (sl.size() >= 2) {
            std::size_t ai = 0, bi = 1;
            double bestD = -1.0;
            for (std::size_t i = 0; i < sl.size(); ++i)
                for (std::size_t j = i + 1; j < sl.size(); ++j) {
                    const double dx = double(sl[i].first) - sl[j].first,
                                 dy = double(sl[i].second) - sl[j].second;
                    const double d = dx * dx + dy * dy;
                    if (d > bestD) { bestD = d; ai = i; bi = j; }
                }
            auto near0 = [&](const std::pair<float, float>& p) {
                const double dx = double(p.first) - minx, dy = double(p.second) - miny;
                return dx * dx + dy * dy;
            };
            std::pair<float, float> a = sl[ai], b = sl[bi];
            if (near0(b) < near0(a)) std::swap(a, b);
            const auto A = nearest_walkable(int(std::floor(a.first)), int(std::floor(a.second)));
            const auto B = nearest_walkable(int(std::floor(b.first)), int(std::floor(b.second)));
            return map_two_starts(A.first, A.second, B.first, B.second, (minx + maxx) / 2, (miny + maxy) / 2);
        }
    }

    std::vector<std::array<double, 3>> cl;
    for (const auto& u : map.objects.units) {
        if (u.unit_type.find("Mineral") == std::string::npos) continue;
        int best = -1;
        for (std::size_t c = 0; c < cl.size(); ++c) {
            const double cx = cl[c][0] / cl[c][2], cy = cl[c][1] / cl[c][2];
            if (std::abs(u.x - cx) <= 10.0 && std::abs(u.y - cy) <= 10.0) { best = int(c); break; }
        }
        if (best < 0) cl.push_back({double(u.x), double(u.y), 1.0});
        else { cl[best][0] += u.x; cl[best][1] += u.y; cl[best][2] += 1.0; }
    }
    std::vector<std::pair<int, int>> mains;
    for (const auto& c : cl)
        if (c[2] >= 4.0) mains.push_back({int(c[0] / c[2] + 0.5), int(c[1] / c[2] + 0.5)});

    int s0x, s0y, s1x, s1y;
    if (mains.size() >= 2) {
        std::size_t ai = 0, bi = 1;
        double bestD = -1.0;
        for (std::size_t i = 0; i < mains.size(); ++i)
            for (std::size_t j = i + 1; j < mains.size(); ++j) {
                const double dx = mains[i].first - mains[j].first,
                             dy = mains[i].second - mains[j].second;
                const double d = dx * dx + dy * dy;
                if (d > bestD) { bestD = d; ai = i; bi = j; }
            }
        auto near0 = [&](std::pair<int, int> p) {
            const double dx = p.first - minx, dy = p.second - miny;
            return dx * dx + dy * dy;
        };
        std::pair<int, int> a = mains[ai], b = mains[bi];
        if (near0(b) < near0(a)) std::swap(a, b);
        std::tie(s0x, s0y) = nearest_walkable(a.first, a.second);
        std::tie(s1x, s1y) = nearest_walkable(b.first, b.second);
    } else {
        std::tie(s0x, s0y) = nearest_walkable(minx + insetx, miny + insety);
        std::tie(s1x, s1y) = nearest_walkable(maxx - insetx, maxy - insety);
    }
    return map_two_starts(s0x, s0y, s1x, s1y, (minx + maxx) / 2, (miny + maxy) / 2);
}

inline bool map_startless_halls(const formats::LoadedMap& map) {
    return std::getenv("OMC_STARTLESS_HALLS") != nullptr && map.objects.start_locations.size() < 2 &&
           map.info.has_playable_area();
}

inline bool map_startless_retail(const formats::LoadedMap& map) {
    return map.objects.start_locations.size() < 2 && !map_startless_halls(map) && std::getenv("OMC_STARTLESS_INVENTED_BASE") == nullptr;
}

inline MapMeleeStarts map_melee_starts(const formats::LoadedMap& map, std::uint64_t start_seed = 0, bool any_pair = true) {
    MapMeleeStarts st = map_melee_starts_corner_layout(map);
    if (map_startless_halls(map)) {
        st.cells[0].first = int(map.info.playable_x0) + 6;
        st.cells[0].second = int(map.info.playable_y0) + 6;
        st.cells[1].first = int(map.info.playable_x1) - 6;
        st.cells[1].second = int(map.info.playable_y1) - 6;
        const std::string spec = std::getenv("OMC_STARTLESS_HALLS");
        const std::size_t semi = spec.find(';');
        if (spec.find(',') != std::string::npos) {
            const std::string part[2] = {spec.substr(0, semi), semi == std::string::npos ? std::string("-") : spec.substr(semi + 1)};
            for (int side = 0; side < 2; ++side) {
                float x = 0.0f, y = 0.0f;
                if (std::sscanf(part[side].c_str(), "%f,%f", &x, &y) != 2) continue;
                st.cells[std::size_t(side)].first = int(std::floor(x));
                st.cells[std::size_t(side)].second = int(std::floor(y));
            }
        }
        return st;
    }
    if (std::getenv("OMC_START_SWAP")) std::swap(st.cells[0], st.cells[1]);
    if (start_seed == 0) return st;
    std::uint64_t z = start_seed + 0xD1B54A32D192ED03ull;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    z ^= z >> 31;
    const auto& sl = map.objects.start_locations;
    if (sl.size() > 2 && any_pair && std::getenv("OMC_START_FURTHEST_PAIR") == nullptr) {
        const std::uint64_t S = sl.size(), k = z % (S * (S - 1));
        const std::size_t a = std::size_t(k / (S - 1));
        std::size_t b = std::size_t(k % (S - 1));
        if (b >= a) ++b;
        st.cells[0] = map_nearest_walkable(map, int(std::floor(sl[a].first)), int(std::floor(sl[a].second)));
        st.cells[1] = map_nearest_walkable(map, int(std::floor(sl[b].first)), int(std::floor(sl[b].second)));
        return st;
    }
    if (z & 1u) std::swap(st.cells[0], st.cells[1]);
    return st;
}

inline bool map_melee_any_pair_rule(const formats::LoadedMap& map) {
    return map.objects.start_locations.size() > 2 && !map_startless_halls(map) && std::getenv("OMC_START_FURTHEST_PAIR") == nullptr;
}

inline MapMeleeStarts map_melee_starts(const formats::LoadedMap& map, const std::vector<int>& teams,
                                       std::uint64_t start_seed = 0) {
    const std::size_t n = teams.size();
    if (n <= 2) return map_melee_starts(map, start_seed);
    const auto& sl = map.objects.start_locations;
    if (sl.size() < n)
        throw std::invalid_argument("map_melee_starts: " + std::to_string(n) + " players on a map authoring " +
                                    std::to_string(sl.size()) + " start locations");
    if (sl.size() > 8)
        throw std::invalid_argument("map_melee_starts: more than eight authored start locations (" +
                                    std::to_string(sl.size()) + ")");
    MapMeleeStarts st = map_melee_starts_corner_layout(map);
    const std::size_t S = sl.size();
    std::vector<std::pair<int, int>> cell(S);
    for (std::size_t i = 0; i < S; ++i)
        cell[i] = map_nearest_walkable(map, int(std::floor(sl[i].first)), int(std::floor(sl[i].second)));
    std::vector<std::int64_t> dist(S * S, 0);
    for (std::size_t i = 0; i < S; ++i)
        for (std::size_t j = 0; j < S; ++j) {
            const double dx = double(cell[i].first - cell[j].first), dy = double(cell[i].second - cell[j].second);
            dist[i * S + j] = std::int64_t(std::llround(std::sqrt(dx * dx + dy * dy) * 1024.0));
        }
    std::vector<std::size_t> pick(n, 0);
    std::vector<char> used(S, 0);
    std::vector<std::vector<std::size_t>> tied;
    std::int64_t best = -1;
    auto walk = [&](auto&& self, std::size_t k, std::int64_t cost) -> void {
        if (best >= 0 && cost > best) return;
        if (k == n) {
            if (best < 0 || cost < best) {
                best = cost;
                tied.clear();
            }
            tied.push_back(pick);
            return;
        }
        for (std::size_t s = 0; s < S; ++s) {
            if (used[s]) continue;
            std::int64_t add = 0;
            for (std::size_t q = 0; q < k; ++q)
                if (teams[k] >= 0 && teams[q] == teams[k]) add += dist[pick[q] * S + s];
            used[s] = 1;
            pick[k] = s;
            self(self, k + 1, cost + add);
            used[s] = 0;
        }
    };
    walk(walk, 0, 0);
    std::size_t chosen = 0;
    if (start_seed != 0 && tied.size() > 1) {
        std::vector<std::size_t> order(tied.size());
        for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::uint64_t z = start_seed;
        auto next = [&z]() {
            z += 0x9E3779B97F4A7C15ull;
            std::uint64_t r = z;
            r = (r ^ (r >> 30)) * 0xBF58476D1CE4E5B9ull;
            r = (r ^ (r >> 27)) * 0x94D049BB133111EBull;
            return r ^ (r >> 31);
        };
        for (std::size_t i = order.size() - 1; i > 0; --i) std::swap(order[i], order[std::size_t(next() % (i + 1))]);
        chosen = order[0];
    }
    st.cells.clear();
    for (std::size_t p = 0; p < n; ++p) st.cells.push_back(cell[tied[chosen][p]]);
    return st;
}

struct MeleeProtos {
    float hall_facing = kPlacedStructureFacing;
    int start_minerals = 50;
    int food_ceiling = 200;
    int worker_count = kStartingWorkers;
    std::vector<std::pair<int, int>> worker_offsets;
    std::vector<MeleePlayerSetup::StartExtra> start_extras;
    sim::Unit hall, worker, mineral, producer, army, supply, geyser;
};

inline MeleePlayerSetup map_melee_player(const MeleeProtos& pr, int sx, int sy, int cx, int cy,
                                         int worker_count, int patches) {
    using sim::Fixed;
    auto cell = [](int c) { return Fixed::from_int(c) + Fixed::from_ratio(1, 2); };
    MeleePlayerSetup p;
    p.start = {cell(sx), cell(sy)};
    p.town_hall = pr.hall;
    p.town_hall_facing = pr.hall_facing;
    p.worker = pr.worker;
    p.worker_count = worker_count;
    p.mineral_field = pr.mineral;
    const int dirx = sx <= cx ? 1 : -1, diry = sy <= cy ? 1 : -1;
    for (int i = 0; i < patches; ++i)
        p.mineral_positions.push_back(
            {cell(sx + dirx * (3 + (i % 4))), cell(sy + diry * (i / 4))});
    p.geyser_field = pr.geyser;
    p.geyser_positions.push_back({cell(sx + dirx * 2), cell(sy - diry * 2)});
    p.geyser_positions.push_back({cell(sx + dirx * 4), cell(sy - diry * 2)});
    p.producer = pr.producer;
    p.army_unit = pr.army;
    p.supply_unit = pr.supply;
    p.start_minerals = pr.start_minerals;
    p.food_ceiling = pr.food_ceiling;
    p.worker_offsets = pr.worker_offsets;
    p.start_extras = pr.start_extras;
    return p;
}

MeleeSetup melee_setup_for_map(const formats::LoadedMap& map, int worker_count = kStartingWorkers,
                                      int patches = 8);

MeleeSetup melee_setup_for_map(const formats::LoadedMap& map, const data::Catalog& cat,
                                      int worker_count = -1, int patches = 8,
                                      const data::UpgradeCatalog* up = nullptr,
                                      const std::vector<std::string>* researched_p0 = nullptr,
                                      const std::vector<std::string>* researched_p1 = nullptr);

}
