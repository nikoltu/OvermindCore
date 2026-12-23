#include "omc/app/melee_game.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <memory>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "omc/app/hud_layout.hpp"
#include "omc/app/shell_retail.hpp"
#include "omc/ui/layout.hpp"

namespace omc::app {

namespace {

constexpr char kPauseTemplate[] = "GameMenuDialog/GameMenuDialogTemplate";
constexpr char kPauseLabelStyle[] = "@@GameFrameMenuButton";
constexpr float kFirstRow = 86.0f, kRowHeight = 70.0f, kGapHeight = 60.0f, kBelowLastRow = 77.0f;
constexpr float kFullWidth = 430.0f, kHalfWidth = 230.0f;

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
    {"AchievementsButton", "AchievementsControl", "@UI/GameMenuAchievements_Control", MeleeGame::PauseRow::None, 0, 0, false},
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

struct RowList {
    const RowDef* first;
    const RowDef* last;
    const RowDef* begin() const { return first; }
    const RowDef* end() const { return last; }
    int lines() const { return (last - 1)->line + 1; }
    const RowDef* find(const std::string& frame) const {
        for (const RowDef& r : *this)
            if (frame == r.frame) return &r;
        return nullptr;
    }
};

RowList rows_of(PauseQuitText quit) {
    if (quit == PauseQuitText::QuitReplay) return {std::begin(kReplayRows), std::end(kReplayRows)};
    return {std::begin(kRows), std::end(kRows)};
}

std::string row_text(const RowDef& r, const PauseMenuState& state) {
    if (r.row == MeleeGame::PauseRow::Pause && state.paused) return "@UI/GameMenuResume_Control";
    if (r.row == MeleeGame::PauseRow::Quit && state.quit == PauseQuitText::AbortMission) return "@UI/GameMenuAbortMission_Control";
    return r.text;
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

bool pause_menu_old() {
    static const bool old = std::getenv("OMC_PAUSE_MENU_OLD") != nullptr;
    return old;
}

void pause_menu_edit(ui::Frame& root, const PauseMenuState& state) {
    const RowList rows = rows_of(state.quit);
    std::vector<ui::Frame>& top = root.children;
    top.erase(std::remove_if(top.begin(), top.end(),
                             [](const ui::Frame& f) { return f.name != "FullscreenBlackoutImage" && f.name != "MainPanel"; }),
              top.end());
    for (ui::Frame& panel : top) {
        if (panel.name != "MainPanel") continue;
        set_value(panel, "Visible", "true");
        set_value(panel, "Height", std::to_string(int(line_top(rows.lines(), true) + kBelowLastRow)));
        std::vector<ui::Frame>& parts = panel.children;
        parts.erase(std::remove_if(parts.begin(), parts.end(), [&rows](const ui::Frame& f) { return unused_part(f.name, rows); }), parts.end());
        for (ui::Frame& f : parts) {
            if (f.name == "ReturnButtonGapFrame") set_anchor(f, "Top", "Min", line_top(rows.lines() - 1, false));
            const RowDef* r = rows.find(f.name);
            if (!r) continue;
            set_anchor(f, "Top", "Min", line_top(r->line, r->after_gap));
            if (r->half != 0 || r->row == MeleeGame::PauseRow::Load) {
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

MeleeGame::PauseRow MeleeGame::pause_row_at(const render::InputState& in) {
    if (!in.view_w || !in.view_h) return PauseRow::None;
    const PauseRects all = pause_rects_all(in.view_w, in.view_h);
    if (in.left_pressed) {
        const float x = in.mouse_x, y = in.mouse_y;
        if (inside(all.resume, x, y)) return PauseRow::Resume;
        if (inside(all.quit, x, y)) return PauseRow::Quit;
        if (all.has_settings && inside(all.settings, x, y)) return PauseRow::Settings;
        if (all.has_save && inside(all.save, x, y)) return PauseRow::Save;
        if (all.has_load && inside(all.load, x, y)) return PauseRow::Load;
        if (all.has_pause && inside(all.pause, x, y)) return PauseRow::Pause;
        if (all.has_messages && inside(all.messages, x, y)) return PauseRow::Messages;
    }
    if (pause_menu_old() || in.key_tokens.empty() || !ui_store_ || !help_glue_ || !help_glue_->ready()) return PauseRow::None;
    PauseMenuState state;
    state.paused = hud_ui_.menu.paused_by_key;
    state.quit = replay_drive_ ? PauseQuitText::QuitReplay : mission_match_ ? PauseQuitText::AbortMission : PauseQuitText::Surrender;
    for (const RowDef& r : rows_of(state.quit)) {
        if (r.row == PauseRow::None || (r.row == PauseRow::Settings && !all.has_settings)) continue;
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
    PauseMenuState state;
    state.paused = hud_ui_.menu.paused_by_key;
    state.quit = replay_drive_ ? PauseQuitText::QuitReplay : mission_match_ ? PauseQuitText::AbortMission : PauseQuitText::Surrender;
    const std::string tag = "pause" + std::to_string(int(state.quit)) + (state.paused ? "r" : "p");
    const RetailGlue::Scene* s = rg.scene(kPauseTemplate, view_w, view_h, tag, [&state](ui::Frame& root) { pause_menu_edit(root, state); });
    if (!s) return false;
    const PauseRects all = pause_rects_all(view_w, view_h);
    const auto look_of = [&](const RowDef& r) {
        ui::FrameLook look;
        const PauseRect* box = nullptr;
        switch (r.row) {
            case PauseRow::Settings: if (all.has_settings) box = &all.settings; break;
            case PauseRow::Save: if (on_save_) box = &all.save; break;
            case PauseRow::Load: if (on_load_) box = &all.load; break;
            case PauseRow::Pause: box = &all.pause; break;
            case PauseRow::Messages: if (message_log_available()) box = &all.messages; break;
            case PauseRow::Quit: box = &all.quit; break;
            case PauseRow::Resume: box = &all.resume; break;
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
                                   for (const RowDef& r : rows_of(state.quit))
                                       if (owner == r.control) return look_of(r);
                                   return ui::FrameLook{};
                               },
                               [](const ui::SolvedFrame& f) { return f.type == "Label"; });
    if (drawn <= 0) return false;
    for (const RowDef& r : rows_of(state.quit)) {
        const int label = rg.find(*s, "ButtonLabel", r.control);
        if (label < 0) continue;
        const ui::Rect box = rg.px_rect(*s, label);
        const std::string ref = row_text(r, state);
        rg.draw_label(out, view_w, view_h, int(box.x), int(box.y), int(box.x + box.w), int(box.y + box.h), rg.text(ref), kPauseLabelStyle,
                      s->scale(), look_of(r), 1.0f, rg.hot_letter(ref));
    }
    return true;
}

}
