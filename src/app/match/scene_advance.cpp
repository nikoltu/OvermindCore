#include "match_internal.hpp"

#include "omc/render/clip_clock.hpp"

namespace omc::app {

void MatchScene::advance_upgrade_flash(const MatchContext& ctx, std::size_t np, float dt_s) {
    if (upg_seen.size() != np) { upg_seen.assign(np, 0); upg_flash_s.assign(np, 0.0f);
        for (std::size_t p = 0; p < np; ++p) upg_seen[p] = sim::RuleAccess::upgrade_level(ctx.world, int32_t(p)); }
    for (std::size_t p = 0; p < np; ++p) {
        const std::vector<std::string>& done = ctx.world.researched(int32_t(p));
        const std::size_t n = sim::RuleAccess::upgrade_level(ctx.world, int32_t(p));
        for (std::size_t k = sim::RuleAccess::upgrades_below(ctx.world, int32_t(p), std::uint32_t(upg_seen[p])); k < done.size(); ++k)
            if (!data::is_script_write(done[k])) upg_flash_s[p] = 0.5f;
        upg_seen[p] = n;
        if (upg_flash_s[p] > 0.0f) upg_flash_s[p] = std::max(0.0f, upg_flash_s[p] - dt_s);
    }
}

void MatchScene::see_deaths(const MatchContext& ctx, const CameraRig& camera, const MeleeLayout& layout,
                            MatchSound& sound,
        const FogView& fog) {
    if (death_seen.size() < ctx.world.units().size())
        death_seen.resize(ctx.world.units().size(), 0);
    for (std::uint32_t id = 0; id < ctx.world.units().size(); ++id) {
        const Unit& u = ctx.world.unit(id);
        if (!u.alive && !death_seen[id]) {
            death_seen[id] = 1;
            if (u.player >= 0) {
                spawn_corpse(ctx, camera, layout, sound, u);
                const auto snap = fog.snapshots.find(id);
                if (snap == fog.snapshots.end() || !snap->second.has_splat) splat_quads.erase(id);
            }
        }
    }
    if (constructing_seen.size() < ctx.world.units().size()) constructing_seen.resize(ctx.world.units().size(), 0);
    for (std::uint32_t id = 0; id < ctx.world.units().size(); ++id) {
        const Unit& u = ctx.world.unit(id);
        constructing_seen[id] = (u.alive && u.constructing) ? 1 : 0;
    }
}

void MatchScene::advance_beams(const MatchContext& ctx, float dt_s) {
    if (beams.empty()) return;
    for (BeamFx& b : beams) {
        b.time_ms += dt_s * 1000.0f;
        b.idle_ms += dt_s * 1000.0f;
        const auto len = [&](int ph) {
            const int sq = b.seq[ph];
            return (b.model && sq >= 0 && std::size_t(sq) < b.model->sequences.size())
                       ? float(b.model->sequences[std::size_t(sq)].length_ms()) : 0.0f;
        };
        const bool lost = b.attacker >= ctx.world.units().size() || !ctx.world.units()[b.attacker].alive ||
                          (!b.point && (b.target >= ctx.world.units().size() || !ctx.world.units()[b.target].alive));
        if (b.phase == 0 && b.time_ms >= len(0)) { b.phase = 1; b.time_ms = render::into_next_clip(b.time_ms, len(0)); }
        if (b.phase == 1) {
            const bool held_open = b.continuous || b.point;
            const bool close = held_open ? (lost || b.idle_ms > b.keep_ms) : (b.time_ms >= len(1));
            if (close) { b.phase = 2; b.time_ms = held_open ? 0.0f : render::into_next_clip(b.time_ms, len(1)); b.turns = 0; }
            else if (held_open) render::turn_clip(b.time_ms, len(1), b.turns);
        }
    }
    beams.erase(std::remove_if(beams.begin(), beams.end(), [](const BeamFx& b) {
                     if (b.phase < 2) return false;
                     const int sq = b.seq[2];
                     const float l = (b.model && sq >= 0 && std::size_t(sq) < b.model->sequences.size())
                                         ? float(b.model->sequences[std::size_t(sq)].length_ms()) : 0.0f;
                     return b.time_ms >= l;
                 }),
                 beams.end());
}

void MatchScene::advance_effect_doodads(float fx_dt_ms) {
    if (effect_doodads.empty()) return;
    for (EffectDoodad& d : effect_doodads) {
        d.time_ms += fx_dt_ms;
        const int sq = d.seq[d.phase];
        const float len = (d.model && sq >= 0) ? float(d.model->sequences[std::size_t(sq)].length_ms()) : 0.0f;
        if (d.phase == 0 && d.time_ms >= len) { d.phase = 1; d.time_ms = render::into_next_clip(d.time_ms, len); }
        else if (d.phase == 1) render::turn_clip(d.time_ms, len, d.turns);
        else if (d.phase == 2 && (sq < 0 || d.time_ms >= len)) d.phase = 3;
    }
    effect_doodads.erase(std::remove_if(effect_doodads.begin(), effect_doodads.end(),
                                         [](const EffectDoodad& d) { return d.phase >= 3; }),
                          effect_doodads.end());
}

void MatchScene::keep_actor_beams(const MatchContext& ctx, const CameraRig& camera) {
    for (const EffectActor& a : fx_host.actors()) {
        if (!a.beam() || a.closing() || a.caster >= ctx.world.units().size()) continue;
        if (a.target >= ctx.world.units().size()) {
            if (a.tx == 0.0f && a.ty == 0.0f) continue;
            beam_refresh(ctx, a.caster, 0xFFFFFFFFu, 2, a.actor, true, 250.0f);
            for (BeamFx& b : beams)
                if (b.attacker == a.caster && b.slot == 2 && b.heal && b.phase < 2) {
                    b.point = true;
                    b.target = 0xFFFFFFFFu;
                    b.to[0] = a.tx;
                    b.to[1] = a.ty;
                    b.to[2] = camera.ground_z_at(ctx, a.tx, a.ty);
                }
            continue;
        }
        beam_refresh(ctx, a.caster, a.target, 2, a.actor, true, 250.0f);
        for (BeamFx& b : beams)
            if (b.attacker == a.caster && b.slot == 2 && b.heal && b.phase < 2) {
                static const bool kSiteOld = std::getenv("OMC_SITE_OPS_OLD") != nullptr;
                const data::SiteOp* at = kSiteOld || !a.site_run.ops ? nullptr : a.site_run.ops->attach();
                if (at && !at->point.empty()) b.site = at->point.c_str();
                else if (kSiteOld && a.site_op.find("Weapon") != std::string::npos) b.site = "Ref_Weapon";
            }
    }
}

void MatchScene::advance_impacts(const MatchContext& ctx, const CameraRig& camera, float accum_ms, float fx_dt_ms) {
    if (impacts.empty()) return;
    for (ImpactFx& f : impacts) {
        f.time_ms += fx_dt_ms;
        if (f.host == kNoFxHost) continue;
        if (f.host >= ctx.world.units().size() || !ctx.world.units()[f.host].alive ||
            f.host >= driver.actors.size()) {
            f.host = kNoFxHost;
            continue;
        }
        place_launch_fx(ctx, camera, accum_ms, ctx.world.units()[f.host], f);
        f.yaw = driver.actors[f.host].facing + f.host_dyaw;
    }
    impacts.erase(std::remove_if(impacts.begin(), impacts.end(),
                                    [](const ImpactFx& f) { return f.length_ms <= 0.0f ||
                                        f.time_ms >= f.length_ms; }),
                     impacts.end());
}

void MatchScene::advance_corpses(float fx_dt_ms) {
    if (corpses.empty()) return;
    static const bool kDeadOld = std::getenv("OMC_CORPSE_DEAD_OLD") != nullptr;
    std::size_t keep = 0;
    for (std::size_t i = 0; i < corpses.size(); ++i)
        if (advance_corpse(corpses[i], fx_dt_ms, !kDeadOld)) {
            if (keep != i) corpses[keep] = corpses[i];
            ++keep;
        }
    corpses.resize(keep);
}

void MatchScene::advance_death_splats(float fx_dt_ms) {
    if (death_splats.empty()) return;
    for (DeathSplat& s : death_splats) s.age_ms += fx_dt_ms;
    death_splats.erase(std::remove_if(death_splats.begin(), death_splats.end(),
                                       [](const DeathSplat& s) { return s.age_ms >= s.attack_ms + s.hold_ms + s.decay_ms; }),
                        death_splats.end());
}

}
