#include "omc/app/match_bytes.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>

#include "match/match_internal.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/data/catalog_hash.hpp"
#include "omc/session/session_identity.hpp"
#include "omc/sim/state_fields.hpp"

namespace omc::app {

struct MatchBytes::Held {
    std::optional<CastPolicy> casts;
    PlayerRules rules;
    std::vector<std::size_t> slot_primed, others_primed;
    std::vector<int> own_counter;
    std::size_t autocast_primed = 0;
    int tick_counter = 0, ai_injects = 0;
    bool grants_done = false, rally_done = false;
    std::vector<std::array<ai::BuildItem, 4>> protos;
    StatRecorder statistics;
    int settings_speed = -1;
    bool speed_from_script = false;
    std::vector<sim::VisionGrid> seen;
    std::vector<ReplayFog> fog;
    sim::ScoreKeeper score;
    MatchLog log;
    OrderRules::Saved orders;
    std::vector<ScriptOrders::ScriptBuild> builds;
    std::set<std::pair<std::uint32_t, std::string>> toggled;
    std::map<std::pair<std::uint32_t, std::string>, int> toggle_ready;
    std::unordered_map<std::uint32_t, std::pair<int, int>> paid;
    ScriptOrders::ScriptMergeWait merge_wait;
    bool first_orders = false, player_roads = true;
    std::vector<ScriptActors::Said> said;
    std::vector<std::string> player_names;
    MatchResult::Outcome outcome = MatchResult::Outcome::Ongoing;
    int surrendered = -1;
    MissionCamera script_camera;
    bool story_camera_set = false, story_model_cam_set = false;
    render::CameraControl story_camera;
    float story_fov = 0.0f;
    std::uint32_t story_model_unit = sim::kNoTarget;
    render::Camera story_model_cam;
    std::string story_model_name, caption_text, caption_shown;
    int caption_tick = 0;
    int help_page = 0;
    std::int64_t effects_cleared = 0, tips_made = 0, help_seen_at = -1, help_wanted = -1;
    bool victory_left = false, ended = false;
    std::uint64_t camera_seq = 0, scene_seq = 0, selection_seq = 0;
    std::int64_t alert_seq = 0, chat_seen = 0, joins_seen = 0, room_camera_seq = 0, save_seen = 0;
    std::set<std::int64_t> shown_alerts;
    std::vector<MissionMatch::PendingOrder> pending;
    std::vector<AlertWatcher::Active> alerts;
    std::string voice_key;
    std::int64_t voice_newest = -1;
};

struct MatchBytes::Fields : sim::StateBytes::Fields {
    using sim::StateBytes::Fields::each;

    template <class... T>
    static void written(const T&...) {}
    template <class... T>
    static void left(const T&...) {}

