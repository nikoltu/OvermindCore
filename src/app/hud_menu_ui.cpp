#include "omc/app/help_frames.hpp"
#include "omc/app/melee_game.hpp"

#include "omc/app/overlay_draw.hpp"
#include "omc/app/ui_hotkeys.hpp"
#include "omc/data/catalog.hpp"
#include "omc/app/shell_retail.hpp"

#include <cstdlib>
#include <memory>

namespace omc::app {

namespace {

bool help_old() {
    static const bool kOld = std::getenv("OMC_HELP_DIALOG_OLD") != nullptr;
    return kOld;
}

bool panels_old() {
    static const bool kOld = std::getenv("OMC_MENU_PANELS_OLD") != nullptr;
    return kOld;
}

bool in_rect(const render::InputState& in, const int r[4]) {
    return r[2] > r[0] && in.mouse_x >= float(r[0]) && in.mouse_x < float(r[2]) && in.mouse_y >= float(r[1]) && in.mouse_y < float(r[3]);
}

constexpr char kHelpTemplate[] = "HelpMenuDialog/HelpMenuDialogGame";
constexpr char kSocialTemplate[] = "GameSocialPanel/SocialPanelTemplate";
constexpr char kChatPanelTemplate[] = "GameChatPanel/ChatPanelTemplate";
constexpr float kSocialW = 422.0f, kSocialH = 550.0f, kChatPanelW = 800.0f, kChatPanelH = 550.0f;

}

bool MeleeGame::hud_menu_on_button(const HudPress& p) {
    if (!p.left || !ui_store_) return false;
    HudMenuUi& m = hud_ui_.menu;
    if (p.id == HudButtonId::MenuHelp && !help_old()) {
        m.help_open = !m.help_open;
        if (m.help_open) m.social_open = m.chat_panel_open = false;
        return true;
    }
    if (p.id == HudButtonId::MenuSocial && !panels_old()) {
        m.social_open = !m.social_open;
        if (m.social_open) m.help_open = m.chat_panel_open = false;
        return true;
    }
    if (p.id == HudButtonId::MenuChat && !panels_old()) {
        m.chat_panel_open = !m.chat_panel_open;
        if (m.chat_panel_open) m.help_open = m.social_open = false;
        return true;
    }
    return false;
}

bool MeleeGame::hud_help_input(const render::InputState& in) {
    HudMenuUi& m = hud_ui_.menu;
    if (!m.help_open && !m.social_open && !m.chat_panel_open) return false;
    const bool keys = cat_ && !cat_->hotkeys().empty();
    const bool esc = in.quit;
    if (m.help_open) {
        bool close = esc;
        if (keys && ui_hotkey_fires(cat_->hotkeys(), "MenuHelp", in)) close = true;
        if (in.left_pressed && in_rect(in, help_close_px_)) close = true;
        if (close) m.help_open = false;
    }
    if (m.social_open) {
        bool close = esc;
        if (keys && ui_hotkey_fires(cat_->hotkeys(), "MenuSocial", in)) close = true;
        if (in.left_pressed && in_rect(in, social_close_px_)) close = true;
        if (close) m.social_open = false;
    }
    if (m.chat_panel_open && esc) m.chat_panel_open = false;
    return true;
}

void MeleeGame::hud_menu_hotkeys(const render::InputState& in) {
    if (!cat_ || pause_menu_open_) return;
    if (!ui_hotkey_fires(cat_->hotkeys(), "PauseGame", in)) return;
    if (net_) {
        net_toggle_pause();
        return;
    }
    hud_ui_.menu.paused_by_key = !hud_ui_.menu.paused_by_key;
    ctx_.clock.set_paused(hud_ui_.menu.paused_by_key);
}

void MeleeGame::hud_help_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    last_help_painted_ = 0;
    last_social_painted_ = 0;
    last_chat_panel_painted_ = 0;
    const HudMenuUi& m = hud_ui_.menu;
    if ((!m.help_open && !m.social_open && !m.chat_panel_open) || !ui_store_ || !view_w || !view_h) return;
    if (!help_glue_) help_glue_ = std::make_unique<RetailGlue>(*ui_store_);
    if (!help_glue_->ready()) return;
    const RetailGlue::SkinScope skin(*help_glue_, ui::layout_race_suffix(human_race()));
    if (m.help_open) {
        const RetailGlue::Scene* s = help_glue_->scene(kHelpTemplate, view_w, view_h);
        if (!s) return;
        const std::vector<char> gone = help_frames_off(s->frames, !mission_view_.hooks.tips.empty());
        last_help_painted_ = help_glue_->paint(*s, out, view_w, view_h, nullptr,
                                               [&](const ui::SolvedFrame& f) { return bool(gone[std::size_t(&f - s->frames.data())]); });
        const int close = help_glue_->find(*s, "CloseButton");
        if (close >= 0) {
            const ui::Rect r = help_glue_->px_rect(*s, close);
            help_close_px_[0] = int(r.x);
            help_close_px_[1] = int(r.y);
            help_close_px_[2] = int(r.x + r.w);
            help_close_px_[3] = int(r.y + r.h);
        }
        tip_page_draw(view_w, view_h, out);
    }
    const float k = float(view_h) / ref_height();
    const ui::FrameLook look{};
    if (m.social_open) {
        const float x1 = float(view_w), y1 = (menu_bar_top() + 7.0f) * k;
        const ui::Rect box{x1 - kSocialW * k, y1 - kSocialH * k, kSocialW * k, kSocialH * k};
        std::vector<std::pair<std::string, std::string>> texts;
        texts.emplace_back("SocialLabel", chat_sender_name(cfg_.human_player));
        last_social_painted_ = help_glue_->paint_template_at(kSocialTemplate, box, out, view_w, view_h, texts, look);
        const RetailGlue::Scene* s = help_glue_->scene(kSocialTemplate, view_w, view_h);
        const int close = s ? help_glue_->find(*s, "CloseButton") : -1;
        if (close >= 0) {
            const ui::Rect root = s->frames[0].rect, c = s->frames[std::size_t(close)].rect;
            const float sk = s->scale();
            const float cx1 = x1 - (root.x + root.w - c.x - c.w) * sk, cy0 = box.y + (c.y - root.y) * sk;
            social_close_px_[0] = int(cx1 - c.w * sk);
            social_close_px_[1] = int(cy0);
            social_close_px_[2] = int(cx1);
            social_close_px_[3] = int(cy0 + c.h * sk);
        }
    }
    if (m.chat_panel_open) {
        const float x1 = float(view_w), y0 = (float(view_h) - kChatPanelH * k) * 0.5f;
        const ui::Rect box{x1 - kChatPanelW * k, y0, kChatPanelW * k, kChatPanelH * k};
        last_chat_panel_painted_ = help_glue_->paint_template_at(kChatPanelTemplate, box, out, view_w, view_h,
                                                                  std::vector<std::pair<std::string, std::string>>{}, look);
    }
}

void MeleeGame::hud_menu_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (!hud_ui_.menu.paused_by_key || pause_menu_open_ || !cat_ || !ui_store_) return;
    const std::string path = cat_->resolve_asset("@UI/PauseScreenDimImage");
    if (path.empty() || path[0] == '@') return;
    const IconAtlas::Icon& mask = icons_.get(*ui_store_, path.c_str());
    if (!mask.ok()) return;
    for (std::uint32_t y = 0; y < view_h; ++y) {
        const std::size_t sy = std::size_t(y) * mask.h / view_h;
        for (std::uint32_t x = 0; x < view_w; ++x) {
            const std::size_t si = (sy * mask.w + std::size_t(x) * mask.w / view_w) * 4;
            const int a = int(mask.rgba[si + 3]) * 165 / 255;
            if (a > 0) draw::blend(out, view_w, view_h, int(x), int(y), mask.rgba[si], mask.rgba[si + 1], mask.rgba[si + 2], std::uint8_t(a));
        }
    }
}

}
