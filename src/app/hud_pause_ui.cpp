#include "omc/app/melee_game.hpp"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <memory>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/hud_layout.hpp"
#include "omc/app/pause_levels.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_scale.hpp"
#include "omc/app/touch_reach.hpp"
#include "omc/ui/ui_canvas.hpp"
#include "omc/platform/touch_input.hpp"
#include "omc/ui/layout.hpp"

namespace omc::app {

namespace {

constexpr char kPauseTemplate[] = "GameMenuDialog/GameMenuDialogTemplate";
constexpr char kPauseLabelStyle[] = "@@GameFrameMenuButton";
constexpr float kFirstRow = 86.0f, kRowHeight = 70.0f, kGapHeight = 60.0f, kBelowLastRow = 77.0f;
constexpr float kFullWidth = 430.0f, kHalfWidth = 230.0f;
constexpr float kTouchFill = 0.97f;
constexpr char kLevelsButton[] = "DifficultyMenuButton";

struct RowDef {
    const char* frame;
    const char* control;
    const char* text;
    MeleeGame::PauseRow row;
    int line;
    int half;
    bool after_gap;
};

constexpr RowDef kRows[] = {
    {"AchievementsButton", "AchievementsControl", "@UI/GameMenuAchievements_Control", MeleeGame::PauseRow::Achievements, 0, 0, false},
    {"MessageLogButton", "MessageLogControl", "@UI/GameMenuMessageLog_Control", MeleeGame::PauseRow::Messages, 1, 0, false},
    {"OptionsButton", "OptionsControl", "@UI/GameMenuOptions_Control", MeleeGame::PauseRow::Settings, 2, 0, false},
    {"SaveButton", "SaveControl", "@UI/GameMenuSave_Control", MeleeGame::PauseRow::Save, 3, -1, false},
    {"LoadButton", "LoadControl", "@UI/GameMenuLoad_Control", MeleeGame::PauseRow::Load, 3, 1, false},
    {"PauseButton", "PauseControl", "@UI/GameMenuPause_Control", MeleeGame::PauseRow::Pause, 4, 0, false},
    {"QuitButton", "QuitControl", "@UI/GameMenuSurrender_Control", MeleeGame::PauseRow::Quit, 5, 0, false},
    {"ReturnButton", "ReturnControl", "@UI/GameMenuReturn_Control", MeleeGame::PauseRow::Resume, 6, 0, true},
};
constexpr RowDef kReplayRows[] = {
    kRows[0],
    kRows[1],
    kRows[2],
    {"LoadButton", "LoadControl", "@UI/GameMenuLoad_Control", MeleeGame::PauseRow::Load, 3, 0, false},
    {"QuitButton", "QuitControl", "@UI/GameMenuQuitReplay_Control", MeleeGame::PauseRow::Quit, 4, 0, false},
    {"ReturnButton", "ReturnControl", "@UI/GameMenuReturn_Control", MeleeGame::PauseRow::Resume, 5, 0, true},
};

constexpr RowDef kEndRows[] = {
    {"QuitButton", "QuitControl", "@UI/GameMenuAbortMission_Control", MeleeGame::PauseRow::Quit, 0, 0, false},
    {"RestartMenuButton", "RestartMenuControl", "@UI/GameMenuRestart_Control", MeleeGame::PauseRow::Restart, 1, 0, false},
    {"PauseButton", "QuitCampaignControl", "@UI/GameMenuQuitCampaign_Control", MeleeGame::PauseRow::QuitCampaign, 2, 0, false},
    {"ReturnButton", "ReturnControl", "@UI/OptionsDialogCancel_Control", MeleeGame::PauseRow::Cancel, 3, 0, true},
};

struct RowList {
    std::vector<RowDef> rows;
    auto begin() const { return rows.begin(); }
    auto end() const { return rows.end(); }
    int lines() const { return rows.back().line + 1; }
    const RowDef* find(const std::string& frame) const {
        for (const RowDef& r : *this)
            if (frame == r.frame) return &r;
        return nullptr;
    }
};

RowList rows_of(PauseQuitText quit, const EndPageItems& items) {
    if (quit == PauseQuitText::QuitReplay) return {{std::begin(kReplayRows), std::end(kReplayRows)}};
    if (quit != PauseQuitText::EndGamePage) return {{std::begin(kRows), std::end(kRows)}};
    RowList out;
    int line = 0;
    for (RowDef r : kEndRows) {
        if ((r.row == MeleeGame::PauseRow::Quit && !items.abort) || (r.row == MeleeGame::PauseRow::Restart && !items.restart)) continue;
        const bool levels = r.row == MeleeGame::PauseRow::Restart && items.levels;
        r.line = line++;
        r.half = levels ? -1 : r.half;
        out.rows.push_back(r);
        if (levels) out.rows.push_back({kLevelsButton, kLevelsControl, "", MeleeGame::PauseRow::Levels, r.line, 1, false});
    }
    return out;
}

PauseQuitText quit_text(bool replay, bool room, bool mission) {
    if (replay) return PauseQuitText::QuitReplay;
    if (room) return PauseQuitText::QuitCampaign;
    return mission ? PauseQuitText::AbortMission : PauseQuitText::Surrender;
}

std::string row_text(const RowDef& r, const PauseMenuState& state) {
    if (r.row == MeleeGame::PauseRow::Levels) return level_name(state.level);
    if (r.row == MeleeGame::PauseRow::Pause && state.paused) return "@UI/GameMenuResume_Control";
    if (r.row == MeleeGame::PauseRow::Quit && state.quit == PauseQuitText::AbortMission) return "@UI/GameMenuAbortMission_Control";
    if (r.row == MeleeGame::PauseRow::Quit && state.quit == PauseQuitText::QuitCampaign) return "@UI/GameMenuQuitCampaign_Control";
    if (r.row == MeleeGame::PauseRow::Quit && state.quit == PauseQuitText::EndGame) return "@UI/GameMenuEndGame_Control";
    return r.text;
}

std::string row_word(RetailGlue& rg, const RowDef& r, const PauseMenuState& state) {
    const std::string word = rg.text(row_text(r, state));
    if (!word.empty()) return word;
    if (r.row == MeleeGame::PauseRow::Cancel) return "Cancel";
    return r.row == MeleeGame::PauseRow::Quit && state.quit == PauseQuitText::EndGame ? "End Game" : word;
}

void set_value(ui::Frame& f, const std::string& name, const std::string& value) {
    f.props.erase(std::remove_if(f.props.begin(), f.props.end(), [&](const core::XmlNode& p) { return p.name == name; }), f.props.end());
    f.props.push_back(core::XmlNode{name, {{"val", value}}, {}, {}});
}

void set_anchor(ui::Frame& f, const std::string& side, const std::string& pos, float offset) {
    f.props.erase(std::remove_if(f.props.begin(), f.props.end(),
                                 [&](const core::XmlNode& p) { return p.name == "Anchor" && p.attr_or("side", "") == side; }),
                  f.props.end());
    f.props.push_back(core::XmlNode{"Anchor", {{"side", side}, {"relative", "$parent"}, {"pos", pos}, {"offset", std::to_string(int(offset))}}, {}, {}});
}

void drop_anchor(ui::Frame& f, const std::string& side) {
    f.props.erase(std::remove_if(f.props.begin(), f.props.end(),
                                 [&](const core::XmlNode& p) { return p.name == "Anchor" && p.attr_or("side", "") == side; }),
                  f.props.end());
}

bool has_side(const ui::Frame& f, const std::string& side) {
    return std::any_of(f.props.begin(), f.props.end(), [&](const core::XmlNode& p) { return p.name == "Anchor" && p.attr_or("side", "") == side; });
}

void hold_height(ui::Frame& panel, float height) {
    static const bool old = std::getenv("OMC_PAUSE_MENU_HEIGHT_OLD") != nullptr;
    const bool filled = std::any_of(panel.props.begin(), panel.props.end(), [](const core::XmlNode& p) {
        const std::string rel = p.attr_or("relative", "");
        return p.name == "Anchor" && p.attr_or("side", "").empty() && !rel.empty() && rel != "$parent" && rel != "$this";
    });
    if (old || filled || !has_side(panel, "Top") || !has_side(panel, "Bottom")) return;
    drop_anchor(panel, "Bottom");
    set_anchor(panel, "Top", "Mid", -0.5f * height);
}

bool ends_with(const std::string& s, const std::string& tail) {
    return s.size() >= tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
}

bool unused_part(const std::string& name, const RowList& rows) {
    if (name == "ReturnButtonGapFrame" || rows.find(name)) return false;
    return ends_with(name, "Button") || ends_with(name, "GapFrame") || name.rfind("GenericButton", 0) == 0 || name == "TitleFrame" ||
           name == "RatingsPanel";
}

float line_top(int line, bool after_gap) { return kFirstRow + kRowHeight * float(line) + (after_gap ? kGapHeight : 0.0f); }

bool inside(const MeleeGame::PauseRect& r, float x, float y) {
    return x >= float(r.x0) && x < float(r.x1) && y >= float(r.y0) && y < float(r.y1);
}

}

bool touch_back_opens_menu(int card_page) {
    static const bool old = std::getenv("OMC_TOUCH_BACK_OLD") != nullptr;
    return !old && card_page == 0 && omc::platform::touch_mode_on() && omc::platform::touch_source_present();
}

float pause_menu_ref_height() {
    static const bool old = std::getenv("OMC_PAUSE_MENU_REF_OLD") != nullptr;
    return old || pause_menu_old() ? ref_height() : RetailGlue::kRefH;
}

float pause_menu_finger_px(std::uint32_t view_h) {
    static const bool old = std::getenv("OMC_PAUSE_MENU_TOUCH_OLD") != nullptr;
    const float dp = omc::platform::screen_height_dp();
    return old || pause_menu_old() || !omc::platform::touch_mode_on() || !omc::platform::touch_source_present() || dp <= 0.0f ? 0.0f : 48.0f * float(view_h) / dp;
}

omc::platform::ScreenCover menu_cover() {
    static const bool old = std::getenv("OMC_MENU_COVER_OLD") != nullptr;
    return old ? omc::platform::ScreenCover{} : omc::platform::screen_cover();
}

PauseMenuView pause_menu_view(const HudAuthoredRects::R& panel, std::uint32_t view_w, std::uint32_t view_h, float finger_px) {
    PauseMenuView v;
    const float own = float(view_h) / pause_menu_ref_height();
    v.k = own * RetailGlue::tall(view_w, view_h) / float(view_h);
    v.x = float(view_w) * 0.5f * (1.0f - v.k / own);
    v.y = float(view_h) * 0.5f * (1.0f - v.k / own);
    const float w = panel.x1 - panel.x0, h = panel.y1 - panel.y0;
    const omc::platform::ScreenCover cover = menu_cover();
    const bool covered = cover.left + cover.top + cover.right + cover.bottom > 0.0f;
    if ((finger_px <= 0.0f && !covered) || w <= 0.0f || h <= 0.0f) return v;
    const float free_w = float(view_w) * (1.0f - cover.left - cover.right), free_h = float(view_h) * (1.0f - cover.top - cover.bottom);
    const float fits = std::min(free_h * kTouchFill / h, free_w * kTouchFill / w);
    const float want = std::min(fits, std::max(v.k, finger_px / kRowHeight));
    if (!covered && want <= v.k) return v;
    v.k = want;
    v.x = float(view_w) * cover.left + free_w * 0.5f - 0.5f * (panel.x0 + panel.x1) * want;
    v.y = float(view_h) * cover.top + free_h * 0.5f - 0.5f * (panel.y0 + panel.y1) * want;
    return v;
}

bool pause_menu_old() {
    static const bool old = std::getenv("OMC_PAUSE_MENU_OLD") != nullptr;
    return old;
}

void pause_menu_edit(ui::Frame& root, const PauseMenuState& state) {
    const RowList rows = rows_of(state.quit, state.items);
    std::vector<ui::Frame>& top = root.children;
    top.erase(std::remove_if(top.begin(), top.end(),
                             [](const ui::Frame& f) { return f.name != "FullscreenBlackoutImage" && f.name != "MainPanel"; }),
              top.end());
    static const bool scrim_old = std::getenv("OMC_PAUSE_SCRIM_OLD") != nullptr;
    for (ui::Frame& shade : top)
        if (shade.name == "FullscreenBlackoutImage" && !scrim_old) set_value(shade, "Alpha", "178");
    for (ui::Frame& panel : top) {
        if (panel.name != "MainPanel") continue;
        set_value(panel, "Visible", "true");
        const float height = line_top(rows.lines(), true) + kBelowLastRow;
        set_value(panel, "Height", std::to_string(int(height)));
        hold_height(panel, height);
        std::vector<ui::Frame>& parts = panel.children;
        parts.erase(std::remove_if(parts.begin(), parts.end(), [&rows](const ui::Frame& f) { return unused_part(f.name, rows); }), parts.end());
        if (const auto from = std::find_if(parts.begin(), parts.end(), [](const ui::Frame& f) { return f.name == "RestartMenuButton"; }); from != parts.end() && rows.find(kLevelsButton)) {
            ui::Frame levels = *from;
            levels.name = kLevelsButton;
            parts.insert(from + 1, std::move(levels));
        }
        for (ui::Frame& f : parts) {
            if (f.name == "ReturnButtonGapFrame") set_anchor(f, "Top", "Min", line_top(rows.lines() - 1, false));
            const RowDef* r = rows.find(f.name);
            if (!r) continue;
            set_anchor(f, "Top", "Min", line_top(r->line, r->after_gap));
            if (r->row == MeleeGame::PauseRow::Restart || r->row == MeleeGame::PauseRow::Levels) set_value(f, "Visible", "true");
            if (r->half != 0 || r->row == MeleeGame::PauseRow::Load || r->row == MeleeGame::PauseRow::Restart) {
                drop_anchor(f, "Right");
                set_anchor(f, "Left", "Mid", r->half > 0 ? kFullWidth * 0.5f - kHalfWidth : -kFullWidth * 0.5f);
                set_value(f, "Width", std::to_string(int(r->half ? kHalfWidth : kFullWidth)));
            }
            for (ui::Frame& c : f.children) {
                if (c.name != "Button") continue;
                c.name = r->control;
                set_value(c, "Text", row_text(*r, state));
            }
        }
    }
}

bool MeleeGame::end_game_menu() const {
    return end_game_.choose && mission_view_.is_mission && !replay_drive_ && !mission_view_.story_view && !pause_menu_old() && ui_store_ && help_glue_ && help_glue_->ready();
}

PauseMenuState MeleeGame::pause_state() const {
    PauseMenuState state;
    state.paused = hud_ui_.menu.paused_by_key;
    state.quit = pause_quit_text();
    state.items = end_items();
    state.level = end_game_.level;
    return state;
}

EndPageItems MeleeGame::end_items() const {
    EndPageItems items;
    if (!end_game_.open) return items;
    const campaign::MenuItems& asked = mission_view_.hooks.menu_items;
    items.abort = asked.shown(campaign::MenuItems::kAbort, true);
    items.restart = asked.shown(campaign::MenuItems::kRestart, true);
    items.levels = items.restart && asked.shown(campaign::MenuItems::kLevels, false);
    return items;
}

PauseQuitText MeleeGame::pause_quit_text() const {
    if (end_game_menu()) return end_game_.open ? PauseQuitText::EndGamePage : PauseQuitText::EndGame;
    return quit_text(replay_drive_, mission_view_.story_view, mission_view_.is_mission);
}

static MeleeGame::PauseRow pause_row_near(const MeleeGame::PauseRects& all, bool end_page, float x, float y, float reach) {
    using Row = MeleeGame::PauseRow;
    static const bool old = std::getenv("OMC_TOUCH_LEAST_OLD") != nullptr;
    struct Hot {
        ui::Rect rect;
        Row row;
    };
    std::vector<Hot> hots;
    const auto add = [&hots](bool has, const MeleeGame::PauseRect& r, Row row) {
        if (has && r.x1 > r.x0) hots.push_back({{float(r.x0), float(r.y0), float(r.x1 - r.x0), float(r.y1 - r.y0)}, row});
    };
    add(true, all.resume, end_page ? Row::Cancel : Row::Resume);
    add(all.has_end_rows, all.restart, Row::Restart);
    add(all.has_end_rows, all.quit_campaign, Row::QuitCampaign);
    add(true, all.quit, Row::Quit);
    add(all.has_settings, all.settings, Row::Settings);
    add(all.has_save, all.save, Row::Save);
    add(all.has_load, all.load, Row::Load);
    add(all.has_pause, all.pause, Row::Pause);
    add(all.has_achievements, all.achievements, Row::Achievements);
    add(all.has_messages, all.messages, Row::Messages);
    const Hot* near = old ? nullptr : touch_nearest(hots, x, y, reach, [](const Hot&) { return true; });
    return near ? near->row : Row::None;
}

MeleeGame::PauseRow MeleeGame::pause_row_at(const render::InputState& in) {
    if (!in.view_w || !in.view_h) return PauseRow::None;
    end_game_.turned = end_game_.turned && (in.left_down || in.left_pressed);
    if (end_game_.turned) return PauseRow::None;
    const PauseRects all = pause_rects_all(in.view_w, in.view_h);
    if (in.left_pressed) {
        const float x = in.mouse_x, y = in.mouse_y;
        if (end_game_.open && end_game_.listing) {
            const int level = level_at(level_list(all.levels, in.view_h), x, y);
            if (level > 0) end_game_.level = level;
            end_game_.listing = false;
            return PauseRow::None;
        }
        if (end_game_.open && inside(all.levels, x, y)) return PauseRow::Levels;
        if (inside(all.resume, x, y)) return end_game_.open ? PauseRow::Cancel : PauseRow::Resume;
        if (all.has_end_rows && inside(all.restart, x, y)) return PauseRow::Restart;
        if (all.has_end_rows && inside(all.quit_campaign, x, y)) return PauseRow::QuitCampaign;
        if (inside(all.quit, x, y)) return PauseRow::Quit;
        if (all.has_settings && inside(all.settings, x, y)) return PauseRow::Settings;
        if (all.has_save && inside(all.save, x, y)) return PauseRow::Save;
        if (all.has_load && inside(all.load, x, y)) return PauseRow::Load;
        if (all.has_pause && inside(all.pause, x, y)) return PauseRow::Pause;
        if (all.has_achievements && inside(all.achievements, x, y)) return PauseRow::Achievements;
        if (all.has_messages && inside(all.messages, x, y)) return PauseRow::Messages;
        if (const PauseRow near = pause_row_near(all, end_game_.open, x, y, touch_reach(in.view_h)); near != PauseRow::None) return near;
    }
    if (pause_menu_old() || in.key_tokens.empty() || !ui_store_ || !help_glue_ || !help_glue_->ready()) return PauseRow::None;
    const PauseMenuState state = pause_state();
    for (const RowDef& r : rows_of(state.quit, state.items)) {
        if (r.row == PauseRow::None || r.row == PauseRow::Levels || (r.row == PauseRow::Settings && !all.has_settings) || (r.row == PauseRow::Achievements && !all.has_achievements)) continue;
        const std::string ref = row_text(r, state);
        const int hot = help_glue_->hot_letter(ref);
        const std::string word = help_glue_->text(ref);
        if (hot < 0 || std::size_t(hot) >= word.size()) continue;
        const int key = std::toupper(static_cast<unsigned char>(word[std::size_t(hot)]));
        for (const std::string& t : in.key_tokens)
            if (t.size() == 1 && std::toupper(static_cast<unsigned char>(t[0])) == key) return r.row;
    }
    return PauseRow::None;
}

bool MeleeGame::pause_dialog_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if (pause_menu_old() || !ui_store_ || !view_w || !view_h) return false;
    if (!help_glue_) help_glue_ = std::make_unique<RetailGlue>(*ui_store_);
    if (!help_glue_->ready()) return false;
    RetailGlue& rg = *help_glue_;
    const RetailGlue::SkinScope skin(rg, ui::layout_race_suffix(human_race()));
    const PauseMenuState state = pause_state();
    const std::string tag = "pause" + std::to_string(int(state.quit)) + (state.paused ? "r" : "p") + (state.items.key() ? std::to_string(state.items.key()) : std::string());
    const RetailGlue::Scene* s = rg.scene(kPauseTemplate, view_w, view_h, tag, [&state](ui::Frame& root) { pause_menu_edit(root, state); });
    if (!s) return false;
    RetailGlue::Scene moved;
    if (const HudPauseRects* pr = hud_pause_rects(*ui_store_, float(view_w) / float(view_h), replay_drive_, end_game_.open, state.items)) {
        const PauseMenuView v = pause_menu_view(pr->panel, view_w, view_h, pause_menu_finger_px(view_h));
        const float in_x = (float(view_w) * RetailGlue::kRefH / float(view_h) - s->canvas_w) * 0.5f, in_y = (RetailGlue::kRefH - s->canvas_h) * 0.5f;
        if (std::fabs(v.k - s->scale()) > 0.0001f * v.k || std::fabs(v.x + in_x * v.k) > 0.5f || std::fabs(v.y + in_y * v.k) > 0.5f) {
            moved = *s;
            moved.canvas_h = float(view_h) / v.k;
            moved.canvas_w = float(view_w) / v.k;
            for (ui::SolvedFrame& f : moved.frames) {
                f.rect.x += v.x / v.k + in_x;
                f.rect.y += v.y / v.k + in_y;
                if (f.name == "FullscreenBlackoutImage" && f.depth <= 1) f.rect = {0.0f, 0.0f, moved.canvas_w, moved.canvas_h};
            }
            s = &moved;
        }
    }
    const PauseRects all = pause_rects_all(view_w, view_h);
    const RowList rows = rows_of(state.quit, state.items);
    const auto look_of = [&](const RowDef& r) {
        ui::FrameLook look;
        const PauseRect* box = nullptr;
        switch (r.row) {
            case PauseRow::Settings: if (all.has_settings) box = &all.settings; break;
            case PauseRow::Achievements: if (all.has_achievements) box = &all.achievements; break;
            case PauseRow::Save: if (on_save_) box = &all.save; break;
            case PauseRow::Load: if (on_load_) box = &all.load; break;
            case PauseRow::Pause: box = &all.pause; break;
            case PauseRow::Messages: if (message_log_available()) box = &all.messages; break;
            case PauseRow::Quit: box = &all.quit; break;
            case PauseRow::Resume:
            case PauseRow::Cancel: box = &all.resume; break;
            case PauseRow::Restart: if (all.has_end_rows) box = &all.restart; break;
            case PauseRow::QuitCampaign: if (all.has_end_rows) box = &all.quit_campaign; break;
            case PauseRow::Levels: box = &all.levels; break;
            case PauseRow::None: break;
        }
        look.disabled = box == nullptr;
        if (box && inside(*box, mouse_x_, mouse_y_)) {
            look.hover = 1.0f;
            look.pressed = pause_held_;
        }
        return look;
    };
    const int drawn = rg.paint(*s, out, view_w, view_h,
                               [&](const std::string& owner) {
                                   for (const RowDef& r : rows)
                                       if (owner == r.control) return look_of(r);
                                   return ui::FrameLook{};
                               },
                               [](const ui::SolvedFrame& f) { return f.type == "Label"; });
    if (drawn <= 0) return false;
    for (const RowDef& r : rows) {
        const int label = rg.find(*s, "ButtonLabel", r.control);
        if (label < 0) continue;
        const ui::Rect box = rg.px_rect(*s, label);
        const std::string ref = row_text(r, state);
        rg.draw_label(out, view_w, view_h, int(box.x), int(box.y), int(box.x + box.w), int(box.y + box.h), row_word(rg, r, state), kPauseLabelStyle,
                      s->scale(), look_of(r), 1.0f, rg.hot_letter(ref));
    }
    if (state.items.levels && end_game_.listing)
        draw_level_list(rg, out, view_w, view_h, level_list(all.levels, view_h), s->scale(), state.level, mouse_x_, mouse_y_);
    return true;
}

}