    static void every_member(const MeleeGame& of) {
        const auto& [
            attribute_names_, presentation_, story_scene_, speed_lock_, speed_floor_, touch_, card_source_, ctx_, camera_, order_rules_,
            script_orders_, replay_, armed_, hud_, pointer_, mission_view_, room_floor_, scene_, script_actors_, fog_view_, cfg_, rules_,
            world_, replay_drive_, net_, net_quit_, net_builds_, net_exits_, driver_, cast_policy_, cat_, hud_group_buttons_,
            hud_buttons_, hud_heroes_, hud_heroes_ms_, hud_heroes_units_, hero_types_, hud_empty_group_tab_, hud_ui_, group_page_,
            hud_group_pane_ids_, hud_page_buttons_, layout_, selection_, mouse_x_, mouse_y_, alt_held_, status_trail_life_,
            status_trail_shield_, status_rate_life_, status_rate_shield_, status_trail_tick_, framed_, accum_ms_, models_, ui_store_,
            ground_height_, pick_volumes_, sound_, script_audio_, icons_, warmed_types_, warming_, selection_warm_, portrait_hz_,
            live_portraits_, portrait_async_, mem_step_marked_, warm_foreign_, warm_started_, warm_seen_, warm_pending_, last_portrait_w_,
            last_portrait_h_, card_cache_on_, card_cache_, card_cache_hits_, hud_catalog_, console_tex_, portrait_renderer_,
            hud_authored_, groups_, messages_, match_log_, message_log_window_, score_, flash_ms_, kDoubleClickMs, clock_ms_,
            player_names_, last_chat_line_rows_, last_chat_bar_drawn_, help_glue_, last_help_painted_, last_social_painted_,
            last_chat_panel_painted_, help_close_px_, social_close_px_, last_recall_slot_, last_recall_ms_, outcome_, surrendered_player_,
            stalemate_ticks_, rules_depth_, lead_override_, acting_, remote_act_, action_count_, group_cast_cell_, best_unit_target_pick_,
            every_unit_target_cast_, cues_, prev_num_, held_num_, pause_menu_open_, shell_covers_menu_, shell_covers_replay_banner_, pause_held_,
            end_game_, on_save_, on_load_, on_settings_, on_achievements_, prev_esc_, card_full_selection_] = of;
        written(
            order_rules_, script_orders_, replay_, mission_view_, script_actors_, world_, cast_policy_, match_log_, score_, player_names_,
            outcome_, surrendered_player_);
        left(
            attribute_names_, presentation_, story_scene_, speed_lock_, speed_floor_, touch_, card_source_, ctx_, camera_, armed_, hud_,
            pointer_, room_floor_, scene_, fog_view_, cfg_, rules_, replay_drive_, net_, net_quit_, net_builds_, net_exits_, driver_,
            cat_, hud_group_buttons_, hud_buttons_, hud_heroes_, hud_heroes_ms_, hud_heroes_units_, hero_types_, hud_empty_group_tab_,
            hud_ui_, group_page_, hud_group_pane_ids_, hud_page_buttons_, layout_, selection_, mouse_x_, mouse_y_, alt_held_,
            status_trail_life_, status_trail_shield_, status_rate_life_, status_rate_shield_, status_trail_tick_, framed_, accum_ms_,
            models_, ui_store_, ground_height_, pick_volumes_, sound_, script_audio_, icons_, warmed_types_, warming_, selection_warm_,
            portrait_hz_, live_portraits_, portrait_async_, mem_step_marked_, warm_foreign_, warm_started_, warm_seen_, warm_pending_,
            last_portrait_w_, last_portrait_h_, card_cache_on_, card_cache_, card_cache_hits_, hud_catalog_, console_tex_,
            portrait_renderer_, hud_authored_, groups_, messages_, message_log_window_, flash_ms_, kDoubleClickMs, clock_ms_,
            last_chat_line_rows_, last_chat_bar_drawn_, help_glue_, last_help_painted_, last_social_painted_, last_chat_panel_painted_,
            help_close_px_, social_close_px_, last_recall_slot_, last_recall_ms_, stalemate_ticks_, rules_depth_, lead_override_, acting_,
            remote_act_, action_count_, group_cast_cell_, best_unit_target_pick_, every_unit_target_cast_, cues_, prev_num_, held_num_,
            pause_menu_open_, shell_covers_menu_, shell_covers_replay_banner_, pause_held_, end_game_, on_save_, on_load_, on_settings_,
            on_achievements_, prev_esc_, card_full_selection_);
    }

    static void every_member(const MissionMatch& of) {
        const auto& [
            victory_left, hovered_, game_, objects_, load_, ms_, camera_seq_, anim_seq_, faces_, sounds_held_, voice_held_, face_ms_, face_rest_ms_, store_,
            scene_seq_, ahead_, line_voice_, scene_trace_, voice_, alert_seq_, chat_seen_, joins_seen_, room_camera_seq_, save_seen_, color_seq_,
            shown_alerts_, ground_seen_, selection_seq_, music_seq_, ambience_seq_, ended_, vision_applied_, vision_prev_, pending_orders_, start_sum_] = of;
        written(
            victory_left, ms_, camera_seq_, scene_seq_, alert_seq_, chat_seen_, joins_seen_, room_camera_seq_, save_seen_, shown_alerts_,
            selection_seq_, ended_, pending_orders_, start_sum_, line_voice_);
        left(
            hovered_, game_, objects_, load_, anim_seq_, faces_, sounds_held_, voice_held_, face_ms_, face_rest_ms_, store_, ahead_, scene_trace_, voice_,
            color_seq_, ground_seen_, music_seq_, ambience_seq_, vision_applied_, vision_prev_);
    }

    static void every_member(const Match& of) {
        const auto& [
            cfg_, world_, ais_, research_, ai_research_, cast_policy_, autocast_primed_, slot_primed_, others_primed_, cat_,
            player_catalogs_, players_, replay_drive_, upgrade_fold_new_, start_grants_done_, start_rally_done_, tick_counter_,
            ai_own_period_, ai_own_counter_, ai_paused_, ai_inject_, ai_injects_, inject_abil_, sender_, runner_, localizer_, recorder_,
            feed_, watcher_, nested_, player_rules_, issuer_, not_admitted_, executed_, refused_, sent_] = of;
        written(
            world_, ais_, cast_policy_, autocast_primed_, slot_primed_, others_primed_, start_grants_done_, start_rally_done_,
            tick_counter_, ai_own_counter_, ai_injects_, player_rules_);
        left(
            cfg_, research_, ai_research_, cat_, player_catalogs_, players_, replay_drive_, upgrade_fold_new_, ai_own_period_, ai_paused_,
            ai_inject_, inject_abil_, sender_, runner_, localizer_, recorder_, feed_, watcher_, nested_, issuer_, not_admitted_,
            executed_, refused_, sent_);
    }

