#pragma once

#include <vector>

#include "omc/ui/layout.hpp"

namespace omc::app {

std::vector<char> help_frames_off(const std::vector<ui::SolvedFrame>& frames, bool tips);

}
