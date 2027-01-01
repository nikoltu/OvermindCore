#include "omc/app/help_frames.hpp"
#include "omc/app/melee_game.hpp"

#include "omc/app/overlay_draw.hpp"
#include "omc/app/touch_reach.hpp"
#include "omc/app/ui_hotkeys.hpp"
#include "omc/data/catalog.hpp"
#include "omc/app/shell_retail.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <optional>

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

bool help_scroll_old() {
    static const bool kOld = std::getenv("OMC_HELP_SCROLL_OLD") != nullptr;
    return kOld;
}

bool in_rect(const render::InputState& in, const int r[4]) {
    if (r[2] <= r[0]) return false;
    const ui::Rect box{float(r[0]), float(r[1]), float(r[2] - r[0]), float(r[3] - r[1])};
    if (const float reach = bar_toggle_old() ? 0.0f : touch_reach(in.view_h); reach > 0.0f) return rect_gap(box, in.mouse_x, in.mouse_y) <= touch_reach_of(box, reach);
    return in.mouse_x >= float(r[0]) && in.mouse_x < float(r[2]) && in.mouse_y >= float(r[1]) && in.mouse_y < float(r[3]);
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
        m.tip_first = 0;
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
    if ((!m.help_open && !m.social_open && !m.chat_panel_open) || (!mission_view_.presentation.hud_drawn() && !room_view())) return false;
    const HudButton* bar = in.left_pressed && !bar_toggle_old() ? hud_buttons_.at(in.mouse_x, in.mouse_y) : nullptr;
    if (bar && (bar->id == HudButtonId::MenuHelp || bar->id == HudButtonId::MenuSocial || bar->id == HudButtonId::MenuChat)) {
        HudPress p;
        p.id = bar->id;
        p.left = true;
        return hud_menu_on_button(p);
    }
    const bool keys = cat_ && !cat_->hotkeys().empty();
    const bool esc = in.quit;
    if (m.help_open) {
        bool close = esc && !m.tech.back();
        if (keys && ui_hotkey_fires(cat_->hotkeys(), "MenuHelp", in)) close = true;
        if (in.left_pressed && in_rect(in, help_close_px_)) close = true;
        if (close) m.help_open = false;
        else if (!m.tech.take(in)) {
            if (!help_scroll_old()) m.scroll_tips(in);
            bool turned = false;
            if (const std::int64_t id = m.tutorials.take(in, mission_view_.hooks, turned)) mission_input({MissionInputKind::TipSeen, std::uint32_t(id)});
            if (turned) m.tip_first = 0;
        }
    }
    if (m.social_open) {
        bool close = esc;
        if (keys && ui_hotkey_fires(cat_->hotkeys(), "MenuSocial", in)) close = true;
        if (in.left_pressed && in_rect(in, social_close_px_)) close = true;
        if (close) m.social_open = false;
    }
    if (m.chat_panel_open && (esc || (!bar_toggle_old() && in.left_pressed && in_rect(in, hud_ui_.menu.chat_close_px)))) m.chat_panel_open = false;
    return true;
}

void HudMenuUi::scroll_tips(const render::InputState& in) {
    const auto has = [&](const char* key) { return std::find(in.key_tokens.begin(), in.key_tokens.end(), key) != in.key_tokens.end(); };
    int way = in.wheel < 0.0f || has("Down") || has("PageDown") ? 1 : in.wheel > 0.0f || has("Up") || has("PageUp") ? -1 : 0;
    if (!in.left_down) tip_drag_y = -1.0f;
    else if (tip_drag_y < 0.0f) tip_drag_y = in.mouse_y, tip_from = tip_first;
    else if (touch_live() && tip_pitch_px > 0.0f) way = tip_from + int(std::lround((tip_drag_y - in.mouse_y) / tip_pitch_px)) - tip_first;
    if (way > 0 && !tip_more) return;
    tip_first = std::max(0, tip_first + std::clamp(way, -1, 1));
}