    static void every_member(const ReplaySession& of) {
        const auto& [
            log, recorder, statistics, settings_speed, speed_from_script, source, cursor, speeds, total, exact_now, finished, diverged,
            fast, states, seat, view, seek_target, seek_from, reload, base_units, seen, fog, creep_index] = of;
        written(
            statistics, settings_speed, speed_from_script, cursor, speeds, seen, fog);
        left(
            log, recorder, source, total, exact_now, finished, diverged, fast, states, seat, view, seek_target, seek_from, reload,
            base_units, creep_index);
    }

    static void every_member(const OrderRules& of) {
        const auto& [
            kept, morph_as_player, autocast_cache, auto_build_time, build_queue, build, build_verb, producer, producer_pending,
            production, train_tap, train_events, gate_tech, behavior_tags, train_gate_strict, hall_needs_builder, group_self_cast,
            best_unit_pick, morph_upgrade_fold, morph_lock_order, morph_swap_at_data, morph_start_delay, morph_behaviors_sim,
            upgrade_on_create, abil_upgrade_fold, defender_range, timed_burrow, timed_depot] = of;
        written(
            kept);
        left(
            morph_as_player, autocast_cache, auto_build_time, build_queue, build, build_verb, producer, producer_pending, production,
            train_tap, train_events, gate_tech, behavior_tags, train_gate_strict, hall_needs_builder, group_self_cast, best_unit_pick,
            morph_upgrade_fold, morph_lock_order, morph_swap_at_data, morph_start_delay, morph_behaviors_sim, upgrade_on_create,
            abil_upgrade_fold, defender_range, timed_burrow, timed_depot);
    }

    static void every_member(const ScriptActors& of) {
        const auto& [
            said, said_limit, anim_types, pending, messages_applied, points, doodads, doodad_index, doodad_pending, doodad_applied,
            point_applied, point_drawn, doodad_drawn, attach_keys, attach_scaled, attach_hidden] = of;
        written(
            said);
        left(
            said_limit, anim_types, pending, messages_applied, points, doodads, doodad_index, doodad_pending, doodad_applied,
            point_applied, point_drawn, doodad_drawn, attach_keys, attach_scaled, attach_hidden);
    }

    static void every_member(const MissionView& of) {
        const auto& [
            story_wanted, text, objectives_bottom, portrait, marks, tick_hook, presentation, cinematic_skip, conversation_probe, hooks,
            room_pointer, feed, cursor, answer_cursor, now, pointer_was_down, digit_was_down, mouse_was_down, escape_spent, keys_held, keys_let_go,
            story_view, script_camera,
            story_camera_set, story_camera, story_fov, story_model_unit, story_model_cam, story_model_name, story_model_cam_set,
            caption_text, caption_shown, caption_tick, is_mission] = of;
        written(
            hooks, answer_cursor, script_camera, story_camera_set, story_camera, story_fov, story_model_unit, story_model_cam,
            story_model_name, story_model_cam_set, caption_text, caption_shown, caption_tick);
        left(
            story_wanted, text, objectives_bottom, portrait, marks, tick_hook, presentation, cinematic_skip, conversation_probe,
            room_pointer, feed, cursor, now, pointer_was_down, digit_was_down, mouse_was_down, escape_spent, keys_held, keys_let_go, story_view,
            is_mission);
    }

    static void every_member(const MissionHooks& of) {
        const auto& [
            hold, group_follow, script_follow, input, time_held, hand, hand_state, hand_kept, pointer, skippable, talk_by_line, ramps, subtitle_box, subtitle_hidden, terrain_ambience,
            effects_cleared, dialogs_open, bar_on_top, window_covers, portrait_lights, dialog_boxes, unit_cursor, tell_noise, book_ability, cursorable, labelled,
            touch, hears_click, pointer_cursor, labels, wants_key, wants_mouse, wants_look, film_seconds, wants_button, button_lit, room,
            ring_flashes, speaking, room_tick, tips, tutorials, help_darkens, in_mission, tree_button, glossary_button, races_off, unit_model,
            help_page,
            tips_made, help_seen_at, help_wanted, camera_steps, room_part, menu_items, cursor_hidden, cursor_rest, rings_hidden,
            smooth_height, fov_upright] = of;
        written(
            effects_cleared, help_page, tips_made, help_seen_at, help_wanted);
        left(
            hold, group_follow, script_follow, input, time_held, hand, hand_state, hand_kept, pointer, skippable, talk_by_line, ramps, subtitle_box, subtitle_hidden, terrain_ambience, dialogs_open,
            bar_on_top, window_covers, portrait_lights, dialog_boxes, unit_cursor, tell_noise, book_ability, cursorable, labelled, touch, hears_click,
            pointer_cursor, labels, wants_key, wants_mouse, wants_look, film_seconds, wants_button, button_lit, room, ring_flashes, speaking, room_tick, tips,
            tutorials, help_darkens, camera_steps, room_part, menu_items, cursor_hidden, cursor_rest, rings_hidden, smooth_height,
            fov_upright, in_mission, tree_button, glossary_button, races_off, unit_model);
    }

