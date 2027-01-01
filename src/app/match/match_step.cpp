#include "match_internal.hpp"
#include "omc/app/match_bytes.hpp"

namespace omc::app {

void MeleeGame::snapshot_positions(std::vector<render::Vec3>& out) const {
    const std::vector<Unit>& units = world_.units();
    if (out.size() < units.size()) out.resize(units.size());
    for (const Unit& u : units)
        out[u.id] = {float(u.x.to_double()), float(u.y.to_double()), 0.0f};
}

void MeleeGame::ClientRules::on_start_grants() {
    static const bool kStartGrantFlashOld = std::getenv("OMC_START_GRANT_FLASH_OLD") != nullptr;
    if (!kStartGrantFlashOld)
        for (std::size_t p = 0; p < g.scene_.upg_seen.size(); ++p) g.scene_.upg_seen[p] = sim::RuleAccess::upgrade_level(g.world_, int32_t(p));
}

void MeleeGame::ClientRules::before_world() {
    ++g.rules_depth_;
    if (!g.order_rules_.kept.defender_approach.empty()) g.step_defender_approach();
    if (!g.script_orders_.builds.empty()) {
        LogRecorder::Script script(g.ctx_.match.recorder(), ReplayPhase::BeforeStep);
        g.script_orders_.run_builds(g.ctx_, g.order_rules_);
    }
    --g.rules_depth_;
}

void MeleeGame::ClientRules::deferred(std::uint32_t id, const std::string& cmd) {
    ++g.rules_depth_;
    g.run_deferred(id, cmd);
    --g.rules_depth_;
}

void MeleeGame::ClientRules::after_world() {
    if (g.mission_view_.tick_hook) {
        LogRecorder::Script script(g.ctx_.match.recorder(), ReplayPhase::AfterStep);
        ++g.rules_depth_;
        g.mission_view_.tick_hook(g.world_.tick());
        --g.rules_depth_;
    }
    for (const sim::World::SelectionHandoff& h : g.world_.take_selection_handoffs()) {
        if (h.to == sim::kNoTarget) {
            if (h.lost_by != g.cfg_.human_player || g.world_.unit(h.from).player == h.lost_by) continue;
            g.selection_.erase(std::remove(g.selection_.begin(), g.selection_.end(), h.from), g.selection_.end());
            g.groups_.drop(h.from);
            continue;
        }
        auto it = std::find(g.selection_.begin(), g.selection_.end(), h.from);
        if (it != g.selection_.end()) {
            if (std::find(g.selection_.begin(), g.selection_.end(), h.to) == g.selection_.end()) *it = h.to;
            else g.selection_.erase(it);
        }
        if (h.groups) g.groups_.replace(h.from, h.to);
    }
    if (const char* lt = OMC_ENV_ONCE("OMC_LIFE_TRACE")) {
        static std::map<std::uint32_t, double> last;
        for (const sim::Unit& lu : g.world_.units()) {
            if (!lu.alive || lu.catalog_id != lt) continue;
            const double v = lu.hp.to_double() + lu.shields.to_double();
            auto it = last.find(lu.id);
            if (it == last.end() || it->second != v)
                std::fprintf(stderr, "[life] tick %d %s %u life %.1f shields %.1f\n", g.world_.tick(), lt, unsigned(lu.id), lu.hp.to_double(), lu.shields.to_double());
            last[lu.id] = v;
        }
    }
}

void MeleeGame::ClientRules::after_research() {
    const int heard = g.replay_drive_ && !replay_seek_old() ? g.replay_.view : g.cfg_.human_player;
    if (g.ctx_.research && heard >= 0)
        for (const std::pair<std::int32_t, std::string>& done : g.ctx_.research->just_completed())
            if (int(done.first) == heard) {
                const std::string sid = g.alert_sound_id(AlertKind::UpgradeComplete);
                if (!sid.empty()) g.sound_.play_alert(sid);
                break;
            }
    g.snapshot_positions(g.scene_.curr_pos);
    if (g.scene_.prev_pos.size() < g.scene_.curr_pos.size()) {
        std::size_t old = g.scene_.prev_pos.size();
        g.scene_.prev_pos.resize(g.scene_.curr_pos.size());
        for (std::size_t k = old; k < g.scene_.curr_pos.size(); ++k) g.scene_.prev_pos[k] = g.scene_.curr_pos[k];
    }
}

void MeleeGame::ClientRules::end_of_tick() {
    ++g.rules_depth_;
    if (!g.replay_drive_ || g.replay_.exact_now) g.run_morph_autocast();
    if (!g.order_rules_.kept.root_walks.empty()) g.step_root_walks();
    g.sync_root_holds();
    --g.rules_depth_;
}

bool MeleeGame::time_stopped() const {
    return ctx_.clock.paused() || (!net_ && !replay_drive_ && mission_view_.hooks.time_held && mission_view_.hooks.time_held());
}

bool MeleeGame::menu_stops_clock() const {
    return !net_ && !menu_time_old() && (pause_menu_open_ || (hud_ui_.menu.message_log_open && ctx_.clock.paused()));
}

bool MeleeGame::run_ticks(float dt_ms, bool sought) {
    const float tick_ms =
        (1000.0f / float(sim::World::kTicksPerSecond)) / float(ctx_.clock.multiplier(ctx_.clock.speed()));
    if (mission_view_.hooks.hold.on) return sought;
    if (!net_ && !replay_drive_ && !ctx_.clock.paused() && mission_view_.hooks.hand && time_stopped()) mission_view_.hooks.hand();
    accum_ms_ += time_stopped() || net_ ? 0.0f : dt_ms;
    if (accum_ms_ > tick_ms * 8.0f) accum_ms_ = tick_ms * 8.0f;
    if (scene_.curr_pos.empty()) snapshot_positions(scene_.curr_pos);
    bool ticked = (net_ && net_step(dt_ms)) || sought;
    while (!net_ && accum_ms_ >= tick_ms) {
        if (replay_drive_) {
            if (world_.tick() >= replay_.total) { accum_ms_ = 0.0f; break; }
            keep_replay_state();
            scene_.prev_pos = scene_.curr_pos;
            replay_tick();
            replay_look();
        } else {
            note_speed(replay_.log);
            scene_.prev_pos = scene_.curr_pos;
            if (mission_view_.hooks.hand) mission_view_.hooks.hand();
            ctx_.match.tick(rules_);
            if (mission_view_.is_mission && MatchBytes::on() && world_.tick() % sim::World::kTicksPerSecond == 0) replay_look_at(cfg_.human_player);
        }
        if (replay_drive_ && world_.tick() >= replay_.total) finish_replay();
        accum_ms_ -= tick_ms;
        ticked = true;
        if (time_stopped() || mission_view_.hooks.hold.on) accum_ms_ = 0.0f;
    }
    mission_view_.hooks.room_part = double(tick_fraction(accum_ms_, tick_ms));
    return ticked;
}

void MeleeGame::report_alerts(float dt_s) {
    sound_.alerts.observe(world_, messages_, dt_s);
    for (const AlertFired& f : sound_.alerts.fired()) {
        if (cat_ && (f.kind == AlertKind::AttackUnit || f.kind == AlertKind::AttackTown)) {
            const int race = human_race();
            const std::string id = std::string(f.kind == AlertKind::AttackUnit ? "AttackUnit" : "AttackTown") +
                                   (race == 1 ? "_Prot" : race == 2 ? "_Zerg" : "_Terr");
            const auto icon = cat_->scalar("CAlert", id, "Icon");
            const auto life = cat_->scalar("CAlert", id, "Life");
            for (auto it = messages_.mutable_all().rbegin(); it != messages_.mutable_all().rend(); ++it)
                if (it->zone == MsgZone::Alert && it->has_target && std::fabs(it->tx - f.x) < 1e-3f &&
                    std::fabs(it->ty - f.y) < 1e-3f) {
                    if (icon && !icon->empty()) it->icon = *icon;
                    if (life && !life->empty()) it->ttl = std::max(it->ttl, float(std::atof(life->c_str())));
                    break;
                }
        }
        const std::string sid = alert_sound_id(f.kind);
        if (!sid.empty()) sound_.play_alert(sid);
    }
}

void MeleeGame::report_empty_nodes() {
    for (const sim::World::ResourceEmptyEvent& e : world_.take_resource_empty_events()) {
        if (cfg_.human_player < 0 || e.player != cfg_.human_player) continue;
        std::string family;
        if (cat_ && e.node < world_.units().size())
            family = cat_->resource_exhausted_alert(world_.units()[e.node].catalog_id);
        messages_.emit(MsgZone::Alert, resource_empty_text(e.is_gas),
                       10.0f, true, float(e.x.to_double()), float(e.y.to_double()));
        const std::string sid = alert_sound_id(AlertKind::ResourceExhausted, family);
        if (!sid.empty()) sound_.play_alert(sid);
    }
}

void MeleeGame::report_command_error() {
    if (world_.last_error() == sim::CmdError::None) return;
    if (cat_ && world_.last_error_player() == cfg_.human_player) {
        const char* key = sim::cmd_error_key(world_.last_error());
        static const bool shared_words_old = std::getenv("OMC_ERROR_WORDS_OLD") != nullptr;
        const int race = human_race();
        const std::string* text = shared_words_old ? nullptr : cat_->strings().find(std::string(key) + (race == 1 ? "_Prot" : race == 2 ? "_Zerg" : "_Terr"));
        if (!text || text->empty()) text = cat_->strings().find(key);
        if (text && !text->empty()) {
            float ttl = 5.0f;
            if (hud_authored_ && hud_authored_->error_timing.ok())
                ttl = hud_authored_->error_timing.duration_ms / 1000.0f;
            messages_.emit(MsgZone::Error, *text, ttl);
        }
        sound_.play_error(MatchSound::error_sound_id(ctx_, human_race(), world_.last_error()));
    }
    world_.clear_last_error();
}

void MeleeGame::bind_effect_host() {
    if (scene_.fx_host.bound() || !cat_ || !models_ || !ui_store_) return;
    scene_.fx_host.bind(
        cat_, [this](const std::string& id) { return models_->effect_cmodel(*ui_store_, id); },
        [this](const std::string& sound) { sound_.play_effect(sound); });
    scene_.fx_host.set_unit_send([this](std::uint32_t unit, const std::string& verb,
        const std::vector<std::string>& args) {
        if (unit < scene_.driver.actors.size()) scene_.driver.actors[unit].send(verb, args);
    });
}

void MeleeGame::judge_match() {
    if (Match::defeat_per_frame_old() && layout_.players.size() > 2 && !MatchResult::sole_player_rule()) world_.refresh_defeats();
    const int judged = result_seat();
    if (!cfg_.no_victory && surrendered_player_ < 0 && ctx_.match.player_rules().left(judged))
        outcome_ = MatchResult::Outcome::Defeat;
    else if (!cfg_.no_victory && surrendered_player_ < 0)
        outcome_ = MatchResult::evaluate(world_, std::max(0, judged), stalemate_ticks_);
}

bool MeleeGame::step(const render::InputState& in_host, float dt_ms,
                     std::vector<render::SceneInstance>& scene, render::Camera& cam) {
    if (held_by_models()) return true;
    render::InputState touch_in;
    render::InputState locked_in, let_go;
    const bool input_locked = mission_view_.presentation.input_locked && !pause_menu_open_;
    const render::InputState& in_arg = drop_held_keys(touch_input(in_host, touch_in), input_locked, let_go);
    if (input_locked) keep_pointer_only(in_arg, locked_in);
    if (input_locked && !net_) keep_menu_key(cat_, in_arg, locked_in);
    if (input_locked && room_view() && mission_view_.presentation.room_bar_shown()) keep_bar_clicks(hud_ui_.menu, hud_buttons_, in_arg, locked_in);
    const render::InputState& in_unchatted = input_locked ? locked_in : in_arg;
    render::InputState chat_in;
    const render::InputState& in = chat_input(in_arg, in_unchatted, input_locked, chat_in);
    ensure_audio();
    publish_alliance_tint();
    const float dt_s = dt_ms / 1000.0f;
    fog_view_.dt_s = dt_s;
    if (!menu_stops_clock()) clock_ms_ += double(dt_ms);
    scene_.advance_upgrade_flash(ctx_, layout_.players.size(), dt_s);
    camera_.user_scrolled = false;
    drop_hidden_from_selection();
    const float aspect = in.view_h ? float(in.view_w) / float(in.view_h) : 1.0f;

    mouse_x_ = in.mouse_x;
    mouse_y_ = in.mouse_y;
    alt_held_ = in.key_alt;
    hud_ui_tick(dt_s);
    hud_chat_tick(dt_s);
    menu_keys(in, input_locked);
    if (pause_menu_open_ || input_locked || hud_ui_.chat.open) mission_view_.keep_let_go(in_arg);
    if (pause_menu_open_) return pause_menu_frame(in, dt_ms, scene, cam);

    if (!mem_step_marked_ && render::mem_mark_fn()) {
        render::mem_mark("first step: begin");
        render::mem_lap_marks() = true;
    }
    render::FrameProfLap step_lap;
    update_camera(in, dt_s);
    apply_story_camera(aspect);
    step_lap.lap("st.camera");
    if (!framed_ && in.view_w && in.view_h) frame_first_view(aspect);
    if (!replay_drive_) handle_commands(in, aspect);
    if (!replay_drive_ && !net_ && cfg_.human_player >= 0)
        for (const MissionInput& click : mission_mouse(mission_view_, in_arg, hud_ui_.chat.open)) mission_input(click);
    if (!replay_drive_) mission_pointer_frame(in, in_arg.left_pressed);
    if (!replay_drive_ && !net_ && cfg_.human_player >= 0 && !hud_ui_.chat.open)
        for (const MissionInput& key : mission_keys(mission_view_, in)) mission_input(key);
    if (!replay_drive_ && !net_ && !input_locked && !mission_view_.story_view && framed_ && cfg_.human_player >= 0 && mission_view_.hooks.wants_look) {
        const render::Vec3 eye = camera_.control.target();
        if (mission_view_.hooks.wants_look(double(eye.x), double(eye.y)))
            mission_input({MissionInputKind::Look, std::uint32_t(std::int32_t(std::lround(eye.x * 16.0f))), std::int32_t(std::lround(eye.y * 16.0f))});
    }
    step_lap.lap("st.commands");
    if (!replay_drive_ && cfg_.human_player >= 0 && size_t(cfg_.human_player) < layout_.players.size()) {
        const MeleePlayerLayout& pl = layout_.players[size_t(cfg_.human_player)];
        order_rules_.find_producer(ctx_, pl.base.depot);
        if (!mission_view_.hooks.menu_items.off(campaign::CommandKind::Hotkeys)) production_keys(in, pl);
        start_queued_builds();
    }
    pointer_.prev_keys.train = in.key_train;
    pointer_.prev_keys.build = in.key_build;
    const bool hotkeys = cat_ && !cat_->hotkeys().empty();
    if (cfg_.human_player >= 0) hotkeys ? selection_hotkeys(in) : selection_digits(in);
    if (!replay_drive_) hud_dispatch_hotkeys(in);
    if ((cfg_.human_player >= 0 || replay_drive_) && hotkeys) view_hotkeys(cat_->hotkeys(), in);
    step_lap.lap("st.hotkeys");

    const bool sought = replay_seeking();
    if (sought && !run_replay_seek(12.0)) {
        cam = camera_.control.camera();
        return true;
    }
    const bool ticked = run_ticks(dt_ms, sought) || std::exchange(mission_view_.hooks.hold.ticked, false);
    if (mission_view_.hooks.hold.on && !ModelHold::units_old()) {
        mission_view_.hooks.hold.ticked = ticked;
        return true;
    }
    aim_script_camera();
    step_lap.lap("st.sim");

    scene_.bind_new_units(ctx_);
    scene_.bind_shown_models(ctx_, camera_, mission_view_.story_view, layout_.unit_variation);
    step_lap.lap("st.bind");

    const float actor_dt = !scene_.actor_game_clock ? dt_ms
                                              : (time_stopped()
                                                  ? 0.0f : dt_ms * float(ctx_.clock.multiplier(ctx_.clock.speed())));
    scene_.driver.observe(world_, actor_dt, ticked);
    if (!script_actors_.pending.empty()) script_actors_.flush_messages(ctx_, scene_);
    static const bool kFxWallClockOld = std::getenv("OMC_FX_WALL_CLOCK_OLD") != nullptr;
    const float fx_dt_ms = kFxWallClockOld ? dt_s * 1000.0f : actor_dt;
    scene_.cloak_clock_ms += double(actor_dt);
    step_lap.lap("st.driver");
    drain_train_events();
    if (mission_view_.story_view && OMC_ENV_ONCE("OMC_STORY_CLIP_TRACE")) sound_.clip_trace.note(scene_, world_, scene_.cloak_clock_ms);
    tell_noises(scene_, mission_view_.hooks.tell_noise);
    sound_.play_unit_events(ctx_, camera_, ticked, mission_view_.story_view);
    if (ticked) {
        report_alerts(dt_s);
        report_empty_nodes();
    }
    report_command_error();
    if (ticked) message_log_captions();
    messages_.advance(dt_s);

    if (ticked) {
        if (score_by_frame()) observe_score();
        scene_.see_deaths(ctx_, camera_, layout_, sound_, fog_view_);
        if (models_ && ui_store_) {
            scene_.show_hits(ctx_, camera_);
            scene_.show_launches(ctx_, camera_, accum_ms_);
        }
        scene_.show_landings(ctx_, camera_);
        scene_.keep_heal_beams(ctx_);
        scene_.keep_recharge_beams(ctx_);
    }
    scene_.advance_beams(ctx_, dt_s);
    scene_.advance_effect_doodads(fx_dt_ms);
    bind_effect_host();
    if (!script_actors_.points.empty() ||
        !script_actors_.doodad_pending.empty()) script_actors_.flush_points(ctx_, scene_);
    scene_.clear_loose_effects(mission_view_.hooks.effects_cleared);
    scene_.fx_host.take_unit_looks(world_, scene_.driver.actors);
    scene_.fx_host.observe(world_, fx_dt_ms, ticked);
    script_actors_.advance_doodads(fx_dt_ms);
    scene_.show_reactions(ctx_, camera_);
    scene_.bind_swapped_models(ctx_);
    scene_.keep_actor_beams(ctx_, camera_);
    scene_.advance_impacts(ctx_, camera_, accum_ms_, fx_dt_ms);
    scene_.advance_corpses(fx_dt_ms);
    scene_.advance_death_splats(fx_dt_ms);
    judge_match();
    sound_.mix(outcome_ == MatchResult::Outcome::Victory);
    if (outcome_ == MatchResult::Outcome::Victory) sound_.start_victory_music(ctx_, human_race());
    sound_.tick_music(ctx_, dt_s);
    step_lap.lap("st.post");
    emit_scene(scene);
    if (!mem_step_marked_ && render::mem_lap_marks()) {
        render::mem_mark("first step: emit_scene (actors, world models)");
        render::mem_lap_marks() = false;
        mem_step_marked_ = true;
    }
    cam = camera_.control.camera();
    static const bool esc_ends = std::getenv("OMC_ESC_FRAME_ENDS_MATCH") != nullptr;
    return esc_ends ? !in.quit : true;
}

void MeleeGame::drain_train_events() {
    if (order_rules_.train_events.empty()) return;
    for (const TrainEv& ev : order_rules_.train_events) {
        const std::uint32_t host = ev.egg != sim::kNoTarget ? ev.egg : ev.producer;
        if (host >= scene_.driver.actors.size()) continue;
        std::string abil;
        if (!ev.produced.empty()) {
            const auto& mk = order_rules_.production.producers_of(ev.produced);
            for (const data::ProductInfo& pi : mk)
                if (!pi.ability.empty()) { abil = pi.ability; break; }
        }
        if (abil.empty()) continue;
        render::frame_prof_count("abiltrain.raised", 1.0);
        scene_.driver.actors[host].raise("AbilTrain", abil, ev.finish ? "Finish" : "Cancel",
                                   {{"AbilTrainProduced", ev.produced}});
    }
    order_rules_.train_events.clear();
}

}
