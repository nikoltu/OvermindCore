#include "omc/app/pause_levels.hpp"

#include <algorithm>

#include "omc/app/shell_retail.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::app {

namespace {

constexpr int kLevels = 4;

}

std::string level_name(int level) { return "@UI/Difficulty0" + std::to_string(std::clamp(level, 1, kLevels)) + "Campaign"; }

LevelList level_list(const MeleeGame::PauseRect& button, std::uint32_t view_h) {
    LevelList list;
    list.item = button.y1 - button.y0;
    list.inset = list.item / 4;
    const int tall = list.item * kLevels + 2 * list.inset;
    const int top = std::max(0, std::min(button.y1, int(view_h) - tall));
    list.box = {button.x0, top, button.x1, top + tall};
    return list;
}

int level_at(const LevelList& list, float x, float y) {
    if (list.item <= 0 || x < float(list.box.x0) || x >= float(list.box.x1)) return 0;
    const int row = int(y) - list.box.y0 - list.inset;
    return row < 0 || row >= list.item * kLevels ? 0 : 1 + row / list.item;
}

void draw_level_list(RetailGlue& glue, std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const LevelList& list, float k, int level, float x, float y) {
    ui::PaintTarget target;
    target.rgba = &out;
    target.w = view_w;
    target.h = view_h;
    const auto art = [&](const char* ref, int x0, int y0, int x1, int y1, bool turned) {
        if (const ui::PaintImage im = glue.image(ref); im.ok()) ui::blit_border(target, x0, y0, x1, y1, im, turned, k, 0x7d, 0xd1, 0xe9, 1.0f, false);
    };
    art("@@UI/DifficultyPulldownMenuBackground", list.box.x0, list.box.y0, list.box.x1, list.box.y1, true);
    const int over = level_at(list, x, y);
    for (int each = 1; each <= kLevels; ++each) {
        const int x0 = list.box.x0 + list.inset, x1 = list.box.x1 - list.inset;
        const int y0 = list.box.y0 + list.inset + list.item * (each - 1), y1 = y0 + list.item;
        if (each == level) art("@@UI/DifficultyPulldownMenuSelected", x0, y0, x1, y1, false);
        if (each == over) art("@@UI/DifficultyPulldownMenuHover", x0, y0, x1, y1, false);
        glue.draw_label(out, view_w, view_h, x0, y0, x1, y1, glue.text(level_name(each)), "@@PlanetPanelLaunchButton", k, ui::FrameLook{}, 1.0f);
    }
}

}
