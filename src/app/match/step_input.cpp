#include "match_internal.hpp"
#include "omc/campaign/mission_natives_state.hpp"

namespace omc::app {

void keep_pointer_only(const render::InputState& in_arg, render::InputState& locked_in) {
    locked_in.view_w = in_arg.view_w;
    locked_in.view_h = in_arg.view_h;
    locked_in.quit = in_arg.quit;
    locked_in.mouse_x = in_arg.mouse_x;
    locked_in.mouse_y = in_arg.mouse_y;
}

void keep_menu_key(const data::Catalog* cat, const render::InputState& in_arg, render::InputState& locked_in) {
    static const bool old = std::getenv("OMC_MENU_KEY_SCENE_OLD") != nullptr;
    if (old || in_arg.key_tokens.empty()) return;
    const bool named = cat && !cat->hotkeys().empty();
    const bool asked = named ? ui_hotkey_fires(cat->hotkeys(), "MenuGame", in_arg)
                             : std::find(in_arg.key_tokens.begin(), in_arg.key_tokens.end(), "F10") != in_arg.key_tokens.end();
    if (!asked) return;
    locked_in.key_tokens = in_arg.key_tokens;
    locked_in.key_ctrl = in_arg.key_ctrl;
    locked_in.key_alt = in_arg.key_alt;
    locked_in.shift = in_arg.shift;
}

void keep_bar_clicks(const HudMenuUi& windows, const HudButtons& buttons, const render::InputState& in_arg, render::InputState& locked_in) {
    if (!windows.help_open && !windows.social_open && !windows.chat_panel_open && !buttons.at(in_arg.mouse_x, in_arg.mouse_y)) return;
    locked_in.left_down = in_arg.left_down;
    locked_in.left_pressed = in_arg.left_pressed;
    locked_in.left_released = in_arg.left_released;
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
        chat_in.middle_down = chat_in.side_down[0] = chat_in.side_down[1] = false;
        chat_in.wheel = 0.0f;
    }
    if (log_took) chat_in.mouse_dx = chat_in.mouse_dy = 0.0f;
    chat_in.key_tokens.clear();
    chat_in.text.clear();
    chat_in.key_char = 0;
    chat_in.key_again.clear();
    chat_in.quit = false;
    chat_in.key_pan_left = chat_in.key_pan_right = chat_in.key_pan_up = chat_in.key_pan_down = false;
    chat_in.key_orbit_left = chat_in.key_orbit_right = false;
    chat_in.key_train = chat_in.key_build = chat_in.key_debug = false;
    chat_in.key_hold = chat_in.key_stop = chat_in.key_patrol = false;
    for (bool& k : chat_in.key_num) k = false;
    return chat_in;
}

static bool scene_rest_old() {
    static const bool old = campaign::native_switch("OMC_SCENE_REST_OLD");
    return old;
}

void MeleeGame::set_mission_presentation(const MissionPresentation& p) {
    const bool begins = p.input_locked && !mission_view_.presentation.input_locked;
    mission_view_.presentation = p;
    if (begins) rest_commands();
}

void MeleeGame::set_outcome(MatchResult::Outcome o) {
    if (o != MatchResult::Outcome::Ongoing && outcome_ == MatchResult::Outcome::Ongoing) rest_commands();
    outcome_ = o;
}

void MeleeGame::rest_commands() {
    if (scene_rest_old() || net_) return;
    clear_armed_modals();
    clear_placement_ghost();
    armed_.modal_shift_kept = armed_.cast_shift_kept = armed_.esc_card = false;
    hud_ui_.minimap.ping_armed = false;
    pointer_.dragging = pointer_.minimap_drag = pointer_.minimap_rdrag = pointer_.touch_box = false;
    pointer_.forget_click();
    if (!campaign::native_switch("OMC_SCENE_KEYS_OLD")) set_card_page(0);
    if (!campaign::native_switch("OMC_SCENE_TOUCH_OLD")) touch_.reset();
}

const render::InputState& MeleeGame::drop_held_keys(const render::InputState& in, bool locked, render::InputState& out) {
    bool any = false;
    for (int d = 0; d < 10; ++d) {
        held_num_[d] = in.key_num[d] && (locked || held_num_[d]);
        any = any || held_num_[d];
    }
    pointer_.repeats_old = (locked || pointer_.repeats_old) && in.key_tokens.empty() && !in.key_char && !campaign::native_switch("OMC_SCENE_KEYS_OLD");
    const bool repeats = pointer_.repeats_old && !in.key_again.empty();
    if (locked || (!any && !repeats) || scene_rest_old()) return in;
    out = in;
    for (int d = 0; d < 10; ++d) out.key_num[d] = in.key_num[d] && !held_num_[d];
    if (repeats) out.key_again.clear();
    return out;
}

