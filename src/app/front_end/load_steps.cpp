#include "omc/app/front_end.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <set>

#include "front_end_internal.hpp"
#include "omc/app/unit_pictures.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/platform/file.hpp"

namespace omc::app {

namespace {

bool own_units_have_pictures(const MeleeGame& game, MeleeModels& models, casc::Storage& store, const MatchStart* start, const std::vector<formats::PlacedDoodad>& around) {
    static const bool old = std::getenv("OMC_LOAD_PICTURES_OLD") != nullptr;
    if (old || !unit_pictures()) return true;
    using Clock = std::chrono::steady_clock;
    constexpr auto kLongest = std::chrono::seconds(6);
    static const MatchStart* waiting = nullptr;
    static Clock::time_point since;
    if (waiting != start) {
        waiting = start;
        since = Clock::now();
    }
    static const bool slices_old = std::getenv("OMC_UPLOAD_SLICES_OLD") != nullptr;
    std::set<const formats::Model*> own;
    for (const sim::Unit& u : game.world().units())
        if (u.alive && int(u.player) == game.human_player() && !u.catalog_id.empty())
            if (const formats::Model* m = models.model_for(u.catalog_id)) own.insert(m);
    if (!slices_old && game.mission()) {
        for (const sim::Unit& u : game.world().units())
            if (u.alive && !u.catalog_id.empty())
                if (const formats::Model* m = models.model_for(u.catalog_id)) own.insert(m);
        for (const formats::PlacedDoodad& d : around)
            if (const formats::Model* m = models.doodad_model(store, d.type, d.variation)) own.insert(m);
    }
    bool ready = true;
    for (const formats::Model* m : own) ready = unit_pictures()(*m, store) && ready;
    if (!ready && Clock::now() - since < kLongest) return false;
    waiting = nullptr;
    return true;
}

}

void FrontEnd::plan_load() {
    const bool synthetic = load_.api_map_bytes.empty() && mission_path_now().empty() &&
                           (setup_.sel_map <= 0 || setup_.sel_map >= int(setup_.maps.size()) ||
                            setup_.maps[std::size_t(setup_.sel_map)].path.empty());
    load_.match_map_path = !mission_path_now().empty() && load_.api_map_bytes.empty()
                          ? mission_path_now()
                          : (synthetic || !load_.api_map_bytes.empty() ? std::string() : setup_.maps[std::size_t(setup_.sel_map)].path);
    load_.invalidate_map_if_changed(load_.match_map_path);
    load_.plan_steps(synthetic, lobby_.slots);
}

static bool first_picture_old() {
    static const bool old = std::getenv("OMC_FIRST_PICTURE_AHEAD_OLD") != nullptr;
    return old;
}

bool FrontEnd::load_aside(const LoadStep& step) {
    static const bool net_old = std::getenv("OMC_NET_LOAD_WORKER_OLD") != nullptr;
    if (LoadWorker::old() || load_plan_old() || (net_old && lobby_.net_match)) return false;
    if (step.kind == LoadStep::Kind::Font || (step.kind == LoadStep::Kind::Layout && first_picture_old())) return false;
    return step.kind != LoadStep::Kind::Start || StartStage(std::atoi(step.arg.c_str())) != StartStage::Finish;
}

void FrontEnd::warm_loading_screen() {
    if (!team_colors_read_) {
        team_colors_read_ = true;
        team_colors_ = data::team_colors(cat_);
    }
    host_.arrow = cat_.cursor_look("Arrow");
    portraits_.hold(cat_, PortraitRef::parse(settings_.profile_portrait()));
    load_.shown_env = load_.current_env;
    lobby_shown_ = lobby_;
}

void FrontEnd::prepare_match_models(const MeleeGame& game) {
    static const bool old = std::getenv("OMC_MISSION_MODELS_AHEAD_OLD") != nullptr;
    if (old || LoadWorker::old() || !campaign_.mission_match) return;
    using Clock = std::chrono::steady_clock;
    constexpr auto kLongest = std::chrono::milliseconds(1500);
    const auto until = Clock::now() + kLongest;
    const auto more = [&] { return Clock::now() < until && models_.memory_bytes(nullptr) < MeleeModels::memory_limit(); };
    std::set<std::pair<std::string, int>> placed;
    for (const auto* list : {&load_.real_doodads, &load_.real_fluff})
        for (const formats::PlacedDoodad& d : *list)
            if (placed.emplace(d.type, d.variation).second && !models_.doodad_model(store_, d.type, d.variation)) ++load_.load_plan.missing;
    std::vector<std::string> types;
    std::set<std::string> seen;
    for (const sim::Unit& u : game.world().units())
        if (u.alive && !u.catalog_id.empty() && seen.insert(u.catalog_id).second) types.push_back(u.catalog_id);
    for (const std::string& name : campaign_.mission_match->script().runtime().vm().program().strings)
        if (!name.empty() && !seen.count(name) && cat_.find("CUnit", name) && seen.insert(name).second) types.push_back(name);
    constexpr std::size_t kTogether = 8;
    for (std::size_t i = 0; i < types.size() && more(); i += kTogether)
        models_.ensure_all(store_, {types.begin() + std::ptrdiff_t(i), types.begin() + std::ptrdiff_t(std::min(i + kTogether, types.size()))}, MeleeModels::memory_limit());
    std::set<std::string> weapons;
    for (const std::string& type : types) {
        if (!more()) return;
        models_.burn_states(store_, type);
        for (const std::string& w : cat_.equipped_weapons(type, true))
            if (weapons.insert(w).second) {
                models_.launch_model(store_, w);
                models_.missile_model(store_, w);
                models_.impact_model(store_, w);
                models_.beam_model(store_, w);
            }
    }
}

void FrontEnd::plan_effect_models(const MeleeGame& game, const MissionMatch* mission) {
    std::vector<std::string> types;
    std::set<std::string> seen;
    const auto add = [&](const std::string& name) {
        if (!name.empty() && !seen.count(name) && cat_.find("CUnit", name) && seen.insert(name).second) types.push_back(name);
    };
    for (const sim::Unit& u : game.world().units())
        if (u.alive) add(u.catalog_id);
    if (mission)
        for (const std::string& name : mission->script().runtime().vm().program().strings) add(name);
    load_.effects_ahead.plan(cat_, game.actor_catalog(), types);
}

bool FrontEnd::step_load(std::uint32_t view_w, std::uint32_t view_h) {
    constexpr auto kTogether = std::chrono::milliseconds(3);
    LoadPlan& plan = load_.load_plan;
    if (load_.worker.busy()) {
        if (!load_.worker.ended(kTogether)) return true;
        portraits_.release();
    } else {
        if (plan.done >= plan.steps.size()) return false;
        const LoadStep step = plan.steps[plan.done];
        plan.label = step.label;
        plan.result = LoadPlan::Result::Done;
        load_.step_ms = 0.0f;
        load_.step_since = std::chrono::steady_clock::now();
        if (load_aside(step)) {
            if (recordings_.writer.busy()) return true;
            warm_loading_screen();
            load_.worker.start([this, step, view_w, view_h] { run_load_step(step, view_w, view_h); });
            if (!load_.worker.ended(kTogether)) return true;
            portraits_.release();
        } else run_load_step(step, view_w, view_h);
    }
    static const bool trace = std::getenv("OMC_LOAD_TRACE") != nullptr;
    if (trace && plan.result != LoadPlan::Result::Waiting && plan.done < plan.steps.size())
        std::fprintf(stderr, "load: %s %.1f ms\n", plan.label.c_str(), std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - load_.step_since).count());
    switch (plan.result) {
        case LoadPlan::Result::Waiting: return true;
        case LoadPlan::Result::NoMap:
            plan.reset();
            router_.replace(lobby_.setup_screen);
            return false;
        case LoadPlan::Result::NoMatch:
            plan.reset();
            load_.loading_frames = 0;
            return true;
        default: break;
    }
    ++plan.done;
    return true;
}

