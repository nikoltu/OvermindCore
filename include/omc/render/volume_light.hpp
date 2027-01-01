#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace omc::render {

inline bool volume_light_old() {
    static const bool old = std::getenv("OMC_VOLUME_LIGHT_OLD") != nullptr;
    return old;
}

inline float volume_face(bool back, float view_depth, float scene_depth, float from) {
    const float cut = std::max(std::min(view_depth, scene_depth) - from, 0.0f);
    return back ? cut : -cut;
}

inline float volume_strength(float thickness, float density) {
    return std::clamp(std::max(0.0f, thickness * density), 0.0f, 1.0f);
}

inline float volume_share(float strength, float back_faces) {
    if (back_faces < 1.5f) return strength;
    return strength >= 1.0f ? 1.0f : 1.0f - std::pow(1.0f - strength, 1.0f / back_faces);
}

}
