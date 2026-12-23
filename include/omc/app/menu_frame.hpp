#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/app/shell_retail.hpp"

namespace omc::app {

struct MenuFrameTarget {
    std::vector<std::uint8_t>& rgba;
    std::uint32_t w = 0, h = 0;
};

void paint_menu_frame(RetailGlue* glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& title);
void paint_menu_button(RetailGlue* glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& label, const ui::FrameLook& look);
std::string result_emblem_ref(RetailGlue& glue, std::uint32_t w, std::uint32_t h);
bool paint_emblem(RetailGlue& glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& ref, const float tint[3], std::uint8_t alpha);

}
