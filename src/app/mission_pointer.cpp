#include "omc/app/melee_game.hpp"

#include "omc/app/control.hpp"
#include "omc/campaign/mission_script.hpp"

namespace omc::app {

void MeleeGame::set_story_camera(float x, float y, const std::vector<std::pair<std::string, float>>& values) {
    constexpr float kHalfTurn = 1.5707963f * 2.0f;
    render::CameraControl c = camera_.control;
    float height = 0.0f;
    for (const auto& [name, value] : values) {
        if (name == "Distance") c.distance = value;
        else if (name == "Pitch") c.pitch = value * render::kDegToRad;
        else if (name == "Yaw") c.yaw = -kHalfTurn * 0.5f + value * render::kDegToRad - kHalfTurn;
        else if (name == "FieldOfView") c.fovy = value * render::kDegToRad;
        else if (name == "HeightOffset") height = value;
        else if (name == "NearClip") c.znear = value;
        else if (name == "FarClip") c.zfar = value;
    }
    c.focus = {x, y, height};
    c.height_offset = 0.0f;
    c.min_distance = std::min(c.min_distance, c.distance);
    c.max_distance = std::max(c.max_distance, c.distance);
    mission_view_.story_camera = c;
    mission_view_.story_camera_set = true;
    camera_.control = c;
}

std::vector<MissionInput> mission_keys(MissionView& view, const render::InputState& in) {
    std::vector<MissionInput> out;
    if (!view.hooks.wants_key) return out;
    std::vector<std::string> keys = in.key_tokens;
    for (int d = 0; d < 10; ++d) {
        if (in.key_num[d] && !view.digit_was_down[d]) keys.push_back(std::string(1, char('0' + d)));
        view.digit_was_down[d] = in.key_num[d];
    }
    if (in.key_char >= 'a' && in.key_char <= 'z') keys.push_back(std::string(1, char(in.key_char - 'a' + 'A')));
    else if (in.key_char) keys.push_back(std::string(1, in.key_char));
    if (in.quit) keys.push_back("Escape");
    using Script = campaign::MissionScript;
    const int modifiers = (in.shift ? Script::kKeyShift : 0) | (in.key_ctrl ? Script::kKeyControl : 0) | (in.key_alt ? Script::kKeyAlt : 0);
    for (const std::string& key : keys)
        if (view.hooks.wants_key(key, modifiers)) out.push_back({MissionInputKind::Key, 0, modifiers, key});
    return out;
}

void MeleeGame::apply_story_camera() {
    if (mission_view_.story_view && mission_view_.story_camera_set) camera_.control = mission_view_.story_camera;
}

void MeleeGame::mission_pointer_frame(const render::InputState& in, float aspect) {
    const bool pressed = in.left_pressed && !mission_view_.pointer_was_down;
    mission_view_.pointer_was_down = in.left_pressed;
    if (!mission_view_.hooks.pointer || net_ || cfg_.human_player < 0 || !in.view_w || !in.view_h) return;
    std::uint32_t over = sim::kNoTarget;
    bool covered = presentation_.input_locked;
    if (!covered && !presentation_.console_hidden) {
        const ConsolePanel console = console_view();
        covered = hud_covers_point(in.view_w, in.view_h, &console, in.mouse_x, in.mouse_y) || hud_buttons_.at(in.mouse_x, in.mouse_y);
    }
    if (!covered) {
        const render::Camera* model_cam = story_model_camera();
        const render::Mat4 mvp = model_cam ? model_cam->view_proj(aspect) : camera_.control.view_proj(aspect);
        Control ctrl = make_control(mvp, in.view_w, in.view_h, cfg_.human_player);
        allow_story_picks(ctrl);
        over = click_select_at(ctrl, ScreenPoint{in.mouse_x, in.mouse_y});
        if (over < world_.units().size() && world_.units()[over].hidden) over = sim::kNoTarget;
    }
    mission_view_.hooks.pointer_cursor = over != sim::kNoTarget && mission_view_.hooks.unit_cursor ? mission_view_.hooks.unit_cursor(over) : std::string();
    mission_view_.hooks.pointer(over, pressed);
}

bool push_unit_instance(std::vector<render::SceneInstance>& scene, const render::SceneInstance& inst, bool hidden, const MeleeModels* story_models,
                        const formats::Model* fallback, const std::string& type) {
    static const bool stand_in_old = std::getenv("OMC_STORY_STANDIN_OLD") != nullptr;
    const bool stand_in = !stand_in_old && story_models && inst.model && inst.model == fallback && story_models->model_for(type) != inst.model;
    if (hidden || stand_in) return false;
    scene.push_back(inst);
    return true;
}

}
