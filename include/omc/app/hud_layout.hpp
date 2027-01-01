#pragma once

#include <cstdint>

#include <string>
#include <vector>

#include "omc/ui/ui_canvas.hpp"
#include "omc/ui/layout.hpp"

namespace omc::casc {
class Storage;
}

namespace omc::app {

struct HudMessageTiming {
    float duration_ms = 0;
    float fade_ms = 0;
    int max_messages = 0;
    bool ok() const { return duration_ms > 0.0f; }
};

struct HudAuthoredRects {
    bool ok = false;
    float canvas_w = 0;
    struct R {
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        bool ok() const { return x1 > x0 && y1 > y0; }
    };
    R minimap;
    R minimap_panel;
    R control_group;
    R alert;
    R error_display;
    R warning_display;
    R idle_button;
    HudMessageTiming error_timing;
    HudMessageTiming warning_timing;
    R chat_display;
    HudMessageTiming chat_timing;
    std::string style_chat_display;
    R chat_bar, chat_bar_bg, chat_recipient_image, chat_recipient_label, chat_edit, chat_help;
    std::string style_chat_bar, style_chat_recipient, style_chat_help;
    std::string style_unit_name, style_unit_type, style_unit_info;
    std::string style_group_count, style_group_index;
    R group_count_box;
    R vital_shield, vital_life, vital_energy;
    std::string style_vital;
    R army_button;
    R warp_button;
    R command;
    R command_tooltip;
    R info;
    R unit_pane;
    R wireframe;
    R progress_bar, progress_button;
    bool progress_ok = false;
    R portrait;
    R resource;
    R buttons[15];
    bool buttons_ok = false;
    R group_slots[24];
    bool group_slots_ok = false;
    R queue_slots[8];
    bool queue_slots_ok = false;
    R cargo_slots[8];
    bool cargo_slots_ok = false;
    R behavior_slots[6];
    bool behavior_slots_ok = false;
    R equipment;
    R page_buttons[6];
    bool page_buttons_ok = false;
    R resource_icon[2];
    R resource_label[2];
    R supply_icon;
    R supply_label;
    bool resource_icons_ok = false;
};

struct MeleeGameUiSolve {
    ui::Frame root;
    std::vector<ui::SolvedFrame> frames;
    float canvas_w = 0.0f;
    float canvas_h = 0.0f;
};
const MeleeGameUiSolve* melee_gameui_solve(casc::Storage& store, float aspect);

const HudAuthoredRects* hud_authored_rects(casc::Storage& store, float aspect);

struct HudPauseRects {
    using R = HudAuthoredRects::R;
    float canvas_w = 0.0f;
    R panel, resume, quit;
    R save, load;
    R settings;
    R achievements, messages, pause;
    R restart, quit_campaign, levels;
    bool ok = false;
};
enum class PauseQuitText { Surrender, AbortMission, QuitReplay, QuitCampaign, EndGame, EndGamePage };
struct EndPageItems {
    bool abort = true, restart = true, levels = false;
    int key() const { return (abort ? 0 : 1) + (restart ? 0 : 2) + (levels ? 4 : 0); }
};
struct PauseMenuState {
    bool paused = false;
    PauseQuitText quit = PauseQuitText::Surrender;
    EndPageItems items{};
    int level = 0;
};
inline constexpr char kLevelsControl[] = "DifficultyMenuControl";
bool pause_menu_old();
void pause_menu_edit(ui::Frame& root, const PauseMenuState& state);
float pause_menu_ref_height();
bool touch_back_opens_menu(int card_page);
struct PauseMenuView {
    float k = 1.0f, x = 0.0f, y = 0.0f;
};
PauseMenuView pause_menu_view(const HudAuthoredRects::R& panel, std::uint32_t view_w, std::uint32_t view_h, float finger_px);
float pause_menu_finger_px(std::uint32_t view_h);
const HudPauseRects* hud_pause_rects(casc::Storage& store, float aspect, bool replay = false, bool end_page = false, const EndPageItems& items = {});

bool hud_console_color(casc::Storage& store, int race, const std::string& name, int rgb[3]);

struct CommandTooltipBox {
    using R = HudAuthoredRects::R;
    struct Item {
        std::string name;
        R rect;
        std::string style;
        std::string texture;
    };
    bool ok = false;
    float w = 0.0f, h = 0.0f;
    std::vector<Item> items;
    const Item* find(const std::string& name) const;
};
struct CommandTooltipFrameSize {
    std::string name;
    float w = 0.0f, h = 0.0f;
};
std::string command_tooltip_style(casc::Storage& store, const std::string& frame);
CommandTooltipBox command_tooltip_box(casc::Storage& store, const std::vector<CommandTooltipFrameSize>& shown);

}
