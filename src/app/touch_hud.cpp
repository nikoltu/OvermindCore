#include "omc/app/touch_hud.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "omc/app/hud_mission_ui.hpp"
#include "omc/app/touch_reach.hpp"
#include "omc/platform/screen_size.hpp"

namespace omc::app {

bool touch_hud_cover_old() {
    static const bool old = std::getenv("OMC_TOUCH_HUD_COVER_OLD") != nullptr;
    return old || !touch_live();
}

bool touch_hud_reach_old() {
    static const bool old = std::getenv("OMC_TOUCH_HUD_REACH_OLD") != nullptr;
    return old || !touch_live();
}

bool touch_hold_tip_old() {
    static const bool old = std::getenv("OMC_TOUCH_HOLD_TIP_OLD") != nullptr;
    return old || !touch_live();
}

bool touch_autocast_old() {
    static const bool old = std::getenv("OMC_TOUCH_AUTOCAST_OLD") != nullptr;
    return old || touch_hold_tip_old();
}

bool touch_plus_old() {
    static const bool old = std::getenv("OMC_TOUCH_PLUS_OLD") != nullptr;
    return old || !touch_live();
}

bool touch_groups_old() {
    static const bool old = std::getenv("OMC_TOUCH_GROUPS_OLD") != nullptr;
    return old || !touch_live();
}

bool touch_alert_old() {
    static const bool old = std::getenv("OMC_TOUCH_ALERT_OLD") != nullptr;
    return old || !touch_live();
}

bool touch_kind_old() {
    static const bool old = std::getenv("OMC_TOUCH_KIND_OLD") != nullptr;
    return old || !touch_live();
}

bool touch_tip_away_old() {
    static const bool old = std::getenv("OMC_TOUCH_TIP_AWAY_OLD") != nullptr;
    return old || !touch_live();
}

float corner_shift(float radius, float from_side, float from_end) {
    if (radius <= 0.0f || from_end >= radius) return 0.0f;
    const float up = radius - std::max(0.0f, from_end);
    return std::max(0.0f, radius - std::sqrt(std::max(0.0f, radius * radius - up * up)) - from_side);
}

HudEdges hud_edges(const HudAuthoredRects* authored, std::uint32_t view_w, std::uint32_t view_h) {
    constexpr float kTopButton = 5.0f;
    HudEdges e;
    if (touch_hud_cover_old() || !view_w || !view_h) return e;
    const omc::platform::ScreenCover cover = omc::platform::screen_cover();
    const float w = float(view_w), h = float(view_h), k = h / ref_height(), round = omc::platform::screen_corner() * h;
    float left = cover.left * w, right = cover.right * w;
    if (authored && authored->ok) {
        const float inner = authored->canvas_w, tall = ref_height();
        left = std::max(left, corner_shift(round, authored->minimap.x0 * k, (tall - authored->minimap.y1) * k));
        right = std::max(right, corner_shift(round, (inner - authored->command.x1) * k, (tall - authored->command.y1) * k));
    }
    const float goals_x = float(mission_hud_px(view_h, mission_hud::kObjectivesX)), goals_y = float(mission_hud_px(view_h, mission_hud::kObjectivesY));
    e.left = int(std::ceil(left));
    e.right = int(std::ceil(right));
    e.top_left = std::max(e.left, int(std::ceil(corner_shift(round, goals_x, goals_y))));
    e.top_right = std::max(e.right, int(std::ceil(corner_shift(round, kTopButton * k, kTopButton * k))));
    return e;
}

void hud_move(HudAuthoredRects& r, float all, float resources) {
    using R = HudAuthoredRects::R;
    const auto move = [](R& at, float by) {
        if (!at.ok()) return;
        at.x0 += by;
        at.x1 += by;
    };
    for (R* at : {&r.minimap, &r.minimap_panel, &r.control_group, &r.alert, &r.error_display, &r.warning_display, &r.idle_button, &r.chat_display, &r.chat_bar,
                  &r.chat_bar_bg, &r.chat_recipient_image, &r.chat_recipient_label, &r.chat_edit, &r.chat_help, &r.vital_shield, &r.vital_life, &r.vital_energy,
                  &r.army_button, &r.warp_button, &r.command, &r.command_tooltip, &r.info, &r.unit_pane, &r.wireframe, &r.progress_bar, &r.progress_button,
                  &r.portrait, &r.equipment})
        move(*at, all);
    const auto each = [&](R* from, std::size_t n) {
        for (std::size_t i = 0; i < n; ++i) move(from[i], all);
    };
    each(r.buttons, std::size(r.buttons));
    each(r.group_slots, std::size(r.group_slots));
    each(r.queue_slots, std::size(r.queue_slots));
    each(r.cargo_slots, std::size(r.cargo_slots));
    each(r.behavior_slots, std::size(r.behavior_slots));
    each(r.page_buttons, std::size(r.page_buttons));
    for (R* at : {&r.resource, &r.resource_icon[0], &r.resource_icon[1], &r.resource_label[0], &r.resource_label[1], &r.supply_icon, &r.supply_label}) move(*at, resources);
}

static ConsoleTexture columns(const ConsoleTexture& from, int first, int put, int count, int w) {
    ConsoleTexture out;
    if (!from.ok() || w <= 0 || count <= 0) return out;
    out.w = std::uint32_t(w);
    out.h = from.h;
    out.picture = from.picture;
    out.rgba.assign(std::size_t(out.w) * out.h * 4, 0);
    for (std::uint32_t y = 0; y < out.h; ++y)
        std::memcpy(out.rgba.data() + (std::size_t(y) * out.w + std::size_t(put)) * 4, from.rgba.data() + (std::size_t(y) * from.w + std::size_t(first)) * 4,
                    std::size_t(count) * 4);
    return out;
}

ConsoleTexture console_between(const ConsoleTexture& inner, int left, int right) { return columns(inner, 0, left, int(inner.w), int(inner.w) + left + right); }

ConsoleTexture console_inner(const ConsoleTexture& wide, int left, int right) {
    const int w = int(wide.w) - left - right;
    return columns(wide, left, 0, w, w);
}

}
