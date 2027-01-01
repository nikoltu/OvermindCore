#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "omc/app/match_stats.hpp"
#include "omc/app/melee.hpp"
#include "omc/app/menu_sound.hpp"
#include "omc/session/race.hpp"
#include "omc/app/score_pages.hpp"
#include "omc/app/shell_scale.hpp"
#include "omc/app/shell_screens.hpp"
#include "omc/app/shell_widgets.hpp"
#include "omc/app/ui_icons.hpp"
#include "omc/app/ui_page.hpp"
#include "omc/app/ui_theme.hpp"
#include "omc/render/font_ttf.hpp"

namespace omc::casc {
class Storage;
}
namespace omc::render {
struct MenuLayers;
}

namespace omc::app {

class MeleeGame;

namespace front_page {
struct Board;
}

struct ScoreRow {
    std::string id;
    std::string publish_name;
    std::int32_t value[2] = {0, 0};
};

struct ShellHost {
    void load_fonts(casc::Storage& store);
    shell::Faces faces() const;
    void dress(front_page::Board& b) const;

    void count_scenes(std::uint64_t renders);
    void forget_frame();
    void drop_pictures();
    void copy_around(std::vector<std::uint8_t>& dst, std::uint32_t view_w, std::uint32_t view_h, int x0, int y0, int x1, int y1) const;
    void keep_part(const std::vector<std::uint8_t>& out, std::uint32_t view_w, int x0, int y0, int x1, int y1);
    std::uint64_t check_misses(const std::vector<std::uint8_t>& out) const;

    bool wants_cursor(std::uint32_t view_w, std::uint32_t view_h) const;
    void paint_cursor(casc::Storage& store, const std::optional<data::CursorLook>& look, render::MenuLayers& layers, std::uint32_t view_w, std::uint32_t view_h,
                      std::vector<std::uint8_t>& out);

    void keep_score(const MeleeGame& game, int own, int rival);
    void keep_players(const MeleeGame& game, const std::vector<MeleeSlot>& slots, int ai_difficulty);
    void draw_score_table(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, LobbyRace p0, LobbyRace p1) const;

    shell::UiState ui;
    MenuSound menu_sound;
    shell::ShellPager ui_pager;
    shell::TouchRest ui_rest;
    std::vector<std::uint8_t> ui_canvas;
    IconAtlas cursor_icons;
    std::optional<data::CursorLook> arrow;
    float cursor_x = -1.0f, cursor_y = -1.0f;
    bool software_cursor = false, cursor_drawn = false;
    MatchResult::Outcome last_outcome = MatchResult::Outcome::Ongoing;
    bool result_kept = false;
    ScorePage score_page = ScorePage::Performance;
    std::map<std::string, UnitTally> last_units;
    StatLog last_statistics;
    std::vector<std::string> last_statistics_names;
    float result_ms = 0.0f;
    bool result_returned = false;
    std::vector<ScoreRow> last_score;
    std::vector<MatchPlayerCard> last_players;
    render::OverlayFont overlay_font;
    render::OverlayFont overlay_font_ext;
    std::map<std::string, theme::Rgb> style_rgb;
    render::OverlayFont overlay_font_bold;
    std::string face_path[theme::kFaceCount];
    bool overlay_font_tried = false;
    std::vector<std::uint8_t> ui_prev, ui_check;
    std::string ui_sig, ui_input_sig;
    double ui_input_ms = -1.0e9;
    long long ui_full_step = -1;
    std::uint64_t ui_scene_renders_seen = 0;
    int ui_no_scene_frames = 0;
    bool ui_scenes_live = false;
    bool ui_menu_left = false;
    bool ui_tmpl_left = false;
    std::string ui_act_sig;
    double ui_act_ms = -1.0e9;
};

}
