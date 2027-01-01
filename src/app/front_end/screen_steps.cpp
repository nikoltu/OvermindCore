#include "omc/app/front_end.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "omc/app/match_leave.hpp"
#include "omc/app/menu_ahead.hpp"
#include "omc/render/face_pose.hpp"

#include "front_end_internal.hpp"
#include "page_kit.hpp"

namespace omc::app {

void FrontEnd::note_input(const render::InputState& in) {
    char buf[160];
    std::snprintf(buf, sizeof buf, "%u %u %.3f %.3f %d%d%d%d%d%d%d %d%d%d%d%d%d%d%d%d%d%d%d%d %d", in.view_w, in.view_h, in.mouse_x, in.mouse_y, in.left_down,
                  in.right_down, in.middle_down, in.shift, in.key_ctrl, in.key_alt, in.key_debug, in.key_pan_left, in.key_pan_right, in.key_pan_up,
                  in.key_pan_down, in.key_orbit_left, in.key_orbit_right, in.key_train, in.key_build, in.key_hold, in.key_stop, in.key_patrol,
                  in.left_pressed || in.left_released, in.right_pressed || in.right_released, int(in.key_char));
    std::string sig = buf;
    for (bool k : in.key_num) sig += k ? '1' : '0';
    const bool held = in.left_down || in.right_down || in.middle_down || in.key_pan_left || in.key_pan_right || in.key_pan_up || in.key_pan_down ||
                      in.key_orbit_left || in.key_orbit_right;
    if (sig != host_.ui_input_sig || held || in.wheel != 0.0f || in.mouse_dx != 0.0f || in.mouse_dy != 0.0f || !in.text.empty() || !in.key_tokens.empty() || !in.key_again.empty() ||
        in.key_char)
        host_.ui_input_ms = glue_clock_ms_;
    host_.ui_input_sig = std::move(sig);
    std::snprintf(buf, sizeof buf, "%u %u %d%d%d%d%d %d", in.view_w, in.view_h, in.left_down, in.right_down, in.middle_down, in.left_pressed || in.left_released,
                  in.right_pressed || in.right_released, int(router_.top()));
    if (held || in.wheel != 0.0f || !in.text.empty() || !in.key_tokens.empty() || !in.key_again.empty() || in.key_char || in.quit || host_.ui_act_sig != buf) host_.ui_act_ms = glue_clock_ms_;
    host_.ui_act_sig = buf;
}

void FrontEnd::step_requests() {
    if (const std::string mended = take_bank_mend(); !mended.empty()) fx_.toast(mended, true);
    if (!boot_screen_request().empty()) {
        std::string name;
        name.swap(boot_screen_request());
        if (!enter_screen(name)) std::fprintf(stderr, "overmindcore: --screen %s: not a screen the client can open on\n", name.c_str());
    }
    if (recordings_.start_log_wanted) {
        recordings_.start_log_wanted = false;
        std::string why;
        if (recordings_.start_log && !resume_log(OrderLog(*recordings_.start_log), recordings_.loading_path, &why)) fx_.toast(why, true);
    }
    if (recordings_.load_anyway) {
        recordings_.load_anyway = false;
        std::string why;
        if (!load_save(std::string(recordings_.load_asked_for), &why, true)) fx_.toast(why, true);
    }
    if (!recordings_.load_pending_path.empty()) {
        const std::string path = recordings_.load_pending_path;
        recordings_.load_pending_path.clear();
        std::string why;
        if (!load_save(path, &why)) fx_.toast(why, true);
    }
    if (skirmish_) {
        const bool open = skirmish_->pause_menu_open();
        if (open && router_.top() == ScreenId::InGame)
            router_.follow("Esc / F10");
        else if (!open && router_.top() == ScreenId::PauseMenu)
            router_.follow("Resume");
    }
    if (router_.top() == ScreenId::ReplayBrowse || router_.top() == ScreenId::LoadGame) {
        poll_recordings();
        if (!recordings_.replays_scanned) scan_replays();
        if (!recordings_.saves_scanned) scan_saves();
    } else {
        static const bool old = std::getenv("OMC_SAVES_SCAN_OLD") != nullptr;
        const bool saves = !old && router_.top() == ScreenId::LoadGame;
        recordings_.replays_scanned = false;
        if (!saves) recordings_.saves_scanned = false;
        else if (!recordings_.saves_scanned) scan_saves();
    }
}

bool FrontEnd::step_replay(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam) {
    const bool leave_old = leave_result_old();
    const bool panel = !leave_old && skirmish_->escape_closes_panel();
    if (!in.quit && skirmish_->held_by_models()) {
        prev_left_ = in.left_pressed;
        return true;
    }
    if (in.quit && !panel && (leave_old || !touch_back_opens_menu(0))) {
        if (leave_old) {
            release_match();
            if (!flow_old()) leave_mission();
            router_.follow("Leave replay");
        } else {
            finish_watched_match();
            quit_held_ = true;
        }
        prev_left_ = in.left_pressed; scene.clear(); cam = menu_ctl_.camera();
        return true;
    }
    render::InputState passed = in;
    if (!MeleeGame::replay_seek_old()) {
        if (!panel) replay_input(passed, in.left_pressed && !prev_left_);
        if (!skirmish_) {
            prev_left_ = in.left_pressed; scene.clear(); cam = menu_ctl_.camera();
            return true;
        }
    } else if (in.left_pressed && !prev_left_ && !panel) {
        const int hit = replay_panel_button(replay_panel_place(in.view_w, in.view_h), in.mouse_x, in.mouse_y);
        const int speed = static_cast<int>(skirmish_->speed());
        if (hit == 1) skirmish_->toggle_pause();
        if (hit == 2 && speed > 0) skirmish_->request_speed(static_cast<GameClock::Speed>(speed - 1));
        if (hit == 3 && speed < static_cast<int>(GameClock::Speed::Faster)) skirmish_->request_speed(static_cast<GameClock::Speed>(speed + 1));
        if (hit) passed.left_pressed = passed.left_down = false;
    }
    std::swap(scene, campaign_.scene_before);
    const render::Camera cam_before = cam;
    const bool stays = skirmish_->step(passed, dt_ms, scene, cam) || leave_old;
    if (stays && skirmish_->mission_hooks().hold.on) {
        std::swap(scene, campaign_.scene_before);
        cam = cam_before;
        prev_left_ = in.left_pressed;
        return true;
    }
    if (panel && in.quit) quit_held_ = true;
    if (skirmish_ && (!stays || (leave_dialog_old() && (replay_complete() || skirmish_->outcome() != MatchResult::Outcome::Ongoing)))) {
        finish_watched_match();
        scene.clear(); cam = menu_ctl_.camera();
    }
    prev_left_ = in.left_pressed;
    return true;
}

float FrontEnd::hold_for_countdown(render::InputState& match_in, float dt_ms) {
    if (lobby_.countdown_ms <= 0.0f) return dt_ms;
    lobby_.countdown_ms = std::max(0.0f, lobby_.countdown_ms - std::max(0.0f, dt_ms));
    render::InputState held;
    held.view_w = match_in.view_w;
    held.view_h = match_in.view_h;
    held.mouse_x = match_in.mouse_x;
    held.mouse_y = match_in.mouse_y;
    held.quit = match_in.quit;
    match_in = held;
    return 0.0f;
}

void FrontEnd::match_decided(bool stays, const render::InputState& in, std::vector<render::SceneInstance>& scene, render::Camera& cam) {
    host_.last_outcome = skirmish_->outcome();
    recordings_.watched_match.reset();
    campaign_.keep_result(host_.last_outcome == MatchResult::Outcome::Victory, &skirmish_->statistics(), score_seat(0), &skirmish_->score());
    record_mission_win();
    note_open_victory();
    if (campaign_.resumed_decided) recordings_.last_recorded_replay.clear();
    else {
        if (campaign_.mission_match && host_.last_outcome == MatchResult::Outcome::Victory) autosave("victory");
        record_match_replay();
        net_finish();
        if (!skirmish_->replay_active()) settings_.record_match(host_.last_outcome == MatchResult::Outcome::Victory, host_.last_outcome == MatchResult::Outcome::Draw && !draw_result_old());
        remember_last_match();
    }
    if (!campaign_.camp_active && !flow_old()) campaign_.mission_map_path.clear();
    host_.result_ms = 0.0f;
    host_.result_kept = (stays || campaign_.camp_active || leave_dialog_old()) && !shell::result_dialog_old() && !shell_v1() && !RetailGlue::switched_off();
    if (host_.result_kept) {
        if (!retail_) retail_ = std::make_unique<RetailGlue>(store_);
        host_.result_kept = retail_->ready();
    }
    if (host_.result_kept) {
        capture_score();
        capture_players();
    } else {
        release_match();
    }
    router_.follow("win/lose condition met");
    prev_left_ = in.left_pressed;
    if (!host_.result_kept) {
        scene.clear();
        cam = menu_ctl_.camera();
    }
}

bool FrontEnd::step_match(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam) {
    ModelHold& hold = skirmish_->mission_hooks().hold;
    if (!hold.films && campaign_.mission_match) {
        campaign_.films_asked.clear();
        campaign_.held_picture.clear();
        campaign_.held_quit = false;
        if (campaign_.painted == CampaignFlow::Painted::Room) campaign_.painted = CampaignFlow::Painted::Other;
        hold.films = [this] { return ModelHold::films_old() || portrait_films_begun(); };
        if (!hold.on) hold.since = std::chrono::steady_clock::now();
        hold.on = !hold.films() || hold.on;
    }
    render::InputState match_in = in;
    bool left = false;
    if (skirmish_->held_by_models()) {
        left = !step_held(in, dt_ms);
        if (!left && campaign_.end_choice == EndGameChoice::None) {
            open_from_menu(in);
            return true;
        }
        match_in = render::InputState{};
        match_in.view_w = in.view_w;
        match_in.view_h = in.view_h;
        dt_ms = 0.0f;
        hold.on = false;
        campaign_.held_quit = false;
    }
    match_in.quit = std::exchange(campaign_.held_quit, false) || match_in.quit;
    if (campaign_.mission_match) campaign_.mission_match->look_ahead(models_, store_);
    load_.effects_ahead.step(models_, store_);
    const bool menu_before = skirmish_->pause_menu_open();
    if (campaign_.mission_match) campaign_.mission_match->hold_sounds(skirmish_->paused());
    walk_room(match_in);
    if (overlay_quit_held_) {
        if (in.quit) match_in.quit = false;
        else overlay_quit_held_ = false;
    }
    settings_from_match_ = false;
    fx_.tick(dt_ms, std::string());
    const HudUiState& layers = skirmish_->hud_ui();
    const bool escape = match_in.quit && !escape_hold_old();
    if (match_in.quit && layers.menu.message_log_open) overlay_quit_held_ = true;
    if (escape && (layers.menu.help_open || layers.menu.social_open || layers.menu.chat_panel_open || layers.chat.open)) overlay_quit_held_ = true;
    const bool net_leave = net_window_input(match_in, dt_ms);
    const float match_dt = hold_for_countdown(match_in, dt_ms);
    touch_guard(match_in);
    story_planet_input(match_in, dt_ms);
    story_dialog_input(match_in);
    ending_input(match_in, dt_ms);
    touch_cover();
    if (escape && !match_in.quit) overlay_quit_held_ = true;
    if (campaign_.mission_match) campaign_.mission_match->step_faces();
    else render::scene_faces().clear();
    std::swap(scene, campaign_.scene_before);
    const render::Camera cam_before = cam;
    const bool stays = !left && !net_leave && skirmish_->step(match_in, match_dt, scene, cam);
    if (stays && skirmish_->mission_hooks().hold.on) {
        std::swap(scene, campaign_.scene_before);
        cam = cam_before;
        prev_left_ = in.left_pressed;
        return true;
    }
    if (stays && menu_before && !skirmish_->pause_menu_open() && !menu_close_old()) {
        overlay_quit_held_ = overlay_quit_held_ || in.quit;
        touch_shut_ = touch_shut_ || in.left_down;
    }
    report_bank_failure();
    keep_purchase(dt_ms);
    if (stays) keep_scene();
    keep_awards();
    const EndGameChoice choice = std::exchange(campaign_.end_choice, EndGameChoice::None);
    if (campaign_.mission_match && (!stays || choice != EndGameChoice::None)) campaign_.mission_match->drop_held_voice();
    if (campaign_.ending && (!stays || choice == EndGameChoice::Abort || skirmish_->outcome() != MatchResult::Outcome::Ongoing)) {
        ending_finish();
        prev_left_ = in.left_pressed; scene.clear(); cam = menu_ctl_.camera();
        return true;
    }
    if (stays && (choice == EndGameChoice::Restart || choice == EndGameChoice::QuitCampaign)) {
        end_mission(choice);
        prev_left_ = in.left_pressed; scene.clear(); cam = menu_ctl_.camera();
        return true;
    }
    if (stays && campaign_.story_cam && !room_models_ready(*skirmish_)) {
        cam = *campaign_.story_cam;
    } else {
        story_light();
        story_camera(stays, in.view_h ? float(in.view_w) / float(in.view_h) : 0.0f, cam);
    }
    story_screens(stays, in.view_w, in.view_h);
    if (stays && skirmish_->story_scene_shown()) skirmish_->story_scene_frame(skirmish_->paused() && !campaign::native_switch("OMC_SCENE_MENU_CLOCK_OLD") ? 0.0f : match_dt, in.view_h ? float(in.view_w) / float(in.view_h) : 0.0f, scene, cam);
    cam.story = stays && (skirmish_->story_view() || skirmish_->story_scene_shown());
    story_sky(stays, scene, cam);
    if (host_.result_returned && !stays) {
        finish_returned_match();
        prev_left_ = in.left_pressed; scene.clear(); cam = menu_ctl_.camera();
        return true;
    }
    const bool watching = !leave_watch_old() && !campaign_.mission_match && skirmish_->human_player() < 0;
    if (watching && (!stays || skirmish_->outcome() != MatchResult::Outcome::Ongoing)) {
        if (router_.top() == ScreenId::PauseMenu) router_.follow("Resume");
        record_match_replay();
        finish_watched_match();
        prev_left_ = in.left_pressed; scene.clear(); cam = menu_ctl_.camera();
        return true;
    }
    const LeaveRoad road = leave_road(skirmish_->replay_active(), skirmish_->outcome());
    if (!stays && !net_leave && road != LeaveRoad::Menu) {
        if (router_.top() == ScreenId::PauseMenu) router_.follow("Resume");
        scene.clear();
        skirmish_->emit_scene(scene);
        cam = skirmish_->camera_control().camera();
    } else if (!stays) {
        record_match_replay();
        remember_last_match();
        release_match();
        leave_mission();
        if (router_.top() == ScreenId::PauseMenu) router_.follow("Quit to Main Menu");
        else router_.unwind_to(ScreenId::GlueRoot);
        prev_left_ = false; scene.clear(); cam = menu_ctl_.camera();
        return true;
    }
    if (campaign_.story_match && router_.top() == ScreenId::InGame && skirmish_->outcome() != MatchResult::Outcome::Ongoing) {
        story_finish();
        prev_left_ = in.left_pressed; scene.clear(); cam = menu_ctl_.camera();
        return true;
    }
    if (router_.top() == ScreenId::InGame && side_map_over()) {
        side_map_finish();
        prev_left_ = in.left_pressed; scene.clear(); cam = menu_ctl_.camera();
        return true;
    }
    if (router_.top() == ScreenId::InGame && campaign_.mission_match && campaign_.mission_match->take_save_request()) autosave("script");
    if (router_.top() == ScreenId::InGame && !host_.result_returned && skirmish_->outcome() != MatchResult::Outcome::Ongoing) match_decided(stays, in, scene, cam);
    if (choice == EndGameChoice::Abort && lost_mission_window()) {
        shell::ShellCtx ctx{*this, settings_, fx_, router_};
        ctx.leave_mission("Return to campaign");
        release_match();
        scene.clear(); cam = menu_ctl_.camera();
        return true;
    }
    open_from_menu(in);
    return true;
}

void FrontEnd::open_from_menu(const render::InputState& in) {
    if (settings_from_match_ && skirmish_ && router_.top() == ScreenId::PauseMenu && router_.follow("Options")) prev_left_ = in.left_pressed;
    if (recordings_.save_window != SaveWindow::None && skirmish_) open_saves_over_match(), prev_left_ = in.left_pressed;
    recordings_.save_window = SaveWindow::None;
    if (achievements_from_match_ && skirmish_ && router_.top() == ScreenId::PauseMenu && router_.follow("AchievementsButton")) prev_left_ = in.left_pressed;
    settings_from_match_ = achievements_from_match_ = false;
}

bool FrontEnd::step_held(const render::InputState& in, float dt_ms) {
    const bool menu = skirmish_->pause_menu_open();
    if (!in.quit) overlay_quit_held_ = false;
    if (!menu && !overlay_quit_held_) campaign_.held_quit = campaign_.held_quit || in.quit;
    settings_from_match_ = false;
    prev_left_ = in.left_pressed;
    const bool stays = skirmish_->held_frame(in, dt_ms);
    if (menu && !skirmish_->pause_menu_open()) overlay_quit_held_ = in.quit;
    if (campaign_.mission_match && (skirmish_->pause_menu_open() || !ModelHold::sounds_old())) campaign_.mission_match->hold_sounds(true);
    return stays;
}

bool FrontEnd::step_loading(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam) {
    load_.loading_ms = load_.loading_frames < 1 && !load_.load_plan.planned ? 0.0f : load_.loading_ms + dt_ms;
    if (load_.loading_ms <= 0.0f) load_.bar = 0.0f;
    load_.step_ms += dt_ms;
    if (last_drawn_ != ScreenId::Loading) {
        fx_.on_screen_change();
        host_.ui.reset_screen();
        last_drawn_ = ScreenId::Loading;
    }
    static const bool escape_old = std::getenv("OMC_LOAD_ESCAPE_OLD") != nullptr;
    load_.quit_asked = load_.quit_asked || in.quit;
    if (load_.worker.busy()) {
        step_load(in.view_w, in.view_h);
    } else if (campaign_.rerun.running()) {
        load_.quit_asked = false;
        step_rerun(in);
    } else if (load_.quit_asked && (escape_old || !campaign_.camp_active)) {
        router_.cancel();
        if (router_.top() == ScreenId::Lobby) router_.replace(lobby_.setup_screen);
        leave_mission();
        load_.restart();
    } else if (load_.loading_frames < 1) {
        ++load_.loading_frames;
    } else {
        if (!load_.load_plan.planned) plan_load();
        if (!step_load(in.view_w, in.view_h)) {
            if (router_.top() == ScreenId::Loading) {
                load_.loading_frames = 0;
                if (load_plan_old()) begin_match();
                else router_.replace(lobby_.setup_screen);
            }
        }
    }
    if (!campaign_.rerun.running()) load_.bar = load_bar(load_.bar, load_.load_plan.done, load_.load_plan.steps.size(), load_.step_ms, dt_ms);
    if (router_.top() != ScreenId::Loading) load_.quit_asked = false;
    if (router_.top() != ScreenId::Loading && !skirmish_) drop_pending_replay();
    prev_left_ = in.left_pressed;
    if (router_.top() == ScreenId::InGame && skirmish_ && !campaign::native_switch("OMC_FIRST_FRAME_OLD")) {
        render::InputState quiet;
        quiet.view_w = in.view_w;
        quiet.view_h = in.view_h;
        quiet.mouse_x = in.mouse_x;
        quiet.mouse_y = in.mouse_y;
        return step_match(quiet, 0.0f, scene, cam);
    }
    scene.clear();
    cam = menu_ctl_.camera();
    return true;
}

void FrontEnd::enter_menu_screen() {
    fx_.on_screen_change();
    host_.ui.reset_screen();
    if (router_.top() == ScreenId::LoadGame) host_.ui.num["loadgame/save"] = recordings_.saves_opened_to_save ? 1 : 0;
    if (!router_.contains(ScreenId::Options)) settings_.snapshot().close();
    if (router_.top() == ScreenId::Lobby) {
        if (!shell_v1()) lobby_.p1_pick = settings_.opponent_race();
        lobby_.p0_pick = settings_.profile_race();
        if (lobby_.p0_pick != LobbyRace::Random) lobby_.slots[0].race = Race(int(lobby_.p0_pick));
    }
    if (router_.top() != ScreenId::Profile) profile_editing_ = false;
    last_drawn_ = router_.top();
}

bool FrontEnd::shell_input(const render::InputState& in, float dt_ms, bool& esc) {
    const MenuAhead::Pass ahead(backdrop_.ahead.get(), backdrop_.ahead_open(glue_clock_ms_));
    render::InputState quiet;
    if (backdrop_.held) {
        quiet.view_w = in.view_w;
        quiet.view_h = in.view_h;
        quiet.mouse_x = in.mouse_x;
        quiet.mouse_y = in.mouse_y;
    }
    try {
        return run_shell_screen(shell::Pass::Input, in.view_w, in.view_h, backdrop_.held ? &quiet : &in, nullptr, dt_ms, nullptr, &esc);
    } catch (const MenuPending&) {
        if (retail_) retail_->reset_pass();
        esc = false;
        return true;
    }
}

std::optional<bool> FrontEnd::step_shell(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam) {
    bool esc = false;
    const bool over_match = settings_over_match();
    const bool result_over = result_over_match();
    if (result_over || (over_match && lobby_.net_match)) {
        render::InputState idle{};
        host_.result_ms += dt_ms;
        idle.view_w = in.view_w;
        idle.view_h = in.view_h;
        std::vector<render::SceneInstance> dropped;
        render::Camera held = cam;
        skirmish_->step(idle, lost_mission_window() ? 0.0f : dt_ms, dropped, held);
    }
    if (!shell_input(in, dt_ms, esc)) return std::nullopt;
    if (host_.result_kept && !router_.contains(ScreenId::GameResult)) {
        host_.result_kept = false;
        if (skirmish_) release_match();
    }
    fx_.tick(dt_ms, host_.ui.hot);
    if (over_match) overlay_quit_held_ = in.quit;
    if (esc && over_match && router_.top() == ScreenId::Achievements && router_.follow("AchievementsCloseButton")) esc = false;
    if (esc && leave_result_dialog()) {
        quit_held_ = true;
        esc = false;
    }
    if (esc && !router_.cancel() && router_.top() != ScreenId::GlueRoot && router_.top() != ScreenId::Lobby) {
        prev_left_ = in.left_pressed;
        return false;
    }
    if (over_match && result_over_match()) quit_held_ = in.quit;
    prev_left_ = in.left_pressed;
    if (router_.top() == ScreenId::Boot) return false;
    scene.clear();
    if ((over_match || (result_over && (host_.result_kept || host_.result_returned))) && skirmish_) {
        skirmish_->emit_scene(scene);
        cam = skirmish_->camera_control().camera();
    } else {
        cam = menu_ctl_.camera();
    }
    return true;
}

bool FrontEnd::step_buttons(const render::InputState& in, float dt_ms, std::vector<render::SceneInstance>& scene, render::Camera& cam, bool click) {
    std::vector<Button> bs = in.view_w && in.view_h ? screen_buttons(in.view_w, in.view_h) : std::vector<Button>{};
    int hovered = -1;
    for (std::size_t n = bs.size(); n-- > 0;)
        if (bs[n].x1 > bs[n].x0 && bs[n].y1 > bs[n].y0 && bs[n].hit(in.mouse_x, in.mouse_y)) { hovered = int(n); break; }
    fx_.tick(dt_ms, hovered >= 0 ? (bs[std::size_t(hovered)].trigger.empty() ? bs[std::size_t(hovered)].label : bs[std::size_t(hovered)].trigger)
                                 : std::string());
    if (hovered >= 0 && (in.mouse_dx != 0.0f || in.mouse_dy != 0.0f)) fx_.focus = hovered;

    if (in.view_h && (router_.top() == ScreenId::Lobby || router_.top() == ScreenId::Custom)) {
        int& scroll = router_.top() == ScreenId::Lobby ? setup_.map_scroll : setup_.custom_scroll;
        if (in.wheel != 0.0f) scroll -= int(in.wheel > 0.0f ? 1 : -1) * 3;
        if (router_.top() == ScreenId::Lobby) clamp_map_scroll(in.view_h); else clamp_custom_scroll(in.view_h);
    }

    if (in.quit) {
        if (router_.top() == ScreenId::GlueRoot && quit_confirm_) quit_confirm_ = false;
        else if (router_.top() == ScreenId::Profile && profile_editing_) profile_editing_ = false;
        else if (!router_.cancel() && router_.top() != ScreenId::GlueRoot && router_.top() != ScreenId::Lobby) {
            prev_left_ = in.left_pressed;
            return false;
        }
    } else if (click) {
        if (hovered >= 0) {
            const Button b = bs[std::size_t(hovered)];
            fx_.focus = hovered;
            activate(b, in.mouse_x, in.view_w, in.view_h);
        } else if (router_.top() == ScreenId::Profile) {
            profile_editing_ = false;
        }
    } else if (in.view_w && in.view_h) {
        shell_keyboard(in, in.view_w, in.view_h);
    }
    if (router_.top() == ScreenId::Boot) { prev_left_ = in.left_pressed; return false; }
    if (router_.top() == ScreenId::Loading) load_.restart();
    prev_left_ = in.left_pressed;

    scene.clear();
    cam = menu_ctl_.camera();
    return true;
}

bool FrontEnd::escape_hold_old() {
    static const bool old = std::getenv("OMC_ESCAPE_HOLD_OLD") != nullptr;
    return old;
}

bool FrontEnd::step_screen(const render::InputState& in, float dt_ms,
                           std::vector<render::SceneInstance>& scene, render::Camera& cam) {
    if (escape_hold_old()) return step_top(in, dt_ms, scene, cam);
    escape_quiet_ms_ = in.quit ? 0.0f : std::min(kEscapeGapMs, escape_quiet_ms_ + std::clamp(dt_ms, 0.0f, 100.0f));
    if (escape_quiet_ms_ >= kEscapeGapMs) escape_shut_ = false;
    const auto match_screen = [](ScreenId id) { return id == ScreenId::InGame || id == ScreenId::PauseMenu || id == ScreenId::ReplayControls; };
    const ScreenId before = router_.top();
    const bool mission = (match_screen(before) || before == ScreenId::Loading) && (campaign_.camp_active || (!load_.worker.busy() && mission_running()));
    render::InputState seen = in;
    if (escape_shut_) seen.quit = false;
    const bool more = step_top(seen, dt_ms, scene, cam);
    const ScreenId after = router_.top();
    if (seen.quit && (after != before || !match_screen(before))) quit_held_ = true;
    if (mission && after != before && !match_screen(after) && !settings_over_match() && escape_quiet_ms_ < kEscapeGapMs) escape_shut_ = true;
    return more;
}

bool FrontEnd::step_top(const render::InputState& in, float dt_ms,
                        std::vector<render::SceneInstance>& scene, render::Camera& cam) {
    cam.story = false;
    host_.cursor_x = in.mouse_x;
    host_.cursor_y = in.mouse_y;
    if (dt_ms > 0.0f) glue_clock_ms_ += double(dt_ms);
    note_input(in);
    release_menu_caches();
    if (load_.worker.busy()) {
        if (router_.top() == ScreenId::Loading) {
            lobby_.pump_while_loading(load_.load_plan.done, load_.load_plan.steps.size());
            return step_loading(in, dt_ms, scene, cam);
        }
        load_.worker.settle();
    }
    menu_ahead_frame(in.view_w, in.view_h);
    net_frame();
    step_requests();
    if (router_.top() == ScreenId::ReplayControls && skirmish_) return step_replay(in, dt_ms, scene, cam);
    if ((router_.top() == ScreenId::InGame || router_.top() == ScreenId::PauseMenu) && skirmish_) return step_match(in, dt_ms, scene, cam);
    if (router_.top() == ScreenId::Loading) return step_loading(in, dt_ms, scene, cam);

    mouse_x_ = in.mouse_x;
    mouse_y_ = in.mouse_y;
    left_down_ = in.left_down;
    const bool click = in.left_pressed && !prev_left_ && in.view_w && in.view_h;
    if (router_.top() != last_drawn_) enter_menu_screen();
    if (const std::optional<bool> stepped = step_shell(in, dt_ms, scene, cam)) return *stepped;
    return step_buttons(in, dt_ms, scene, cam, click);
}

}