    static void every_member(const AlertWatcher& of) {
        const auto& [fired_, player_, shadows_, active_, overlap_] = of;
        written(active_);
        left(fired_, player_, shadows_, overlap_);
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const ai::BuildItem*) {
        OMC_STATE_FIELDS(
            proto, minerals, gas, build_time, army, count, morph_self, addon_self, morph_bodies, morph_steps, morph_extras,
            morph_finish_beh)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const PlayerRules*) {
        OMC_STATE_FIELDS(
            left_, shared_)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const OrderRules::Saved*) {
        OMC_STATE_FIELDS(
            morph_abil, morph_paid, root_walks, defender_approach, autocast_was_morphing, autocast_off, build_seen, build_baselined)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const OrderRules::RootWalk*) {
        OMC_STATE_FIELDS(
            abil, x, y)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const OrderRules::DefenderApproach*) {
        OMC_STATE_FIELDS(
            x, y, range, ox, oy)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const StatPoint*) {
        OMC_STATE_FIELDS(
            army, mined, gas, bank_minerals, bank_gas, used, limit, workers, actions)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const StatItem*) {
        OMC_STATE_FIELDS(
            start, end, used, limit, name, count, kind, state)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const StatTotals*) {
        OMC_STATE_FIELDS(
            mined, gas, lost_minerals, lost_gas, unspent_minerals, unspent_gas, beats, capped, active_ticks, workers_trained,
            units_trained, units_killed, units_lost, built, razed, structures_lost, army_peak, actions)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const StatPlayer*) {
        OMC_STATE_FIELDS(
            seen, out, points, items, items_dropped, totals)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const StatLog*) {
        OMC_STATE_FIELDS(
            ticks, stride, players, names)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const StatRecorder*) {
        OMC_STATE_FIELDS(
            log_, name_index_, shadow_, live_, events_, kills_, open_, now_, used_, provided_, supply_tick_, supply_, tick_, primed_,
            order_cursor_, action_tick_, action_groups_)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const StatRecorder::Shadow*) {
        OMC_STATE_FIELDS(
            player, kind, live, building, morphing, salvaged, name)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const sim::PlayerScore*) {
        OMC_STATE_FIELDS(
            units_alive, structures_alive, units_produced, units_lost, structures_built, structures_lost, minerals, gas, defeated,
            ever_had_assets)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const sim::ScoreKeeper*) {
        OMC_STATE_FIELDS(
            scores_, shadow_)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const sim::ScoreKeeper::Shadow*) {
        OMC_STATE_FIELDS(
            alive, player, structure, seen)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const MatchLogLine*) {
        OMC_STATE_FIELDS(
            kind, tick, who, text, channel, ink)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const MissionCaption*) {
        OMC_STATE_FIELDS(
            speaker, text, unit, model, animation, start_tick, talking, light, camera, placed, loops, holds, base_holds, base, base_tick)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const MatchLog*) {
        OMC_STATE_FIELDS(
            lines_, on_screen_, added_)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const sim::VisionGrid*) {
        OMC_STATE_FIELDS(
            w_, h_, cell_, bounds_, cells_)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const RememberedBuilding*) {
        OMC_STATE_FIELDS(
            catalog_id, player, x, y, facing, speed, minimap_radius, build_progress, attributes, constructing, flying)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const ScriptOrders::ScriptBuild*) {
        OMC_STATE_FIELDS(
            worker, x, y, unit, abil, time)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const sim::AbilitySpec*) {
        OMC_STATE_FIELDS(
            effect, energy_cost, cooldown, req_attr_mask, exc_attr_mask, require_energy, require_energy_pool, vital_gates, life_cost)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const AutoCastFilter*) {
        OMC_STATE_FIELDS(
            visible, exc_constructing, exc_invulnerable, req_destructible, req_attr, exc_attr, req_plane, exc_plane)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const CastPolicy::Entry*) {
        OMC_STATE_FIELDS(
            unit_id, slot, range, nearest, req_attr, exc_attr, req_energy, point_cast, aoe_radius, aoe_spares_buildings, self_cast, support, acquire_attackers,
            helps_allies, repair, charged, heal_vital, engage_range, cooldown, abil_id, autocast_default_on, autocast_caster_gates,
            autocast_not_behaviors, requires_creep, requires_ground, requires_air, rel_authored, exc_rel, calldown_unit, calldown_count,
            requires_spawner, button_req, instant_self, toggle, autocast_ops, autocast_roots, autocast_filter, target_filter)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const render::Vec3*) {
        OMC_STATE_FIELDS(
            x, y, z)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const render::Camera*) {
        OMC_STATE_FIELDS(
            eye, center, up, fovy, znear, zfar, mirror_x, orthographic, ortho_half_h, ortho_half_w, transparent_clear, clear_black,
            dof_focus, dof_start, dof_end, dof_amount, dof_radius_px, dof_start_near, dof_end_near, shadow_clip, story)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const render::CameraControl*) {
        OMC_STATE_FIELDS(
            focus, distance, yaw, pitch, roll, height_offset, min_distance, max_distance, min_pitch, max_pitch, fovy, znear, zfar,
            shadow_clip, world_up, mirror_x, dof_amount, dof_focus, dof_start, dof_end, dof_start_near, dof_end_near)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const MissionCamera::Glide*) {
        auto& [on, from, to, start, ticks, slow_part] = v;
        io.value(on);
        if (on) all(io, from, to, start, ticks, slow_part);
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const CastPolicy::Variant*) {
        OMC_STATE_FIELDS(effect, entry)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const CastPolicy*) {
        auto& [
            charge_shapes_, charge_kinds_, reduced_, looked_, printed_, flat_shapes_, cat_, button_gate_, command_gate_, toggle_caster_,
            cast_listener_, button_reader_, gate_epoch_, gate_open_, cd_fold_, book_listener_, abils_, ondemand_, effect_abil_, upgrades_,
            variants_, entries_, autocast_cache_, choice_cache_, autocast_toggle_, flag_cache_] = v;
        all(io,
            abils_, ondemand_, effect_abil_, variants_, entries_, autocast_cache_, choice_cache_, autocast_toggle_);
        kept(
            charge_shapes_, charge_kinds_, reduced_, looked_, printed_, cat_, button_gate_, command_gate_, toggle_caster_, cast_listener_,
            button_reader_, gate_epoch_, gate_open_, cd_fold_, book_listener_, flag_cache_, flat_shapes_, upgrades_);
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const sim::MorphExtras*) {
        OMC_STATE_FIELDS(delay_min, delay_max, behaviors_on, behaviors_off)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const ScriptOrders::ScriptMergeWait*) {
        OMC_STATE_FIELDS(tick, unit, abil)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const ScriptActors::Said*) {
        OMC_STATE_FIELDS(to, id, actor, text, doodads)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const MissionMatch::PendingOrder*) {
        OMC_STATE_FIELDS(id, ability, cmd, target, has_point, x, y, queued)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const AlertWatcher::Active*) {
        OMC_STATE_FIELDS(kind, x, y, age)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const sim::Bounds*) {
        OMC_STATE_FIELDS(min_x, min_y, max_x, max_y)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const sim::AbilitySystem*) {
        OMC_STATE_FIELDS(specs)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const StatRecorder::Event*) {
        OMC_STATE_FIELDS(step, player, key, name, count, kind, worker)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const StatRecorder::Open*) {
        OMC_STATE_FIELDS(key, item, name)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const StatRecorder::ActionKey*) {
        OMC_STATE_FIELDS(player, kind, type, target, queued, word)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const StatRecorder::ActionGroup*) {
        OMC_STATE_FIELDS(key, units)
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const ReplayFog*) {
        auto& [units, creep] = v;
        bool has = creep != nullptr;
        all(io, units, has);
        if (!has) return;
        std::vector<std::uint8_t> cells;
        if (creep) cells = *creep;
        io.value(cells);
        if constexpr (!std::is_const_v<V>) creep = std::make_shared<const std::vector<std::uint8_t>>(std::move(cells));
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const MissionCamera*) {
        auto& [glides, standing, saved, has_saved, seen] = v;
        bool stands = standing.has_value();
        render::Vec3 at = standing.value_or(render::Vec3{});
        all(io, glides, stands, at, saved, has_saved, seen);
        if constexpr (!std::is_const_v<V>) standing = stands ? std::optional<render::Vec3>(at) : std::nullopt;
    }

