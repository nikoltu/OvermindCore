#pragma once

#include "page_kit.hpp"

namespace omc::app::front_page {

void draw_shell_root(const Board& b, const std::vector<Ctl>& ctls);

void draw_play_hub(const Board& b, const std::vector<Ctl>& ctls);

struct ProfileInfo {
    std::string name;
    bool editing = false;
    int matches = 0, wins = 0, draws = 0;
    float caret = 0.0f;
};

void draw_profile(const Board& b, const std::vector<Ctl>& ctls, const ProfileInfo& info);

void draw_quit_dialog(const Board& b, const std::vector<Ctl>& ctls);

void draw_home(const Board& b, const std::vector<Ctl>& ctls);

struct CustomInfo {
    std::string selected;
    std::string size_line;
    std::string count_line;
    std::string error;
    const IconAtlas::Icon* preview = nullptr;
    bool preview_pending = false;
};

void draw_custom(const Board& b, const std::vector<Ctl>& ctls, const CustomInfo& info);

struct OptionsInfo {
    int selected_rail = 0;
    bool engine_page = false;
    int documents = 0;
    std::vector<std::string> row_values;
    std::vector<float> row_fracs;
};

void draw_options(const Board& b, const std::vector<Ctl>& ctls, const OptionsInfo& info);

void draw_pause(const Board& b, const std::vector<Ctl>& ctls);

struct LoadInfo {
    std::string map_name;
    std::string p0_race, p1_race;
    theme::Rgb p0_color, p1_color;
    bool have_colors = false;
    int done = 0, total = 0;
    std::string stage;
    float pulse = 0.0f;
    std::string difficulty, speed;
};

void draw_loading(const Board& b, const LoadInfo& info);

struct LobbyInfo {
    std::string selected;
    std::string count_line;
    std::string error;
    std::string host_name;
    const IconAtlas::Icon* preview = nullptr;
    bool preview_pending = false;
};

void draw_lobby(const Board& b, const std::vector<Ctl>& ctls, const LobbyInfo& info, int act_start,
                int act_back, int act_folder, int map_row0);

}
