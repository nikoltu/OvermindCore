#include "omc/app/front_end.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/app/campaign_shelf.hpp"
#include "omc/app/map_doodads.hpp"
#include "omc/app/plan_hand.hpp"
#include "omc/app/race_melee_setup.hpp"
#include "omc/app/shipping_wiring.hpp"
#include "omc/campaign/mission_natives_state.hpp"
#include "omc/data/audio.hpp"
#include "omc/render/creep_layer.hpp"
#include "omc/core/frame_prof.hpp"

#include "front_end_internal.hpp"

namespace omc::app {

using sim::Fixed;

namespace {

Fixed Fx(float v) { return Fixed::from_ratio(int(std::lround(double(v) * 64.0)), 64); }

}

static bool arena_sites(const ArenaMap& m, const std::vector<MeleeSlot>& slots, std::vector<const ArenaMap::Base*>& out) {
    out.clear();
    if (slots.size() < 2 || slots.size() > 4 || m.players.size() < 2) return false;
    if (slots.size() == 2) {
        out = {&m.players[0].main, &m.players[1].main};
        return true;
    }
    const ArenaMap::Base* side_sites[2][2] = {{&m.players[0].main, &m.players[0].natural}, {&m.players[1].main, &m.players[1].natural}};
    int used[2] = {0, 0};
    std::vector<std::pair<int, int>> key_side;
    for (std::size_t p = 0; p < slots.size(); ++p) {
        const int key = slots[p].team >= 0 ? slots[p].team : -(int(p) + 2);
        int side = -1;
        for (const auto& ks : key_side)
            if (ks.first == key) side = ks.second;
        if (side < 0) {
            side = key_side.empty() ? 0 : (key_side.size() == 1 ? 1 : (used[1] < used[0] ? 1 : 0));
            key_side.emplace_back(key, side);
        }
        if (used[side] >= 2) side = 1 - side;
        out.push_back(side_sites[side][used[side]++]);
    }
    return true;
}

bool FrontEnd::begin_match() {
    MatchStart st;
    for (int i = 0; i < int(StartStage::Count); ++i)
        if (!run_start_stage(st, StartStage(i))) return false;
    return true;
}

void FrontEnd::load_neutrals(const MatchStart& st, std::size_t part, std::size_t parts) {
    if (load_plan_old()) {
        for (const sim::Unit& n : st.setup.neutrals)
            if (!n.catalog_id.empty()) models_.ensure(store_, n.catalog_id);
        return;
    }
    std::vector<std::string> types, want;
    std::set<std::string> seen;
    for (const sim::Unit& n : st.setup.neutrals)
        if (!n.catalog_id.empty() && seen.insert(n.catalog_id).second) types.push_back(n.catalog_id);
    for (std::size_t i = types.size() * part / parts; i < types.size() * (part + 1) / parts; ++i) want.push_back(types[i]);
    models_.ensure_all(store_, want, MeleeModels::memory_limit());
    for (const std::string& t : want) ++(models_.model_for(t) ? load_.load_plan.warmed : load_.load_plan.missing);
}

bool FrontEnd::run_start_stage(MatchStart& st, StartStage stage) {
    const bool made = st.game != nullptr;
    if (made) {
        skirmish_.swap(st.game);
        campaign_.mission_match.swap(st.mission);
    }
    const bool ok = start_stage(st, stage);
    if (ok && stage >= StartStage::Game && stage < StartStage::Finish) {
        skirmish_.swap(st.game);
        campaign_.mission_match.swap(st.mission);
    }
    return ok;
}

bool FrontEnd::start_setup(MatchStart& st) {
    load_.match_error.clear();
    st.synthetic = load_.api_map_bytes.empty() && mission_path_now().empty() &&
                           (setup_.sel_map <= 0 || setup_.sel_map >= int(setup_.maps.size()) || setup_.maps[setup_.sel_map].path.empty());
    load_.match_map_path = !mission_path_now().empty() && load_.api_map_bytes.empty()
                          ? mission_path_now()
                          : (st.synthetic || !load_.api_map_bytes.empty() ? std::string() : setup_.maps[setup_.sel_map].path);
    load_.invalidate_map_if_changed(load_.match_map_path);
    campaign_.mission_match.reset();
    st.mission_path = mission_path_now();
    st.saved_mission = recordings_.replay_pending && recordings_.replay_log_pending.has_mission;
    campaign_.resumed_decided = false;
    campaign_.bank_failure_shown = false;
    campaign_.purchases_kept = 0;
    campaign_.purchase_wait_ms = 0.0f;
    st.mission_world = !st.synthetic && (!recordings_.replay_pending || st.saved_mission) && load_.api_map_bytes.empty() &&
                               is_mission_map_path(st.mission_path) && !mission_match_old();
    if (st.mission_path.empty() && setup_.sel_map > 0 && std::size_t(setup_.sel_map) < setup_.maps.size() && setup_.maps[std::size_t(setup_.sel_map)].casc)
        st.mission_path = setup_.maps[std::size_t(setup_.sel_map)].path;
    st.revision = recordings_.replay_pending ? replay_rules_revision(recordings_.replay_log_pending) : sim::kSimulationRevision;
    {
        std::array<int, 16> none;
        none.fill(-1);
        set_map_team_slots(none);
    }

    if (!(st.synthetic ? start_on_arena(st) : start_on_map(st))) return false;
    for (const MeleeSlot& sl : lobby_.slots) {
        const RaceUnits u = race_units(sl.race);
        for (const char* tok : {u.hall, u.worker, u.producer, u.supply, u.army})
            models_.ensure(store_, tok);
    }
    return true;
}

bool FrontEnd::start_on_arena(MatchStart& st) {
    load_.match_any_pair = false;
    data::Production prod;
    prod.build(cat_);
    std::vector<const ArenaMap::Base*> sites;
    if (!arena_) {
        load_.match_error = "no map selected";
        load_.worker.on_frame([this] { router_.replace(lobby_.setup_screen); });
        return false;
    }
    if (!arena_sites(*arena_, lobby_.slots, sites)) {
        load_.match_error = "the built-in arena seats 2 to 4 players (its two mains and two naturals); this st.setup has " +
                       std::to_string(lobby_.slots.size());
        load_.worker.on_frame([this] { router_.replace(lobby_.setup_screen); });
        return false;
    }
    for (std::size_t p = 0; p < lobby_.slots.size(); ++p) {
        const MeleeProtos pr = race_protos(cat_, lobby_.slots[p].race);
        const ArenaMap::Base& base = *sites[p];
        MeleePlayerSetup ps;
        ps.team = lobby_.slots[p].team;
        ps.start = {Fx(base.town.x), Fx(base.town.y)};
        ps.town_hall = pr.hall;
        ps.town_hall_facing = pr.hall_facing;
        ps.worker = pr.worker;
        ps.worker_count = pr.worker_count;
        ps.worker_offsets = pr.worker_offsets;
        ps.start_extras = pr.start_extras;
        ps.mineral_field = pr.mineral;
        ps.geyser_field = pr.geyser;
        for (const ArenaMap::Resource& res : base.resources) {
            if (res.kind == ArenaMap::ResourceKind::Mineral)
                ps.mineral_positions.push_back({Fx(res.position.x), Fx(res.position.y)});
            else if (res.kind == ArenaMap::ResourceKind::Geyser)
                ps.geyser_positions.push_back({Fx(res.position.x), Fx(res.position.y)});
        }
        ps.producer = pr.producer;
        ps.supply_unit = pr.supply;
        ps.army_unit = pr.army;
        ps.start_minerals = pr.start_minerals;
        ps.food_ceiling = pr.food_ceiling;
        apply_race_costs(ps, cat_, lobby_.slots[p].race, prod);
        st.setup.players.push_back(ps);
    }
    st.ground = &arena_->ground;
    st.map_w = arena_->width;
    st.map_h = arena_->height;
    st.nav = &arena_->nav;
    return true;
}

int FrontEnd::mission_level(const MatchStart& st) const {
    if (st.saved_mission) return recordings_.replay_log_pending.mission.difficulty;
    return campaign_.camp_active ? campaign_.camp_difficulty : plan_level();
}

bool FrontEnd::start_on_map(MatchStart& st) {
    for (int phase = 0; phase < kMapPhases; ++phase) {
        if (!build_real_map_phase(phase)) {
            load_.worker.on_frame([this] { router_.replace(lobby_.setup_screen); });
            return false;
        }
        static const char* const kPhase[] = {"map: phase 0 (archive, terrain)", "map: phase 1", "map: phase 2", "map: phase 3", "map: phase 4", "map: phase 5"};
        render::mem_mark(kPhase[phase]);
    }
    const std::uint64_t start_seed = recordings_.replay_pending ? recordings_.replay_log_pending.seed : (load_.match_seed ? load_.match_seed : MeleeGameConfig{}.seed);
    const bool any_pair = recordings_.replay_pending ? recordings_.replay_log_pending.any_start_pair : true;
    load_.match_any_pair = any_pair && lobby_.slots.size() == 2 && map_melee_any_pair_rule(*load_.real_map);
    if (st.mission_world) {
        const int level = mission_level(st);
        if (!placed_level_old()) formats::settle_level(load_.real_map->objects, level > 0 ? level : 2);
        st.setup = mission_setup_for_map(*load_.real_map, cat_);
    } else if (lobby_.slots.size() == 2 && lobby_.slots[0].team == -1 && lobby_.slots[1].team == -1) {
        st.setup = melee_setup_for_map(*load_.real_map, cat_, lobby_.slots[0].race, lobby_.slots[1].race, -1, 8, start_seed, any_pair, st.revision);
    } else {
        try {
            st.setup = melee_setup_for_map(*load_.real_map, cat_, lobby_.slots, -1, 8, start_seed, any_pair, st.revision);
        } catch (const std::exception& e) {
            load_.match_error = std::string("this map cannot seat the st.setup: ") + e.what();
            load_.worker.on_frame([this] { router_.replace(lobby_.setup_screen); });
            return false;
        }
    }
    load_.ground_cuts.restore();
    load_.ground_cuts.ground = &load_.real_ground;
    load_.ground_cuts.roads = &load_.real_roads;
    st.ground = &load_.real_ground;
    st.map_w = float(load_.real_map->width);
    st.map_h = float(load_.real_map->height);
    st.nav = &load_.real_map->nav;
    st.setup.body_cells = load_.real_map->cells_of_bodies();
    st.placement = &load_.real_map->placement;
    if (load_.real_map->info.has_players) {
        std::array<int, 16> slots;
        slots.fill(-1);
        for (std::size_t pid = 1; pid < 16; ++pid) slots[pid - 1] = int(load_.real_map->info.player_color[pid]);
        set_map_team_slots(slots);
    }
    if (load_.real_map->info.has_playable_area()) {
        st.playable_x0 = float(load_.real_map->info.playable_x0);
        st.playable_y0 = float(load_.real_map->info.playable_y0);
        st.playable_x1 = float(load_.real_map->info.playable_x1);
        st.playable_y1 = float(load_.real_map->info.playable_y1);
    }
    return true;
}

MeleeGameConfig FrontEnd::game_config(const MatchStart& st) const {
    MeleeGameConfig cfg;
    cfg.human_player = st.mission_world ? 0 : melee_human_player(lobby_.slots);
    cfg.mission = st.mission_world;
    cfg.sim_revision = st.revision;
    if (recordings_.replay_pending) cfg.seed = recordings_.replay_log_pending.seed;
    else if (load_.match_seed) cfg.seed = load_.match_seed;
    if (!recordings_.replay_pending) cfg.ai_difficulty = settings_.ai_difficulty();
    if (!recordings_.replay_pending) {
        const std::vector<int> rungs = melee_slot_difficulties(lobby_.slots);
        for (int r : rungs)
            if (r > 0) cfg.slot_difficulty = rungs;
    } else if (recordings_.replay_log_pending.has_difficulty) {
        cfg.ai_difficulty = recordings_.replay_log_pending.ai_difficulty;
        cfg.slot_difficulty.assign(recordings_.replay_log_pending.slot_difficulty.begin(), recordings_.replay_log_pending.slot_difficulty.end());
    }
    return cfg;
}

void FrontEnd::start_game(const MatchStart& st) {
    MeleeGameConfig cfg = game_config(st);
    net_config(cfg);
    render::mem_mark("match: st.setup chosen, race models");
    skirmish_ = std::make_unique<MeleeGame>(cfg);
    render::mem_mark("match: MeleeGame constructed");
    if (load_.real_map && !st.mission_world && !recordings_.replay_pending && is_mission_map_path(st.mission_path) && !std::getenv("OMC_MISSION_TEXT_OLD")) {
        std::shared_ptr<MissionOverlay> mo = MissionOverlay::open(store_, cat_, st.mission_path);
        if (mo) {
            skirmish_->set_mission_text([mo](int tick) {
                mo->advance_to(tick);
                return mo->text();
            });
            render::mem_mark("match: mission script started");
        }
    }
    if (!recordings_.replay_pending || recordings_.resume_pending) apply_settings_to_match();
    else skirmish_->settings_speed(settings_.game_speed(), true);
    skirmish_->set_ground_fog(ground_fog_);
    skirmish_->set_reveal_map(reveal_map_);
    if (load_.real_map && !load_.real_map->info.fog_type.empty()) skirmish_->set_fog_type(load_.real_map->info.fog_type);
    if (double_click_ms_ > 0.0) skirmish_->set_double_click_ms(double_click_ms_);
    if (console_renderer_) skirmish_->set_console_renderer(console_renderer_);
    if (portrait_renderer_) skirmish_->set_portrait_renderer(portrait_renderer_);
    skirmish_->set_ui_storage(&store_);
    skirmish_->mission_hooks().unit_model = [this](const std::string& unit, int w, int h, float ms, float turn) { return planet_window_unit(unit, w, h, ms, turn); };
    if (cfg.human_player >= 0 && skirmish_->player_name(cfg.human_player).empty()) skirmish_->set_player_name(cfg.human_player, settings_.profile_name());
    finish_match_setup();
    skirmish_->set_build_verb(sim::BuildVerb::Committed);
    skirmish_->register_creep_masks(cat_);
    skirmish_->set_creep_diffuse(render::resolve_creep_diffuse(store_));
    if (load_.real_map && !std::getenv("OMC_CREEP_CORE_TEXTURE"))
        if (auto v = cat_.scalar("CTerrain", load_.real_map->tileset, "CreepBaseTexture"); v && !v->empty()) {
            std::string rel = *v;
            for (char& c : rel)
                if (c == '\\') c = '/';
            skirmish_->set_creep_diffuse(rel);
        }
}

void FrontEnd::give_map_heights(MatchStart& st) {
    st.tiers = formats::tier_heights(*load_.real_map);
    st.z_offset = formats::engine_z_offset(*load_.real_map);
    skirmish_->set_tier_heights(st.tiers);
    {
        std::vector<sim::Fixed> level_h;
        for (float f : st.tiers) level_h.push_back(sim::Fixed::from_double(double(f)));
        skirmish_->world().set_level_heights(std::move(level_h));
    }
    skirmish_->set_air_floor(formats::air_floor_z(*load_.real_map));
    std::uint32_t gw = 0, gh = 0;
    std::vector<float> gh_grid = !load_.real_map->cliff.empty() ? formats::bake_ground_heights_vertex(*load_.real_map, gw, gh)
                                                                 : formats::bake_ground_heights(*load_.real_map, gw, gh);
    raise_bridge_decks(cat_, *load_.real_map, gh_grid, gw, gh, false);
    if (!gh_grid.empty()) skirmish_->set_ground_heights(std::move(gh_grid), gw, gh);
    if (!load_.real_map->cliff.empty()) {
        const float voff = st.z_offset;
        const std::uint32_t vw = load_.real_map->cliff.width + 1, vh = load_.real_map->cliff.height + 1;
        std::vector<float> vgrid(std::size_t(vw) * vh, 0.0f);
        for (std::uint32_t r = 0; r < vh; ++r)
            for (std::uint32_t c = 0; c < vw; ++c) vgrid[std::size_t(r) * vw + c] = formats::vertex_ground_z(*load_.real_map, st.tiers, voff, c, r);
        if (const char* box = std::getenv("OMC_GROUND_TRACE")) load_.trace_heights(box, voff);
        raise_bridge_decks(cat_, *load_.real_map, vgrid, vw, vh, true);
        skirmish_->set_vertex_heights(std::move(vgrid), vw, vh);
    }
    skirmish_->set_minimap_image(load_.real_map->minimap_rgba, load_.real_map->minimap_w,
                                 load_.real_map->minimap_h);
}

void FrontEnd::start_world(MatchStart& st) {
    skirmish_->setup(st.setup, &models_, st.ground, st.map_w, st.map_h, st.nav, st.placement, st.playable_x0,
                     st.playable_y0, st.playable_x1, st.playable_y1);
    render::mem_mark("match: MeleeGame::st.setup (world, nav, actors)");
    static const bool mission_camera_old = std::getenv("OMC_MISSION_CAMERA_OLD") != nullptr;
    if (load_.real_map && load_.real_map->scripted_camera.found && (!st.mission_world || mission_camera_old) && !std::getenv("OMC_NO_MAP_CAMERA")) {
        const formats::ScriptedCamera& sc = load_.real_map->scripted_camera;
        render::CameraControl& cc = skirmish_->camera_control();
        cc.distance = sc.distance;
        cc.max_distance = std::max(cc.max_distance, sc.distance);
        cc.min_distance = std::min(cc.min_distance, sc.distance);
        cc.pitch = sc.pitch_deg * render::kDegToRad;
        cc.fovy = sc.fov_deg * render::kDegToRad;
        cc.yaw = -1.5707963f + (sc.yaw_deg - 180.0f) * render::kDegToRad;
        cc.height_offset = 0.0f;
    }
}

void FrontEnd::start_mission_script(const MatchStart& st) {
    if (load_.real_map && !campaign::native_switch("OMC_AMBIENCE_TERRAIN_OLD")) skirmish_->mission_hooks().terrain_ambience = data::terrain_ambience(cat_, load_.real_map->tileset);
    if (!load_.real_map || !st.mission_world) return;
    skirmish_->name_mission_player(recordings_.replay_pending ? &recordings_.replay_log_pending : nullptr, settings_.profile_name());
    scene_films_prepare();
    campaign_.mission_match = MissionMatch::open(store_, cat_, st.mission_path, load_.real_map->objects, *skirmish_,
                                        mission_level(st), mission_start());
    if (!campaign_.mission_match) skirmish_->drop_mission_record();
    if (campaign_.mission_match) {
        std::shared_ptr<MissionMatch> mm = campaign_.mission_match;
        if (campaign_.camp_active) read_achievements();
        awards_fresh_ = true;
        skirmish_->set_tick_hook([mm](int tick) { mm->on_tick(tick); });
        skirmish_->set_mission_text([mm](int) { return mm->text(); });
        skirmish_->set_speed_lock([mm] { return mm->script().runtime().speed_locked(); });
        skirmish_->set_speed_floor([mm] { return mm->script().natives().speed_minimum; });
        render::mem_mark("match: mission script bound to the match world");
    }
}

void FrontEnd::start_scenery(const MatchStart& st) {
    if (!load_.real_map) return;
    skirmish_->set_water(&load_.real_water, load_.real_water_rgba);
    if (const std::vector<std::uint8_t>* wx = load_.real_map->game_data_file("WaterData.xml")) skirmish_->set_map_water_xml(*wx);
    skirmish_->set_script_ground_target(&load_.ground_cuts, water_region_types(load_.real_map->water), formats::engine_z_offset(*load_.real_map));
    skirmish_->set_roads(&load_.real_roads);
    load_.settle_doodads(cat_, st.tiers, st.z_offset);
    if (std::getenv("OMC_SHORELINE") && !std::getenv("OMC_NO_SHORELINE")) load_.add_shoreline(store_);
    skirmish_->set_doodads(&load_.real_doodads);
    load_.scatter_fluff(cat_, st.tiers, st.z_offset);
    skirmish_->set_fluff(&load_.real_fluff);
    if (std::getenv("OMC_ENV_TRACE"))
        std::fprintf(stderr, "bounds: map %u x %u cells, camera l %d b %d r %d t %d (has %d)\n", load_.real_map->cell_width(), load_.real_map->cell_height(),
                     int(load_.real_map->info.camera_left), int(load_.real_map->info.camera_bottom), int(load_.real_map->info.camera_right), int(load_.real_map->info.camera_top),
                     int(load_.real_map->info.has_camera_bounds));
    if (load_.real_map->info.has_camera_bounds) {
        skirmish_->set_camera_bounds_x(float(load_.real_map->info.camera_left), float(load_.real_map->info.camera_right));
        skirmish_->set_camera_bounds_y(float(load_.real_map->info.camera_bottom));
    }
    skirmish_->set_cliffs(&load_.real_cliffs.instances, load_.ground_piece_region);
    prepare_match_models(*skirmish_);
}

void FrontEnd::read_upgrades_ahead() {
    if (research_up_ && research_up_->roots() == cat_.mission_roots()) return;
    load_.upgrades_ahead = std::async(std::launch::async, [&store = store_, roots = cat_.mission_roots()] {
        auto made = std::make_unique<data::UpgradeCatalog>();
        try {
            if (roots.empty()) made->load_melee(store);
            else made->load_roots(store, roots);
        } catch (const std::exception&) {
        }
        return made;
    });
}

void FrontEnd::start_upgrades() {
    if (research_up_ && research_up_->roots() == cat_.mission_roots()) return;
    if (load_.upgrades_ahead.valid()) {
        research_up_ = load_.upgrades_ahead.get();
        if (research_up_->roots() == cat_.mission_roots()) return;
    }
    research_up_ = std::make_unique<data::UpgradeCatalog>();
    try {
        if (cat_.mission_roots().empty()) research_up_->load_melee(store_);
        else research_up_->load_roots(store_, cat_.mission_roots());
    } catch (const std::exception&) {
    }
}

void FrontEnd::start_rules(MatchStart& st) {
    std::vector<Race> races;
    for (const MeleeSlot& sl : lobby_.slots) races.push_back(sl.race);
    render::mem_mark("match: doodads, cliffs, research catalog");
    apply_shipping_wiring(*skirmish_, cat_, research_up_.get(), &st.setup, &races);
    render::mem_mark("match: shipping wiring");
    if (portrait_full_rate_) skirmish_->set_portrait_hz(0.0f);
    load_.worker.on_frame([this] { apply_performance_settings(); });
    for (std::size_t p = 0; p < lobby_.slots.size(); ++p) {
        const RaceUnits u = race_units(lobby_.slots[p].race);
        skirmish_->set_spawn_models(int(p), models_.model_for(u.worker), models_.model_for(u.army),
                                    models_.model_for(u.producer));
    }
}

bool FrontEnd::start_finish(const MatchStart& st) {
    if (st.saved_mission && !campaign_.mission_match) {
        leave_rerun("The script of this mission could not be started.");
        return false;
    }
    story_begin();
    if (!recordings_.replay_pending || recordings_.resume_pending) campaign_.last_mission = st.mission_world ? LastMission{st.mission_path, campaign_.camp_pick, campaign_.camp_active, campaign_.camp_sel} : LastMission{};
    if (!shell_v1() && !shell::save_window_old()) {
        skirmish_->set_pause_actions([this] { recordings_.save_window = SaveWindow::Save; }, [this] { recordings_.save_window = SaveWindow::Load; });
    } else skirmish_->set_pause_actions([this] {
        const bool mission = mission_running();
        const bool ok = !save_game().empty();
        if (ok || !mission) skirmish_->show_save_result(ok);
    }, [this] { recordings_.load_pending_path = newest_save(); });
    skirmish_->set_mission_match(campaign_.mission_match != nullptr);
    campaign_.end_choice = EndGameChoice::None;
    skirmish_->end_page().level = campaign_.camp_difficulty;
    if (offers_end_game(campaign_.mission_match && campaign_.camp_active && campaign_.picked(), recordings_.replay_pending && !recordings_.resume_pending, campaign_.story_match))
        skirmish_->set_end_game_action([this](EndGameChoice choice) { campaign_.end_choice = choice; });
    if (!shell_v1()) skirmish_->set_pause_settings_action([this] { settings_from_match_ = true; });
    lobby_.countdown_ms = 0.0f;
    if (recordings_.replay_pending) {
        if (!start_replay()) return true;
    } else {
        if (router_.top() == ScreenId::Loading) router_.follow("load complete");
        else router_.replace(ScreenId::InGame);
        if (lobby_.start_countdown && !campaign_.mission_match && !lobby_.net_match) lobby_.countdown_ms = kCountdownMs;
        if (campaign_.mission_match) {
            const bool room = is_story_map(store_, load_.match_map_path) && !campaign::native_switch("OMC_ROOM_AUTOSAVE_OLD");
            forget_left_game();
            autosave(room ? "room" : "start");
        }
    }
    net_attach();
    return true;
}

bool FrontEnd::start_replay() {
    skirmish_->begin_replay(recordings_.replay_log_pending);
    recordings_.replay_pending = false;
    if (recordings_.resume_pending) {
        recordings_.resume_pending = false;
        if (campaign_.mission_match) {
            campaign_.rerun.start(*skirmish_, campaign_.mission_match.get(), recordings_.replay_log_pending);
            if (campaign_.camp_active && !campaign_shelf_old()) campaign_.rerun.before_live([this] {
                campaign_.read_flows(store_);
                if (campaign_.camp_sel < 0 || std::size_t(campaign_.camp_sel) >= campaign_.camp_flows.size()) return true;
                return bring_campaign(campaign_, campaign_.camp_flows[std::size_t(campaign_.camp_sel)], recordings_.replay_log_pending.mission.banks);
            });
            return false;
        }
        skirmish_->run_replay_to_end();
        if (skirmish_->replay_diverged()) fx_.warn("This saved game no longer plays the same way as when it was saved.");
        skirmish_->resume_live();
        drop_kept_before_load();
        if (router_.top() == ScreenId::Loading) router_.follow("load complete");
        else router_.replace(ScreenId::InGame);
    } else {
        if (const char* warning = replay_revision_warning(recordings_.replay_log_pending)) fx_.warn(warning);
        if (router_.top() == ScreenId::Loading) router_.follow("replay load complete");
        else router_.replace(ScreenId::ReplayControls);
    }
    return true;
}

static bool mission_before_rules_old() {
    static const bool kOld = campaign::native_switch("OMC_MISSION_BEFORE_RULES_OLD");
    return kOld;
}

bool FrontEnd::start_stage(MatchStart& st, StartStage stage) {
    switch (stage) {
        case StartStage::Setup: return start_setup(st);
        case StartStage::Units: load_neutrals(st, 0, 1); break;
        case StartStage::Game:
            start_game(st);
            if (load_.real_map) give_map_heights(st);
            break;
        case StartStage::World: start_world(st); break;
        case StartStage::Mission:
            if (mission_before_rules_old()) start_mission_script(st);
            break;
        case StartStage::Doodads: start_scenery(st); break;
        case StartStage::Upgrades: start_upgrades(); break;
        case StartStage::Rules:
            start_rules(st);
            if (!mission_before_rules_old()) start_mission_script(st);
            break;
        case StartStage::Finish: return start_finish(st);
        default: break;
    }
    return true;
}

}
