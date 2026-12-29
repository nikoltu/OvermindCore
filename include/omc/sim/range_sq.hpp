#pragma once

#include <cstdint>
#include <cstdlib>

#include "omc/core/fixed.hpp"

namespace omc::sim {

inline bool range_wrap_old() {
    static const bool kOld = std::getenv("OMC_RANGE_WRAP_OLD") != nullptr;
    return kOld;
}

inline Fixed sq_sum(Fixed a, Fixed b) {
    const std::int64_t v = ((std::int64_t(a.raw()) * a.raw()) >> Fixed::kShift) +
                           ((std::int64_t(b.raw()) * b.raw()) >> Fixed::kShift);
    if (v > INT32_MAX && range_wrap_old()) return Fixed::from_raw(std::int32_t(std::uint32_t(v)));
    return Fixed::from_raw(v > INT32_MAX ? INT32_MAX : std::int32_t(v));
}

inline Fixed sq(Fixed r) { return sq_sum(r, Fixed()); }

}
