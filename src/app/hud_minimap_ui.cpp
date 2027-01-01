#include "omc/app/melee_game.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/app/hud_mission_ui.hpp"
#include "omc/app/player_options.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

static constexpr float kBlindTerrainLight = 0.8f;

bool MeleeGame::hud_minimap_on_button(const HudPress& p) {
    if (!p.left) return false;
    if (p.id == HudButtonId::MinimapColor) {
        static const bool kOld = std::getenv("OMC_ALLIANCE_COLORS_OLD") != nullptr;
        if (kOld) return false;
        hud_ui_.minimap.alliance_colors = !hud_ui_.minimap.alliance_colors;
        publish_alliance_tint();
        return true;
    }
    if (p.id == HudButtonId::MinimapTerrain) {
        hud_ui_.minimap.show_terrain = !hud_ui_.minimap.show_terrain;
        return true;
    }
    if (p.id == HudButtonId::MinimapPing) {
        if (mission_view_.hooks.menu_items.off(campaign::CommandKind::Pings)) return say_forbidden(), true;
        hud_ui_.minimap.ping_armed = !hud_ui_.minimap.ping_armed;
        if (hud_ui_.minimap.ping_armed) armed_.clear_moves();
        return true;
    }
    return false;
}

static bool mouse_spec_fires(const data::StringTable& hk, const char* name, const char* button, const render::InputState& in) {
    const std::string* spec = hk.find(std::string("UI/Hotkey/") + name);
    if (!spec) return false;
    std::size_t start = 0;
    while (start <= spec->size()) {
        std::size_t comma = spec->find(',', start);
        if (comma == std::string::npos) comma = spec->size();
        const std::string alt = spec->substr(start, comma - start);
        start = comma + 1;
        const std::size_t at = alt.rfind('+');
        if ((at == std::string::npos ? alt : alt.substr(at + 1)) != button) continue;
        const std::string mods = at == std::string::npos ? std::string() : alt.substr(0, at + 1);
        if ((mods.find("Control+") != std::string::npos) == in.key_ctrl && (mods.find("Shift+") != std::string::npos) == in.shift &&
            (mods.find("Alt+") != std::string::npos) == in.key_alt)
            return true;
    }
    return false;
}

bool MeleeGame::hud_minimap_take_click(const render::InputState& in, bool have_point, float wx, float wy) {
    static const bool legacy = std::getenv("OMC_HUD_BUTTONS_LEGACY") != nullptr;
    if (legacy || !cat_) return false;
    HudMinimapUi& m = hud_ui_.minimap;
    const data::StringTable& hk = cat_->hotkeys();
    if (m.ping_armed && in.right_pressed && mouse_spec_fires(hk, "TargetCancel", "RightMouseButton", in)) {
        m.ping_armed = false;
        return true;
    }
    if (!in.left_pressed) return false;
    const bool quick = !m.ping_armed && mouse_spec_fires(hk, "QuickPing", "LeftMouseButton", in);
    if (!m.ping_armed && !quick) return false;
    if (!have_point) return m.ping_armed;
    HudMinimapUi::Ping ping;
    ping.x = wx;
    ping.y = wy;
    m.pings.push_back(ping);
    m.ping_armed = false;
    if (std::getenv("OMC_ENV_TRACE")) std::fprintf(stderr, "[hud] ping at %.1f,%.1f%s\n", double(wx), double(wy), quick ? " (quick)" : "");
    return true;
}

void MeleeGame::hud_minimap_apply(HudContent& content, MinimapBackdrop& backdrop) {
    const HudMinimapUi& m = hud_ui_.minimap;
    if (!m.show_terrain) backdrop.terrain = nullptr;
    if (player_options().color_blind) backdrop.light = kBlindTerrainLight;
    float ping_time = 6.0f;
    if (cat_)
        if (const auto pt = cat_->scalar("CAlert", "Attack", "PingTime"); pt && !pt->empty()) ping_time = float(std::atof(pt->c_str()));
    for (const HudMinimapUi::Ping& p : m.pings) {
        if (p.age_s >= ping_time) continue;
        HudContent::MinimapPing ping;
        ping.x = p.x;
        ping.y = p.y;
        ping.age = p.age_s;
        ping.ping_time = ping_time;
        ping.r = ping.g = ping.b = 255;
        content.pings.push_back(ping);
    }
    mission_view_.marks.clear();
    if (mission_view_.text) mission_view_.marks = mission_view_.text(world_.tick()).marks;
    content.marks = mission_view_.marks;
}

void MeleeGame::mission_marks_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    const Control ctrl = make_control(camera_.control.view_proj(float(view_w) / float(view_h)), view_w, view_h, cfg_.human_player);
    const HudRect view{0, 0, int(view_w), int(view_h)};
    const float reach = float(view_w) + float(view_h);
    for (const MissionMark& m : mission_view_.marks) {
        if (!m.ground) continue;
        float x = 0.0f, y = 0.0f;
        if (!ctrl.project_on_ground(m.x, m.y, x, y) || !(std::fabs(x) < reach) || !(std::fabs(y) < reach)) continue;
        objective_mark_draw(out, view_w, view_h, view, int(x + 0.5f), int(y + 0.5f), m);
    }
}

}
