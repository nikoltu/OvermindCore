#include "omc/app/front_end.hpp"

#include <cstdlib>

#include "front_end_internal.hpp"

namespace omc::app {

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

bool FrontEnd::step_load(std::uint32_t view_w, std::uint32_t view_h) {
    if (load_.load_plan.done >= load_.load_plan.steps.size()) return false;
    const LoadStep s = load_.load_plan.steps[load_.load_plan.done];
    const bool old_plan = load_plan_old();
    load_.load_plan.label = s.label;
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
                    load_.load_plan.reset();
                    router_.replace(lobby_.setup_screen);
                    return false;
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
            if (stage == StartStage::Finish) load_.load_plan.start.reset();
            if (!run_start_stage(*start, stage)) {
                load_.load_plan.reset();
                load_.loading_frames = 0;
                return true;
            }
            if (stage == StartStage::Finish) load_.loading_frames = 0;
            break;
        }
        case LoadStep::Kind::Model:
        default: {
            if (models_.ensure(store_, s.arg)) ++load_.load_plan.warmed;
            else ++load_.load_plan.missing;
            break;
        }
    }
    ++load_.load_plan.done;
    return true;
}

bool FrontEnd::build_real_map_phase(int phase) {
    if (load_.map_built) return true;
    try {
        if (phase == 0) load_.read_archive(store_, mission_path_now(), setup_.selected());
        else if (phase == 1) {
            auto assets = load_.archive_assets();
            backdrop_.stop();
            store_.set_overlay(std::move(assets));
            backdrop_.stop();
            load_.load_dependencies(store_, cat_, mission_path_now());
            load_.decode_map(store_, cat_, models_, mission_path_now());
            load_.read_environment(cat_);
        } else if (phase == 2) load_.build_cliffs(store_);
        else if (phase == 3) load_.build_ground(store_, models_);
        else if (phase == 4) {
            if (texture_cb_) texture_cb_(load_.real_ground, *load_.real_map);
        } else load_.build_water_and_roads(store_, models_);
        return true;
    } catch (const std::exception& e) {
        const std::string which = setup_.selected() ? setup_.selected()->name : std::string("the supplied archive");
        load_.match_error = "cannot load \"" + which + "\": " + e.what();
        fx_.toast(load_.match_error, true);
        load_.drop_map();
        return false;
    }
}

}
