#include "omc/app/graphics_locks.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/render/quality.hpp"

namespace omc::app::shell {

bool graphics_locks_old() {
    static const bool old = std::getenv("OMC_GRAPHICS_LOCKS_OLD") != nullptr;
    return old || render::graphics_rows_old();
}

bool touch_shadow_row_old() {
    static const bool old = std::getenv("OMC_TOUCH_SHADOW_ROW_OLD") != nullptr;
    return old || graphics_locks_old();
}

int graphics_allowed(const std::string& row, int level, int shaders) {
    if (graphics_locks_old()) return level;
    if (row == "lighting") return shaders < 2 ? 0 : level;
    if (row == "shadows") return shaders < 1 ? 0 : std::max(level, 1);
    if (row == "models") return shaders < 1 ? std::min(level, 1) : level;
    if (row == "ssao") return shaders < 3 ? 0 : level;
    return level;
}

std::uint32_t graphics_locks(const std::string& row, int shaders) {
    std::uint32_t out = 0;
    for (int level = 0; level < 5; ++level)
        if (graphics_allowed(row, level, shaders) != level) out |= 1u << level;
    return out;
}

int next_open(std::uint32_t locked, int from, int step, int count) {
    for (int at = from + step; at >= 0 && at < count; at += step)
        if (!item_locked(locked, at)) return at;
    return from;
}

}
