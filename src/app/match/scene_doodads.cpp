#include "scene_emitter.hpp"

#include "omc/render/clip_clock.hpp"

namespace omc::app {

static bool same_placement(const formats::PlacedDoodad& a, const formats::PlacedDoodad& b) {
    return a.x == b.x && a.y == b.y && a.z == b.z && a.rotation == b.rotation && a.pitch == b.pitch &&
        a.roll == b.roll &&
           a.sx == b.sx && a.sy == b.sy && a.sz == b.sz && a.variation == b.variation && a.type == b.type;
}

static bool on_creep(const sim::CreepGrid& grid, float x, float y) {
    int cx = 0, cy = 0;
    grid.to_cell(sim::Fixed::from_double(x), sim::Fixed::from_double(y), cx, cy);
    return grid.in_bounds(cx, cy) && grid.is_creep_cell(cx, cy);
}

void SceneEmitter::emit_fluff() {
    static const bool kFluffOnCreepOld = std::getenv("OMC_FLUFF_ON_CREEP_OLD") != nullptr;
    if (scene_.fluff && models_ && ui_store_ && scene_.script_ground.shows(campaign::GroundState::kDoodads)) {
        static const float kFluffRange = std::getenv("OMC_FLUFF_RANGE")
            ? float(std::atof(std::getenv("OMC_FLUFF_RANGE"))) : 40.0f;
        const float fx = camera_.control.focus.x, fy = camera_.control.focus.y;
        if (scene_.fluff_draw.size() != scene_.fluff->size()) scene_.fluff_draw.assign(scene_.fluff->size(),
            MatchScene::DoodadDraw{});
        for (std::size_t di = 0; di < scene_.fluff->size(); ++di) {
            const formats::PlacedDoodad& d = (*scene_.fluff)[di];
            const float dx = d.x - fx, dy = d.y - fy;
            if (dx * dx + dy * dy > kFluffRange * kFluffRange) continue;
            if (engulf_grid && !kFluffOnCreepOld && on_creep(*engulf_grid, d.x, d.y)) continue;
            MatchScene::DoodadDraw& dd = scene_.fluff_draw[di];
            if (!dd.ready || !same_placement(dd.src, d)) {
                dd = MatchScene::DoodadDraw{};
                dd.src = d;
                dd.ready = true;
                dd.model = models_->foliage_model(*ui_store_, d.type, d.variation);
                if (dd.model) dd.world = app::doodad_world_matrix(d);
            }
            if (!dd.model) continue;
            render::SceneInstance inst;
            inst.model = dd.model;
            inst.source_id = render::source_id(render::SourceKind::Fluff, di);
            inst.world = dd.world;
            inst.team = {0, 0, 0, -2.0f};
            inst.seq = -1;
            scene.push_back(inst);
        }
    }
}

void SceneEmitter::bind_doodad(const formats::PlacedDoodad& d, MatchScene::DoodadDraw& dd) {
    dd = MatchScene::DoodadDraw{};
    dd.src = d;
    dd.ready = true;
    dd.model = models_->doodad_model(*ui_store_, d.type, d.variation);
    if (dd.model) {
        dd.world = app::doodad_world_matrix(d);
        dd.seed = doodad_seed(d);
        dd.seq = render::select_sequence(*dd.model, {"Stand"}, dd.seed);
        auto tk = scene_.stand_takes.find(model_cache_key(dd.model));
        if (tk == scene_.stand_takes.end()) tk = scene_.stand_takes.emplace(model_cache_key(dd.model),
            render::variation_takes(*dd.model, "Stand")).first;
        dd.takes = &tk->second;
        dd.thin_at = app::doodad_thin_level(cat_, d, *dd.model);
    }
}

bool SceneEmitter::script_doodad(const formats::PlacedDoodad& d, const MatchScene::DoodadDraw& dd,
                                 render::SceneInstance& inst) {
    if (script_actors_.doodads.empty()) return true;
    const auto sdi = script_actors_.doodads.find(d.id);
    if (sdi == script_actors_.doodads.end()) return true;
    const ScriptActors::ScriptDoodad& sd = sdi->second;
    if (sd.inst.bus_visible_set && !sd.inst.bus_visible) return false;
    if (sd.inst.bus_opacity_set && sd.inst.bus_opacity <= 0.0f) return false;
    if (sd.inst.bus_opacity_set) inst.opacity = std::min(inst.opacity, sd.inst.bus_opacity);
    if (sd.swapped) {
        inst.model = sd.swapped;
        inst.seq = render::select_sequence(*sd.swapped, {"Stand"}, dd.seed);
    }
    if (const render::AnimSlot* ts = sd.inst.top_slot(); ts && ts->sequence >= 0 && inst.model &&
                                                   std::size_t(ts->sequence) < inst.model->sequences.size()) {
        inst.seq = ts->sequence;
        inst.time_ms = ts->time_ms;
        render::show_turns(inst, ts->looped ? 1 : 0);
        ++script_actors_.doodad_drawn;
        scene.push_back(inst);
        return false;
    }
    return true;
}

void SceneEmitter::emit_doodad(const formats::PlacedDoodad& d, MatchScene::DoodadDraw& dd, std::uint8_t density) {
    static const bool kDoodadClock = std::getenv("OMC_DOODAD_FROZEN") == nullptr;
    static const bool kDoodadTakes = std::getenv("OMC_DOODAD_NO_VARIATIONS") == nullptr;
    if (!dd.ready || !same_placement(dd.src, d)) bind_doodad(d, dd);
    if (!dd.model) return;
    if (dd.thin_at != 0 && density >= dd.thin_at) return;
    render::SceneInstance inst;
    inst.model = dd.model;
    inst.source_id = render::source_id(render::SourceKind::Placed, dd.seed);
    inst.world = dd.world;
    inst.team = {0, 0, 0, -2.0f};
    inst.seq = dd.seq;
    if (!script_doodad(d, dd, inst)) return;
    if (kDoodadClock && inst.seq >= 0 && std::size_t(inst.seq) < dd.model->sequences.size()) {
        const double len = double(dd.model->sequences[std::size_t(inst.seq)].length_ms());
        if (len > 0.0) render::show_clip(inst, render::clip_clock(clock_ms_, len));
    }
    if (kDoodadTakes && kDoodadClock && inst.seq >= 0) {
        float take_ms = 0.0f;
        const int take = render::select_variation(*dd.model, *dd.takes, dd.seed, double(clock_ms_), &take_ms, dd.walk);
        if (take >= 0) {
            if (dd.takes->cands.size() > 1) render::show_turns(inst, clock_ms_ > double(take_ms) + 1.0 ? 1 : 0);
            inst.seq = take;
            inst.time_ms = take_ms;
        }
    }
    scene.push_back(inst);
}

static void list_doodad_clips(const formats::PlacedDoodad& d, const formats::Model* dm, int picked) {
    static std::set<std::uint64_t> listed;
    if (listed.insert(model_cache_key(dm)).second) {
        std::fprintf(stderr,
            "[doodadseq] %s var %d picked %d bones %zu at %.2f %.2f %.2f rot %.3f scale %.3f %.3f %.3f verts %u\n",
                d.type.c_str(), int(d.variation), picked,
                     dm->bones.size(), double(d.x), double(d.y), double(d.z), double(d.rotation), double(d.sx),
                         double(d.sy), double(d.sz), dm->vertex_count);
        for (std::size_t qi = 0; qi < dm->sequences.size(); ++qi)
            std::fprintf(stderr, "[doodadseq]   %zu '%s' %u ms\n", qi, dm->sequences[qi].name.c_str(),
                dm->sequences[qi].length_ms());
    }
}

void SceneEmitter::emit_traced_doodad(const formats::PlacedDoodad& d, const DoodadSwitches& env) {
    static const bool kDoodadClock = std::getenv("OMC_DOODAD_FROZEN") == nullptr;
    static const bool kDoodadTakes = std::getenv("OMC_DOODAD_NO_VARIATIONS") == nullptr;
    int dvar = d.variation;
    if (const char* dv = env.var) {
        const std::string spec = dv;
        const std::size_t c1 = spec.find(':');
        if (c1 != std::string::npos && spec.compare(0, c1, d.type) == 0) dvar = std::atoi(spec.c_str() + c1 + 1);
    }
    if (const char* sk = env.skip)
        if (d.type == sk) return;
    const formats::Model* dm = models_->doodad_model(*ui_store_, d.type, dvar);
    if (!dm) return;
    render::SceneInstance inst;
    inst.model = dm;
    inst.world = app::doodad_world_matrix(d);
    if (const char* dx = env.xform) {
        const std::string spec = dx;
        const std::size_t c1 = spec.find(':');
        float sxy = 1.0f, sz = 1.0f, dz = 0.0f;
        if (c1 != std::string::npos && spec.compare(0, c1, d.type) == 0 &&
            std::sscanf(spec.c_str() + c1 + 1, "%f:%f:%f", &sxy, &sz, &dz) >= 1)
            inst.world = render::translation(0.0f, 0.0f, dz) * inst.world * render::scaling(sxy, sxy, sz);
    }
    inst.team = {0, 0, 0, -2.0f};
    const std::uint64_t dseed = doodad_seed(d);
    inst.seq = render::select_sequence(*dm, {"Stand"}, dseed);
    if (kDoodadClock && inst.seq >= 0 && std::size_t(inst.seq) < dm->sequences.size()) {
        const double len = double(dm->sequences[std::size_t(inst.seq)].length_ms());
        if (len > 0.0) render::show_clip(inst, render::clip_clock(clock_ms_, len));
    }
    if (kDoodadTakes && kDoodadClock && inst.seq >= 0) {
        float take_ms = 0.0f;
        const int take = render::select_variation(*dm, "Stand", dseed, double(clock_ms_), &take_ms);
        if (take >= 0) {
            inst.seq = take;
            inst.time_ms = take_ms;
        }
    }
    if (const char* ds = env.seq) {
        const std::string spec = ds;
        const std::size_t c1 = spec.find(':');
        if (c1 != std::string::npos && spec.compare(0, c1, d.type) == 0) {
            list_doodad_clips(d, dm, inst.seq);
            const std::size_t c2 = spec.find(':', c1 + 1);
            const int want = std::atoi(spec.c_str() + c1 + 1);
            if (want >= 0 && std::size_t(want) < dm->sequences.size()) inst.seq = want;
            if (want == -2) inst.seq = -1;
            if (c2 != std::string::npos) inst.time_ms = float(std::atof(spec.c_str() + c2 + 1));
        }
    }
    scene.push_back(inst);
}

void SceneEmitter::emit_doodads() {
    if (!scene_.doodads || !models_ || !ui_store_ || !scene_.script_ground.shows(campaign::GroundState::kDoodads)) return;
    const DoodadSwitches env{OMC_ENV_ONCE("OMC_DOODAD_VAR"), OMC_ENV_ONCE("OMC_DOODAD_SKIP"),
                             OMC_ENV_ONCE("OMC_DOODAD_XFORM"), OMC_ENV_ONCE("OMC_DOODAD_SEQ")};
    const bool reuse = !env.var && !env.skip && !env.xform && !env.seq;
    const std::uint8_t density = std::uint8_t(render::render_quality().doodads);
    if (reuse &&
        scene_.doodad_draw.size() != scene_.doodads->size()) scene_.doodad_draw.assign(scene_.doodads->size(),
            MatchScene::DoodadDraw{});
    for (std::size_t di = 0; di < scene_.doodads->size(); ++di) {
        const formats::PlacedDoodad& d = (*scene_.doodads)[di];
        if (reuse) emit_doodad(d, scene_.doodad_draw[di], density);
        else emit_traced_doodad(d, env);
    }
}

void SceneEmitter::emit_cliffs() {
    if (!scene_.cliffs || !scene_.script_ground.shows(campaign::GroundState::kTerrain)) return;
    const std::vector<render::SceneInstance>& cliffs = scene_.script_ground.hidden_cells.empty() ? *scene_.cliffs : scene_.cliffs_shown;
    scene.insert(scene.end(), cliffs.begin(), cliffs.end());
}

}
