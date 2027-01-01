#include "omc/app/player_options.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <iterator>

#include "omc/app/shell_ui.hpp"
#include "omc/app/player_variables.hpp"
#include "omc/audio/mixer.hpp"
#include "omc/audio/voice_limit.hpp"
#include "omc/render/window_control.hpp"

namespace omc::app {

namespace {

constexpr char kSoundBox[] = "SoundCheckBox", kGlobalBox[] = "GlobalCheckBox", kMovementBox[] = "SoundMovementCheckBox";

struct Box {
    const char* name;
    bool PlayerOptions::*field;
    const char* bus;
    bool usual;
};

constexpr Box kBoxes[] = {{"SubtitlesCheckBox", &PlayerOptions::subtitles, "", true},
                          {"ShowAlertsCheckBox", &PlayerOptions::alerts, "", true},
                          {"GameTooltipsCheckBox", &PlayerOptions::tooltips, "", true},
                          {"MouseScrollEnabledCheckBox", &PlayerOptions::edge_scroll, "", true},
                          {"MouseWheelZoomCheckBox", &PlayerOptions::wheel_zoom, "", true},
                          {"MusicCheckBox", nullptr, "sound.music", true},
                          {"SoundAmbienceCheckBox", nullptr, "sound.ambient", true},
                          {"SoundEffectsCheckBox", nullptr, "sound.effects", true},
                          {"SoundUICheckBox", nullptr, "sound.ui", true},
                          {"SoundVoicesCheckBox", nullptr, "sound.voice", true},
                          {kSoundBox, nullptr, "", true},
                          {kGlobalBox, nullptr, "", true},
                          {kMovementBox, nullptr, "", true},
                          {"SoundErrorsCheckBox", &PlayerOptions::errors, "", true},
                          {"SoundResponsesCheckBox", &PlayerOptions::responses, "", true},
                          {"ReverbCheckBox", &PlayerOptions::reverb, "", true},
                          {"MusicContinuousCheckBox", &PlayerOptions::music_continuous, "", false},
                          {"TeamColoredLifeStatusCheckBox", &PlayerOptions::team_life, "", false},
                          {"ColorBlindModeCheckBox", &PlayerOptions::color_blind, "", false},
                          {"TeenCheckBox", &PlayerOptions::teen, "", false},
                          {"ShowWorkerStatusCheckBox", &PlayerOptions::worker_status, "", true},
                          {"ShowCurrentOrderModelCheckBox", &PlayerOptions::order_model, "", true},
                          {"SelectAllConjoinedCheckBox", &PlayerOptions::select_conjoined, "", false},
                          {"SelectUncontrollableCheckBox", &PlayerOptions::select_foreign, "", true},
                          {"CameraSmartPanCheckBox", &PlayerOptions::smart_pan, "", false},
                          {"DragScrollInvertedCheckBox", &PlayerOptions::drag_inverted, "", false}};

struct Slide {
    const char* name;
    float PlayerOptions::*field;
    float usual;
    float low, high;
    const char* unit;
};

constexpr Slide kSlides[] = {{"SoundChannelsSlider", nullptr, float(audio::VoiceLimit::kMost), 8.0f, 128.0f, ""},
                             {"SoundAlertFadeSlider", &PlayerOptions::alert_fade, 100.0f, 0.0f, 100.0f, "%"},
                             {"GammaSlider", &PlayerOptions::gamma, kGammaUsual * 100.0f, 0.0f, 100.0f, nullptr},
                             {"CursorSizeSlider", &PlayerOptions::cursor, kCursorUsual * 100.0f, 0.0f, 100.0f, nullptr},
                             {"DragScrollSpeedSlider", &PlayerOptions::drag_speed, kDragUsual * 100.0f, 0.0f, 100.0f, "%"}};

const Box* box_of(const std::string& name) {
    const auto it = std::find_if(std::begin(kBoxes), std::end(kBoxes), [&](const Box& b) { return name == b.name; });
    return it == std::end(kBoxes) ? nullptr : &*it;
}

const Slide* slide_of(const std::string& name) {
    const auto it = std::find_if(std::begin(kSlides), std::end(kSlides), [&](const Slide& s) { return name == s.name; });
    return it == std::end(kSlides) ? nullptr : &*it;
}

std::string key_of(const std::string& control, const char* kind) { return "options." + control.substr(0, control.size() - std::string(kind).size()); }

bool first_value(const std::string& check_box, bool usual) {
    std::string key = PlayerVariables::lower_case(check_box.substr(0, check_box.size() - 8));
    if (key == "selectuncontrollable") key = "selectuncontrolable";
    return PlayerVariables::get_bool(key, usual);
}

float chosen(const ShellSettings& settings, const Slide& s) {
    const std::string v = player_options_old() ? std::string() : settings.get(key_of(s.name, "Slider"));
    if (v.empty() && s.name == std::string("SoundChannelsSlider")) return std::clamp(float(PlayerVariables::get_int("soundchannels", int(s.usual))), s.low, s.high);
    return v.empty() ? s.usual : std::clamp(float(std::atof(v.c_str())), s.low, s.high);
}

int whole(const Slide& s, float at) { return int(std::lround(s.low + (s.high - s.low) * std::clamp(at, 0.0f, 1.0f))); }

}

PlayerOptions& player_options() {
    static PlayerOptions options;
    return options;
}

bool player_options_old() {
    static const bool old = std::getenv("OMC_PLAYER_OPTIONS_OLD") != nullptr;
    return old;
}

bool player_option_works(const std::string& check_box) { return !player_options_old() && box_of(check_box) && !player_option_impossible(check_box); }

std::string player_pulldown_box(const std::string& pulldown) {
    return !player_options_old() && pulldown == "SoundMovementPulldown" ? kMovementBox : std::string();
}

bool player_option_impossible([[maybe_unused]] const std::string& control) {
    if (player_options_old()) return false;
#ifdef __ANDROID__
    for (const char* name : {kGlobalBox, "DragScrollInvertedCheckBox", "DragScrollSpeedSlider", "CursorSizeSlider"})
        if (control == name) return true;
#endif
    if (control == "GammaSlider") return !render::window_control().gamma_works.load();
    return control == "ShowUnitPointsCheckBox";
}

bool player_option_on(const ShellSettings& settings, const std::string& check_box) {
    const Box* box = box_of(check_box);
    if (!player_option_works(check_box)) return !box || box->usual;
    const std::string v = settings.get(key_of(check_box, "CheckBox"));
    if (v.empty()) return first_value(check_box, box->usual);
    return v == "1" || v == "true" || v == "on";
}

bool sound_bus_switched_off(const ShellSettings& settings, const std::string& bus) {
    if (bus == "Movement") return !player_option_on(settings, kMovementBox);
    for (const Box& b : kBoxes)
        if (*b.bus && bus == b.bus) return !player_option_on(settings, b.name);
    return false;
}

void read_player_options(const ShellSettings& settings) {
    PlayerOptions& now = player_options();
    for (const Box& b : kBoxes)
        if (b.field) now.*b.field = player_option_on(settings, b.name);
    for (const Slide& s : kSlides)
        if (s.field) now.*s.field = chosen(settings, s) / 100.0f;
    const float channels = chosen(settings, kSlides[0]);
    now.channels = channels == kSlides[0].usual ? 0 : int(channels);
    audio::HouseSound& house = audio::house_sound();
    house.on.store(player_option_on(settings, kSoundBox));
    house.behind.store(player_option_on(settings, kGlobalBox));
}

bool player_slider_works(const std::string& slider) { return !player_options_old() && slide_of(slider) && !player_option_impossible(slider); }

float player_slider_at(const ShellSettings& settings, const std::string& slider) {
    const Slide* s = slide_of(slider);
    return s ? (chosen(settings, *s) - s->low) / (s->high - s->low) : 0.0f;
}

std::string player_slider_value(const std::string& slider, float at) {
    const Slide* s = slide_of(slider);
    return s ? std::to_string(whole(*s, at)) : std::string();
}

std::string player_slider_text(const std::string& slider, float at) {
    const Slide* s = slide_of(slider);
    return s && s->unit ? std::to_string(whole(*s, at)) + s->unit : std::string();
}

std::string player_slider_key(const std::string& slider) { return key_of(slider, "Slider"); }

std::vector<std::string> player_slider_keys() {
    std::vector<std::string> out;
    for (const Slide& s : kSlides) out.push_back(player_slider_key(s.name));
    return out;
}

float gamma_exponent(float at) { return at == kGammaUsual ? 1.0f : std::pow(2.0f, (kGammaUsual - at) * 2.0f); }

float cursor_scale(float at) { return at < kCursorUsual ? 0.5f + 0.5f * at / kCursorUsual : 1.0f + (at - kCursorUsual) / (1.0f - kCursorUsual); }

float drag_factor(const PlayerOptions& options) { return std::max(0.05f, options.drag_speed / kDragUsual) * (options.drag_inverted ? -1.0f : 1.0f); }

}
