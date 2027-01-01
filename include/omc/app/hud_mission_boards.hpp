#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/app/hud_render.hpp"
#include "omc/app/mission_text.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::campaign {
class MissionScript;
}

namespace omc::app {

namespace mission_hud {

inline constexpr float kBoardsRight = 20.0f;
inline constexpr float kBoardsTop = 60.0f;
inline constexpr float kBoardsGap = 8.0f;
inline constexpr float kBoardsLineStep = 25.0f;

inline constexpr float kBoardSizeUnits = 1200.0f;
inline constexpr float kBoardPad = 8.0f;
inline constexpr float kBoardCellGap = 12.0f;
inline constexpr float kBoardBarW = 140.0f;
inline constexpr float kBoardIconGap = 4.0f;
inline constexpr std::uint8_t kBoardBackRgb[3] = {8, 12, 20};
inline constexpr std::uint8_t kBoardBackAlpha = 170;
inline constexpr std::uint8_t kBarBackRgb[3] = {22, 27, 33};
inline constexpr MissionBoardRgb kBoardTextColor{255, 255, 255};
inline constexpr MissionBoardRgb kBoardTitleColor{150, 255, 150};
inline constexpr MissionBoardRgb kBoardBarColor{70, 150, 90};

}

struct MissionBoardIcon {
    std::string path;
    HudRect rect;
};

struct MissionBoardItem {
    std::string text;
    int text_x = 0, text_y = 0, em = 0;
    MissionBoardRgb color;
    HudRect bar, bar_fill;
    MissionBoardRgb bar_color;
    std::vector<MissionBoardIcon> icons;
};

struct MissionBoardPanel {
    HudRect rect;
    std::vector<MissionBoardItem> items;
};

using MissionBoardImages = std::function<ui::PaintImage(const std::string& path)>;

bool mission_boards_old();
std::vector<MissionBoard> mission_boards_of(const campaign::MissionScript& ms, int script_player);
struct MissionBoardRoom {
    float size = 1.0f;
    int right = 0, bottom = 0;
    std::vector<HudRect> taken;
};
std::vector<MissionBoardPanel> mission_board_layout(const std::vector<MissionBoard>& boards, std::uint32_t view_w, std::uint32_t view_h,
                                                    const MissionBoardRoom& room = {});
void mission_boards_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const std::vector<MissionBoardPanel>& panels,
                         const MissionBoardImages& images);

}