    template <class IO, class V>
    static void each(IO& io, V& v, const Held*) {
        auto& [
            casts, rules, slot_primed, others_primed, own_counter, autocast_primed, tick_counter, ai_injects, grants_done, rally_done,
            protos, statistics, settings_speed, speed_from_script, seen, fog, score, log, orders, builds, toggled, toggle_ready, paid,
            merge_wait, first_orders, player_roads, said, player_names, outcome, surrendered, script_camera, story_camera_set,
            story_model_cam_set, story_camera, story_fov, story_model_unit, story_model_cam, story_model_name, caption_text,
            caption_shown, caption_tick, help_page, effects_cleared, tips_made, help_seen_at, help_wanted, victory_left, ended,
            camera_seq, scene_seq, selection_seq, alert_seq, chat_seen, joins_seen, room_camera_seq, save_seen, shown_alerts, pending, alerts,
            voice_key, voice_newest] = v;
        bool has = casts.has_value();
        io.value(has);
        if (has && casts) io.value(*casts);
        all(io,
            rules, slot_primed, others_primed, own_counter, autocast_primed, tick_counter, ai_injects, grants_done, rally_done, protos,
            statistics, settings_speed, speed_from_script, seen, fog, score, log, orders, builds, toggled, toggle_ready, paid, merge_wait,
            first_orders, player_roads, said, player_names, outcome, surrendered, script_camera, story_camera_set, story_model_cam_set,
            story_camera, story_fov, story_model_unit, story_model_cam, story_model_name, caption_text, caption_shown, caption_tick,
            help_page, effects_cleared, tips_made, help_seen_at, help_wanted, victory_left, ended, camera_seq, scene_seq, selection_seq,
            alert_seq, chat_seen, joins_seen, room_camera_seq, save_seen, shown_alerts, pending, alerts, voice_key, voice_newest);
    }
};

namespace {

constexpr std::uint64_t kMagic = 0x5441545348435441ull;
constexpr std::uint64_t kLayout = 2;

struct Header {
    std::string engine_version, commit, diff_hash;
    bool dirty = false;
    std::uint64_t ruleset = 0, data = 0, start = 0;
    std::int32_t tick = 0;

