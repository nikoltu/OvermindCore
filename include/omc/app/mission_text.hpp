#pragma once

#include <map>
#include <set>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "omc/app/ui_frames.hpp"

namespace omc::app {

struct MissionObjective {
    std::string text;
    bool primary = true;
    int state = 0;
};

struct MissionCaption {
    std::string speaker;
    std::string text;
    std::string unit;
    std::string model;
    std::string animation;
    std::int64_t start_tick = 0;
    bool talking = false;
    std::string light{};
    std::string camera{};
    bool placed = false;
    bool loops = true, holds = false, base_holds = false;
    std::string base{};
    std::int64_t base_tick = 0;
    bool has_portrait() const { return !unit.empty() || !model.empty(); }
};

struct MissionMark {
    float x = 0.0f, y = 0.0f;
    float scale = 1.0f;
    std::uint8_t r = 0, g = 0, b = 0;
    bool ground = true;
    std::string tooltip;
};

struct MissionPortraitImage {
    std::uint32_t w = 0, h = 0;
    std::vector<std::uint8_t> rgba;
    bool loading = false;
    bool ok() const { return w && h && rgba.size() == std::size_t(w) * h * 4; }
};

using MissionPortraitSource = std::function<MissionPortraitImage(const MissionCaption& speaker, int w, int h)>;

struct MissionBoardRgb {
    std::uint8_t r = 255, g = 255, b = 255;
};

struct MissionBoardCell {
    std::string text;
    std::string icon_left, icon_right;
    int column = 1;
    int align = 0;
    int font_size = 0;
    MissionBoardRgb color;
    bool bar = false;
    float bar_fraction = 0.0f;
    MissionBoardRgb bar_color;
    bool wide = false;
};

enum class MissionBoardRowKind : std::uint8_t { Timer, Title, Header, Group, Row };

struct MissionBoardRow {
    MissionBoardRowKind kind = MissionBoardRowKind::Row;
    std::vector<MissionBoardCell> cells;
};

struct MissionBoard {
    std::vector<MissionBoardRow> rows;
    std::map<int, int> column_widths;
};

struct MissionText {
    std::vector<std::string> objectives;
    std::string speaker;
    std::string caption;
    std::vector<MissionObjective> objective_rows;
    std::vector<MissionCaption> captions;
    std::vector<MissionMark> marks;
    std::vector<MissionBoard> boards;
};

struct MissionPresentation {
    bool input_locked = false;
    bool camera_locked = false;
    bool console_hidden = false;
    float letterbox = 0.0f;
    float fade = 0.0f;
    unsigned char fade_r = 0, fade_g = 0, fade_b = 0;
    std::string overlay;
    float overlay_shown = 0.0f;
    bool world_hidden = false;
    bool resources_hidden = false;
    bool supply_hidden = false;
    std::uint32_t frames_hidden = 0;
    std::map<std::uint32_t, float> duration_bars;
    std::set<std::uint32_t> forced_bars;
    bool menu_bar_named = false;
    bool hud_drawn() const;
    bool room_bar_shown() const { return (!input_locked || menu_bar_named) && fade < 1.0f; }
    bool hides(UiFrame f) const { return (frames_hidden & ui_frame_bit(f)) != 0; }
    bool covers() const { return fade > 0.0f || world_hidden || overlay_shown > 0.0f; }
    bool scene_on(bool room) const { return input_locked || (console_hidden && !room); }
    bool active() const { return input_locked || console_hidden || letterbox > 0.0f || covers(); }
};

}
