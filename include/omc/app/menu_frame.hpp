#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/app/shell_retail.hpp"
#include "omc/platform/screen_size.hpp"

namespace omc::app {

struct MenuFrameTarget {
    std::vector<std::uint8_t>& rgba;
    std::uint32_t w = 0, h = 0;
};

void paint_menu_frame(RetailGlue* glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& title);
void paint_menu_button(RetailGlue* glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& label, const ui::FrameLook& look, int hot = -1);
ui::Rect replay_panel_rect(std::uint32_t w, std::uint32_t h, float scale = 1.0f, const omc::platform::ScreenCover& cover = {});
int replay_panel_button(const ui::Rect& panel, float x, float y);
bool paint_replay_panel(RetailGlue& glue, const MenuFrameTarget& t, float progress, const std::string& clock, const std::string& note, bool paused,
                        const ui::Rect& panel, bool game_panel = false, bool complete = false);
std::string result_emblem_ref(RetailGlue& glue, std::uint32_t w, std::uint32_t h);
bool paint_emblem(RetailGlue& glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& ref, const float tint[3], std::uint8_t alpha);

bool paint_victory_art(RetailGlue& glue, const MenuFrameTarget& t, int race_group, ui::Rect* emblem_at = nullptr);
void paint_glow_word(RetailGlue& glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& word, const std::string& style, float px_per_unit, float pale);
}
