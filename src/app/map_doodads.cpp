#include "omc/app/map_doodads.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "omc/data/catalog.hpp"

namespace omc::app {

std::uint8_t doodad_thin_level(const data::Catalog* cat, const formats::PlacedDoodad& d, const formats::Model& m) {
    if (!cat || !m.lights.empty()) return 0;
    if (!cat->doodad_nav_footprint_offsets(d.type).empty() || !cat->doodad_shape_footprint_offsets(d.type).empty()) return 0;
    const float ex = (m.bounds_max[0] - m.bounds_min[0]) * std::fabs(d.sx);
    const float ey = (m.bounds_max[1] - m.bounds_min[1]) * std::fabs(d.sy);
    const float ez = (m.bounds_max[2] - m.bounds_min[2]) * std::fabs(d.sz);
    const float size = std::max(ex, std::max(ey, ez));
    if (!(size > 0.0f)) return 0;
    if (size < kDoodadThinMedium) return 1;
    if (size < kDoodadThinLow) return 2;
    return 0;
}

bool footprint_layers_blank(const data::Catalog& cat, const std::string& fp) {
    bool any_layer = false;
    for (const core::XmlNode& layer : cat.resolved("CFootprint", fp)) {
        if (layer.name != "Layers") continue;
        any_layer = true;
        for (const core::XmlNode& row : layer.children) {
            if (row.name != "Rows") continue;
            const std::string* v = row.attr("value");
            for (const char ch : v ? *v : row.text)
                if (ch != '.' && ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n') return false;
        }
    }
    return any_layer;
}

bool footprint_boosts_cliff(const data::Catalog& cat, const std::string& fp) {
    for (const core::XmlNode& layer : cat.resolved("CFootprint", fp)) {
        if (layer.name != "Layers" || layer.attr_or("index", "") != "Place") continue;
        for (const core::XmlNode& set : layer.children) {
            if (set.name != "Sets") continue;
            for (const core::XmlNode& f : set.children)
                if (f.name == "Positive" && f.attr_or("index", "") == "BoostCliff" && f.attr_or("value", "0") != "0")
                    return true;
        }
    }
    return false;
}

FootprintRings doodad_footprint_rings(const data::Catalog& cat, const std::string& fp) {
    if (cat.footprint_has_layer(fp, "Pathing")) {
        const std::vector<std::pair<int, int>> cells = cat.pathing_footprint_offsets(fp, "Pathing");
        if (!cells.empty()) return footprint_cell_squares(cells);
    }
    if (footprint_layers_blank(cat, fp) && std::getenv("OMC_FOOTPRINT_BLANK_LAYERS_OLD") == nullptr) return {};
    FootprintRings rings = cat.footprint_shape_rings(fp);
    if (!rings.empty()) return rings;
    if (cat.footprint_has_layer(fp, "Pathing") && std::getenv("OMC_FOOTPRINT_EMPTY_PATH_OLD") == nullptr) return {};
    return footprint_cell_squares(cat.pathing_footprint_offsets(fp));
}

std::size_t stamp_map_doodads_placed(const data::Catalog& cat, formats::LoadedMap& map) {
    std::size_t stamped = 0, place_only = 0;
    const std::size_t n = std::size_t(map.nav.width()) * std::size_t(map.nav.height());
    for (const formats::PlacedDoodad& d : map.objects.doodads) {
        if (d.no_footprint) continue;
        const std::optional<std::string> fp = cat.scalar("CActorDoodad", d.type, "Footprint");
        if (!fp || fp->empty()) continue;
        if (footprint_boosts_cliff(cat, *fp) && std::getenv("OMC_FOOTPRINT_BRIDGE_OLD") == nullptr) {
            const std::vector<std::pair<int, int>> place =
                rasterize_footprint(footprint_cell_squares(cat.pathing_footprint_offsets(*fp)), d.x, d.y, 0.0);
            if (map.place_only_block.size() != n) map.place_only_block.assign(n, 0);
            for (const std::pair<int, int>& c : place) {
                if (!map.nav.in_bounds(c.first, c.second)) continue;
                const std::size_t i = std::size_t(c.second) * std::size_t(map.nav.width()) + std::size_t(c.first);
                if (!map.place_only_block[i]) ++place_only;
                map.place_only_block[i] = 1;
            }
            continue;
        }
        const std::vector<std::pair<int, int>> nav = rasterize_footprint(doodad_footprint_rings(cat, *fp), d.x, d.y, d.rotation);
        if (nav.empty()) continue;
        if (map.body_nav_block.size() != n) map.body_nav_block.assign(n, 0);
        if (map.body_place_block.size() != n) map.body_place_block.assign(n, 0);
        for (const std::pair<int, int>& c : nav) {
            if (!map.nav.in_bounds(c.first, c.second)) continue;
            const std::size_t i = std::size_t(c.second) * std::size_t(map.nav.width()) + std::size_t(c.first);
            map.body_nav_block[i] = 1;
            map.body_place_block[i] = 1;
            if (map.nav.is_blocked_cell(c.first, c.second)) continue;
            map.nav.set_blocked(c.first, c.second, true);
            map.note_block(c.first, c.second, formats::LoadedMap::kBlockDoodad);
            ++stamped;
        }
    }
    if (stamped || place_only) {
        map.blocked_cells += stamped;
        map.doodad_blocked += stamped;
        map.placement = formats::build_terrain_map(map);
    }
    return stamped;
}

void raise_bridge_decks(const data::Catalog& cat, const formats::LoadedMap& map, std::vector<float>& cells, std::uint32_t w, std::uint32_t h, bool corners) {
    if (cells.size() < std::size_t(w) * h || std::getenv("OMC_PAINTED_OPEN_OLD") != nullptr) return;
    const int reach = corners ? 1 : 0;
    for (const formats::PlacedDoodad& d : map.objects.doodads) {
        if (d.no_footprint || !d.height_absolute) continue;
        const std::optional<std::string> fp = cat.scalar("CActorDoodad", d.type, "Footprint");
        if (!fp || fp->empty() || !footprint_boosts_cliff(cat, *fp)) continue;
        for (const std::pair<int, int>& c : rasterize_footprint(footprint_cell_squares(cat.pathing_footprint_offsets(*fp)), d.x, d.y, 0.0))
            for (int y = c.second; y <= c.second + reach; ++y)
                for (int x = c.first; x <= c.first + reach; ++x) {
                    if (x < 0 || y < 0 || x >= int(w) || y >= int(h)) continue;
                    float& z = cells[std::size_t(y) * w + std::size_t(x)];
                    z = std::max(z, d.z);
                }
    }
}

std::size_t stamp_map_doodads(const data::Catalog& cat, formats::LoadedMap& map) {
    if (!map.nav.configured()) return 0;
    if (std::getenv("OMC_DOODAD_FOOTPRINT_OLD") == nullptr) return stamp_map_doodads_placed(cat, map);
    const bool floor_anchor = std::getenv("OMC_DOODAD_ANCHOR_OLD") != nullptr;
    std::size_t stamped = 0;
    for (const formats::PlacedDoodad& d : map.objects.doodads) {
        if (d.no_footprint) continue;
        const std::vector<std::pair<int, int>> offs = cat.doodad_nav_footprint_offsets(d.type);
        if (offs.empty()) continue;
        int cx = int(d.x), cy = int(d.y);
        if (!floor_anchor) {
            int x0 = offs[0].first, x1 = x0, y0 = offs[0].second, y1 = y0;
            for (const std::pair<int, int>& o : offs) {
                x0 = std::min(x0, o.first);
                x1 = std::max(x1, o.first);
                y0 = std::min(y0, o.second);
                y1 = std::max(y1, o.second);
            }
            const double ox = double(d.x) - 0.5 * double(x0 + x1 + 1);
            const double oy = double(d.y) - 0.5 * double(y0 + y1 + 1);
            cx = (x1 - x0) % 2 ? int(std::ceil(ox - 0.5)) : int(std::floor(ox + 0.5));
            cy = (y1 - y0) % 2 ? int(std::ceil(oy - 0.5)) : int(std::floor(oy + 0.5));
        }
        note_body_occupancy(map, cx, cy, offs, cat.doodad_shape_footprint_offsets(d.type));
        for (const std::pair<int, int>& o : offs) {
            const int x = cx + o.first, y = cy + o.second;
            if (!map.nav.in_bounds(x, y) || map.nav.is_blocked_cell(x, y)) continue;
            map.nav.set_blocked(x, y, true);
            map.note_block(x, y, formats::LoadedMap::kBlockDoodad);
            ++stamped;
        }
    }
    if (stamped) {
        map.blocked_cells += stamped;
        map.doodad_blocked += stamped;
        map.placement = formats::build_terrain_map(map);
    }
    return stamped;
}

std::size_t stamp_map_units(const data::Catalog& cat, formats::LoadedMap& map) {
    if (!map.nav.configured()) return 0;
    std::size_t stamped = 0;
    for (const formats::PlacedUnit& u : map.objects.units) {
        if (cat.unit_stats(u.unit_type).speed != 0) continue;
        const std::vector<std::pair<int, int>> offs = cat.unit_nav_footprint_offsets(u.unit_type);
        if (offs.empty()) continue;
        const int cx = int(u.x), cy = int(u.y);
        note_body_occupancy(map, cx, cy, offs, cat.unit_shape_footprint_offsets(u.unit_type));
        for (const std::pair<int, int>& o : offs) {
            const int x = cx + o.first, y = cy + o.second;
            if (!map.nav.in_bounds(x, y) || map.nav.is_blocked_cell(x, y)) continue;
            map.nav.set_blocked(x, y, true);
            map.note_block(x, y, formats::LoadedMap::kBlockBody);
            ++stamped;
        }
    }
    if (stamped) {
        map.blocked_cells += stamped;
        map.unit_blocked += stamped;
        map.placement = formats::build_terrain_map(map);
    }
    return stamped;
}

}
