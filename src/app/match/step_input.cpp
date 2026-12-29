#include "match_internal.hpp"

namespace omc::app {

void keep_pointer_only(const render::InputState& in_arg, render::InputState& locked_in) {
    locked_in.view_w = in_arg.view_w;
    locked_in.view_h = in_arg.view_h;
    locked_in.quit = in_arg.quit;
    locked_in.mouse_x = in_arg.mouse_x;
    locked_in.mouse_y = in_arg.mouse_y;
}

const render::InputState& MeleeGame::chat_input(const render::InputState& in_arg,
                                                const render::InputState& in_unchatted, bool input_locked,
        render::InputState& chat_in) {
    const bool log_took = message_log_input(in_arg);
    const HudMenuUi& windows = hud_ui_.menu;
    const bool over_room = windows.help_open || windows.social_open || windows.chat_panel_open;
    const bool help_took = log_took || ((!input_locked || over_room) && hud_help_input(in_unchatted));
    const bool chat_took = help_took || (!input_locked && !replay_drive_ && hud_chat_keys(in_unchatted));
    if (!chat_took) return in_unchatted;
    chat_in = in_unchatted;
    if (help_took) {
        chat_in.left_down = chat_in.left_pressed = chat_in.left_released = false;
        chat_in.right_down = chat_in.right_pressed = chat_in.right_released = false;
        chat_in.middle_down = false;
        chat_in.wheel = 0.0f;
    }
    if (log_took) chat_in.mouse_dx = chat_in.mouse_dy = 0.0f;
    chat_in.key_tokens.clear();
    chat_in.text.clear();
    chat_in.key_char = 0;
    chat_in.quit = false;
    chat_in.key_pan_left = chat_in.key_pan_right = chat_in.key_pan_up = chat_in.key_pan_down = false;
    chat_in.key_orbit_left = chat_in.key_orbit_right = false;
    chat_in.key_train = chat_in.key_build = chat_in.key_debug = false;
    chat_in.key_hold = chat_in.key_stop = chat_in.key_patrol = false;
    for (bool& k : chat_in.key_num) k = false;
    return chat_in;
}

void MeleeGame::drop_hidden_from_selection() {
    selection_.erase(std::remove_if(selection_.begin(), selection_.end(),
                                    [&](std::uint32_t id) {
                                        if (id >= world_.units().size()) return false;
                                        const sim::Unit& su = world_.unit(id);
                                        return (su.loaded && world_.cargo_hidden()) || su.hidden;
                                    }),
                     selection_.end());
}

void MeleeGame::menu_keys(const render::InputState& in, bool input_locked) {
    const bool esc_edge = in.quit && !prev_esc_;
    prev_esc_ = in.quit;
    static const bool esc_opens = std::getenv("OMC_ESC_OPENS_MENU") != nullptr;
    bool menu_key = false;
    if (cat_ && !cat_->hotkeys().empty()) menu_key = ui_hotkey_fires(cat_->hotkeys(), "MenuGame", in);
    else
        for (const std::string& t : in.key_tokens) menu_key = menu_key || t == "F10";
    armed_.esc_card = false;
    if (esc_edge) {
        if (pause_menu_open_) { pause_menu_open_ = false; ctx_.clock.set_paused(hud_ui_.menu.paused_by_key); }
        else if (cancel_pending_modal()) {   }
        else if (mission_view_.conversation_probe && mission_view_.conversation_probe() &&
            mission_input({MissionInputKind::TransmissionSkip})) {   }
        else if (input_locked && mission_view_.cinematic_skip && mission_input({MissionInputKind::CinematicSkip})) {   }
        else if (esc_opens || touch_back_opens_menu(armed_.card_page)) open_pause_menu();
        else armed_.esc_card = true;
    } else if (menu_key && !pause_menu_open_) {
        open_pause_menu();
    }
}

bool MeleeGame::pause_menu_frame(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene,
        render::Camera& cam) {
    pause_held_ = in.left_down;
    const auto close = [this] { pause_menu_open_ = false; ctx_.clock.set_paused(hud_ui_.menu.paused_by_key); };
    switch (pause_row_at(in)) {
        case PauseRow::None: break;
        case PauseRow::Resume: close(); break;
        case PauseRow::Quit:
            if (net_ && !net_quit()) {
                close();
                break;
            }
            leave_match();
            return false;
        case PauseRow::Pause:
            if (net_) {
                net_toggle_pause();
                close();
                break;
            }
            hud_ui_.menu.paused_by_key = !hud_ui_.menu.paused_by_key;
            close();
            break;
        case PauseRow::Messages: if (open_message_log() && pause_menu_open_) close(); break;
        case PauseRow::Settings: on_settings_(); break;
        case PauseRow::Achievements: on_achievements_(); break;
        case PauseRow::Save: if (on_save_) on_save_(); break;
        case PauseRow::Load: if (on_load_) on_load_(); break;
    }
    if (net_ && pause_menu_open_) return net_menu_frame(in, dt_ms, scene, cam);
    emit_scene(scene);
    cam = camera_.control.camera();
    return true;
}

void MeleeGame::frame_first_view(float aspect) {
    std::vector<render::Vec3> pts;
    for (const Unit& u : world_.units())
        if (u.alive) pts.push_back({float(u.x.to_double()), float(u.y.to_double()), 0.0f});
    camera_.control.fit(pts, aspect);
    framed_ = true;
}

}
