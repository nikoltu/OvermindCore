#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace omc::campaign {

struct WaterMorph {
    std::string state;
    std::int64_t start = 0;
    std::int64_t ticks = 0;
};

inline auto state_fields(WaterMorph& m) { return std::tie(m.state, m.start, m.ticks); }
inline auto state_fields(const WaterMorph& m) { return std::tie(m.state, m.start, m.ticks); }

struct GroundState {
    static constexpr std::int32_t kAll = 0, kTerrain = 1, kWater = 2, kDoodads = 3, kFixedBackground = 4, kBackgroundTerrain = 5;
    static constexpr std::int32_t kMostCells = 256;

    std::map<std::string, std::vector<WaterMorph>> water;
    std::vector<std::uint32_t> hidden_cells;
    std::uint32_t hidden_parts = 0;
    std::map<int, std::int64_t> region_objects, point_objects;

    static std::uint32_t cell(int x, int y) { return std::uint32_t(y) << 16 | std::uint32_t(x); }

    bool empty() const { return water.empty() && hidden_cells.empty() && hidden_parts == 0 && region_objects.empty() && point_objects.empty(); }
    bool shows(std::int32_t part) const { return (hidden_parts >> part & 1u) == 0; }
    bool cell_hidden(float x, float y) const;

    void morph(const std::string& type, const std::string& state, std::int64_t now, std::int64_t ticks);
    void show_cells(std::vector<std::uint32_t> cells, bool show);
    void show_part(std::int64_t part, bool show);
};

inline auto state_fields(GroundState& g) { return std::tie(g.water, g.hidden_cells, g.hidden_parts, g.region_objects, g.point_objects); }
inline auto state_fields(const GroundState& g) { return std::tie(g.water, g.hidden_cells, g.hidden_parts, g.region_objects, g.point_objects); }

}
