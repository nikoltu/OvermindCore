#pragma once

#include <cstdlib>
#include <vector>

#include "omc/app/hud.hpp"

namespace omc::app {

template <class HasIcon>
void clear_undrawn_equipment(std::vector<EquipmentEntry>& cells, bool icons_drawn, HasIcon has_icon) {
    for (EquipmentEntry& e : cells)
        if (!icons_drawn || (!e.icon.empty() && !has_icon(e.icon))) e.icon.clear();
}

inline bool equipment_cell_backed(const EquipmentEntry& e) {
    static const bool old = std::getenv("OMC_EQUIPMENT_PATCH_OLD") != nullptr;
    return old || !e.icon.empty();
}

}
