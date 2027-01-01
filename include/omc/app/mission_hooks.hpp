#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "omc/app/touch_reach.hpp"
#include "omc/app/drawn_body.hpp"
#include "omc/app/hud_render.hpp"
#include "omc/campaign/camera_steps.hpp"
#include "omc/campaign/menu_items.hpp"
#include "omc/campaign/room_state.hpp"
#include "omc/campaign/screen_state.hpp"
#include "omc/data/environment.hpp"
#include "omc/render/mat4.hpp"
#include "omc/session/replay.hpp"

namespace omc::formats {
struct Model;
}

namespace omc::render {
struct SceneInstance;
}

namespace omc::app {

class MeleeModels;
struct MissionPresentation;

struct ScriptFollow {
    std::int64_t seq = 0;
    float dx = 0.0f, dy = 0.0f;
    bool move(const campaign::GroupFollow* asked, const sim::World& world, const std::vector<render::Vec3>& before, float part, float& x, float& y);
};

struct ModelHold {
    bool on = false, cut = false, ticked = false;
    std::chrono::steady_clock::time_point since;
    std::optional<std::chrono::steady_clock::time_point> room_since;
    bool room_late() const;
    bool waits(bool menu) const { return on && !menu; }
    std::function<void()> go_on;
    std::function<bool()> films;
    std::set<std::string> kinds;
    static bool old(), films_old(), menu_old(), units_old(), sounds_old(), limit_old(), canvas_old(), canvas_any_old();
    static constexpr std::chrono::seconds kMost{6};
};

struct CursorRest {
    double seconds = -1.0;
    float x = 0.0f, y = 0.0f;
    double since_ms = 0.0;
    bool hidden = false;
    void follow(float at_x, float at_y, bool pressed, double now_ms);
};

struct MissionHooks {
    ModelHold hold;
    std::optional<campaign::GroupFollow> group_follow;
    ScriptFollow script_follow;
    std::function<bool(const MissionInput&)> input;
    std::function<bool()> time_held;
    std::function<void()> hand;
    std::function<std::string()> hand_state;
    std::string hand_kept;
    std::function<void(std::uint32_t, bool)> pointer;
    std::function<bool()> skippable, talk_by_line;
    std::function<void(double tick, MissionPresentation& shown)> ramps;
    std::optional<HudRect> subtitle_box;
    bool subtitle_hidden = false;
    std::string terrain_ambience;
    std::int64_t effects_cleared = 0;
    bool dialogs_open = false, bar_on_top = false, window_covers = false;
    std::map<std::string, data::EnvLight> portrait_lights;
    std::vector<HudRect> dialog_boxes;
    std::function<std::string(std::uint32_t)> unit_cursor;
    std::function<void(std::uint32_t, const std::string& actor, const std::string& message)> tell_noise;
    std::function<void(std::uint32_t, const std::string&)> book_ability;
    std::function<bool(std::uint32_t)> cursorable;
    std::function<bool(std::uint32_t)> labelled;
    RoomTouch touch;
    std::function<bool(std::uint32_t)> hears_click;
    std::string pointer_cursor;
    std::vector<LabelBox> labels;
    std::function<bool(const std::string&, int)> wants_key;
    std::function<bool(std::uint32_t button, bool down)> wants_mouse;
    std::function<bool(double x, double y)> wants_look;
    std::function<double(const std::string& path)> film_seconds;
    std::function<bool(const std::string&)> wants_button;
    std::function<bool(const std::string&, const std::string&, int)> button_lit;
    campaign::RoomState room;
    std::map<std::uint32_t, campaign::RingFlash> ring_flashes;
    std::set<std::uint32_t> speaking;
    double room_tick = 0.0;
    std::vector<campaign::HelpTip> tips;
    std::vector<campaign::HelpTutorial> tutorials;
    std::map<std::int64_t, bool> help_darkens;
    bool in_mission = false, tree_button = true, glossary_button = true;
    std::vector<std::string> races_off;
    std::function<std::vector<std::uint8_t>(const std::string& unit, int w, int h, float ms, float turn)> unit_model;
    int help_page = 0;
    std::int64_t tips_made = 0;
    std::vector<const campaign::HelpTip*> tip_alerts() const;
    void take_tips(const campaign::ScreenState& screens, int player);
    std::int64_t help_seen_at = -1, help_wanted = -1;
    void ask_help(const campaign::ScreenState& screens, int player, std::int64_t now);
    void forget_old_help(std::int64_t now);
    const campaign::CameraSteps* camera_steps = nullptr;
    double room_part = 0.0;
    campaign::MenuItems menu_items;
    bool cursor_hidden = false;
    CursorRest cursor_rest;
    bool rings_hidden = false;
    void scene_rings(bool scene);
    bool smooth_height = true;
    bool fov_upright = true;
    double room_now() const { return room_tick + room_part; }
    bool ring_shown(std::uint32_t unit, bool selected, double tick) const {
        const auto it = ring_flashes.find(unit);
        return it == ring_flashes.end() ? selected && !rings_hidden : it->second.lit(tick);
    }
};

bool push_unit_instance(std::vector<render::SceneInstance>& scene, const render::SceneInstance& inst, bool hidden, const MeleeModels* story_models,
                        const formats::Model* fallback, const std::string& type);

}
