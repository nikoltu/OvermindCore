#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/app/melee_game.hpp"

namespace omc::app {

class RetailGlue;

struct LevelList {
    MeleeGame::PauseRect box;
    int item = 0, inset = 0;
};

std::string level_name(int level);
LevelList level_list(const MeleeGame::PauseRect& button, std::uint32_t view_h);
int level_at(const LevelList& list, float x, float y);
void draw_level_list(RetailGlue& glue, std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const LevelList& list, float k, int level, float x, float y);

}
