#include "scene_emitter.hpp"

namespace omc::app {

static constexpr float kCreepUvTilesPerCell = 1.0f;

struct CreepUv {
    bool per_cell = std::getenv("OMC_CREEP_UV_PER_CELL") != nullptr;
    float angle = (std::getenv("OMC_CREEP_UV_ANGLE")
        ? float(std::atof(std::getenv("OMC_CREEP_UV_ANGLE"))) : -15.0f) * 0.01745329252f;
    float span = std::getenv("OMC_CREEP_UV_SPAN") ? float(std::atof(std::getenv("OMC_CREEP_UV_SPAN"))) : 91.5f;
};

static const CreepUv& creep_uv() {
    static const CreepUv uv;
    return uv;
}

static void trace_creep(const sim::World& world, const formats::Model& model, const sim::CreepGrid& cg) {
    std::string hex;
    static const char* kHex = "0123456789abcdef";
    std::uint32_t acc = 0, nb = 0, cells = 0;
    for (int cy = 0; cy < cg.height(); ++cy)
        for (int cx = 0; cx < cg.width(); ++cx) {
            const bool on = cg.is_creep_cell(cx, cy);
            cells += on ? 1u : 0u;
            acc = (acc << 1) | (on ? 1u : 0u);
            if (++nb == 8) { hex.push_back(kHex[(acc >> 4) & 15]); hex.push_back(kHex[acc & 15]); acc = 0; nb = 0; }
        }
    if (nb) { acc <<= (8 - nb); hex.push_back(kHex[(acc >> 4) & 15]); hex.push_back(kHex[acc & 15]); }
    if (!model.materials.empty())
        for (const formats::M3Layer& L : model.materials[0].layers) std::fprintf(stderr,
            "[creeptex] %s = %s\n", L.usage.c_str(), L.image_path.c_str());
    std::fprintf(stderr, "[creep] tick %llu w %d h %d cells %u hex %s\n",
        static_cast<unsigned long long>(world.tick()), cg.width(), cg.height(), cells, hex.c_str());
}

void SceneEmitter::build_creep(const sim::CreepGrid& cg) {
    const CreepUv& uv = creep_uv();
    static const float kCreepDrawLift = std::getenv("OMC_CREEP_LIFT")
        ? float(std::atof(std::getenv("OMC_CREEP_LIFT"))) : 0.01f;
    static const bool kCreepCentre = std::getenv("OMC_CREEP_CENTRE_HEIGHTS") != nullptr;
    scene_.creep_model = render::build_creep_model(
        cg, [this](float wx, float wy) { return kCreepCentre
            ? ground_z_at(wx, wy) : vertex_ground_at(wx, wy); }, kCreepDrawLift,
        uv.per_cell ? kCreepUvTilesPerCell : 10.0f, fog_view_.creep_diffuse,  1,
        uv.per_cell ? 0.0f : uv.span, uv.per_cell ? 0.0f : uv.span, uv.angle);
    if (!scene_.creep_model.materials.empty() && cat_) {
        const auto slot = [&](const char* field, const char* usage) {
            auto v = cat_->tag_default_scalar("CTerrain", field);
            if (!v || v->empty()) return;
            formats::M3Layer L;
            L.usage = usage;
            L.image_path = *v;
            for (char& c : L.image_path)
                if (c == '\\') c = '/';
            scene_.creep_model.materials[0].layers.push_back(L);
        };
        slot("CreepEdgeNormalMap", "Normal");
        slot("CreepBaseSpecularMap", "Specular");
        slot("CreepNoiseMap", "AlphaMask");
        slot("CreepHeightMap", "AlphaMask2");
    }
    static const bool kCreepPiecesOld = std::getenv("OMC_CREEP_PIECES_OLD") != nullptr;
    if (scene_.ground && !uv.per_cell && !kCreepPiecesOld)
        render::drape_creep_model(scene_.creep_model, cg, *scene_.ground, scene_.ground_piece_region, 2.0f * kCreepDrawLift, 10.0f, uv.span, uv.span, uv.angle);
    scene_.creep_coverage.w = std::uint32_t(std::max(0, cg.width()));
    scene_.creep_coverage.h = std::uint32_t(std::max(0, cg.height()));
    scene_.creep_coverage.world_w = float(cg.cell_size().to_double()) * float(cg.width());
    scene_.creep_coverage.world_h = float(cg.cell_size().to_double()) * float(cg.height());
    scene_.creep_coverage.alpha.assign(std::size_t(scene_.creep_coverage.w) * scene_.creep_coverage.h, 0);
    for (int cy = 0; cy < cg.height(); ++cy)
        for (int cx = 0; cx < cg.width(); ++cx)
            if (cg.is_creep_cell(cx,
                cy)) scene_.creep_coverage.alpha[std::size_t(cy) * scene_.creep_coverage.w + std::size_t(cx)] = 255;
    if (std::getenv("OMC_CREEP_TRACE")) trace_creep(world_, scene_.creep_model, cg);
}

void SceneEmitter::creep_look(render::SceneInstance& c, const sim::CreepGrid& cg) {
    const CreepUv& uv = creep_uv();
    c.fx.kind = render::FxKind::Creep;
    c.fx.p0[0] = float(cg.origin_x().to_double());
    c.fx.p0[1] = float(cg.origin_y().to_double());
    c.fx.p0[2] = scene_.creep_coverage.world_w;
    c.fx.p0[3] = scene_.creep_coverage.world_h;
    c.fx.p1[0] = 0.45f;
    static const bool kCreepStatic = std::getenv("OMC_CREEP_STATIC") != nullptr;
    static const float kCreepHeightStrength = std::getenv("OMC_CREEP_HEIGHT_STRENGTH")
        ? float(std::atof(std::getenv("OMC_CREEP_HEIGHT_STRENGTH"))) : 15.0f;
    static const float kCreepNoiseRate = std::getenv("OMC_CREEP_NOISE_RATE")
        ? float(std::atof(std::getenv("OMC_CREEP_NOISE_RATE"))) : 0.0255f;
    static const bool kCreepModelLambert = std::getenv("OMC_CREEP_MODEL_LAMBERT") != nullptr;
    c.fx.t = float(clock_ms_ * 0.001);
    c.fx.team_emissive[0] = kCreepNoiseRate;
    c.fx.team_emissive[1] = kCreepStatic ? 0.0f : kCreepHeightStrength;
    c.fx.team_emissive[2] = 0.45f;
    c.fx.team_emissive[3] = kCreepModelLambert ? 0.0f : 0.25f;
    static const bool kCreepNoiseRim = std::getenv("OMC_CREEP_NOISE_RIM") != nullptr;
    c.fx.p1[1] = (kCreepNoiseRim || OMC_ENV_ONCE("OMC_CREEP_UV_PER_CELL")) ? 0.0f : OMC_ENV_ONCE("OMC_CREEP_HOLES_OLD") ? 1.0f : 2.0f;
    c.fx.p1[2] = 0.2f;
    c.fx.p1[3] = 0.0f;
    c.coverage = &scene_.creep_coverage;
    engulf_grid = &cg;
    engulf_fx = c.fx;
    static const bool kEngulfUvOld = std::getenv("OMC_CREEP_ENGULF_UV_OLD") != nullptr;
    if (!kEngulfUvOld) {
        const float cell = float(cg.cell_size().to_double());
        const float k = uv.per_cell ? (cell > 0.0f ? kCreepUvTilesPerCell / cell : 1.0f) : 10.0f / uv.span;
        const float ca = uv.per_cell ? 1.0f : std::cos(uv.angle), sa = uv.per_cell ? 0.0f : std::sin(uv.angle);
        const float flip = uv.per_cell ? 1.0f : -1.0f;
        engulf_fx.mask_x[0] = k * ca;
        engulf_fx.mask_x[1] = k * sa;
        engulf_fx.mask_x[2] = k * sa * -flip;
        engulf_fx.mask_x[3] = k * ca * flip;
        engulf_fx.cloak[3] = 1.0f;
    }
}

void SceneEmitter::emit_creep() {
    fog_view_.refresh_creep_seen(ctx_);
    const sim::CreepGrid& cg = fog_view_.creep_fogged ? fog_view_.creep_seen : world_.creep().grid();
    if (fog_view_.creep_fogged && fog_view_.creep_seen_dirty) {
        ++fog_view_.creep_seen_gen;
        fog_view_.creep_seen_dirty = false;
    }
    const std::uint64_t sum = fog_view_.creep_fogged
        ? (0x9E3779B97F4A7C15ull ^ fog_view_.creep_seen_gen) : cg.checksum();
    if (!scene_.creep_model_built || sum != scene_.creep_drawn_checksum) {
        build_creep(cg);
        scene_.creep_drawn_checksum = sum;
        scene_.creep_model_built = true;
        ++scene_.creep_model_gen;
    }
    if (scene_.creep_model.vertex_count == 0) return;
    render::SceneInstance c;
    c.model = &scene_.creep_model;
    c.mesh_version = scene_.creep_model_gen;
    c.world = render::Mat4::identity();
    c.team = {0, 0, 0, -1.0f};
    c.seq = -1;
    if (scene_.creep_coverage.valid()) creep_look(c, cg);
    scene.push_back(c);
}

void SceneEmitter::begin_engulf() {
    static const bool kCreepEngulfOld = std::getenv("OMC_CREEP_ENGULF_OLD") != nullptr;
    if (cat_ && scene_.engulf_cat != cat_) {
        scene_.engulf_cat = cat_;
        scene_.engulf_spec = creep_engulf_spec(*cat_);
        scene_.engulf_units.clear();
    }
    if (scene_.creep_engulf_ready < 0 && cat_ && models_ && ui_store_) {
        const formats::Model* em = scene_.engulf_spec.valid()
            ? models_->cmodel(*ui_store_, scene_.engulf_spec.model) : nullptr;
        scene_.creep_engulf_ready = em && !em->creep_materials.empty() ? 1 : 0;
    }
    creep_engulf = !kCreepEngulfOld && scene_.creep_engulf_ready == 1 && engulf_grid && models_ &&
        !scene_.creep_model.materials.empty();
    engulf_dt_s = scene_.creep_engulf_clock_ms < 0.0
        ? 0.0f : float((scene_.cloak_clock_ms - scene_.creep_engulf_clock_ms) * 0.001);
    scene_.creep_engulf_clock_ms = scene_.cloak_clock_ms;
}

}
