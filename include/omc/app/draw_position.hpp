#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "omc/render/mat4.hpp"

namespace omc::app {

inline float tick_fraction(float accum_ms, float tick_ms) {
    return tick_ms > 0.0f ? std::min(1.0f, accum_ms / tick_ms) : 0.0f;
}

inline std::array<float, 2> draw_position(const std::vector<render::Vec3>& prev, const std::vector<render::Vec3>& curr, std::uint32_t id,
                                          float alpha, float raw_x, float raw_y) {
    if (id >= prev.size() || id >= curr.size()) return {raw_x, raw_y};
    const render::Vec3& p = prev[id];
    const render::Vec3& c = curr[id];
    return {p.x + (c.x - p.x) * alpha, p.y + (c.y - p.y) * alpha};
}

}