void FrontEnd::run_load_step(const LoadStep& s, std::uint32_t view_w, std::uint32_t view_h) {
    const bool old_plan = load_plan_old();
    switch (s.kind) {
        case LoadStep::Kind::MapBytes:
        case LoadStep::Kind::MapTerrain:
        case LoadStep::Kind::MapCliffs:
        case LoadStep::Kind::MapMesh:
        case LoadStep::Kind::MapPaint:
        case LoadStep::Kind::MapWater: {
            const int first = int(s.kind) - int(LoadStep::Kind::MapBytes);
            const int last = old_plan && s.kind == LoadStep::Kind::MapMesh ? kMapPhases - 1 : first;
            for (int phase = first; phase <= last; ++phase)
                if (!build_real_map_phase(phase)) {
                    load_.load_plan.result = LoadPlan::Result::NoMap;
                    return;
                }
            ++load_.load_plan.warmed;
            break;
        }
        case LoadStep::Kind::Layout: {
            const float aspect = view_h ? float(view_w) / float(view_h) : 16.0f / 9.0f;
            if (hud_authored_rects(store_, aspect)) ++load_.load_plan.warmed;
            else ++load_.load_plan.missing;
            break;
        }
        case LoadStep::Kind::Font: {
            ensure_overlay_font();
            if (draw::active_font()) ++load_.load_plan.warmed;
            else ++load_.load_plan.missing;
            break;
        }
        case LoadStep::Kind::Models: {
            std::vector<std::string> want;
            for (std::size_t from = 0, to; (to = s.arg.find('|', from)) != std::string::npos; from = to + 1) want.push_back(s.arg.substr(from, to - from));
            models_.ensure_all(store_, want);
            for (const std::string& t : want) ++(models_.model_for(t) ? load_.load_plan.warmed : load_.load_plan.missing);
            break;
        }
        case LoadStep::Kind::Neutrals:
            if (load_.load_plan.start) load_neutrals(*load_.load_plan.start, std::size_t(std::atoi(s.arg.c_str())), kNeutralParts);
            break;
        case LoadStep::Kind::Start: {
            if (!load_.load_plan.start) load_.load_plan.start = std::make_shared<MatchStart>();
            const std::shared_ptr<MatchStart> start = load_.load_plan.start;
            const StartStage stage = StartStage(std::atoi(s.arg.c_str()));
            if (stage == StartStage::Setup) load_.effects_ahead.clear();
            if (stage == StartStage::Finish && start->game && !own_units_have_pictures(*start->game, models_, store_, start.get(), load_.real_doodads)) {
                load_.load_plan.result = LoadPlan::Result::Waiting;
                return;
            }
            if (stage == StartStage::Finish && start->game && !room_models_ready(*start->game)) {
                load_.load_plan.result = LoadPlan::Result::Waiting;
                return;
            }
            if (stage == StartStage::Finish) load_.load_plan.start.reset();
            if (!run_start_stage(*start, stage)) {
                load_.load_plan.result = LoadPlan::Result::NoMatch;
                return;
            }
            if (stage == StartStage::Finish) load_.loading_frames = 0;
            if (stage == StartStage::Rules && start->game && load_aside(s)) plan_effect_models(*start->game, start->mission.get());
            if (stage == StartStage::Rules && start->game && load_aside(s) && !first_picture_old()) {
                is_story_map(store_, load_.match_map_path);
                const int seat = start->game->human_player();
                start->game->make_hud_ahead(seat >= 0 && std::size_t(seat) < lobby_.slots.size() ? int(lobby_.slots[std::size_t(seat)].race) : -1, view_w, view_h);
            }
            break;
        }
        case LoadStep::Kind::Model:
        default: {
            if (models_.ensure(store_, s.arg)) ++load_.load_plan.warmed;
            else ++load_.load_plan.missing;
            break;
        }
    }
}