bool MissionPresentation::hud_drawn() const {
    static const bool old = std::getenv("OMC_HIDDEN_HUD_OLD") != nullptr;
    return old || !console_hidden;
}

void MeleeGame::menu_layers_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (!pause_menu_open_) pointer_.touch_keys.draw(out, view_w, view_h);
    hud_help_draw(view_w, view_h, out);
    message_log_draw(view_w, view_h, out);
    pause_overlay(view_w, view_h, out);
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
    if (!m.help_open) hud_ui_.menu.tutorials.film.reset(), hud_ui_.menu.tech.leave();
    if (shell_covers_menu_ || (!m.help_open && !m.social_open && !m.chat_panel_open) || !ui_store_ || !view_w || !view_h) return;
    if (!help_glue_) help_glue_ = std::make_unique<RetailGlue>(*ui_store_);
    if (!help_glue_->ready()) return;
    const RetailGlue::SkinScope skin(*help_glue_, ui::layout_race_suffix(human_race()));
    if (m.help_open) {
        const RetailGlue::Scene* s = help_glue_->scene(kHelpTemplate, view_w, view_h);
        if (!s) return;
        const std::optional<TechAsk> ask = cat_ ? std::optional<TechAsk>(TechAsk{*help_glue_, *cat_, world_, mission_view_.hooks, cfg_.human_player, human_race(), view_w, view_h}) : std::nullopt;
        const bool tech = ask && hud_ui_.menu.tech.settle(*ask);
        const std::vector<char> gone = help_frames_off(s->frames, !mission_view_.hooks.tips.empty() || !mission_view_.hooks.tutorials.empty() || tech);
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
        if (ask) hud_ui_.menu.tech.draw(*ask, out);
        if (!tech) tip_page_draw(view_w, view_h, out);
    }
    const float k = float(view_h) / ref_height();
    const ui::FrameLook look{};
    const auto close_place = [&](const char* tpl, const ui::Rect& box, int (&px)[4]) {
        const RetailGlue::Scene* s = help_glue_->scene(tpl, view_w, view_h);
        const int close = s ? help_glue_->find(*s, "CloseButton") : -1;
        if (close < 0) return;
        const ui::Rect root = s->frames[0].rect, c = s->frames[std::size_t(close)].rect;
        const float sk = s->scale();
        const float cx1 = box.x + box.w - (root.x + root.w - c.x - c.w) * sk, cy0 = box.y + (c.y - root.y) * sk;
        px[0] = int(cx1 - c.w * sk);
        px[1] = int(cy0);
        px[2] = int(cx1);
        px[3] = int(cy0 + c.h * sk);
    };
    if (m.social_open) {
        const float x1 = float(view_w) - float(hud_.edges.right), y1 = (menu_bar_top() + 7.0f) * k;
        const ui::Rect box{x1 - kSocialW * k, y1 - kSocialH * k, kSocialW * k, kSocialH * k};
        std::vector<std::pair<std::string, std::string>> texts;
        texts.emplace_back("SocialLabel", chat_sender_name(cfg_.human_player));
        last_social_painted_ = help_glue_->paint_template_at(kSocialTemplate, box, out, view_w, view_h, texts, look);
        close_place(kSocialTemplate, box, social_close_px_);
    }
    if (m.chat_panel_open) {
        const float x1 = float(view_w) - float(hud_.edges.right), y0 = (float(view_h) - kChatPanelH * k) * 0.5f;
        const ui::Rect box{x1 - kChatPanelW * k, y0, kChatPanelW * k, kChatPanelH * k};
        last_chat_panel_painted_ = help_glue_->paint_template_at(kChatPanelTemplate, box, out, view_w, view_h,
                                                                  std::vector<std::pair<std::string, std::string>>{}, look);
        close_place(kChatPanelTemplate, box, hud_ui_.menu.chat_close_px);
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
