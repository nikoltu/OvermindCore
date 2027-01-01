#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

#include "omc/campaign/ground_state.hpp"
#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

bool GroundState::cell_hidden(float x, float y) const {
    if (hidden_cells.empty() || !(x >= 0.0f) || !(y >= 0.0f) || x >= float(kMostCells) || y >= float(kMostCells)) return false;
    return std::binary_search(hidden_cells.begin(), hidden_cells.end(), cell(int(x), int(y)));
}

void GroundState::morph(const std::string& type, const std::string& state, std::int64_t now, std::int64_t ticks) {
    std::vector<WaterMorph>& run = water[type];
    std::size_t done = run.size();
    while (done > 0 && run[done - 1].start + run[done - 1].ticks > now) --done;
    if (done > 1) run.erase(run.begin(), run.begin() + std::ptrdiff_t(done - 1));
    run.push_back({state, now, std::max<std::int64_t>(ticks, 0)});
}

void GroundState::show_cells(std::vector<std::uint32_t> cells, bool show) {
    std::sort(cells.begin(), cells.end());
    std::vector<std::uint32_t> out;
    if (show) std::set_difference(hidden_cells.begin(), hidden_cells.end(), cells.begin(), cells.end(), std::back_inserter(out));
    else std::set_union(hidden_cells.begin(), hidden_cells.end(), cells.begin(), cells.end(), std::back_inserter(out));
    hidden_cells = std::move(out);
}

void GroundState::show_part(std::int64_t part, bool show) {
    if (part < kAll || part > kBackgroundTerrain) return;
    const std::uint32_t bits = part == kAll ? 0x3Eu : 1u << part;
    hidden_parts = show ? hidden_parts & ~bits : hidden_parts | bits;
}

namespace {

std::vector<std::uint32_t> region_cells(const RegionObj& region) {
    constexpr int n = GroundState::kMostCells;
    float x0 = 0.0f, y0 = 0.0f, x1 = float(n), y1 = float(n);
    std::vector<std::uint32_t> cells;
    if (!region.entire_map && !region.region.bounds(x0, y0, x1, y1)) return cells;
    const auto edge = [](float v) { return int(std::clamp(v, 0.0f, float(n))); };
    for (int y = edge(std::floor(y0)); y < edge(std::ceil(y1)); ++y)
        for (int x = edge(std::floor(x0)); x < edge(std::ceil(x1)); ++x)
            if (region.entire_map || region.region.contains(float(x) + 0.5f, float(y) + 0.5f)) cells.push_back(GroundState::cell(x, y));
    return cells;
}

}

void MissionScript::bind_ground_natives() {
    if (native_switch("OMC_SCRIPT_GROUND_OLD")) return;
    script::Vm& vm = rt_.vm();
    vm.bind("WaterSetState", [this](NativeCall& c) {
        const std::string& water = c.s(0);
        const std::size_t bar = water.find('|');
        if (bar == std::string::npos || bar == 0) {
            note_unsupported("WaterSetState " + water + " names no water and state");
            return Value{};
        }
        ground_.morph(water.substr(0, bar), water.substr(bar + 1), rt_.vm().now(), rt_.time_to_ticks(c.i(1), 0));
        ++ground_seq_;
        return Value{};
    });
    vm.bind("TerrainShowRegion", [this](NativeCall& c) {
        const RegionObj* r = rt_.vm().as<RegionObj>(c.i(0));
        if (!r) return Value{};
        ground_.show_cells(region_cells(*r), c.b(1));
        ++ground_seq_;
        return Value{};
    });
    vm.bind("EnvironmentShow", [this](NativeCall& c) {
        ground_.show_part(c.i(0), c.b(1));
        ++ground_seq_;
        return Value{};
    });
}

}
