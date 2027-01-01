#pragma once

#include <cstdint>
#include <string>

#include "omc/app/panel_label.hpp"
#include "omc/campaign/story_panels.hpp"

namespace omc::app {

bool panel_tips_old();
std::string panel_tip_text(const campaign::StoryPanels& model, std::int32_t entry, bool pressed);
void panel_tip_need(RetailGlue& glue, const std::string& marked);
ui::Rect panel_tip_place(float x, float y, float w, float h, float view_w, float view_h, float gap);
void panel_tip_need(RetailGlue& glue, const campaign::StoryPanels& model, std::int32_t entry);
void panel_tip(RetailGlue& glue, const PanelCanvas& canvas, const std::string& marked, float x, float y);

}
