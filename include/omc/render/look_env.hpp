#pragma once

#include <cstdlib>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "omc/core/env_once.hpp"

namespace omc::render {

struct LookTrial {
    std::string name;
    std::vector<std::pair<std::string, std::string>> set;
};

struct LookNow {
    const LookTrial* trial = nullptr;
    std::string part;
    std::set<std::string> heard;
};

LookNow*& look_now();
const char* look_value(const char* name, const char* usual);

template <class T>
T look_number(const char* value, T usual) {
    return value ? T(std::atof(value)) : usual;
}

}

#define OMC_LOOK_ENV(name) ::omc::render::look_value(name, OMC_ENV_ONCE(name))
