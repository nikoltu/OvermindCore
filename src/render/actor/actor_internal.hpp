#pragma once

#include <cstdlib>

#include "omc/render/actor.hpp"

namespace omc::render {

float clip_len(const formats::Model& m, int seq);
float presentation_random(std::uint32_t unit, std::uint32_t count, std::uint64_t salt);

inline bool anim_clear_old() {
    static const bool k = std::getenv("OMC_ANIM_CLEAR_OLD") != nullptr;
    return k;
}

}
