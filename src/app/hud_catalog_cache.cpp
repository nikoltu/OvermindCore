#include "omc/app/hud_catalog_cache.hpp"

namespace omc::app {

void HudCatalogCache::bind(const data::Catalog& cat) {
    if (stamp_ == cat.data_stamp()) return;
    stamp_ = cat.data_stamp();
    units_.clear();
    colors_.reset();
    order_.reset();
    autocast_.clear();
}

const HudUnitFacts& HudCatalogCache::unit(const data::Catalog& cat, const std::string& unit_id) {
    bind(cat);
    auto it = units_.find(unit_id);
    if (it != units_.end()) return it->second;
    HudUnitFacts f;
    f.abilities = cat.array_links("CUnit", unit_id, "AbilArray");
    f.minimap_icon = cat.unit_minimap_icon(unit_id);
    f.range_rings = cat.minimap_range_rings(unit_id);
    f.render_priority = cat.minimap_render_priority(unit_id);
    f.radar_range = cat.radar_range(unit_id);
    f.warps_in = !cat.unit_warp_products(unit_id).empty();
    f.radar_off_while_constructing = cat.radar_disabled_while_constructing(unit_id);
    return units_.emplace(unit_id, std::move(f)).first->second;
}

bool HudCatalogCache::autocast_offered(const data::Catalog& cat, const std::string& abil_id) {
    bind(cat);
    auto it = autocast_.find(abil_id);
    if (it == autocast_.end()) it = autocast_.emplace(abil_id, cat.ability_autocast(abil_id).offered).first;
    return it->second;
}

const data::Catalog::MinimapColors& HudCatalogCache::minimap_colors(const data::Catalog& cat) {
    bind(cat);
    if (!colors_) colors_ = cat.minimap_colors();
    return *colors_;
}

const std::vector<std::string>& HudCatalogCache::minimap_priority_order(const data::Catalog& cat) {
    bind(cat);
    if (!order_) order_ = cat.minimap_priority_order();
    return *order_;
}

}
