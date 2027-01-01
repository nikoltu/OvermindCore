#pragma once

#include <cstdint>

#include "omc/app/hud_layout.hpp"
#include "omc/render/console_panel.hpp"

namespace omc::app {

bool touch_hud_cover_old();
bool touch_hud_reach_old();
bool touch_hold_tip_old();
bool touch_plus_old();
bool touch_autocast_old();
bool touch_groups_old();
bool touch_alert_old();
bool touch_kind_old();
bool touch_tip_away_old();

struct HudEdges {
    int left = 0, right = 0, top_left = 0, top_right = 0;
    bool any() const { return left || right || top_left || top_right; }
    bool operator==(const HudEdges& o) const { return left == o.left && right == o.right && top_left == o.top_left && top_right == o.top_right; }
    bool operator!=(const HudEdges& o) const { return !(*this == o); }
};

float corner_shift(float radius, float from_side, float from_end);
HudEdges hud_edges(const HudAuthoredRects* authored, std::uint32_t view_w, std::uint32_t view_h);
void hud_move(HudAuthoredRects& r, float all, float resources);
ConsoleTexture console_between(const ConsoleTexture& inner, int left, int right);
ConsoleTexture console_inner(const ConsoleTexture& wide, int left, int right);

}
