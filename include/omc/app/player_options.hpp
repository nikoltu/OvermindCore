#pragma once

#include <string>
#include <vector>

namespace omc::app {

class ShellSettings;

inline constexpr float kGammaUsual = 0.55f, kCursorUsual = 0.3f, kDragUsual = 0.2f;

struct PlayerOptions {
    bool subtitles = true, alerts = true, tooltips = true, edge_scroll = true, wheel_zoom = true;
    bool errors = true, responses = true, reverb = true, music_continuous = false;
    bool team_life = false, color_blind = false, teen = false;
    bool worker_status = true, order_model = true, select_conjoined = false, select_foreign = true;
    bool smart_pan = false, drag_inverted = false;
    float alert_fade = 1.0f, gamma = kGammaUsual, cursor = kCursorUsual, drag_speed = kDragUsual;
    int channels = 0;
};

PlayerOptions& player_options();
bool player_options_old();
bool player_option_works(const std::string& check_box);
std::string player_pulldown_box(const std::string& pulldown);
bool player_option_impossible(const std::string& control);
bool player_option_on(const ShellSettings& settings, const std::string& check_box);
bool sound_bus_switched_off(const ShellSettings& settings, const std::string& bus);
void read_player_options(const ShellSettings& settings);

bool player_slider_works(const std::string& slider);
float player_slider_at(const ShellSettings& settings, const std::string& slider);
std::string player_slider_text(const std::string& slider, float at);
std::string player_slider_key(const std::string& slider);
std::string player_slider_value(const std::string& slider, float at);
std::vector<std::string> player_slider_keys();

float gamma_exponent(float at);
float cursor_scale(float at);
float drag_factor(const PlayerOptions& options);

}