void MeleeGame::drop_hidden_from_selection() {
    selection_.erase(std::remove_if(selection_.begin(), selection_.end(),
                                    [&](std::uint32_t id) {
                                        if (id >= world_.units().size()) return false;
                                        const sim::Unit& su = world_.unit(id);
                                        return (su.loaded && world_.cargo_hidden()) || su.hidden || su.script_state(sim::kScriptUnselectable);
                                    }),
                     selection_.end());
}

void MeleeGame::menu_keys(const render::InputState& in, bool input_locked) {
    const bool esc_edge = in.quit && !prev_esc_;
    prev_esc_ = in.quit;
    if (!in.quit) mission_view_.escape_spent = false;
    static const bool esc_opens = std::getenv("OMC_ESC_OPENS_MENU") != nullptr;
    bool menu_key = false;
    if (cat_ && !cat_->hotkeys().empty()) menu_key = ui_hotkey_fires(cat_->hotkeys(), "MenuGame", in);
    else
        for (const std::string& t : in.key_tokens) menu_key = menu_key || t == "F10";
    armed_.esc_card = false;
    if (esc_edge && !in.left_down && !in.left_released && !campaign::native_switch("OMC_ESCAPE_DRAG_OLD")) pointer_.dragging = false;
    if (esc_edge) {
        if (pause_menu_open_ && end_game_.open) end_game_.turn(false);
        else if (pause_menu_open_) { pause_menu_open_ = false; ctx_.clock.set_paused(hud_ui_.menu.paused_by_key); }
        else if (cancel_pending_modal()) {   }
        else if (!talk_escape_old() && mission_view_.hooks.skippable && mission_view_.hooks.skippable() && mission_view_.cinematic_skip && mission_input({MissionInputKind::CinematicSkip})) mission_view_.escape_spent = true;
        else if (mission_view_.conversation_probe && mission_view_.conversation_probe() &&
            mission_input({MissionInputKind::TransmissionSkip, 0, talk_escape_old() ? 0 : 1})) mission_view_.escape_spent = true;
        else if ((input_locked || (mission_view_.hooks.skippable && mission_view_.hooks.skippable())) && mission_view_.cinematic_skip && mission_input({MissionInputKind::CinematicSkip})) mission_view_.escape_spent = true;
        else if (!esc_opens && !touch_room_back_old() && (mission_view_.story_view || pointer_.touch_keys.shown()) && touch_live() && mission_view_.hooks.wants_key &&
                 mission_view_.hooks.wants_key("Escape", 0)) armed_.esc_card = true;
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
            if (end_game_menu() && !end_game_.open) {
                end_game_.turn(true);
                break;
            }
            if (end_game_.open) end_game_.choose(EndGameChoice::Abort);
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
        case PauseRow::Restart: end_game_.choose(EndGameChoice::Restart); break;
        case PauseRow::QuitCampaign: end_game_.choose(EndGameChoice::QuitCampaign); break;
        case PauseRow::Levels: end_game_.listing = true; break;
        case PauseRow::Cancel: end_game_.turn(false); break;
    }
    if (net_ && pause_menu_open_) return net_menu_frame(in, dt_ms, scene, cam);
    emit_scene(scene);
    cam = camera_.control.camera();
    return true;
}

bool MeleeGame::held_frame(const render::InputState& in, float dt_ms) {
    if (ModelHold::menu_old()) return true;
    render::InputState asked;
    if (!pause_menu_open_) {
        keep_menu_key(cat_, in, asked);
        menu_keys(asked, true);
        prev_esc_ = in.quit;
        return true;
    }
    menu_keys(in, true);
    if (!pause_menu_open_) return true;
    std::vector<render::SceneInstance> unseen;
    render::Camera same;
    mouse_x_ = in.mouse_x;
    mouse_y_ = in.mouse_y;
    return pause_menu_frame(in, dt_ms, unseen, same);
}

void MeleeGame::frame_first_view(float aspect) {
    std::vector<render::Vec3> pts;
    for (const Unit& u : world_.units())
        if (u.alive) pts.push_back({float(u.x.to_double()), float(u.y.to_double()), 0.0f});
    camera_.control.fit(pts, aspect);
    framed_ = true;
}

}
