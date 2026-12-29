#include <algorithm>
#include <cstdlib>
#include <memory>

#include "omc/app/help_frames.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/ui_page.hpp"
#include "omc/campaign/per_player.hpp"
#include "omc/core/frame_prof.hpp"

namespace omc::app {

namespace {

constexpr char kTipTemplate[] = "TipAlertPanel/TipAlertListBoxItemTemplate";
constexpr char kTipPageTemplate[] = "HelpPanel/HelpPanelListBoxItem";
constexpr char kHelpTemplate[] = "HelpMenuDialog/HelpMenuDialogGame";
constexpr double kTipW = 500.0, kTipH = 78.0, kTipRight = 35.0, kTipButton = 102.0, kTipButtonRight = 32.0, kTipIcon = 16.0;
constexpr float kPageIconX = 25.0f, kPageIconY = 30.0f, kPageIcon = 64.0f, kPageTextX = 113.0f, kPageTitleY = 24.0f, kPageTextY = 61.0f, kPageTextRight = 30.0f,
                kPageItem = 120.0f, kPageBelow = 30.0f, kPageGap = 10.0f;
constexpr double kTipUpMatch = 470.0, kTipUpRoom = 150.0, kBarH = 56.0, kConsoleH = 267.0;

bool room_bar_old() {
    static const bool old = std::getenv("OMC_ROOM_BAR_OLD") != nullptr;
    return old;
}

HudButtonId tip_button(std::size_t i) { return HudButtonId(std::size_t(HudButtonId::Tip0) + i); }

}

static void draw_button_face(const ui::PaintImage& sheet, int x0, int y0, int x1, int y1, std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h) {
    if (!sheet.ok() || x1 <= x0 || y1 <= y0) return;
    const std::uint32_t rows = std::max<std::uint32_t>(1, sheet.h / 3);
    const std::vector<std::uint8_t>& px = *sheet.rgba;
    for (int y = std::max(0, y0); y < std::min(y1, int(view_h)); ++y)
        for (int x = std::max(0, x0); x < std::min(x1, int(view_w)); ++x) {
            const float u = std::clamp((float(x - x0) + 0.5f) * float(sheet.w) / float(x1 - x0) - 0.5f, 0.0f, float(sheet.w - 1));
            const float v = std::clamp((float(y - y0) + 0.5f) * float(rows) / float(y1 - y0) - 0.5f, 0.0f, float(rows - 1));
            const std::uint32_t u0 = std::uint32_t(u), v0 = std::uint32_t(v), u1 = std::min(u0 + 1, sheet.w - 1), v1 = std::min(v0 + 1, rows - 1);
            const float fu = u - float(u0), fv = v - float(v0);
            float sum[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            const auto add = [&](std::uint32_t sx, std::uint32_t sy, float part) {
                for (int k = 0; k < 4; ++k) sum[k] += part * float(px[(std::size_t(sy) * sheet.w + sx) * 4 + std::size_t(k)]);
            };
            add(u0, v0, (1.0f - fu) * (1.0f - fv));
            add(u1, v0, fu * (1.0f - fv));
            add(u0, v1, (1.0f - fu) * fv);
            add(u1, v1, fu * fv);
            if (sum[3] > 0.5f) draw::blend(out, view_w, view_h, x, y, std::uint8_t(sum[0] + 0.5f), std::uint8_t(sum[1] + 0.5f), std::uint8_t(sum[2] + 0.5f), std::uint8_t(sum[3] + 0.5f));
        }
}

std::vector<char> help_frames_off(const std::vector<ui::SolvedFrame>& frames, bool tips) {
    static const bool old = std::getenv("OMC_HELP_PAGES_OLD") != nullptr;
    std::vector<char> off(frames.size(), 0);
    int hidden_from = -1;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const ui::SolvedFrame& f = frames[i];
        if (hidden_from >= 0 && f.depth > hidden_from) {
            off[i] = 1;
            continue;
        }
        hidden_from = -1;
        bool hide = f.name == "TipAlertMovingFrame";
        if (!old) {
            for (const char* page : {"ControlsPanel", "GameMechanicsPanel", "TipPanel", "TutorialPanel", "TechGlossaryPanel", "TechTreePanel"}) hide = hide || f.name == page;
            hide = hide || (tips && f.name == "WelcomePanel") || f.type == "ListBox";
        }
        if (!hide) continue;
        off[i] = 1;
        hidden_from = f.depth;
    }
    return off;
}

std::vector<const campaign::HelpTip*> MissionHooks::tip_alerts() const {
    std::vector<const campaign::HelpTip*> shown;
    for (const campaign::HelpTip& tip : tips)
        if (tip.alerted) shown.push_back(&tip);
    if (shown.size() > std::size_t(kHudTipButtons)) shown.erase(shown.begin(), shown.end() - kHudTipButtons);
    return shown;
}

void MissionHooks::take_tips(const campaign::ScreenState& screens, int player) {
    tips.clear();
    if (player < 0 || player >= campaign::kPlayers) return;
    const campaign::PlayerMask bit = campaign::player_bit(player);
    for (const campaign::HelpTip& tip : screens.tips) {
        if (!(tip.players & bit)) continue;
        tips.push_back(tip);
        tips.back().alerted &= bit;
    }
}

bool MeleeGame::room_view() const { return mission_view_.story_view && !room_bar_old(); }

float MeleeGame::menu_bar_top() const { return float(1200.0 - kBarH - (room_view() ? 0.0 : kConsoleH)); }

void MeleeGame::refresh_room_buttons(std::uint32_t view_w, std::uint32_t view_h) {
    const MissionPresentation& shown = mission_view_.presentation;
    if (shown.input_locked || shown.fade >= 1.0f) return;
    if (!shown.hides(UiFrame::MenuBar)) {
        const double sc = double(view_h) / double(ref_height());
        const double right = double(view_w) / sc, y0 = 1200.0 - kBarH + 9.0;
        const auto add = [&](HudButtonId id, double x0, double w, const char* tip, const char* hotkey) {
            HudButton b;
            b.id = id;
            b.rect = HudRect{int(x0 * sc + 0.5), int(y0 * sc + 0.5), int((x0 + w) * sc + 0.5), int((y0 + 36.0) * sc + 0.5)};
            b.tooltip_key = tip;
            b.hotkey = hotkey;
            hud_buttons_.add(b);
        };
        add(HudButtonId::MenuHelp, right - 232.0, 36.0, "UI/HelpButtonToolTip", "MenuHelp");
        add(HudButtonId::MenuChat, right - 182.0, 36.0, "", "");
        add(HudButtonId::MenuSocial, right - 131.0, 36.0, "UI/SocialButtonToolTip", "MenuSocial");
        add(HudButtonId::MenuMenu, right - 80.0, 70.0, "UI/GameMenuButtonTooltip", "MenuGame");
    }
    tip_buttons_refresh(view_w, view_h);
    if (pause_menu_open_) hud_buttons_.set_pointer(-1.0f, -1.0f);
}

void MeleeGame::tip_buttons_refresh(std::uint32_t view_w, std::uint32_t view_h) {
    if (mission_view_.presentation.hides(UiFrame::Tips)) return;
    const double sc = double(view_h) / double(ref_height());
    const double right = double(view_w) / sc + kTipRight - kTipButtonRight;
    const double bottom = 1200.0 - (mission_view_.story_view ? kTipUpRoom : kTipUpMatch);
    const std::size_t n = mission_view_.hooks.tip_alerts().size();
    for (std::size_t i = 0; i < n; ++i) {
        const double middle = bottom - kTipH * (double(i) + 0.5);
        HudButton b;
        b.id = tip_button(i);
        b.rect = HudRect{int((right - kTipButton) * sc + 0.5), int((middle - kTipButton * 0.5) * sc + 0.5), int(right * sc + 0.5),
                         int((middle + kTipButton * 0.5) * sc + 0.5)};
        b.hit = HudRect{b.rect.x0, int((middle - kTipH * 0.5) * sc + 0.5), b.rect.x1, int((middle + kTipH * 0.5) * sc + 0.5)};
        b.tooltip_key = "UI/TipAlertToolTip";
        hud_buttons_.add(b);
    }
}

bool MeleeGame::tip_on_button(const HudPress& p) {
    if (p.id < HudButtonId::Tip0 || p.id > HudButtonId::Tip5) return false;
    const std::vector<const campaign::HelpTip*> alerts = mission_view_.hooks.tip_alerts();
    const std::size_t i = std::size_t(p.id) - std::size_t(HudButtonId::Tip0);
    if (i >= alerts.size()) return false;
    const std::int64_t id = alerts[i]->id;
    if (p.left) {
        hud_ui_.menu.tip_shown = id;
        hud_ui_.menu.help_open = true;
        hud_ui_.menu.social_open = hud_ui_.menu.chat_panel_open = false;
    }
    mission_input({MissionInputKind::TipSeen, std::uint32_t(id)});
    return true;
}

void MeleeGame::tips_draw(HudPass& pass) {
    if (!ui_store_ || mission_view_.presentation.hides(UiFrame::Tips)) return;
    const std::vector<const campaign::HelpTip*> alerts = mission_view_.hooks.tip_alerts();
    if (alerts.empty()) return;
    if (!help_glue_) help_glue_ = std::make_unique<RetailGlue>(*ui_store_);
    if (!help_glue_->ready()) return;
    const RetailGlue::SkinScope skin(*help_glue_, ui::layout_race_suffix(human_race()));
    const HudPen& pen = pass.pen;
    const double sc = double(pen.view_h) / double(ref_height());
    for (std::size_t i = 0; i < alerts.size(); ++i) {
        const HudButton* b = hud_buttons_.find(tip_button(i));
        if (!b) continue;
        ui::FrameLook look{};
        look.hover = hud_buttons_.hovered() == b;
        const double middle = double(b->rect.y0 + b->rect.y1) * 0.5;
        const double x1 = double(b->rect.x1) + kTipButtonRight * sc;
        const ui::Rect box{float(x1 - kTipW * sc), float(middle - kTipH * 0.5 * sc), float(kTipW * sc), float(kTipH * sc)};
        help_glue_->paint_template_at(kTipTemplate, box, pen.out, pen.view_w, pen.view_h, {{"NameLabel", alerts[i]->alert}}, look,
                                      [](const ui::SolvedFrame& f) { return f.name == "FlashFrame" || f.name == "IconImage"; });
        draw_button_face(help_glue_->image(look.hover > 0.0f ? "@@UI/TechGlossaryButtonHover" : "@@UI/TechGlossaryButtonNormal"), b->rect.x0, b->rect.y0, b->rect.x1, b->rect.y1, pen.out,
                         pen.view_w, pen.view_h);
        const int in = int(kTipIcon * sc + 0.5);
        if (!alerts[i]->icon.empty())
            pen.icon(icons_.get(*ui_store_, alerts[i]->icon.c_str()), b->rect.x0 + in, b->rect.y0 + in, b->rect.x1 - in, b->rect.y1 - in);
    }
}

void MeleeGame::tip_page_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    const std::vector<campaign::HelpTip>& tips = mission_view_.hooks.tips;
    if (tips.empty()) return;
    const RetailGlue::Scene* s = help_glue_->scene(kHelpTemplate, view_w, view_h);
    const int panel = s ? help_glue_->find(*s, "PanelFrame") : -1;
    if (panel < 0) return;
    const ui::Rect area = help_glue_->px_rect(*s, panel);
    const float k = float(view_h) / ref_height();
    const std::int64_t first = hud_ui_.menu.tip_shown;
    std::vector<const campaign::HelpTip*> order;
    for (std::size_t i = tips.size(); i-- > 0;) order.push_back(&tips[i]);
    std::stable_partition(order.begin(), order.end(), [first](const campaign::HelpTip* t) { return t->id == first; });
    UiPageHost host;
    host.image = [this](const std::string& ref) { return help_glue_->image(ref); };
    host.font = [this](const std::string& name) -> const render::OverlayFont* {
        ui::FontStyle face;
        face.font = name;
        return help_glue_->font(face);
    };
    host.styles = help_glue_->styles();
    host.text_style = "StandardTemplate";
    UiPage page;
    const float left = area.x / k + kPageGap, right = (area.x + area.w) / k - kPageGap, bottom = (area.y + area.h) / k;
    const float text_w = right - left - kPageTextX - kPageTextRight;
    float y = area.y / k + kPageGap;
    for (const campaign::HelpTip* tip : order) {
        UiWords title, text;
        title.text = tip->title;
        title.style = std::string("HelpPanelListBoxItemTitle_") + ui::layout_race_suffix(human_race());
        text.text = tip->text;
        text.style = "HelpPanelListBoxItemDescription";
        const UiSize title_size = measure_words(host, title, k, text_w), text_size = measure_words(host, text, k, text_w);
        const float item = std::max(kPageItem, kPageTextY + text_size.h + kPageBelow);
        if (y + item > bottom) break;
        const ui::Rect box{left * k, y * k, (right - left) * k, item * k};
        help_glue_->paint_template_at(kTipPageTemplate, box, out, view_w, view_h, std::vector<std::pair<std::string, std::string>>{}, ui::FrameLook{},
                                      [](const ui::SolvedFrame& f) { return f.name != "BorderImage" && f.name != "TitleBackgroundImage" && f.name != "HelpPanelListBoxItem"; });
        if (!tip->icon.empty()) {
            campaign::DialogImage icon;
            icon.ref = tip->icon;
            page.image({left + kPageIconX, y + kPageIconY, kPageIcon, kPageIcon}, icon, 1.0f, {}, false);
        }
        page.words({left + kPageTextX, y + kPageTitleY, text_w, title_size.h}, std::move(title), 1.0f);
        page.words({left + kPageTextX, y + kPageTextY, text_w, text_size.h}, std::move(text), 1.0f);
        y += item + kPageGap;
    }
    page.paint(host, k, out, view_w, view_h);
}

void MeleeGame::room_overlay(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (!room_view() || !ui_store_ || cfg_.human_player < 0) return;
    refresh_hud_buttons(view_w, view_h);
    const MissionPresentation& shown = mission_view_.presentation;
    if (!shown.input_locked && shown.fade < 1.0f) {
        render::FrameProfLap lap;
        HudPass pass = hud_pass(view_w, view_h, out, lap);
        hud_.draw_menu_bar(ctx_, pass, 1200.0);
        tips_draw(pass);
    }
    hud_help_draw(view_w, view_h, out);
}

}
