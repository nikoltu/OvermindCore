#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/hud_render.hpp"
#include "omc/app/mission_text.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/campaign/mission_script.hpp"

namespace omc::app {

enum class SubtitleSeat : std::uint8_t { Screen, Dialog, Hidden };

struct SubtitleSpot {
    float x = 0.0f, bottom = 0.0f, width = 0.0f, k = 1.0f;
};

bool film_caption_old();
SubtitleSeat subtitle_seat(const campaign::MissionScript& script, bool dialog_placed);
SubtitleSpot subtitle_spot(const HudRect& dialog, std::uint32_t view_h);

void subtitle_need(RetailGlue& glue);
void subtitle_box(RetailGlue& glue, const std::vector<std::pair<std::string, std::string>>& lines, const SubtitleSpot& spot, std::vector<std::uint8_t>& out,
                  std::uint32_t w, std::uint32_t h);

HudRect film_portrait_picture(std::uint32_t view_h);

void portrait_border_draw(const ui::PaintImage& frame, const ui::Rect& picture, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h);

void film_portrait_draw(const ui::PaintImage& frame, const MissionPortraitImage& image, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h);

void film_subtitles_draw(RetailGlue& glue, const std::vector<MissionCaption>& captions, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h);

}
