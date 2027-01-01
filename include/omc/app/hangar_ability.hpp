#pragma once

#include "omc/data/catalog.hpp"

namespace omc::app {

inline bool hangar_ability(const data::Catalog* cat, const std::string& abil_id) {
    if (!cat || abil_id.empty()) return false;
    const data::Catalog::Entry* e = cat->find("CAbil", abil_id);
    return e && e->tag == "CAbilArmMagazine" && !cat->calldown_magazine(abil_id);
}

}