bool FrontEnd::build_real_map_phase(int phase) {
    if (load_.map_built) return true;
    try {
        if (phase == 0) {
            load_.read_archive(store_, mission_path_now(), setup_.selected());
            load_.archive_files = load_.archive_assets();
        }
        else if (phase == 1) {
            load_.upgrades_ahead = {};
            load_.worker.on_frame([this] {
                backdrop_.stop();
                models_.let_go_waits();
                store_.set_overlay(std::move(load_.archive_files));
                backdrop_.stop();
            });
            load_.archive_files.clear();
            load_.load_dependencies(store_, cat_, mission_path_now());
            load_.decode_map(store_, cat_, models_, mission_path_now());
            load_.read_environment(cat_);
            if (!LoadWorker::old()) read_upgrades_ahead();
        } else if (phase == 2) load_.build_cliffs(store_);
        else if (phase == 3) load_.build_ground(store_, models_);
        else if (phase == 4) {
            if (texture_cb_) texture_cb_(load_.real_ground, *load_.real_map);
        } else load_.build_water_and_roads(store_, models_);
        return true;
    } catch (const std::exception& e) {
        const std::string mission = campaign::native_switch("OMC_LOAD_BROKEN_MAP_OLD") ? std::string() : mission_path_now();
        if (!mission.empty() && recordings_.resume_pending && recordings_.replay_log_pending.has_mission) {
            std::fprintf(stderr, "[save] map not read: %s\n", e.what());
            load_.drop_map();
            load_.worker.on_frame([this] { leave_rerun("The map of this saved game could not be read."); });
            recordings_.start_save.clear();
            recordings_.start_log.reset();
            return false;
        }
        const std::string title = campaign_.picked() ? campaign_.picked()->title : std::string();
        const std::string which = !mission.empty()    ? title.empty() ? omc::platform::u8string(omc::platform::u8path(mission).stem()) : title
                                  : setup_.selected() ? setup_.selected()->name
                                                      : std::string("the supplied archive");
        load_.match_error = "cannot load \"" + which + "\": " + e.what();
        load_.worker.on_frame([this] { fx_.toast(load_.match_error, true); });
        load_.drop_map();
        return false;
    }
}

}
