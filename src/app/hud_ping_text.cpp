#include <algorithm>
#include <cmath>

#include "omc/app/hud_mission_boards.hpp"
#include "omc/app/hud_mission_ui.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/overlay_draw.hpp"

namespace omc::app {

using namespace mission_hud;

std::optional<PingText> ping_text_at(const std::vector<MissionMark>& marks, const MarkPlace& place, float mouse_x, float mouse_y, std::uint32_t view_w,
                                     std::uint32_t view_h) {
    for (auto m = marks.rbegin(); m != marks.rend(); ++m) {
        int x = 0, y = 0;
        if (m->tooltip.empty() || !place(*m, x, y)) continue;
        const float radius = 0.5f * kMarkSize * float(view_h) / kRefViewHeight * m->scale;
        if (std::hypot(mouse_x - float(x), mouse_y - float(y)) > radius) continue;
        PingText out;
        out.text = m->tooltip;
        out.em = std::max(8, mission_hud_px(view_h, kObjectiveTextSize));
        out.pad = mission_hud_px(view_h, kBoardPad);
        const int w = draw::text_w_em(out.text, out.em, 0.0f) + 2 * out.pad, h = draw::text_h_em(out.em) + 2 * out.pad;
        const int x0 = std::max(0, std::min(x - w / 2, int(view_w) - w));
        int y0 = y - int(radius) - h;
        if (y0 < 0) y0 = y + int(radius);
        out.box = {x0, y0, x0 + w, y0 + h};
        return out;
    }
    return std::nullopt;
}

void MeleeGame::ping_text_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    const HudMenuUi& menu = hud_ui_.menu;
    if (mission_view_.marks.empty() || pause_menu_open_ || menu.help_open || menu.message_log_open || mission_view_.presentation.console_hidden) return;
    const ConsolePanel console = console_view();
    const ConsolePanel* cp = console_tex_.ok() ? &console : nullptr;
    const HudRect map = mission_view_.presentation.hides(UiFrame::Minimap) ? HudRect{} : hud_minimap_rect(view_w, view_h, cp);
    const bool on_map = mouse_x_ >= float(map.x0) && mouse_x_ < float(map.x1) && mouse_y_ >= float(map.y0) && mouse_y_ < float(map.y1);
    if (!on_map && (hud_buttons_.at(mouse_x_, mouse_y_) || hud_covers_point(view_w, view_h, &console, mouse_x_, mouse_y_))) return;
    const Control ctrl = make_control(camera_.control.view_proj(float(view_w) / float(view_h)), view_w, view_h, cfg_.human_player);
    const auto place = [&](const MissionMark& m, int& x, int& y) {
        if (on_map) {
            hud_minimap_world_to_pixel(map, camera_.minimap_extent(), m.x, m.y, x, y);
            return true;
        }
        float sx = 0.0f, sy = 0.0f;
        const float reach = float(view_w) + float(view_h);
        if (!m.ground || !ctrl.project_on_ground(m.x, m.y, sx, sy) || !(std::fabs(sx) < reach) || !(std::fabs(sy) < reach)) return false;
        x = int(sx + 0.5f);
        y = int(sy + 0.5f);
        return true;
    };
    const std::optional<PingText> tip = ping_text_at(mission_view_.marks, place, mouse_x_, mouse_y_, view_w, view_h);
    if (!tip) return;
    draw::fill_a(out, view_w, view_h, tip->box.x0, tip->box.y0, tip->box.x1, tip->box.y1, kBoardBackRgb[0], kBoardBackRgb[1], kBoardBackRgb[2], kBoardBackAlpha);
    draw::text_em(out, view_w, view_h, tip->box.x0 + tip->pad, tip->box.y0 + tip->pad, tip->text, tip->em, 0.0f, kBoardTextColor.r, kBoardTextColor.g, kBoardTextColor.b);
}

}
