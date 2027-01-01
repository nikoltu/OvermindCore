#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "omc/app/hud_render.hpp"
#include "omc/app/mission_text.hpp"

namespace omc::data {
class StringTable;
}

namespace omc::app {

namespace mission_hud {

inline constexpr float kRefViewHeight = 863.0f;

inline constexpr float kObjectivesX = 32.0f;
inline constexpr float kObjectivesY = 29.0f;
inline constexpr float kObjectivesLineStep = 25.0f;
inline constexpr float kObjectivesGroupGap = 10.0f;
inline constexpr float kObjectiveBoxX = 40.0f;
inline constexpr float kObjectiveBoxDy = 2.0f;
inline constexpr float kObjectiveBoxSize = 14.0f;
inline constexpr float kObjectiveBoxLine = 1.5f;
inline constexpr float kObjectiveTextX = 60.0f;
inline constexpr float kObjectiveTextSize = 17.0f;
inline constexpr float kObjectiveTextW = 330.0f;
inline constexpr float kObjectivesPortraitGap = 4.0f;

inline constexpr float kPortraitX = 5.0f;
inline constexpr float kPortraitTop = 247.0f;
inline constexpr float kPortraitW = 198.0f;
inline constexpr float kPortraitH = 290.0f;
inline constexpr float kPortraitPictureX = 20.0f;
inline constexpr float kPortraitPictureTop = 264.0f;
inline constexpr float kPortraitPictureW = 168.0f;
inline constexpr float kPortraitPictureH = 258.0f;
inline constexpr float kPortraitCaptionGap = 8.0f;
inline constexpr float kPortraitScanStep = 5.0f;
inline constexpr float kPortraitScanLine = 1.0f;

inline constexpr int kSubtitleMaxLines = 4;
inline constexpr float kSubtitleLineStep = 21.0f;
inline constexpr float kSubtitleTextSize = 16.0f;
inline constexpr float kSubtitlePanelGap = 6.0f;
inline constexpr int kSubtitleMaxSpeakers = 4;
inline constexpr float kSubtitleLeftOfCentre = 257.0f;
inline constexpr float kSubtitleLowestY = 577.0f;
inline constexpr float kSubtitleStackStep = 23.0f;
inline constexpr float kSubtitleMaxW = 580.0f;

inline constexpr float kMarkSize = 34.0f;
inline constexpr float kMarkLine = 2.5f;
inline constexpr float kMarkTick = 6.0f;

inline constexpr const char* kMainHeadingKeys[] = {"UI/MainObjectives", "UI/PrimaryObjectives"};
inline constexpr const char* kBonusHeadingKeys[] = {"UI/BonusObjectives", "UI/SecondaryObjectives"};
inline constexpr const char* kMainHeading = "Main Objectives";
inline constexpr const char* kBonusHeading = "Bonus Objectives";

inline constexpr std::uint8_t kHeadingRgb[3] = {150, 255, 150};
inline constexpr std::uint8_t kRowRgb[3] = {255, 255, 255};
inline constexpr std::uint8_t kCheckRgb[3] = {70, 220, 90};
inline constexpr std::uint8_t kFailedRgb[3] = {220, 110, 100};
inline constexpr std::uint8_t kFrameOuterRgb[3] = {22, 27, 33};
inline constexpr std::uint8_t kFrameSteelRgb[3] = {72, 84, 96};
inline constexpr std::uint8_t kFrameInsideRgb[3] = {7, 11, 15};
inline constexpr std::uint8_t kScanRgb[3] = {120, 150, 165};
inline constexpr std::uint8_t kScanAlpha = 60;
inline constexpr std::uint8_t kSpeakerRgb[3] = {230, 190, 40};
inline constexpr std::uint8_t kOutlineRgb[3] = {10, 12, 16};
inline constexpr std::uint8_t kSubtitleRgb[3] = {235, 240, 250};

}

int mission_hud_px(std::uint32_t view_h, float ref);

struct ObjectiveLine {
    bool heading = false;
    bool primary = true;
    std::size_t row = 0;
    int text_x = 0, text_y = 0;
    HudRect box;
    std::string text;
    bool first = true;
    std::size_t hidden = 0;
};

bool mission_hud_old();
struct PingText {
    std::string text;
    HudRect box;
    int em = 0, pad = 0;
};

using MarkPlace = std::function<bool(const MissionMark& mark, int& x, int& y)>;
std::optional<PingText> ping_text_at(const std::vector<MissionMark>& marks, const MarkPlace& place, float mouse_x, float mouse_y, std::uint32_t view_w,
                                     std::uint32_t view_h);

std::vector<ObjectiveLine> objective_layout(const std::vector<MissionObjective>& rows, std::uint32_t view_h, int left = 0);
std::string objective_heading(const data::StringTable* strings, bool primary);
void objectives_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h,
                     const std::vector<MissionObjective>& rows, const data::StringTable* strings, int left = 0);

HudRect mission_portrait_rect(std::uint32_t view_h, int left = 0);
HudRect mission_portrait_picture(std::uint32_t view_h, const HudRect& frame);
HudRect mission_portrait_rect_above(std::uint32_t view_h, int caption_top);
void mission_portrait_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const HudRect& r,
                           const MissionPortraitImage& image);

struct SubtitleLine {
    std::string speaker;
    std::string text;
    int x = 0, text_x = 0, y = 0;
};

std::vector<SubtitleLine> subtitle_layout(const std::vector<MissionCaption>& captions, int x0, int x1, int bottom, std::uint32_t view_h);
std::vector<SubtitleLine> subtitle_stack(const std::vector<MissionCaption>& captions, std::uint32_t view_w, std::uint32_t view_h);
void subtitles_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const std::vector<SubtitleLine>& lines,
                    bool outline = false);

void objective_mark_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const HudRect& clip, int cx, int cy,
                         const MissionMark& mark);
void minimap_marks_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const HudRect& minimap,
                        const MinimapExtent& extent, const std::vector<MissionMark>& marks);

}
