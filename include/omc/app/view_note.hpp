#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "omc/app/control_groups.hpp"

namespace omc::app {

struct ViewNote {
    float x = 0.0f, y = 0.0f;
    float distance = 0.0f;
    std::string camera;
    std::string armed;
    std::vector<std::uint32_t> selection;
    std::array<std::vector<std::uint32_t>, ControlGroups::kSlotCount> groups;
    int groups_read = 0;
    bool selection_read = false;

    std::string text() const;
    bool read(const std::string& from, std::size_t units);
};

}
