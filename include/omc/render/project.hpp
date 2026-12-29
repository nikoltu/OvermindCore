#pragma once

#include <cstdint>

#include "omc/render/mat4.hpp"

namespace omc::render {

inline bool project(const Mat4& mvp, float x, float y, float z, std::uint32_t width, std::uint32_t height, float& px, float& py) {
    const auto& m = mvp.m;
    float cx = m[0] * x + m[4] * y + m[8] * z + m[12];
    float cy = m[1] * x + m[5] * y + m[9] * z + m[13];
    float cw = m[3] * x + m[7] * y + m[11] * z + m[15];
    if (cw <= 1e-6f) return false;
    px = (cx / cw * 0.5f + 0.5f) * float(width);
    py = (cy / cw * 0.5f + 0.5f) * float(height);
    return true;
}

}
