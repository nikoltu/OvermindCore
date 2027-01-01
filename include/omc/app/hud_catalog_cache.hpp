#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/data/catalog.hpp"

namespace omc::app {

struct HudUnitFacts {
    std::vector<std::string> abilities;
    std::optional<data::MinimapLook> minimap_icon;
    std::vector<double> range_rings;
    std::string render_priority;
    double radar_range = 0.0;
    bool radar_off_while_constructing = false;
    bool warps_in = false;

    bool has_ability(const std::string& id) const {
        return std::find(abilities.begin(), abilities.end(), id) != abilities.end();
    }
};

class HudCatalogCache {
public:
    const HudUnitFacts& unit(const data::Catalog& cat, const std::string& unit_id);
    bool autocast_offered(const data::Catalog& cat, const std::string& abil_id);
    const data::MinimapColors& minimap_colors(const data::Catalog& cat);
    const std::vector<std::string>& minimap_priority_order(const data::Catalog& cat);

private:
    void bind(const data::Catalog& cat);

    std::uint64_t stamp_ = 0;
    std::unordered_map<std::string, HudUnitFacts> units_;
    std::unordered_map<std::string, bool> autocast_;
    std::optional<data::MinimapColors> colors_;
    std::optional<std::vector<std::string>> order_;
};

}
