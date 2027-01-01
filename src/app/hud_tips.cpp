#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <memory>

#include "omc/app/player_options.hpp"
#include "omc/app/help_frames.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/ui_page.hpp"
#include "omc/campaign/per_player.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/platform/display_control.hpp"
#include "omc/platform/touch_input.hpp"

namespace omc::app {

namespace {

constexpr char kTipTemplate[] = "TipAlertPanel/TipAlertListBoxItemTemplate";
constexpr char kTipPageTemplate[] = "HelpPanel/HelpPanelListBoxItem";
constexpr char kHelpTemplate[] = "HelpMenuDialog/HelpMenuDialogGame";
constexpr double kTipW = 500.0, kTipH = 78.0, kTipRight = 35.0, kTipButton = 102.0, kTipButtonRight = 32.0, kTipIcon = 16.0;
constexpr float kPageDark = 0.5f, kPageIconX = 25.0f, kPageIconY = 30.0f, kPageIcon = 64.0f, kPageTextX = 113.0f, kPageTitleY = 24.0f, kPageTextY = 61.0f, kPageTextRight = 30.0f,
                kPageItem = 120.0f, kPageBelow = 30.0f, kPageGap = 10.0f, kPageTab = 48.0f, kPageFilm = 0.5f;
constexpr std::int64_t kPageFlashMs = 1200;
constexpr double kTipUpMatch = 470.0, kTipUpRoom = 150.0, kBarH = 56.0, kConsoleH = 267.0;

bool room_bar_old() {
    static const bool old = std::getenv("OMC_ROOM_BAR_OLD") != nullptr;
    return old;
}

double room_cover(std::uint32_t view_w) { return touch_cover_old() ? 0.0 : double(omc::platform::screen_cover().right) * double(view_w); }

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
    tutorials.clear();
    help_darkens.clear();
    races_off.clear();
    in_mission = tree_button = glossary_button = true;
    if (player < 0 || player >= campaign::kPlayers) return;
    const campaign::PlayerMask bit = campaign::player_bit(player);
    const auto off = [bit](const campaign::HelpButton& b) { return (b.named & bit) && !(b.on & bit); };
    tree_button = !off(screens.help.tree);
    glossary_button = !off(screens.help.glossary);
    for (const auto& [race, shown] : screens.help.races)
        if (off(shown)) races_off.push_back(race);
    for (const auto& [id, viewed] : screens.help.darkens) help_darkens[id] = (viewed & bit) != 0;
    for (const campaign::HelpTip& tip : screens.tips) {
        if (!(tip.players & bit)) continue;
        tips.push_back(tip);
        tips.back().alerted &= bit;
    }
    for (const campaign::HelpTutorial& t : screens.tutorials) {
        if (!(t.players & bit)) continue;
        tutorials.push_back(t);
        tutorials.back().flashing &= bit;
    }
}

void MissionHooks::ask_help(const campaign::ScreenState& screens, int player, std::int64_t now) {
    if (player < 0 || player >= campaign::kPlayers || screens.help_asked_at < 0 || screens.help_asked_at == help_seen_at) return;
    help_seen_at = screens.help_asked_at;
    if (!(screens.help_asked & campaign::player_bit(player)) || now - help_seen_at > sim::World::kTicksPerSecond) return;
    help_wanted = screens.tips_made;
    help_page = screens.help_page;
}

void MissionHooks::forget_old_help(std::int64_t now) {
    if (now - help_seen_at > sim::World::kTicksPerSecond) help_wanted = -1;
}

int HelpTutorials::shown_page(const MissionHooks& hooks) const {
    return hooks.tutorials.empty() ? 0 : hooks.tips.empty() ? 1 : page;
}

std::int64_t HelpTutorials::take(const render::InputState& in, const MissionHooks& hooks, bool& turned) {
    if (hooks.tutorials.empty()) return 0;
    const auto on = [&in](const ui::Rect& r) { return r.w > 0.0f && in.mouse_x >= r.x && in.mouse_x < r.x + r.w && in.mouse_y >= r.y && in.mouse_y < r.y + r.h; };
    if (in.left_pressed)
        for (int k = 0; k < 2; ++k)
            if (on(tabs[k]) && k != shown_page(hooks)) {
                page = k;
                turned = true;
                rows.clear();
            }
    if (shown_page(hooks) != 1) return 0;
    if (in.left_pressed)
        for (const auto& [id, r] : rows)
            if (on(r)) chosen = id;
    const auto of = [&](std::int64_t id) { return std::find_if(hooks.tutorials.begin(), hooks.tutorials.end(), [id](const campaign::HelpTutorial& t) { return t.id == id; }); };
    auto now = of(chosen);
    if (now == hooks.tutorials.end()) now = std::prev(hooks.tutorials.end());
    chosen = now->id;
    const auto darkens = hooks.help_darkens.find(chosen);
    if ((!now->flashing && (darkens == hooks.help_darkens.end() || darkens->second)) || seen == chosen) return 0;
    return seen = chosen;
}

void HudMenuUi::show_help(std::int64_t tip, int page) {
    tutorials.page = page == 1 ? 1 : 0;
    tutorials.chosen = 0;
    tech.leave();
    tip_shown = tip;
    tip_first = 0;
    help_open = true;
    social_open = chat_panel_open = false;
}

bool MeleeGame::room_view() const { return mission_view_.story_view && !room_bar_old(); }

float MeleeGame::menu_bar_top() const { return float(1200.0 - kBarH - (room_view() ? 0.0 : kConsoleH)); }

void MeleeGame::refresh_room_buttons(std::uint32_t view_w, std::uint32_t view_h) {
    const MissionPresentation& shown = mission_view_.presentation;
    if (!shown.room_bar_shown()) return;
    if (!shown.hides(UiFrame::MenuBar)) {
        const double sc = double(view_h) / double(ref_height());
        const double right = double(view_w) / sc - room_cover(view_w) / sc, y0 = 1200.0 - kBarH + 9.0;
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
    if (!shown.input_locked) tip_buttons_refresh(view_w, view_h);
    if (pause_menu_open_) hud_buttons_.set_pointer(-1.0f, -1.0f);
}

void MeleeGame::tip_buttons_refresh(std::uint32_t view_w, std::uint32_t view_h) {
    if (mission_view_.presentation.hides(UiFrame::Tips)) return;
    const double sc = double(view_h) / double(ref_height());
    const double right = double(view_w) / sc + kTipRight - kTipButtonRight - (mission_view_.story_view ? room_cover(view_w) / sc : hud_.edge_right());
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
        hud_ui_.menu.show_help(id);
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

namespace {

struct HelpItem {
    std::int64_t id = 0;
    const std::string &title, &text, &icon;
    bool flashing = false, chosen = false;
};

float finger_units(std::uint32_t view_h, float k) { return touch_live() ? float(omc::platform::finger_px(float(view_h))) / k : 0.0f; }

}

void MeleeGame::tip_page_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    const MissionHooks& hooks = mission_view_.hooks;
    HudMenuUi& menu = hud_ui_.menu;
    HelpTutorials& lessons = menu.tutorials;
    lessons.rows.clear();
    lessons.tabs[0] = lessons.tabs[1] = lessons.film_box = {};
    if (hooks.tips.empty() && hooks.tutorials.empty()) return;
    const RetailGlue::Scene* s = help_glue_->scene(kHelpTemplate, view_w, view_h);
    const int panel = s ? help_glue_->find(*s, "PanelFrame") : -1;
    if (panel < 0) return;
    ui::Rect area = help_glue_->px_rect(*s, panel);
    area.h = menu.tech.above(area);
    const float k = float(view_h) / ref_height();
    const int shown = lessons.shown_page(hooks);
    std::vector<HelpItem> order;
    if (shown == 1) {
        for (const campaign::HelpTutorial& t : hooks.tutorials) order.push_back({t.id, t.title, t.text, t.icon, t.flashing != 0, t.id == lessons.chosen});
    } else {
        for (std::size_t i = hooks.tips.size(); i-- > 0;) order.push_back({hooks.tips[i].id, hooks.tips[i].title, hooks.tips[i].text, hooks.tips[i].icon});
    }
    std::vector<const HelpItem*> list;
    for (const HelpItem& item : order) list.push_back(&item);
    if (shown == 0) std::stable_partition(list.begin(), list.end(), [&menu](const HelpItem* t) { return t->id == menu.tip_shown; });
    UiPageHost host;
    ui::PaintImage film;
    host.image = [this, &film](const std::string& ref) { return ref == kFilmRef ? film : help_glue_->image(ref); };
    host.font = [this](const std::string& name) -> const render::OverlayFont* {
        ui::FontStyle face;
        face.font = name;
        return help_glue_->font(face);
    };
    host.styles = help_glue_->styles();
    host.text_style = "StandardTemplate";
    const std::string title_style = std::string("HelpPanelListBoxItemTitle_") + ui::layout_race_suffix(human_race());
    UiPage page;
    const float left = area.x / k + kPageGap, right = (area.x + area.w) / k - kPageGap, bottom = (area.y + area.h) / k;
    const float text_w = right - left - kPageTextX - kPageTextRight;
    float y = area.y / k + kPageGap;
    if (!hooks.tutorials.empty()) {
        const float high = std::max(kPageTab, finger_units(view_h, k));
        const int from = hooks.tips.empty() ? 1 : 0;
        const float wide = (right - left - float(1 - from) * kPageGap) / float(2 - from);
        for (int i = from; i < 2; ++i) {
            const ui::Rect tab{left + float(i - from) * (wide + kPageGap), y, wide, high};
            lessons.tabs[i] = {tab.x * k, tab.y * k, tab.w * k, tab.h * k};
            page.fill(tab, 60, 90, 130, i == shown ? 0.75f : 0.3f);
            UiWords name;
            name.text = i ? "Tutorials" : "Tips";
            name.style = title_style;
            name.across = "Center";
            name.down = "Middle";
            page.words(tab, std::move(name), 1.0f);
        }
        y += high + kPageGap;
    }
    if (shown == 1 && ui_store_) {
        std::string path;
        for (const campaign::HelpTutorial& t : hooks.tutorials)
            if (t.id == lessons.chosen) path = t.film;
        film = WindowFilm::play(lessons.film, *ui_store_, [this](const video::FilmSound::Use& use) { if (audio()) audio()->with_mixer(use); }, std::int32_t(lessons.chosen), path,
                                double(omc::platform::display_clock_ms()));
        if (!path.empty() && !WindowFilm::old()) {
            const ui::Rect room{left, y, right - left, (bottom - y) * kPageFilm};
            const ui::Rect at = film.ok() ? WindowFilm::fitted(room, float(film.w), float(film.h)) : room;
            lessons.film_box = {at.x * k, at.y * k, at.w * k, at.h * k};
            page.fill(room, 0, 0, 0, 1.0f);
            if (film.ok()) {
                campaign::DialogImage picture;
                picture.ref = kFilmRef;
                page.image(at, picture, 1.0f, {}, false);
            }
            y += room.h + kPageGap;
        }
    } else {
        lessons.film.reset();
    }
    int& skip = menu.tip_first;
    skip = std::clamp(skip, 0, int(list.size()) - 1);
    menu.tip_more = false;
    menu.tip_pitch_px = (kPageItem + kPageGap) * k;
    list.erase(list.begin(), list.begin() + skip);
    const float beat = float(omc::platform::display_clock_ms() % kPageFlashMs) / float(kPageFlashMs);
    for (const HelpItem* item_at : list) {
        const auto darkens = hooks.help_darkens.find(item_at->id);
        const float light = darkens != hooks.help_darkens.end() && darkens->second && !item_at->chosen ? kPageDark : 1.0f;
        UiWords title, text;
        title.text = item_at->title;
        title.style = title_style;
        text.text = item_at->text;
        text.style = "HelpPanelListBoxItemDescription";
        const UiSize title_size = measure_words(host, title, k, text_w), text_size = measure_words(host, text, k, text_w);
        const float item = std::max(kPageItem, kPageTextY + text_size.h + kPageBelow);
        if (y + item > bottom) {
            menu.tip_more = true;
            break;
        }
        const ui::Rect box{left * k, y * k, (right - left) * k, item * k};
        help_glue_->paint_template_at(kTipPageTemplate, box, out, view_w, view_h, std::vector<std::pair<std::string, std::string>>{}, ui::FrameLook{},
                                      [](const ui::SolvedFrame& f) { return f.name != "BorderImage" && f.name != "TitleBackgroundImage" && f.name != "HelpPanelListBoxItem"; });
        if (shown == 1) lessons.rows.emplace_back(item_at->id, box);
        if (item_at->flashing) page.fill({left, y, right - left, item}, 255, 220, 120, 0.15f + 0.3f * std::fabs(1.0f - 2.0f * beat));
        else if (item_at->chosen) page.fill({left, y, right - left, item}, 60, 90, 130, 0.3f);
        if (!item_at->icon.empty()) {
            campaign::DialogImage icon;
            icon.ref = item_at->icon;
            page.image({left + kPageIconX, y + kPageIconY, kPageIcon, kPageIcon}, icon, light, {}, false);
        }
        page.words({left + kPageTextX, y + kPageTitleY, text_w, title_size.h}, std::move(title), light);
        page.words({left + kPageTextX, y + kPageTextY, text_w, text_size.h}, std::move(text), light);
        y += item + kPageGap;
    }
    page.paint(host, k, out, view_w, view_h);
}

void MeleeGame::room_overlay(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, bool over_dialogs) {
    MissionHooks& hooks = mission_view_.hooks;
    if (!over_dialogs) hooks.bar_on_top = false;
    if (!room_view() || !ui_store_ || cfg_.human_player < 0) return;
    const MissionPresentation& shown = mission_view_.presentation;
    if (!over_dialogs) {
        static const bool old = std::getenv("OMC_BAR_UNDER_DIALOGS_OLD") != nullptr;
        refresh_hud_buttons(view_w, view_h);
        hooks.bar_on_top = !old && hooks.dialogs_open && shown.input_locked && shown.room_bar_shown() && !shown.hides(UiFrame::MenuBar);
        if (hooks.bar_on_top || hooks.window_covers) return;
    }
    if (shown.room_bar_shown()) {
        render::FrameProfLap lap;
        HudPass pass = hud_pass(view_w, view_h, out, lap);
        hud_.draw_menu_bar(ctx_, pass, 1200.0, room_cover(view_w) * double(ref_height()) / double(view_h));
        if (!shown.input_locked) tips_draw(pass);
        const HudMenuUi& menu = hud_ui_.menu;
        const bool window = pause_menu_open_ || menu.help_open || menu.social_open || menu.chat_panel_open || menu.message_log_open;
        if (!room_bar_tips_old() && !window && player_options().tooltips) hud_.draw_tooltip(ctx_, pass, std::nullopt);
    }
    hud_help_draw(view_w, view_h, out);
}

}
