#pragma once

#include <cstdint>
#include <cstdlib>

namespace omc::sim {

inline bool addon_forms_old() {
    static const bool old = std::getenv("OMC_ADDON_BOTH_OLD") != nullptr;
    return old;
}
constexpr bool addon_has(std::int32_t kind, std::int32_t part) { return (kind & part) == part && part != 0; }

}
