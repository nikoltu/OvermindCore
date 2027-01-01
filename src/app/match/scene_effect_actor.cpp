#include "scene_emitter.hpp"

namespace omc::app {

void SceneEmitter::scale_effect_actor(const EffectActor& a, const Unit& hu, float (&fx_scale)[3]) {
    static const bool kAutoScaleOld = std::getenv("OMC_AUTOSCALE_OLD") != nullptr;
    static const bool kAutoInheritOld = std::getenv("OMC_AUTOSCALE_INHERIT_OLD") != nullptr;
    static const bool kAutoStructOld = std::getenv("OMC_AUTOSCALE_STRUCTURE_OLD") != nullptr;
    const bool host_structure = !kAutoStructOld && (hu.attributes & sim::kAttrStructure) != 0;
    if (a.auto_scale > 0.0f && a.inherit_scale && cat_ && !kAutoScaleOld && !kAutoInheritOld && !host_structure) {
        std::unordered_map<std::string, std::array<float, 3>>& host_fit = scene_.host_fit;
        auto it = host_fit.find(hu.catalog_id);
        if (it == host_fit.end()) {
            const std::string uid = data::unit_actor_id(*cat_, hu.catalog_id);
            const std::optional<std::string> am = cat_->scalar("CActorUnit", uid, "Model");
            const std::string mid = (!am || am->empty() || am->find("##") != std::string::npos) ? uid : *am;
            const float r = float(std::atof(cat_->scalar("CModel", mid, "Radius").value_or("0.5").c_str()));
            std::array<float, 3> hs = data::resolve_unit_model_scale(*cat_, uid);
            for (float& v : hs) v *= r > 0.0f ? r : 0.5f;
            it = host_fit.emplace(hu.catalog_id, hs).first;
        }
        for (int k = 0; k < 3; ++k) fx_scale[k] *= a.auto_scale * it->second[std::size_t(k)];
    } else if (a.auto_scale > 0.0f) {
        const float ref = kAutoScaleOld ? 1.0f : a.auto_ref;
        for (float& v : fx_scale) v *= a.auto_scale * float(hu.radius.to_double()) / ref;
    } else if (a.inherit_scale && cat_) {
        const std::array<float, 3> hs = data::resolve_unit_model_scale(*cat_, data::unit_actor_id(*cat_,
            hu.catalog_id));
        for (int k = 0; k < 3; ++k) fx_scale[k] *= hs[std::size_t(k)];
    }
}

void SceneEmitter::place_effect_actor(const EffectActor& a, float (&p)[3], float& fx_yaw, float (&fx_scale)[3]) {
    static const bool kVisualsOld = std::getenv("OMC_ACTOR_VISUALS_OLD") != nullptr;
    const Unit& hu = world_.units()[a.unit];
    if (a.site_op.find("Center") != std::string::npos) scene_.unit_attach_world(ctx_, camera_, hu,
        "Ref_Center", nullptr, p, true);
    else if (hu.flying) p[2] = air_z_at(p[0], p[1]);
    static const bool kOverheadOld = std::getenv("OMC_ATTACH_OVERHEAD_OLD") != nullptr;
    if (!kOverheadOld &&
        a.site_op.find("Overhead") != std::string::npos) scene_.unit_attach_world(ctx_, camera_, hu,
            "Ref_Overhead", nullptr, p);
    if (a.held) {
        p[0] = a.x;
        p[1] = a.y;
    }
    if (kVisualsOld) return;
    if (a.unit < scene_.driver.actors.size()) fx_yaw = scene_.driver.actors[a.unit].facing + 1.5707963f;
    scale_effect_actor(a, hu, fx_scale);
}

render::HostLook SceneEmitter::host_look(const Unit& u) const {
    render::HostLook look;
    look.visible = !u.hidden && !(u.loaded && world_.cargo_hidden()) && !u.in_gas_structure && !sim::World::not_drawn(u);
    if (u.id < scene_.driver.actors.size() && scene_.driver.actors[u.id].bus_tint_set)
        for (std::size_t k = 0; k < 3; ++k) look.tint[k] = scene_.driver.actors[u.id].bus_tint[k];
    if (const UnitLook* fx = scene_.fx_host.look(u.id)) {
        if (fx->bus.bus_visible_set && !fx->bus.bus_visible) look.visible = false;
        if (fx->bus.bus_opacity_set) look.opacity = std::min(1.0f, fx->bus.bus_opacity);
        if (fx->bus.bus_tint_set)
            for (std::size_t k = 0; k < 3; ++k) look.tint[k] *= fx->bus.bus_tint[k];
    }
    const int player = u.mimic_player >= 0 ? u.mimic_player : u.player;
    look.team = team_colour_for(cat_, player, false);
    look.team_emissive = team_emissive_for(cat_, player);
    return look;
}

void SceneEmitter::site_clock(render::SiteWorld& site) const {
    site.clock_ms = clock_ms_;
    site.ground = [](const void* who, float x, float y) { return static_cast<const SceneEmitter*>(who)->ground_z_at(x, y); };
    site.who = this;
}

void SceneEmitter::host_site(const Unit& u, render::SiteWorld& site) {
    const render::ActorInstance* a = u.id < scene_.driver.actors.size() ? &scene_.driver.actors[u.id] : nullptr;
    if (u.id < scene_.pick_pose.size() && scene_.pick_pose[u.id].model && scene_.pick_pose[u.id].frame == scene_.pick_frame) {
        const MatchScene::PickPose& drawn = scene_.pick_pose[u.id];
        site.host.model = drawn.model;
        site.host.seq = drawn.seq;
        site.host.time_ms = drawn.time_ms;
        site.at = drawn.world;
    } else {
        float p[3];
        scene_.unit_attach_world(ctx_, camera_, u, nullptr, nullptr, p);
        const std::array<float, 3> s = unit_draw_scale(cat_, u.catalog_id);
        site.at = render::translation(p[0], p[1], p[2]) * render::rotation_z((a ? a->facing : 0.0f) + 1.5707963f) *
                  render::scaling(s[0], s[1], s[2]);
        if (a && a->model) {
            site.host.model = a->model;
            site.host.seq = scene_.driver.actors[u.id].current_sequence();
            site.host.time_ms = a->current_time();
        }
    }
    if (a && a->model == site.host.model) {
        site.host.turret_bone = a->turret_bone;
        site.host.turret_yaw = a->turret_yaw;
    }
}

bool SceneEmitter::site_effect_actor(const EffectActor& a, const float (&p)[3], float yaw, render::SiteFrame& frame) {
    static const bool kSiteOld = std::getenv("OMC_SITE_OPS_OLD") != nullptr;
    render::SiteRun& run = a.site_run;
    if (kSiteOld || a.script || !run.ops) return false;
    const std::vector<Unit>& units = world_.units();
    const bool hosted = a.unit < units.size() && units[a.unit].alive;
    if (run.started && (a.unit != sim::kNoTarget && (!hosted || (a.stationary && !a.held)))) {
        frame = run.last;
        return true;
    }
    render::SiteWorld site;
    site_clock(site);
    site.at = render::translation(p[0], p[1], p[2]) * render::rotation_z(yaw);
    if (hosted) host_site(units[a.unit], site);
    if (a.stationary || !a.model->projectors.empty()) {
        site.at.m[12] = a.x;
        site.at.m[13] = a.y;
    }
    site.has_target = a.tx != 0.0f || a.ty != 0.0f;
    site.target[0] = a.tx;
    site.target[1] = a.ty;
    if (site.has_target) site.target[2] = ground_z_at(a.tx, a.ty);
    if (!run.started) {
        site.seed = a.inst.seed;
        if (a.caster < units.size()) scene_.unit_attach_world(ctx_, camera_, units[a.caster], nullptr, nullptr, site.caster_at);
        if (a.target < units.size()) scene_.unit_attach_world(ctx_, camera_, units[a.target], nullptr, nullptr, site.target_at);
        run.seed = site.seed;
        std::copy(site.caster_at, site.caster_at + 3, run.caster_at);
        std::copy(site.target_at, site.target_at + 3, run.target_at);
    } else {
        site.seed = run.seed;
        std::copy(run.caster_at, run.caster_at + 3, site.caster_at);
        std::copy(run.target_at, run.target_at + 3, site.target_at);
    }
    frame = run.run(site);
    return true;
}

static bool binds_hardpoint(const data::Catalog& cat, const std::string& actor) {
    bool bound = false;
    for (const core::XmlNode& n : cat.resolved("CActorModel", actor)) {
        if (n.name != "HostedAttaches") continue;
        const std::string* name = n.attr("Name");
        bool hardpoint = false;
        for (const core::XmlNode* q : n.elements("AttachQuery"))
            if (const std::string* mth = q->attr("Methods"); mth &&
                mth->find("Hardpoint") != std::string::npos) hardpoint = true;
        if (!name || !hardpoint) continue;
        for (const core::XmlNode& o : cat.resolved("CActorModel", actor))
            if (o.name == "On")
                if (const std::string* s = o.attr("Send"); s &&
                    s->rfind("RefSetFromRequest " + *name + " ", 0) == 0) bound = true;
    }
    return bound;
}

void SceneEmitter::aim_effect_actor(const EffectActor& a, render::SceneInstance& inst, float (&p)[3], float fx_yaw,
                                    const float (&fx_scale)[3], bool attached) {
    std::unordered_map<std::string, bool>& binds = scene_.hardpoint_binds;
    auto bit = binds.find(a.actor);
    if (bit == binds.end())
        bit = binds.emplace(a.actor, binds_hardpoint(*cat_, a.actor)).first;
    int hb = -1;
    if (bit->second)
        for (std::size_t b = 0; b < a.model->bones.size(); ++b)
            if (a.model->bones[b].name == "Ref_Hardpoint") { hb = int(b); break; }
    if (hb >= 0) {
        if (attached && a.site_op.find("Weapon") != std::string::npos) {
            scene_.unit_attach_world(ctx_, camera_, world_.units()[a.unit], "Ref_Weapon", "Ref_Center", p);
            inst.world = render::translation(p[0], p[1],
                p[2]) * render::rotation_z(fx_yaw) * render::scaling(fx_scale[0], fx_scale[1], fx_scale[2]);
        }
        float tp[3] = {0.0f, 0.0f, 0.0f};
        scene_.unit_attach_world(ctx_, camera_, world_.units()[a.target], "Ref_Center", nullptr, tp, true);
        inst.beam_bone = hb;
        inst.beam_target = {tp[0], tp[1], tp[2]};
    }
}

struct SceneEmitter::DecalPose {
    struct BoxField {
        std::size_t projector;
        int field;
        float value;
    };
    float yaw;
    float (&p)[3];
    float (&scale)[3];
    std::vector<render::Mat4> bones;
    std::vector<float> sig;
    std::vector<BoxField> box_fields;
    std::vector<float> box_k;
    bool decal = false;
    float host_opacity = 1.0f;

