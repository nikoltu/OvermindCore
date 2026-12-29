#pragma once

#include <cstdlib>

#include "omc/core/fixed.hpp"

namespace omc::data {

inline double authored_seconds(const char* text) {
    return sim::Fixed::from_double(std::strtod(text, nullptr)).to_double();
}

}
