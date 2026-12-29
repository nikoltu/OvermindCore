#pragma once

#include <cstring>

#include "omc/render/mat4.hpp"

namespace omc::render {

typedef float Lane4 __attribute__((vector_size(16)));

inline Lane4 lane4(const float* p) {
    Lane4 v;
    std::memcpy(&v, p, 16);
    return v;
}

inline Mat4 mul4(const Mat4& a, const Mat4& b) {
    const Lane4 a0 = lane4(&a.m[0]), a1 = lane4(&a.m[4]), a2 = lane4(&a.m[8]), a3 = lane4(&a.m[12]), zero = {};
    Mat4 r;
    for (std::size_t c = 0; c < 16; c += 4) {
        const Lane4 s = zero + a0 * b.m[c] + a1 * b.m[c + 1] + a2 * b.m[c + 2] + a3 * b.m[c + 3];
        std::memcpy(&r.m[c], &s, 16);
    }
    return r;
}

inline Mat4 place4(const float t[3], const float r[4], const float s[3]) {
    const Mat4 q = from_quat(r[0], r[1], r[2], r[3]);
    const float all = t[0] + t[1] + t[2] + s[0] + s[1] + s[2] + q.m[0] + q.m[1] + q.m[2] + q.m[4] + q.m[5] + q.m[6] + q.m[8] + q.m[9] + q.m[10];
    if (!(all * 0.0f == 0.0f)) return translation(t[0], t[1], t[2]) * q * scaling(s[0], s[1], s[2]);
    Mat4 out;
    for (std::size_t c = 0; c < 3; ++c)
        for (std::size_t k = 0; k < 3; ++k) out.m[c * 4 + k] = (0.0f + q.m[c * 4 + k]) * s[c] + 0.0f;
    for (std::size_t k = 0; k < 3; ++k) out.m[12 + k] = t[k] + 0.0f;
    out.m[15] = 1.0f;
    return out;
}

}