    void read(const EffectActor& a);
    void read_boxes(const EffectActor& a);
    void read_bones(const EffectActor& a);
    void read_tiling(const EffectActor& a);
};

void SceneEmitter::DecalPose::read(const EffectActor& a) {
    bones = render::pose_world(*a.model, std::uint32_t(a.seq), a.time_ms);
    sig = {p[0], p[1], yaw, scale[0], scale[1], scale[2]};
    read_boxes(a);
    read_bones(a);
    read_tiling(a);
}

void SceneEmitter::DecalPose::read_boxes(const EffectActor& a) {
    static const bool kBoxAnimOld = std::getenv("OMC_PROJECTOR_BOX_ANIM_OLD") != nullptr;
    if (!kBoxAnimOld)
        for (std::size_t pi = 0; pi < a.model->projectors.size(); ++pi) {
            const formats::M3Projector& pj = a.model->projectors[pi];
            const float init[6] = {pj.z_bottom, pj.z_top, pj.x_left, pj.x_right, pj.y_front, pj.y_back};
            for (int k = 0; k < 6; ++k) {
                if (pj.box_flags[k] == 0) continue;
                float value = init[k];
                render::animated_layer_field(*a.model, std::uint32_t(a.seq), pj.box_interp[k], pj.box_flags[k],
                    pj.box_id[k], a.time_ms, 1, &init[k], &value);
                box_fields.push_back({pi, k, value});
                sig.push_back(value);
            }
        }
}

void SceneEmitter::DecalPose::read_bones(const EffectActor& a) {
    for (const formats::M3Projector& pj : a.model->projectors) {
        if (pj.type != 1 || pj.bone >= bones.size()) continue;
        decal = true;
        for (int k = 0; k < 16; ++k) sig.push_back(bones[pj.bone].m[k]);
    }
}

void SceneEmitter::DecalPose::read_tiling(const EffectActor& a) {
    static const bool kDecalClampOld = std::getenv("OMC_FX_DECAL_CLAMP_OLD") != nullptr;
    box_k.assign(a.model->projectors.size(), 1.0f);
    if (!kDecalClampOld)
        for (std::size_t pi = 0; pi < a.model->projectors.size(); ++pi) {
            const formats::M3Projector& pj = a.model->projectors[pi];
            if (pj.material_type != 1 || pj.material_index >= a.model->materials.size()) continue;
            for (const formats::M3Layer& ly : a.model->materials[pj.material_index].layers) {
                if (ly.usage != "Diffuse") continue;
                if ((ly.word36 & 0xcu) != 0) break;
                float til[2] = {ly.anim.uv_tiling[0], ly.anim.uv_tiling[1]};
                render::animated_layer_field(*a.model, std::uint32_t(a.seq), ly.anim.uv_tiling_interp,
                    ly.anim.uv_tiling_flags, ly.anim.uv_tiling_id, a.time_ms, 2,
                                             ly.anim.uv_tiling, til);
                if (std::isfinite(til[0]) && til[0] > 1e-3f) box_k[pi] = 1.0f / til[0];
                break;
            }
            sig.push_back(box_k[pi]);
        }
}

static void read_decal_life(const EffectActor& a, MatchScene::FxDecal& fd) {
    fd.attack_ms = fd.hold_ms = fd.decay_ms = 0.0f;
    for (const formats::M3Projector& pj : a.model->projectors)
        if (pj.type == 1 && pj.life_hold + pj.life_decay > 0.0f) {
            fd.attack_ms = std::max(fd.attack_ms, pj.life_attack * 1000.0f);
            fd.hold_ms = std::max(fd.hold_ms, pj.life_hold * 1000.0f);
            fd.decay_ms = std::max(fd.decay_ms, pj.life_decay * 1000.0f);
        }
}

static float decal_opacity(const EffectActor& a, const MatchScene::FxDecal& fd) {
    float op = 1.0f;
    static const bool kLifeHostOld = std::getenv("OMC_PROJECTOR_LIFE_HOST_OLD") != nullptr;
    if (fd.hold_ms + fd.decay_ms > 0.0f && kLifeHostOld) {
        if (fd.attack_ms > 0.0f && a.age_ms < fd.attack_ms) op = a.age_ms / fd.attack_ms;
        else if (const float after = a.age_ms - fd.attack_ms - fd.hold_ms; after > 0.0f) op = fd.decay_ms > 0.0f
            ? std::max(0.0f, 1.0f - after / fd.decay_ms) : 0.0f;
    } else if (fd.hold_ms + fd.decay_ms > 0.0f) {
        if (fd.attack_ms > 0.0f && a.age_ms < fd.attack_ms) op = a.age_ms / fd.attack_ms;
        if (a.end_ms >= 0.0f)
            if (const float after = a.age_ms - a.end_ms - fd.hold_ms; after > 0.0f)
                op = std::min(op, fd.decay_ms > 0.0f ? std::max(0.0f, 1.0f - after / fd.decay_ms) : 0.0f);
    }
    return op;
}

void SceneEmitter::build_effect_decal(const EffectActor& a, DecalPose& pose, MatchScene::FxDecal& fd) {
    static std::uint64_t next_fx_decal_key = std::uint64_t(3) << 48;
    static const bool kDecalClampOld = std::getenv("OMC_FX_DECAL_CLAMP_OLD") != nullptr;
    formats::PlacedDoodad d{};
    d.rotation = pose.yaw;
    d.sx = pose.scale[0];
    d.sy = pose.scale[1];
    d.sz = pose.scale[2];
    std::unique_ptr<formats::Model> box_model;
    if (!pose.box_fields.empty()) {
        box_model = std::make_unique<formats::Model>(*a.model);
        for (const DecalPose::BoxField& bf : pose.box_fields) {
            formats::M3Projector& bp = box_model->projectors[bf.projector];
            float* const field[6] = {&bp.z_bottom, &bp.z_top, &bp.x_left, &bp.x_right, &bp.y_front, &bp.y_back};
            *field[bf.field] = bf.value;
        }
    }
    const formats::Model* proj_model = box_model ? box_model.get() : a.model;
    const float cx = pose.p[0], cy = pose.p[1];
    const std::function<float(std::size_t)> scale_of = [&pose](std::size_t pi) { return pi < pose.box_k.size()
        ? pose.box_k[pi] : 1.0f; };
    fd.mesh = build_projector_items(std::vector<ProjectorItem>{{proj_model, d}}, 0.0f, [&](float x,
        float y) { return ground_z_at(cx + x, cy + y); }, 1.0f, nullptr, &pose.bones,
                                    &scale_of);
    if (!kDecalClampOld)
        for (formats::M3Material& mt : fd.mesh.materials)
            for (formats::M3Layer& ly : mt.layers)
                if (ly.usage == "Diffuse" && (ly.word36 & 0xcu) == 0) {
                    ly.anim.uv_tiling[0] = ly.anim.uv_tiling[1] = 1.0f;
                    ly.anim.uv_tiling_flags = 0;
                }
    fd.key = ++next_fx_decal_key;
    fd.sig = std::move(pose.sig);
    fd.seq = keep_layer_anims(fd.mesh, *a.model, a.seq) ? 0 : -1;
    read_decal_life(a, fd);
}

void SceneEmitter::emit_effect_decal(const EffectActor& a, DecalPose& pose) {
    pose.read(a);
    if (!pose.decal) return;
    const std::string key = a.actor + "#" + std::to_string(a.instance) + "#" + std::to_string(a.unit) + "#" + std::to_string(model_cache_key(a.model)) +
                            (a.fade_id ? "#f" + std::to_string(a.fade_id) : std::string());
    MatchScene::FxDecal& fd = scene_.fx_decals[key];
    fd.frame = scene_.fx_decal_frame + 1;
    bool same = fd.key != 0 && fd.sig.size() == pose.sig.size();
    for (std::size_t k = 0; same && k < pose.sig.size(); ++k) same = std::fabs(fd.sig[k] - pose.sig[k]) < 1e-3f;
    if (!same) build_effect_decal(a, pose, fd);
    const float op = decal_opacity(a, fd) * pose.host_opacity;
    if (op > 0.0f && fd.mesh.vertex_count && !fd.mesh.regions.empty()) {
        render::SceneInstance di;
        di.model = &fd.mesh;
        di.world = render::translation(pose.p[0], pose.p[1], 0.03f);
        di.mesh_version = fd.key;
        di.team = {0.0f, 0.0f, 0.0f, -1.0f};
        di.seq = fd.seq;
        di.time_ms = fd.seq >= 0 ? a.time_ms : 0.0f;
        di.opacity = op;
        scene.push_back(di);
    }
}

void SceneEmitter::emit_effect_actor(const EffectActor& a) {
    if (!a.model || a.seq < 0 || a.beam() || a.overlay()) return;
    if (fog_ready && !a.script && a.player != cfg_.human_player &&
        fog_view_.vision.state_at(sim::Fixed::from_double(a.x),
            sim::Fixed::from_double(a.y)) != sim::Visibility::Visible)
        return;
    float p[3] = {a.x, a.y, ground_z_at(a.x, a.y)};
    if (a.script) p[2] += a.z;
    const bool attached = (!a.stationary || a.held) && a.unit < world_.units().size() && world_.units()[a.unit].alive;
    float fx_yaw = 1.5707963f + 1.5707963f;
    if (a.script && a.yaw_set) fx_yaw = a.yaw + 1.5707963f;
    float fx_scale[3] = {a.scale[0], a.scale[1], a.scale[2]};
    render::SiteFrame frame;
    const bool sited = site_effect_actor(a, p, fx_yaw, frame);
    if (sited) {
        for (int k = 0; k < 3; ++k) p[k] = frame.p[k];
        fx_yaw = frame.yaw();
        static const bool kVisualsOld = std::getenv("OMC_ACTOR_VISUALS_OLD") != nullptr;
        if (attached && !kVisualsOld) scale_effect_actor(a, world_.units()[a.unit], fx_scale);
    } else if (attached) {
        place_effect_actor(a, p, fx_yaw, fx_scale);
    }
    render::SceneInstance inst;
    inst.model = a.model;
    inst.source_id = render::source_id(render::SourceKind::Actor, a.instance, a.unit, a.field_key, a.script_key, render::source_part(a.actor));
    inst.world = render::translation(p[0], p[1], p[2]) * render::rotation_z(fx_yaw) *
                 render::scaling(fx_scale[0], fx_scale[1], fx_scale[2]);
    if (sited) inst.world = frame.world(fx_scale);
    inst.seq = a.seq;
    inst.time_ms = a.time_ms;
    inst.alive_ms = a.age_ms;
    inst.looped = a.inst.looped() ? 1 : 0;
    if (const render::AnimSlot* ts = a.inst.top_slot(); ts && ts->rate > 0.0f) inst.clip_rate = ts->rate;
    inst.team = team_colour_for(cat_, a.player, false);
    inst.team_emissive = team_emissive_for(cat_, a.player);
    static const bool kBusOpacityOld = std::getenv("OMC_ACTOR_VISIBILITY_OLD") != nullptr;
    if (!kBusOpacityOld) {
        if (a.inst.bus_visible_set && !a.inst.bus_visible) return;
        if (a.inst.bus_opacity_set) {
            if (a.inst.bus_opacity <= 0.0f) return;
            inst.opacity = std::min(inst.opacity, a.inst.bus_opacity);
        }
    }
    render::LookTie& tie = a.site_run.tie;
    if (tie.wants_host() && a.unit < world_.units().size() && world_.units()[a.unit].alive)
        tie.take(host_look(world_.units()[a.unit]));
    if (!tie.apply(inst)) return;
    static const bool kHardpointOld = std::getenv("OMC_FX_HARDPOINT_TARGET_OLD") != nullptr;
    if (!kHardpointOld && cat_ && a.target < world_.units().size() && world_.units()[a.target].alive)
        aim_effect_actor(a, inst, p, fx_yaw, fx_scale, attached && !sited);
    if (attached && !a.fade_id) scene_.note_part(a.unit, inst);
    if (!a.fade_id) scene.push_back(inst);
    if (a.script && !a.fade_id) ++script_actors_.point_drawn;
    static const bool kFxDecalOld = std::getenv("OMC_FX_DECAL_OLD") != nullptr;
    if (!kFxDecalOld && a.model && !a.model->projectors.empty() && a.seq >= 0 &&
        std::size_t(a.seq) < a.model->sequences.size()) {
        DecalPose pose{fx_yaw, p, fx_scale, {}, {}, {}, {}};
        if (tie.taken && tie.inherits.opacity) pose.host_opacity = tie.look.opacity;
        emit_effect_decal(a, pose);
    }
}

void SceneEmitter::emit_effect_actors() {
    script_actors_.point_drawn = 0;
    script_actors_.doodad_drawn = 0;
    std::vector<const EffectActor*> fx_drawn;
    fx_drawn.reserve(scene_.fx_host.actors().size() + scene_.fx_host.fading().size());
    for (const EffectActor& a : scene_.fx_host.actors()) fx_drawn.push_back(&a);
    for (const EffectActor& a : scene_.fx_host.fading()) fx_drawn.push_back(&a);
    for (const EffectActor* drawn : fx_drawn) emit_effect_actor(*drawn);
    ++scene_.fx_decal_frame;
    for (auto it = scene_.fx_decals.begin(); it != scene_.fx_decals.end();) it = it->second.frame == scene_.fx_decal_frame ? std::next(it) : scene_.fx_decals.erase(it);
}

}
