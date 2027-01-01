#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/script/vm.hpp"

namespace omc::campaign {

struct OrderObj : script::Object {
    std::string ability;
    int cmd = 0;
    int kind = 0;
    double x = 0, y = 0;
    std::int64_t target = 0;
    int autocast = -1;
    std::vector<std::int64_t> targets;
};

}