    bool operator==(const Header& o) const {
        return engine_version == o.engine_version && commit == o.commit && diff_hash == o.diff_hash && dirty == o.dirty && ruleset == o.ruleset &&
               data == o.data && start == o.start;
    }
};

template <class IO, class H>
void each_header(IO& io, H& h) {
    io.value(h.engine_version);
    io.value(h.commit);
    io.value(h.diff_hash);
    io.value(h.dirty);
    io.value(h.ruleset);
    io.value(h.data);
    io.value(h.start);
    io.value(h.tick);
}

Header header_of(const MeleeGame& game, std::uint64_t start) {
    const SessionIdentity now = local_session_identity();
    Header h{now.engine_version, now.commit, now.diff_hash, now.dirty, now.ruleset_hash, 0, start, game.world().tick()};
    if (game.catalog()) h.data = data::sim_data_hash(*game.catalog());
    return h;
}

void put_part(sim::StateOut<MatchBytes::Fields>& out, const std::vector<std::uint8_t>& part) {
    out.number(part.size());
    out.bytes.insert(out.bytes.end(), part.begin(), part.end());
}

}

bool MatchBytes::on() {
    const char* e = std::getenv("OMC_SAVE_STATE");
    return e && *e && *e != '0';
}

std::uint64_t MatchBytes::start_of(const MeleeGame& game, const MissionMatch& mission) {
    std::vector<std::uint8_t> bytes = sim::StateBytes::write(game.world());
    const script::ProgramHash program = script::program_hash(mission.script().runtime().vm().program());
    bytes.insert(bytes.end(), program.begin(), program.end());
    return sim::sum_of(bytes.data(), bytes.size());
}

void MatchBytes::see_as_shown(const MeleeGame& game, Held& to) {
    const int p = game.cfg_.human_player;
    if (p < 0 || std::size_t(p) >= to.seen.size()) return;
    sim::VisionGrid& kept = to.seen[std::size_t(p)];
    const sim::VisionGrid& shown = game.fog_view_.vision;
    if (kept.width() != shown.width() || kept.cells_.size() != shown.cells_.size()) return;
    for (std::size_t k = 0; k < kept.cells_.size(); ++k) kept.cells_[k] = std::max(std::min(kept.cells_[k], sim::Visibility::Explored), shown.cells_[k]);
    if (std::size_t(p) < to.fog.size()) to.fog[std::size_t(p)].look(game.world_, p, kept, game.replay_.creep_index);
}

void MatchBytes::hold(const MeleeGame& game, const MissionMatch& mission, Held& to) {
    const Match& m = game.ctx_.match;
    if (m.cast_policy_) to.casts.emplace(*m.cast_policy_);
    to.rules = m.player_rules_;
    to.slot_primed = m.slot_primed_;
    to.others_primed = m.others_primed_;
    to.own_counter = m.ai_own_counter_;
    to.autocast_primed = m.autocast_primed_;
    to.tick_counter = m.tick_counter_;
    to.ai_injects = m.ai_injects_;
    to.grants_done = m.start_grants_done_;
    to.rally_done = m.start_rally_done_;
    for (const std::unique_ptr<ai::MeleeAI>& a : m.ais_) {
        const ai::MeleeConfig& c = a->config();
        to.protos.push_back({c.army_unit, c.worker_unit, c.producer_unit, c.supply_unit});
    }
    to.statistics = game.replay_.statistics;
    to.settings_speed = game.replay_.settings_speed;
    to.speed_from_script = game.replay_.speed_from_script;
    to.seen = game.replay_.seen;
    to.fog = game.replay_.fog;
    see_as_shown(game, to);
    to.score = game.score_;
    to.log = game.match_log_;
    to.orders = game.order_rules_.kept;
    const ScriptOrders& s = game.script_orders_;
    to.builds = s.builds;
    to.toggled = s.toggled;
    to.toggle_ready = s.toggle_ready;
    to.paid = s.paid;
    to.merge_wait = s.merge_wait;
    to.first_orders = s.first_orders;
    to.player_roads = s.player_roads;
    to.said = game.script_actors_.said_to_the_living(game.ctx_);
    to.player_names = game.player_names_;
    to.outcome = game.outcome_;
    to.surrendered = game.surrendered_player_;
    const MissionView& v = game.mission_view_;
    to.script_camera = v.script_camera;
    to.story_camera_set = v.story_camera_set;
    to.story_model_cam_set = v.story_model_cam_set;
    to.story_camera = v.story_camera;
    to.story_fov = v.story_fov;
    to.story_model_unit = v.story_model_unit;
    to.story_model_cam = v.story_model_cam;
    to.story_model_name = v.story_model_name;
    to.caption_text = v.caption_text;
    to.caption_shown = v.caption_shown;
    to.caption_tick = v.caption_tick;
    to.help_page = v.hooks.help_page;
    to.effects_cleared = v.hooks.effects_cleared;
    to.tips_made = v.hooks.tips_made;
    to.help_seen_at = v.hooks.help_seen_at;
    to.help_wanted = v.hooks.help_wanted;
    if (const HudMenuUi& menu = game.hud_ui_.menu; to.help_wanted < 0 && menu.help_open) {
        to.help_wanted = menu.tip_shown;
        to.help_page = menu.tutorials.page;
    }
    to.victory_left = mission.victory_left;
    to.ended = mission.ended_;
    to.camera_seq = mission.camera_seq_;
    to.scene_seq = mission.scene_seq_;
    to.selection_seq = mission.selection_seq_;
    to.alert_seq = mission.alert_seq_;
    to.chat_seen = mission.chat_seen_;
    to.joins_seen = mission.joins_seen_;
    to.room_camera_seq = mission.room_camera_seq_;
    to.save_seen = mission.save_seen_;
    to.shown_alerts = mission.shown_alerts_;
    to.pending = *mission.pending_orders_;
    to.alerts = game.sound_.alerts.active_;
    to.voice_key = mission.line_voice_.key;
    to.voice_newest = mission.line_voice_.newest;
}

void MatchBytes::give(const Held& from, MeleeGame& game, MissionMatch& mission) {
    Match& m = game.ctx_.match;
    if (m.cast_policy_ && from.casts) *m.cast_policy_ = *from.casts;
    m.player_rules_ = from.rules;
    m.slot_primed_ = from.slot_primed;
    m.others_primed_ = from.others_primed;
    m.ai_own_counter_ = from.own_counter;
    m.autocast_primed_ = from.autocast_primed;
    m.tick_counter_ = from.tick_counter;
    m.ai_injects_ = from.ai_injects;
    m.start_grants_done_ = from.grants_done;
    m.start_rally_done_ = from.rally_done;
    for (std::size_t i = 0; i < from.protos.size() && i < m.ais_.size(); ++i) {
        ai::MeleeConfig& c = m.ais_[i]->config();
        c.army_unit = from.protos[i][0];
        c.worker_unit = from.protos[i][1];
        c.producer_unit = from.protos[i][2];
        c.supply_unit = from.protos[i][3];
    }
    ReplaySession& r = game.replay_;
    r.statistics = from.statistics;
    r.settings_speed = from.settings_speed;
    r.speed_from_script = from.speed_from_script;
    r.seen = from.seen;
    r.fog = from.fog;
    r.cursor = r.source.orders.size();
    r.speeds = r.source.speeds.size();
    game.score_ = from.score;
    game.match_log_ = from.log;
    game.order_rules_.kept = from.orders;
    game.order_rules_.gate_tech = OrderRules::GateTech{};
    ScriptOrders& s = game.script_orders_;
    s.builds = from.builds;
    s.toggled = from.toggled;
    s.toggle_ready = from.toggle_ready;
    s.paid = from.paid;
    s.merge_wait = from.merge_wait;
    s.first_orders = from.first_orders;
    s.player_roads = from.player_roads;
    game.player_names_ = from.player_names;
    game.outcome_ = from.outcome;
    game.surrendered_player_ = from.surrendered;
    MissionView& v = game.mission_view_;
    v.cursor = r.log.mission.samples.size();
    v.answer_cursor = r.log.mission.attach_answers.size();
    v.script_camera = from.script_camera;
    v.story_camera_set = from.story_camera_set;
    v.story_model_cam_set = from.story_model_cam_set;
    v.story_camera = from.story_camera;
    v.story_fov = from.story_fov;
    v.story_model_unit = from.story_model_unit;
    v.story_model_cam = from.story_model_cam;
    v.story_model_name = from.story_model_name;
    v.caption_text = from.caption_text;
    v.caption_shown = from.caption_shown;
    v.caption_tick = from.caption_tick;
    v.hooks.help_page = from.help_page;
    v.hooks.effects_cleared = from.effects_cleared;
    v.hooks.tips_made = from.tips_made;
    v.hooks.help_seen_at = from.help_seen_at;
    v.hooks.help_wanted = from.help_wanted;
    mission.victory_left = from.victory_left;
    mission.ended_ = from.ended;
    mission.camera_seq_ = from.camera_seq;
    mission.scene_seq_ = mission.ms_->scene().path.empty() ? from.scene_seq : 0;
    mission.selection_seq_ = from.selection_seq;
    mission.alert_seq_ = from.alert_seq;
    mission.chat_seen_ = from.chat_seen;
    mission.joins_seen_ = from.joins_seen;
    mission.room_camera_seq_ = from.room_camera_seq;
    mission.save_seen_ = from.save_seen;
    mission.shown_alerts_ = from.shown_alerts;
    *mission.pending_orders_ = from.pending;
    game.sound_.alerts.active_ = from.alerts;
    mission.line_voice_.key = from.voice_key;
    mission.line_voice_.newest = from.voice_newest;
    game.snapshot_positions(game.scene_.curr_pos);
    game.script_actors_.say_again(game.ctx_, game.scene_, from.said);
}

std::vector<std::uint8_t> MatchBytes::write(const MeleeGame& game, const MissionMatch& mission, std::string& why) {
    const std::vector<std::uint8_t> world = sim::StateBytes::write(game.world());
    std::vector<std::uint8_t> script;
    if (world.empty()) why = "the world is in a step";
    if (!mission.start_sum_) why = "the start of the mission is unknown";
    if (world.empty() || !mission.start_sum_ || !mission.script().save_state(script, why)) return {};
    Held held;
    hold(game, mission, held);
    sim::StateOut<Fields> out;
    out.number(kMagic);
    out.number(kLayout);
    const Header header = header_of(game, mission.start_sum_);
    each_header(out, header);
    out.value(held);
    put_part(out, world);
    put_part(out, script);
    put_part(out, mission.script().save_rest());
    sim::put_sum(out.bytes);
    return std::move(out.bytes);
}

bool MatchBytes::read(MeleeGame& game, MissionMatch& mission, const std::vector<std::uint8_t>& bytes) {
    if (!mission.start_sum_ || !sim::sum_good(bytes.data(), bytes.size())) return false;
    sim::StateIn<Fields> in(bytes.data(), bytes.data() + bytes.size() - 8);
    if (in.number() != kMagic || in.number() != kLayout) return false;
    Header header;
    each_header(in, header);
    if (!(header == header_of(game, mission.start_sum_)) || header.tick != game.replay_.total) return false;
    Held held;
    if (game.cast_policy_) held.casts.emplace(*game.cast_policy_);
    in.value(held);
    std::array<std::vector<std::uint8_t>, 3> parts;
    for (std::vector<std::uint8_t>& part : parts) in.plain(part);
    if (!in.ended()) return false;
    const sim::World before = game.world_;
    std::string why;
    if (!sim::StateBytes::read(game.world_, parts[0])) return false;
    if (!mission.script().restore_state(parts[1], why) || !mission.script().restore_rest(parts[2])) {
        game.world_ = before;
        return false;
    }
    give(held, game, mission);
    return true;
}

}
