#include "omc/app/melee_game.hpp"

#include <algorithm>

#include "omc/app/control.hpp"
#include "omc/app/drawn_body.hpp"
#include "omc/app/room_view.hpp"
#include "omc/campaign/mission_script.hpp"

namespace omc::app {

void MeleeGame::set_story_camera(float x, float y, const std::vector<std::pair<std::string, float>>& values) {
    constexpr float kHalfTurn = 1.5707963f * 2.0f;
    render::CameraControl c = camera_.control;
    float height = 0.0f;
    if (!values.empty() && !campaign::native_switch("OMC_CAMERA_LEVEL_OLD")) c.pitch = 0.0f;
    if (!values.empty() && !campaign::native_switch("OMC_STORY_CAMERA_YAW_OLD")) c.yaw = -kHalfTurn * 1.5f;
    if (!values.empty()) c.roll = c.shadow_clip = 0.0f;
    if (!values.empty() && campaign::native_switch("OMC_STORY_CAMERA_BARE")) {
        const render::CameraControl bare;
        c.distance = bare.distance;
        c.fovy = mission_view_.story_fov = bare.fovy;
        c.znear = bare.znear;
        c.zfar = bare.zfar;
    }
    for (const auto& [name, value] : values) {
        if (name == "Distance") c.distance = value;
        else if (name == "Pitch") c.pitch = value * render::kDegToRad;
        else if (name == "Yaw") c.yaw = -kHalfTurn * 0.5f + value * render::kDegToRad - kHalfTurn;
        else if (name == "FieldOfView") c.fovy = mission_view_.story_fov = value * render::kDegToRad;
        else if (name == "HeightOffset") height = value;
        else if (name == "Roll" && !campaign::native_switch("OMC_CAMERA_ROLL_OLD")) c.roll = (campaign::native_switch("OMC_CAMERA_ROLL_FLIP") ? -value : value) * render::kDegToRad;
        else if (name == "ShadowClip" && !campaign::native_switch("OMC_CAMERA_SHADOW_CLIP_OLD")) c.shadow_clip = value;
        else if (name == "NearClip") c.znear = value;
        else if (name == "FarClip") c.zfar = value;
    }
    aim_story_dof(c, values);
    const bool smoothed = campaign::native_switch("OMC_STORY_CAMERA_SMOOTH") && mission_view_.hooks.smooth_height;
    c.focus = {x, y, height + story_camera_ground(values, smoothed ? air_z_at(x, y) : ground_z_at(x, y))};
    c.height_offset = 0.0f;
    c.min_distance = std::min(c.min_distance, c.distance);
    c.max_distance = std::max(c.max_distance, c.distance);
    mission_view_.story_camera = c;
    mission_view_.story_camera_set = true;
    camera_.control = c;
}

static bool line_can_go(const MissionView& view) {
    const bool apart = view.story_view || view.presentation.input_locked || !campaign::native_switch("OMC_TALK_LINE_PLAY_OLD");
    return apart && view.hooks.talk_by_line && view.hooks.talk_by_line();
}

static MissionInput next_line() { return {MissionInputKind::TransmissionSkip, 0, int(campaign::TalkSkip::Line)}; }

std::vector<MissionInput> mission_mouse(MissionView& view, const render::InputState& in, bool typing) {
    using Button = campaign::MouseButton;
    std::vector<MissionInput> out;
    if (!typing && std::find(in.key_tokens.begin(), in.key_tokens.end(), "Space") != in.key_tokens.end() && line_can_go(view)) out.push_back(next_line());
    const std::pair<Button, bool> held[] = {{Button::Left, in.left_down || in.left_pressed}, {Button::Right, in.right_down || in.right_pressed}, {Button::Middle, in.middle_down && !touch_live()},
                                               {Button::SideBack, in.side_down[0]}, {Button::SideForward, in.side_down[1]}};
    static const bool no_middle = campaign::native_switch("OMC_MIDDLE_BUTTON_OLD"), no_side = campaign::native_switch("OMC_SIDE_BUTTONS_OLD");
    for (std::size_t k = 0; k < std::size(held); ++k) {
        if ((no_middle && k == 2) || (no_side && k > 2)) continue;
        const auto [button, down] = held[k];
        if (down == view.mouse_was_down[k]) continue;
        view.mouse_was_down[k] = down;
        if (view.hooks.wants_mouse && view.hooks.wants_mouse(std::uint32_t(button), down)) out.push_back({MissionInputKind::MouseButton, std::uint32_t(button), down ? 1 : 0});
    }
    return out;
}

std::vector<MissionInput> mission_keys(MissionView& view, const render::InputState& in) {
    std::vector<MissionInput> out;
    if (!view.hooks.wants_key) return out;
    static const bool moves_old = campaign::native_switch("OMC_SCRIPT_KEY_UP_OLD");
    const std::vector<omc::platform::KeyMove> none, &moves = moves_old ? none : in.key_moves;
    std::vector<std::string> keys = in.key_tokens;
    for (int d = 0; d < 10; ++d) {
        if (in.key_num[d] && !view.digit_was_down[d]) keys.push_back(std::string(1, char('0' + d)));
        view.digit_was_down[d] = in.key_num[d];
    }
    if (in.key_char >= 'a' && in.key_char <= 'z') keys.push_back(std::string(1, char(in.key_char - 'a' + 'A')));
    else if (in.key_char) keys.push_back(std::string(1, in.key_char));
    const bool spent = view.escape_spent && !campaign::native_switch("OMC_SKIP_ESCAPE_KEY_OLD");
    if (in.quit && !(spent && campaign::native_switch("OMC_SPENT_ANY_KEY_OLD"))) keys.push_back("Escape");
    using Script = campaign::MissionScript;
    const int modifiers = (in.shift ? Script::kKeyShift : 0) | (in.key_ctrl ? Script::kKeyControl : 0) | (in.key_alt ? Script::kKeyAlt : 0);
    const auto send = [&](const std::string& key, int how) {
        if (view.hooks.wants_key(key, how)) out.push_back({MissionInputKind::Key, 0, how, key});
    };
    for (const std::string& key : view.keys_let_go) send(key, modifiers | Script::kKeyUp);
    view.keys_let_go.clear();
    for (const std::string& key : keys) {
        const bool moved = std::any_of(moves.begin(), moves.end(), [&](const omc::platform::KeyMove& m) { return m.down && m.key == key; });
        if (!moved && !view.keys_held.count(key)) send(key, spent && key == "Escape" ? modifiers | Script::kKeySpent : modifiers);
    }
    for (const omc::platform::KeyMove& m : moves) {
        if (m.down) view.keys_held.insert(m.key);
        else view.keys_held.erase(m.key);
        send(m.key, m.down ? modifiers : modifiers | Script::kKeyUp);
    }
    return out;
}

void MissionView::keep_let_go(const render::InputState& in) {
    for (const omc::platform::KeyMove& m : in.key_moves)
        if (!m.down && keys_held.erase(m.key)) keys_let_go.push_back(m.key);
}

void MeleeGame::apply_story_camera(float aspect) {
    if (!mission_view_.story_view || !mission_view_.story_camera_set) return;
    camera_.control = mission_view_.story_camera;
    const float across = mission_view_.story_fov;
    if (!mission_view_.hooks.fov_upright && across > 0.0f && aspect > 0.0f) camera_.control.fovy = fov_down(across, aspect);
    else camera_.control.fovy = room_fovy(camera_.control.fovy, aspect);
}

static float volume_middle(const PickVolumes& bodies, std::uint32_t id, const float o[3], const float d[3]) {
    std::vector<PickVolume> volumes;
    if (id == sim::kNoTarget || !bodies.volumes(id, volumes)) return -1.0f;
    const float end[3] = {o[0] + d[0], o[1] + d[1], o[2] + d[2]}, back[3] = {-d[0], -d[1], -d[2]};
    float nearest = 2.0f, middle = -1.0f;
    for (const PickVolume& v : volumes) {
        const float in = ray_volume_t(v, o, d), out = ray_volume_t(v, end, back);
        if (in < 0.0f || in >= nearest) continue;
        nearest = in;
        middle = out >= 0.0f ? 0.5f * (in + 1.0f - out) : in;
    }
    return middle;
}

static std::vector<DrawnBody> drawn_bodies(const sim::World& world, const MatchScene& scene) {
    std::vector<DrawnBody> out;
    for (const sim::Unit& u : world.units()) {
        if (!u.alive || u.hidden || u.loaded || u.in_gas_structure || sim::World::not_drawn(u) || u.id >= scene.pick_pose.size()) continue;
        const MatchScene::PickPose& p = scene.pick_pose[u.id];
        if (p.model && p.frame == scene.pick_frame && p.model != scene.driver.default_model) out.push_back({u.id, p.model, p.world, p.seq, p.time_ms});
    }
    static const bool kPartOld = std::getenv("OMC_ROOM_PART_OLD") != nullptr;
    if (kPartOld) return out;
    for (const MatchScene::PickPart& part : scene.pick_parts) {
        const auto host = std::lower_bound(out.begin(), out.end(), part.unit, [](const DrawnBody& b, std::uint32_t id) { return !b.part && b.unit < id; });
        if (host != out.end() && !host->part && host->unit == part.unit) out.push_back({part.unit, part.pose.model, part.pose.world, part.pose.seq, part.pose.time_ms, true});
    }
    return out;
}

std::uint32_t MeleeGame::mission_unit_at(float x, float y, std::uint32_t view_w, std::uint32_t view_h, bool pressed) const {
    const float aspect = float(view_w) / float(view_h);
    const render::Camera* model_cam = story_model_camera();
    const render::Mat4 mvp = model_cam ? model_cam->view_proj(aspect) : camera_.control.view_proj(aspect);
    Control ctrl = make_control(mvp, view_w, view_h, cfg_.human_player);
    allow_story_picks(ctrl);
    std::uint32_t over = click_select_at(ctrl, ScreenPoint{x, y});
    BodyClick click;
    if (mission_view_.story_view && !campaign::native_switch("OMC_ROOM_BODY_OLD")) {
        click.label = label_at(mission_view_.hooks.labels, x / float(view_w), y / float(view_h));
        const auto& listens = mission_view_.hooks.hears_click;
        const bool things = listens && !campaign::native_switch("OMC_ROOM_THING_OLD");
        if ((click.label || over != sim::kNoTarget || things) && ctrl.view_ray(ScreenPoint{x, y}, click.o, click.d)) {
            click.over = over;
            click.volume_t = volume_middle(pick_volumes_, over, click.o, click.d);
            const std::vector<DrawnBody> bodies = drawn_bodies(world_, scene_);
            over = body_that_answers(click, bodies, [&ctrl](std::uint32_t id) { return ctrl.pick_allowed(id); });
            if (things) over = mission_view_.room_pointer.choose(click, over, bodies, listens);
            if (pressed && listens) trace_room_click(click, over, bodies, listens, [this](std::uint32_t id) { return world_.units()[id].catalog_id; });
        }
    }
    return over < world_.units().size() && world_.units()[over].hidden ? sim::kNoTarget : over;
}

void MissionHooks::scene_rings(bool scene) { rings_hidden = scene && !campaign::native_switch("OMC_SCENE_RINGS_OLD"); }

void CursorRest::follow(float at_x, float at_y, bool pressed, double now_ms) {
    if (at_x != x || at_y != y || pressed || seconds < 0.0) since_ms = now_ms;
    x = at_x;
    y = at_y;
    hidden = seconds >= 0.0 && now_ms - since_ms >= seconds * 1000.0;
}

void MeleeGame::mission_pointer_frame(const render::InputState& in, bool left_pressed) {
    const HudMenuUi& windows = hud_ui_.menu;
    const bool covers = windows.message_log_open || windows.help_open || windows.social_open || windows.chat_panel_open;
    const bool cut_line = left_pressed && !covers && !mission_view_.pointer_was_down && !net_ && cfg_.human_player >= 0 && !hud_buttons_.at(in.mouse_x, in.mouse_y) &&
                          line_can_go(mission_view_) && mission_input(next_line());
    mission_view_.hooks.cursor_rest.follow(float(in.mouse_x), float(in.mouse_y), in.left_pressed || in.right_pressed, clock_ms_);
    const bool pressed = mission_view_.hooks.touch.on ? mission_view_.hooks.touch.click : in.left_pressed && !mission_view_.pointer_was_down;
    mission_view_.pointer_was_down = left_pressed;
    if (!mission_view_.hooks.pointer || net_ || cfg_.human_player < 0 || !in.view_w || !in.view_h) return;
    std::uint32_t over = sim::kNoTarget;
    bool covered = presentation_.input_locked;
    if (!covered && !presentation_.console_hidden) {
        const ConsolePanel console = console_view();
        covered = hud_covers_point(in.view_w, in.view_h, &console, in.mouse_x, in.mouse_y) || hud_buttons_.at(in.mouse_x, in.mouse_y);
    }
    if (mission_view_.hooks.touch.on) over = mission_view_.hooks.touch.target;
    else if (!covered) over = mission_unit_at(in.mouse_x, in.mouse_y, in.view_w, in.view_h, pressed);
    mission_view_.room_pointer.follow(mission_view_.hooks.labels, over);
    mission_view_.hooks.pointer_cursor = over != sim::kNoTarget && mission_view_.hooks.unit_cursor ? mission_view_.hooks.unit_cursor(over) : std::string();
    mission_view_.hooks.pointer(over, pressed && !cut_line);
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
