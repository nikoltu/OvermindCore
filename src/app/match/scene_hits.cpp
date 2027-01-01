#include "match_internal.hpp"

namespace omc::app {

static int start_clip(const formats::Model& m, std::uint32_t seed) {
    int seq = render::select_sequence(m, {"Birth"}, seed);
    if (seq < 0) seq = render::select_sequence(m, {"Stand"}, seed);
    return seq < 0 ? 0 : seq;
}

void MatchScene::add_impact(const ImpactFx& f) {
    if (impacts.size() >= 512) return;
    impacts.push_back(f);
    impacts.back().serial = ++fx_serial;
}

void MatchScene::add_shield_ripple(const MatchContext& ctx, const ImpactFx& sf, std::uint32_t target, float ax,
                                   float ay, float an) {
    const formats::Model* rm = ctx.models->cmodel(*ctx.store, flare.ripple_model);
    if (!rm || rm->sequences.empty()) return;
    int rseq = render::select_sequence(*rm, flare.ripple_clip, target);
    if (rseq < 0) rseq = 0;
    ImpactFx rf = sf;
    rf.model = rm;
    rf.seq = rseq;
    rf.length_ms = float(rm->sequences[std::size_t(rseq)].length_ms());
    rf.x = sf.x + ax / an * sf.scale;
    rf.y = sf.y + ay / an * sf.scale;
    rf.scale = 1.0f;
    add_impact(rf);
}

void MatchScene::add_shield_flare(const MatchContext& ctx, const CameraRig& camera,
        const sim::World::HitEvent& h, const sim::Unit& shooter, const sim::Unit& victim,
        bool flare_data) {
    const formats::Model* sm = ctx.models->cmodel(*ctx.store, flare_data
        ? flare.model : std::string("ProtossShieldDamage"));
    if (!sm || sm->sequences.empty()) return;
    int sseq = render::select_sequence(*sm, flare_data
        ? flare.clip : std::vector<std::string>{"Birth"}, h.target);
    if (sseq < 0) sseq = render::select_sequence(*sm, {"Stand"}, h.target);
    if (sseq < 0) sseq = 0;
    ImpactFx sf;
    sf.model = sm;
    sf.seq = sseq;
    sf.length_ms = float(sm->sequences[std::size_t(sseq)].length_ms());
    float c3[3];
    unit_attach_world(ctx, camera, victim, "Ref_Center", nullptr, c3);
    sf.x = c3[0]; sf.y = c3[1]; sf.z = c3[2];
    const float ax = float(shooter.x.to_double()) - sf.x, ay = float(shooter.y.to_double()) - sf.y;
    if (ax != 0.0f || ay != 0.0f) sf.yaw = std::atan2(ay, ax);
    const float dmg01 = std::min(1.0f, std::max(0.0f, (float(h.amount.to_double()) - 5.0f) / (45.0f - 5.0f)));
    sf.scale = 0.7f + (2.0f - 0.7f) * dmg01;
    if (flare_data) sf.scale = app::shield_flare_radius(flare, float(h.amount.to_double()));
    sf.player = victim.player;
    add_impact(sf);
    const float an = std::sqrt(ax * ax + ay * ay);
    if (flare_data && !flare.ripple_model.empty() && an > 0.0f) add_shield_ripple(ctx, sf, h.target, ax, ay, an);
}

void MatchScene::impact_point(const MatchContext& ctx, const CameraRig& camera,
        const sim::World::HitEvent& h, const sim::Unit& shooter, const sim::Unit& victim,
        const std::string& wid, ImpactFx& f) {
    f.x = float(h.x.to_double());
    f.y = float(h.y.to_double());
    f.z = camera.ground_z_at(ctx, f.x, f.y);
    if (victim.id < driver.actors.size()) {
        render::ActorInstance& ta = driver.actors[victim.id];
        render::Mat4 att;
        const int tseq = ta.model ? ta.current_sequence() : -1;
        if (tseq >= 0 &&
            render::attachment_transform(*ta.model, "Ref_Center", std::uint32_t(tseq), ta.current_time(), att))
            f.z += att.m[14];
    }
    if (victim.flying && ctx.cat) f.z += ctx.cat->unit_display_height(victim.catalog_id);
    if (ctx.cat && !wid.empty()) {
        auto vit = volume_impacts.find(wid);
        if (vit == volume_impacts.end())
            vit = volume_impacts.emplace(wid,
                ctx.cat->weapon_impact_attach_methods(wid).find("AMVolumesTargets") != std::string::npos).first;
        float vp[3];
        if (vit->second &&
            impact_volume_point(ctx, camera, victim, float(shooter.x.to_double()),
                float(shooter.y.to_double()),
                                (std::uint64_t(h.attacker) << 32) ^ (std::uint64_t(ctx.world.tick()) << 12) ^ h.target, vp)) {
            f.x = vp[0];
            f.y = vp[1];
            f.z = vp[2];
        }
    }
    f.player = victim.player;
}

void MatchScene::add_surface_impact(const MatchContext& ctx, const CameraRig& camera,
        const sim::World::HitEvent& h, const sim::Unit& shooter, const sim::Unit& victim,
        const std::string& wid) {
    if (surface_cat != ctx.cat) {
        squib_types.clear();
        impact_reactions.clear();
        surface_cat = ctx.cat;
    }
    std::string surface;
    if (victim.shields_max.raw() > 0 && h.on_shields) {
        surface = "Shield";
    } else {
        auto sit = squib_types.find(victim.catalog_id);
        if (sit == squib_types.end()) sit = squib_types.emplace(victim.catalog_id,
            data::resolve_unit_squib_type(*ctx.cat, victim.catalog_id)).first;
        surface = sit->second;
    }
    const std::string key = wid + "|" + surface;
    auto rit = impact_reactions.find(key);
    if (rit == impact_reactions.end()) rit = impact_reactions.emplace(key,
        ctx.cat->weapon_impact_reaction_id(wid, surface).value_or(std::string())).first;
    if (!rit->second.empty())
        if (const formats::Model* rm = ctx.models->cmodel(*ctx.store, rit->second); rm && !rm->sequences.empty()) {
            const int rseq = start_clip(*rm, h.target);
            ImpactFx rf;
            rf.model = rm;
            rf.seq = rseq;
            rf.length_ms = float(rm->sequences[std::size_t(rseq)].length_ms());
            impact_point(ctx, camera, h, shooter, victim, wid, rf);
            const float ax = float(shooter.x.to_double()) - rf.x, ay = float(shooter.y.to_double()) - rf.y;
            if (ax != 0.0f || ay != 0.0f) rf.yaw = std::atan2(ay, ax);
            add_impact(rf);
        }
}

void MatchScene::show_hit(const MatchContext& ctx, const CameraRig& camera, const sim::World::HitEvent& h) {
    const Unit& shooter = ctx.world.units()[h.attacker];
    const Unit& victim = ctx.world.units()[h.target];
    const std::string& wid = h.slot == 1 ? shooter.wpn2_id : shooter.wpn_id;
    static const bool kFlareOld = std::getenv("OMC_SHIELD_FLARE_OLD") != nullptr;
    if (ctx.cat && flare_cat != ctx.cat) {
        flare = app::shield_flare_spec(*ctx.cat);
        flare_cat = ctx.cat;
    }
    const bool flare_data = !kFlareOld && flare.valid();
    if (victim.shields_max.raw() > 0 && h.on_shields) add_shield_flare(ctx, camera, h, shooter, victim, flare_data);
    const formats::Model* fm = ctx.models->impact_model(*ctx.store, wid);
    if (OMC_ENV_ONCE("OMC_SHOT_TRACE")) {
        static std::set<std::string> told_impact;
        if (told_impact.insert(shooter.catalog_id + "/" + wid).second)
            std::fprintf(stderr, "[impact] %s weapon '%s' hit -> %s (%zu clips)\n", shooter.catalog_id.c_str(),
                wid.c_str(), fm ? "an impact model" : "NO IMPACT",
                         fm ? fm->sequences.size() : std::size_t(0));
    }
    static const bool kSurfaceOld = std::getenv("OMC_IMPACT_SURFACE_OLD") != nullptr;
    if (!kSurfaceOld && ctx.cat && !wid.empty()) add_surface_impact(ctx, camera, h, shooter, victim, wid);
    if (!fm || fm->sequences.empty()) return;
    const int seq = start_clip(*fm, h.target);
    ImpactFx fx;
    fx.model = fm;
    fx.seq = seq;
    fx.length_ms = float(fm->sequences[std::size_t(seq)].length_ms());
    impact_point(ctx, camera, h, shooter, victim, wid, fx);
    add_impact(fx);
}

void MatchScene::show_hits(const MatchContext& ctx, const CameraRig& camera) {
    for (const sim::World::HitEvent& h : ctx.world.take_hit_events())
        if (h.attacker < ctx.world.units().size() && h.target < ctx.world.units().size()) show_hit(ctx, camera, h);
}

void MatchScene::show_launches(const MatchContext& ctx, const CameraRig& camera, float accum_ms) {
    static const bool kLaunchHostOld = std::getenv("OMC_FX_LAUNCH_HOST_OLD") != nullptr;
    for (const sim::World::LaunchEvent& l : ctx.world.take_launch_events()) {
        if (l.attacker >= ctx.world.units().size()) continue;
        const Unit& shooter = ctx.world.units()[l.attacker];
        const std::string& wid = l.slot == 1 ? shooter.wpn2_id : shooter.wpn_id;
        if (!wid.empty() && l.target < ctx.world.units().size()) {
            const float period_ms = float((l.slot == 1
                ? shooter.wpn2_period : shooter.wpn_period).to_double()) * 1000.0f;
            beam_refresh(ctx, l.attacker, l.target, l.slot, wid, false, std::max(250.0f, period_ms * 1.5f));
        }
        const formats::Model* fm = ctx.models->launch_model(*ctx.store, wid);
        if (!fm || fm->sequences.empty()) continue;
        const int seq = start_clip(*fm, l.attacker);
        ImpactFx fx;
        fx.model = fm;
        fx.seq = seq;
        fx.length_ms = float(fm->sequences[std::size_t(seq)].length_ms());
        place_launch_fx(ctx, camera, accum_ms, shooter, fx);
        if (l.target < ctx.world.units().size()) {
            const Unit& t = ctx.world.units()[l.target];
            const float tx = float(t.x.to_double()), ty = float(t.y.to_double());
            if (tx != fx.x || ty != fx.y) fx.yaw = std::atan2(ty - fx.y, tx - fx.x);
        }
        fx.player = shooter.player;
        if (!kLaunchHostOld && shooter.id < driver.actors.size()) {
            fx.host = shooter.id;
            fx.host_dyaw = fx.yaw - driver.actors[shooter.id].facing;
        }
        add_impact(fx);
    }
}

void MatchScene::show_landings(const MatchContext& ctx, const CameraRig& camera) {
    static const bool kFxLandOld = std::getenv("OMC_ACTOR_VISUALS_OLD") != nullptr;
    if (kFxLandOld || !ctx.models || !ctx.store || !ctx.cat) return;
    for (const sim::PendingEffect& pe : ctx.world.pending_effects()) {
        if (pe.missile_tag == 0 || pe.flight.raw() <= 0) continue;
        if (pe.remaining.to_double() * double(sim::World::kTicksPerSecond) > 1.0) continue;
        if (effect_tag_names.empty())
            for (const std::string& id : ctx.cat->ids("CEffect")) effect_tag_names.emplace(behavior_id_hash(id), id);
        const auto nm = effect_tag_names.find(pe.missile_tag);
        if (nm == effect_tag_names.end()) continue;
        const formats::Model* fm = ctx.models->impact_model(*ctx.store, nm->second);
        if (!fm || fm->sequences.empty()) continue;
        const int seq = start_clip(*fm, pe.ctx.target);
        ImpactFx fx;
        fx.model = fm;
        fx.seq = seq;
        fx.length_ms = float(fm->sequences[std::size_t(seq)].length_ms());
        fx.x = float(pe.ctx.tx.to_double());
        fx.y = float(pe.ctx.ty.to_double());
        fx.z = camera.ground_z_at(ctx, fx.x, fx.y);
        fx.player = pe.ctx.origin;
        if (pe.home && pe.ctx.target < ctx.world.units().size() && ctx.world.units()[pe.ctx.target].alive) {
            float c3[3];
            unit_attach_world(ctx, camera, ctx.world.units()[pe.ctx.target], "Ref_Center", nullptr, c3);
            fx.x = c3[0];
            fx.y = c3[1];
            fx.z = c3[2];
        }
        add_impact(fx);
    }
}

static std::string recharge_beam_of(const data::Catalog& cat, const std::string& type) {
    std::string beam;
    for (const std::string& ab : cat.array_links("CUnit", type, "AbilArray")) {
        if (ab.empty() || !beam.empty()) continue;
        std::string eff = cat.scalar("CAbil", ab, "Effect").value_or("");
        if (eff.empty()) eff = ab;
        for (const data::Catalog::ActorSubscription& s : cat.actors_on("Effect", eff, "Start")) {
            if (s.family != "CActorAction") continue;
            std::string b = cat.scalar(s.family, s.actor, "Beam").value_or("");
            const std::string token = s.actor.substr(0, s.actor.find('@'));
            const std::size_t at = b.find("##id##");
            if (at != std::string::npos) b.replace(at, 6, token);
            if (!b.empty()) { beam = b; break; }
        }
    }
    return beam;
}

void MatchScene::keep_heal_beams(const MatchContext& ctx) {
    for (const sim::HealerInstance& h : ctx.world.healers()) {
        if (h.vital != sim::HealVital::Life) continue;
        if (h.caster >= ctx.world.units().size() || h.target >= ctx.world.units().size()) continue;
        if (!ctx.world.units()[h.caster].alive || !ctx.world.units()[h.target].alive) continue;
        beam_refresh(ctx, h.caster, h.target, 0, "MedivacHealBeam", true, 250.0f);
    }
}

void MatchScene::keep_recharge_beams(const MatchContext& ctx) {
    static const bool kBatteryBeamOld = std::getenv("OMC_BATTERY_BEAM_OLD") != nullptr;
    if (kBatteryBeamOld || !ctx.cat) return;
    for (const sim::HealerInstance& h : ctx.world.healers()) {
        if (h.vital == sim::HealVital::Life) continue;
        if (h.caster >= ctx.world.units().size() || h.target >= ctx.world.units().size()) continue;
        if (!ctx.world.units()[h.caster].alive || !ctx.world.units()[h.target].alive) continue;
        const std::string& type = ctx.world.units()[h.caster].catalog_id;
        auto it = recharge_beam.find(type);
        if (it == recharge_beam.end())
            it = recharge_beam.emplace(type, recharge_beam_of(*ctx.cat, type)).first;
        if (!it->second.empty()) beam_refresh(ctx, h.caster, h.target, 1, it->second, true, 250.0f);
    }
}

void MatchScene::show_reactions(const MatchContext& ctx, const CameraRig& camera) {
    for (const ActionReaction& rx : fx_host.take_reactions()) {
        if (rx.cmodel.empty() || !ctx.models || !ctx.store) continue;
        const formats::Model* rm = ctx.models->cmodel(*ctx.store, rx.cmodel);
        if (!rm || rm->sequences.empty()) continue;
        const int rseq = start_clip(*rm, rx.unit);
        ImpactFx rf;
        rf.model = rm;
        rf.seq = rseq;
        rf.length_ms = float(rm->sequences[std::size_t(rseq)].length_ms());
        rf.x = rx.x;
        rf.y = rx.y;
        rf.z = camera.ground_z_at(ctx, rf.x, rf.y);
        if (rx.unit < driver.actors.size() && rx.unit < ctx.world.units().size()) {
            render::ActorInstance& ta = driver.actors[rx.unit];
            render::Mat4 att;
            const int tseq = ta.model ? ta.current_sequence() : -1;
            if (tseq >= 0 &&
                render::attachment_transform(*ta.model, "Ref_Center", std::uint32_t(tseq), ta.current_time(), att))
                rf.z += att.m[14];
            const Unit& vu = ctx.world.units()[rx.unit];
            if (vu.flying && ctx.cat) rf.z += ctx.cat->unit_display_height(vu.catalog_id);
            rf.player = vu.player;
        }
        add_impact(rf);
    }
}

}
