#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "omc/formats/m3.hpp"
#include "omc/formats/map_archive.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {

inline constexpr float kDoodadThinMedium = 1.5f;
inline constexpr float kDoodadThinLow = 4.0f;

std::uint8_t doodad_thin_level(const data::Catalog* cat, const formats::PlacedDoodad& d, const formats::Model& m);

inline void note_body_occupancy(formats::LoadedMap& map, int cx, int cy,
                                const std::vector<std::pair<int, int>>& nav,
                                const std::vector<std::pair<int, int>>& place) {
    const std::size_t n = std::size_t(map.nav.width()) * std::size_t(map.nav.height());
    if (map.body_nav_block.size() != n) map.body_nav_block.assign(n, 0);
    if (map.body_place_block.size() != n) map.body_place_block.assign(n, 0);
    auto mark = [&](std::vector<std::uint8_t>& mask, const std::vector<std::pair<int, int>>& offs) {
        for (const std::pair<int, int>& o : offs) {
            const int x = cx + o.first, y = cy + o.second;
            if (!map.nav.in_bounds(x, y)) continue;
            mask[std::size_t(y) * std::size_t(map.nav.width()) + std::size_t(x)] = 1;
        }
    };
    mark(map.body_nav_block, nav);
    mark(map.body_place_block, place);
}

using FootprintRings = std::vector<std::vector<std::pair<double, double>>>;

inline FootprintRings footprint_cell_squares(const std::vector<std::pair<int, int>>& cells) {
    FootprintRings out;
    if (cells.empty()) return out;
    int x0 = cells[0].first, x1 = x0, y0 = cells[0].second, y1 = y0;
    for (const std::pair<int, int>& c : cells) {
        x0 = std::min(x0, c.first);
        x1 = std::max(x1, c.first);
        y0 = std::min(y0, c.second);
        y1 = std::max(y1, c.second);
    }
    const double mx = 0.5 * double(x0 + x1 + 1), my = 0.5 * double(y0 + y1 + 1);
    for (const std::pair<int, int>& c : cells) {
        const double a = double(c.first) - mx, b = double(c.second) - my;
        out.push_back({{a, b}, {a + 1.0, b}, {a + 1.0, b + 1.0}, {a, b + 1.0}});
    }
    return out;
}

bool footprint_layers_blank(const data::Catalog& cat, const std::string& fp);

bool footprint_boosts_cliff(const data::Catalog& cat, const std::string& fp);

FootprintRings doodad_footprint_rings(const data::Catalog& cat, const std::string& fp);

inline constexpr std::int64_t kRasterScale = 65536;

using RasterRings = std::vector<std::vector<std::pair<std::int64_t, std::int64_t>>>;

inline std::int64_t raster_units(double v) { return std::llround(v * double(kRasterScale)); }

inline std::int64_t raster_floor_cell(std::int64_t v) {
    return v >= 0 ? v / kRasterScale : -((-v + kRasterScale - 1) / kRasterScale);
}

inline bool raster_point_on_edge(const RasterRings& rings, std::int64_t px, std::int64_t py) {
    for (const std::vector<std::pair<std::int64_t, std::int64_t>>& ring : rings)
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const std::pair<std::int64_t, std::int64_t>& a = ring[i];
            const std::pair<std::int64_t, std::int64_t>& b = ring[(i + 1) % ring.size()];
            if (a == b) continue;
            const std::int64_t cross = (b.first - a.first) * (py - a.second) - (b.second - a.second) * (px - a.first);
            if (cross != 0) continue;
            if (px >= std::min(a.first, b.first) && px <= std::max(a.first, b.first) && py >= std::min(a.second, b.second) &&
                py <= std::max(a.second, b.second))
                return true;
        }
    return false;
}

inline bool raster_point_inside(const RasterRings& rings, std::int64_t px, std::int64_t py) {
    if (raster_point_on_edge(rings, px, py)) return false;
    bool in = false;
    for (const std::vector<std::pair<std::int64_t, std::int64_t>>& ring : rings)
        for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
            const std::int64_t xi = ring[i].first, yi = ring[i].second;
            const std::int64_t xj = ring[j].first, yj = ring[j].second;
            if ((yi > py) == (yj > py)) continue;
            const std::int64_t cross = (xj - xi) * (py - yi) - (px - xi) * (yj - yi);
            if (yj > yi ? cross > 0 : cross < 0) in = !in;
        }
    return in;
}

inline std::vector<std::pair<int, int>> rasterize_footprint(const FootprintRings& local, double x, double y,
                                                            double rotation) {
    std::vector<std::pair<int, int>> cells;
    if (local.empty()) return cells;
    const double quarter = 1.5707963267948966;
    const int k = ((int(std::floor(rotation / quarter + 0.5)) % 4) + 4) % 4;
    const std::int64_t ox = raster_units(x), oy = raster_units(y);
    RasterRings rings;
    std::int64_t minx = 0, miny = 0, maxx = 0, maxy = 0;
    bool first = true;
    for (const std::vector<std::pair<double, double>>& ring : local) {
        rings.emplace_back();
        for (const std::pair<double, double>& lv : ring) {
            std::pair<std::int64_t, std::int64_t> v{raster_units(lv.first), raster_units(lv.second)};
            for (int i = 0; i < k; ++i) v = {-v.second, v.first};
            v.first += ox;
            v.second += oy;
            if (first || v.first < minx) minx = v.first;
            if (first || v.first > maxx) maxx = v.first;
            if (first || v.second < miny) miny = v.second;
            if (first || v.second > maxy) maxy = v.second;
            first = false;
            rings.back().push_back(v);
        }
    }
    static const std::int64_t kSample[4][2] = {{kRasterScale / 4, kRasterScale / 4},
                                               {3 * kRasterScale / 4, kRasterScale / 4},
                                               {kRasterScale / 4, 3 * kRasterScale / 4},
                                               {3 * kRasterScale / 4, 3 * kRasterScale / 4}};
    const std::int64_t cy1 = raster_floor_cell(maxy + kRasterScale - 1), cx1 = raster_floor_cell(maxx + kRasterScale - 1);
    for (std::int64_t cy = raster_floor_cell(miny) - 1; cy <= cy1; ++cy)
        for (std::int64_t cx = raster_floor_cell(minx) - 1; cx <= cx1; ++cx)
            for (const auto& smp : kSample)
                if (raster_point_inside(rings, cx * kRasterScale + smp[0], cy * kRasterScale + smp[1])) {
                    cells.emplace_back(int(cx), int(cy));
                    break;
                }
    return cells;
}

std::size_t stamp_map_doodads_placed(const data::Catalog& cat, formats::LoadedMap& map);

std::size_t stamp_map_doodads(const data::Catalog& cat, formats::LoadedMap& map);

void raise_bridge_decks(const data::Catalog& cat, const formats::LoadedMap& map, std::vector<float>& cells, std::uint32_t w, std::uint32_t h, bool corners);

std::size_t stamp_map_units(const data::Catalog& cat, formats::LoadedMap& map);

}
