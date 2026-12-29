#pragma once

#include <cstdint>

#include "omc/core/fixed.hpp"

namespace omc::sim {

constexpr uint32_t kNoTarget = 0xFFFFFFFF;

struct EffectFrame {
    std::uint32_t tag = 0;
    std::uint32_t unit = kNoTarget;
    Fixed x, y;
    std::uint32_t caster = kNoTarget;
};

struct EffectContext {
    uint32_t source = kNoTarget;
    uint32_t target = kNoTarget;
    uint32_t holder = kNoTarget;
    EffectFrame frames[2];
    Fixed sx, sy;
    Fixed tx, ty;
    int32_t origin = -1;
    Fixed range;
    bool has_weapon = false;
    Fixed wpn_amount;
    std::uint32_t wpn_bonus_attr = 0;
    Fixed wpn_bonus_amount;
    Fixed wpn_armor_reduction{Fixed::from_int(1)};
    int32_t recall_index = -1;
    Fixed cast_x, cast_y;
    bool has_cast_point = false;
    std::uint32_t missile = 0;
    std::uint32_t marker = 0;
    bool virtual_unit = false;
    int32_t period_index = 0;
};

}
