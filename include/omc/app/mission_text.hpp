#pragma once

#include <string>
#include <vector>

namespace omc::app {

struct MissionText {
    std::vector<std::string> objectives;
    std::string speaker;
    std::string caption;
};

}
