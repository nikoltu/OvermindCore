#include "frame_record.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include "omc/render/look_env.hpp"

namespace omc::render {

void SceneRenderer::fit_light(FrameRecord& fr) {
    const Camera& cam = fr.cam;
    fr.view_proj = cam.view_proj(float(targets_.width) / float(targets_.height));
    const bool kSsaoEnv = OMC_LOOK_ENV("OMC_SSAO") != nullptr;
    fr.ssao_on = (kSsaoEnv || (tun_.live_quality && render_quality().occlusion_in(cam.story))) && tun_.ao_radius > 0.0f && !cam.transparent_clear && !cam.orthographic && tun_.gamma_space && tun_.rig.present;

    fr.shadow_dir = tun_.light_dir;
    fr.rig_swap = OMC_LOOK_ENV("OMC_RIG_SWAP") && tun_.rig.present && tun_.rig.fill.present;
    if (fr.rig_swap) {
        const float sgn = dot(tun_.light_dir, tun_.rig.key.dir) < 0.0f ? -1.0f : 1.0f;
        fr.shadow_dir = normalize(Vec3{sgn * tun_.rig.fill.dir.x, sgn * tun_.rig.fill.dir.y, sgn * tun_.rig.fill.dir.z});
    }
    fr.box =
        fit_shadow_ortho(scratch_.aabb_min, scratch_.aabb_max, cam, float(targets_.width) / float(targets_.height), fr.shadow_dir,
                         tun_.fit_pad, tun_.shadow_dim, tun_.shadow_clip, tun_.camera_fit_shadow);
    static const bool kHoldOld = std::getenv("OMC_SHADOW_HOLD_OLD") != nullptr;
    if (tun_.camera_fit_shadow && !kHoldOld) {
        fr.box = shadow_box_.fit(fr.box, fr.shadow_dir, tun_.shadow_dim);
        frame_prof_count("shadow.box_steps", double(shadow_box_.steps()));
    }
    if (OMC_LOOK_ENV("OMC_LIGHT_TRACE"))
        std::fprintf(stderr, "shadow fit: aabb (%.1f,%.1f,%.1f)-(%.1f,%.1f,%.1f) box x[%.1f,%.1f] y[%.1f,%.1f] z[%.1f,%.1f] texel %.3f clip %.1f camfit %d\n",
                     scratch_.aabb_min.x, scratch_.aabb_min.y, scratch_.aabb_min.z, scratch_.aabb_max.x, scratch_.aabb_max.y, scratch_.aabb_max.z, fr.box.xmn, fr.box.xmx, fr.box.ymn, fr.box.ymx,
                     fr.box.znear, fr.box.zfar, double(fr.box.texel(tun_.shadow_dim)), double(tun_.shadow_clip), int(tun_.camera_fit_shadow));
    Mat4 lview = look_at(fr.box.eye, fr.box.center, fr.box.up);
    Mat4 lproj = ortho(fr.box.xmn, fr.box.xmx, fr.box.ymn, fr.box.ymx, fr.box.znear, fr.box.zfar);
    fr.light_vp = lproj * lview;
}

void SceneRenderer::view_globals(FrameRecord& fr) {
    const Camera& cam = fr.cam;
    GlobalsUBO& globals = fr.globals;
    std::memcpy(globals.viewProj, fr.view_proj.m.data(), 64);
    std::memcpy(globals.lightVP, fr.light_vp.m.data(), 64);
    globals.shadowParams[0] = 1.0f / float(tun_.shadow_dim);
    globals.shadowParams[1] = tun_.depth_bias;
    if (const char* sb = OMC_LOOK_ENV("OMC_SHADOW_BIAS")) globals.shadowParams[1] = float(std::atof(sb));
    {
        const char* sw = OMC_LOOK_ENV("OMC_SHADOW_BIAS_WORLD");
        const float world_bias = sw ? float(std::atof(sw)) : (tun_.camera_fit_shadow ? 0.04f : 0.0f);
        if (world_bias > 0.0f && fr.box.zfar > fr.box.znear && !OMC_LOOK_ENV("OMC_SHADOW_BIAS")) globals.shadowParams[1] = world_bias / (fr.box.zfar - fr.box.znear);
    }
    fr.shadow_q = tun_.live_quality ? render_quality().shadows : ShadowQuality::Full;
    globals.shadowParams[2] = (OMC_LOOK_ENV("OMC_NO_SHADOW") || fr.shadow_q == ShadowQuality::Off) ? 0.0f : tun_.shadow_strength;
    globals.shadowParams[3] = tun_.gloss;
    globals.eyePos[0] = cam.eye.x;
    globals.eyePos[1] = cam.eye.y;
    globals.eyePos[2] = cam.eye.z;
    globals.eyePos[3] = OMC_LOOK_ENV("OMC_NO_SPEC") || (tun_.live_quality && !render_quality().highlights()) ? 0.0f : tun_.spec_strength;
    globals.lightDir[0] = fr.shadow_dir.x;
    globals.lightDir[1] = fr.shadow_dir.y;
    globals.lightDir[2] = fr.shadow_dir.z;
    globals.lightDir[3] = 0.0f;
    globals.lightDir[3] = tun_.gamma_space ? 1.0f : 0.0f;
    if (const char* dl = OMC_LOOK_ENV("OMC_DBL_LAMBERT")) globals.lightDir[3] = std::string(dl) == "all" ? 2.0f : std::string(dl) == "off" ? 0.0f : 1.0f;
    if (OMC_LOOK_ENV("OMC_SPEC_GATE_NL0")) globals.lightDir[3] += 0.25f;
    if (OMC_LOOK_ENV("OMC_PROJ_MODEL_LIGHT")) globals.lightDir[3] += 0.5f;
    if (OMC_LOOK_ENV("OMC_SPEC_LAYER_ALPHA")) globals.lightDir[3] += 0.125f;
    globals.shadowExtra[3] = OMC_LOOK_ENV("OMC_TERRAIN_TINT_ALBEDO_OLD") ? 1.0f : 0.0f;
    globals.rigAmbient[0] = tun_.rig.ambient[0];
    globals.rigAmbient[1] = tun_.rig.ambient[1];
    globals.rigAmbient[2] = tun_.rig.ambient[2];
    globals.rigAmbient[3] = tun_.rig.present ? 1.0f : 0.0f;
    if (OMC_LOOK_ENV("OMC_LIGHT_TRACE"))
        std::fprintf(stderr, "rig ambient=(%.3f,%.3f,%.3f) HDRAmbientMultiplier %.3f bloom threshold %.3f gain %.3f scale %.3f\n", double(tun_.rig.ambient[0]),
                     double(tun_.rig.ambient[1]), double(tun_.rig.ambient[2]), double(tun_.hdr_ambient_mult), double(tun_.bloom_threshold), double(tun_.bloom_gain), double(tun_.bloom_scale));
}

void SceneRenderer::rig_globals(FrameRecord& fr) {
    GlobalsUBO& globals = fr.globals;
    const RigLight* ls[3] = {&tun_.rig.key, &tun_.rig.fill, &tun_.rig.back};
    if (fr.rig_swap) std::swap(ls[0], ls[1]);
    for (int i = 0; i < 3; ++i) {
        globals.rigDir[i][0] = ls[i]->dir.x;
        globals.rigDir[i][1] = ls[i]->dir.y;
        globals.rigDir[i][2] = ls[i]->dir.z;
        globals.rigDir[i][3] = (ls[i]->present && !(i > 0 && OMC_LOOK_ENV("OMC_NO_FILLBACK"))) ? 1.0f : 0.0f;
        for (int c = 0; c < 3; ++c) globals.rigColor[i][c] = ls[i]->color[c];
        if (const char* fb = i > 0 ? OMC_LOOK_ENV("OMC_FILLBACK") : nullptr) {
            const std::string mode(fb);
            if (mode == "neg" || mode == "negxy") { globals.rigDir[i][0] = -ls[i]->dir.x; globals.rigDir[i][1] = -ls[i]->dir.y; }
            if (mode == "neg" || mode == "negz") globals.rigDir[i][2] = -ls[i]->dir.z;
            if (mode.find_first_not_of("0123456789.") == std::string::npos)
                for (int c = 0; c < 3; ++c) globals.rigColor[i][c] *= float(std::atof(fb));
        }
        globals.rigColor[i][3] = i == 0 && ls[i]->heeds_occlusion && OMC_LOOK_ENV("OMC_KEY_OCCLUSION") ? 1.0f : 0.0f;
        if (OMC_LOOK_ENV("OMC_LIGHT_OCCLUSION_FLAGS")) globals.rigColor[i][3] = ls[i]->heeds_occlusion ? 1.0f : 2.0f;
        if (OMC_LOOK_ENV("OMC_LIGHT_TRACE"))
            std::fprintf(stderr, "rig[%d] present=%d travel=(%.3f,%.3f,%.3f) colour=(%.3f,%.3f,%.3f)\n", i, int(ls[i]->present), ls[i]->dir.x, ls[i]->dir.y,
                         ls[i]->dir.z, ls[i]->color[0], ls[i]->color[1], ls[i]->color[2]);
    }
    globals.rigParams[0] = OMC_LOOK_ENV("OMC_SHADOW_FLOOR") ? float(std::atof(OMC_LOOK_ENV("OMC_SHADOW_FLOOR"))) : tun_.rig_shadow_floor;
    globals.rigParams[1] = tun_.hdr_ambient_mult;
    globals.rigParams[2] = tun_.hdr_diffuse_mult;
    globals.rigParams[3] = tun_.hdr_emis_mult;
    for (int c = 0; c < 3; ++c) globals.keySpec[c] = tun_.rig.key.spec[c] * (tun_.gamma_space ? tun_.hdr_spec_mult : 1.0f);
    globals.keySpec[3] = (tun_.gamma_space && tun_.rig.present) ? 1.0f : 0.0f;
    for (int i = 0; i < 3; ++i) {
        for (int c = 0; c < 3; ++c) globals.rigSpec[i][c] = ls[i]->spec[c] * (tun_.gamma_space ? tun_.hdr_spec_mult : 1.0f);
        globals.rigSpec[i][3] = 0.0f;
        if (OMC_LOOK_ENV("OMC_LIGHT_TRACE"))
            std::fprintf(stderr, "rig[%d] spec=(%.3f,%.3f,%.3f)\n", i, globals.rigSpec[i][0], globals.rigSpec[i][1], globals.rigSpec[i][2]);
    }
    const bool spec_all_lights = OMC_LOOK_ENV("OMC_SPEC_ALL_LIGHTS") != nullptr;
    globals.rigSpec[0][3] = spec_all_lights ? 1.0f : 0.0f;
    globals.rigSpec[1][3] = tun_.live_quality && !render_quality().normal_maps() ? 1.0f : 0.0f;
    globals.rigSpec[2][3] = tun_.live_quality && !render_quality().painted_occlusion() ? 1.0f : 0.0f;
}

void SceneRenderer::ground_globals(FrameRecord& fr) {
    const std::vector<const SceneInstance*>& live = fr.live;
    GlobalsUBO& globals = fr.globals;
    for (const SceneInstance* p : live)
        if (p->model && p->model->has_splat_payload()) {
            if (TerrainSplat* ts = ensure_splat(*p->model)) {
                globals.terrainExtent[0] = ts->extent[0];
                globals.terrainExtent[1] = ts->extent[1];
            }
            bool any_height = false;
            for (size_t L = 0; L < 8 && L < p->model->splat_height.size(); ++L) {
                for (int k = 0; k < 3; ++k) globals.terrainHeight[L][k] = p->model->splat_height[L][size_t(k)];
                any_height = any_height || p->model->splat_height[L][2] > 0.5f;
            }
            globals.terrainHeight[0][3] = any_height ? 1.0f : 0.0f;
            break;
        }
    globals.fogExtent[0] = fog_.world_w;
    globals.fogExtent[1] = fog_.world_h;
    globals.fogExtent[2] = fog_.present && fog_in_scene() ? 1.0f : 0.0f;
    const float kTeamPow = look_number(OMC_LOOK_ENV("OMC_TEAM_COLOR_POW"), 0.0f);
    globals.fogExtent[3] = kTeamPow;
}

void SceneRenderer::light_globals(FrameRecord& fr) {
    const Camera& cam = fr.cam;
    GlobalsUBO& globals = fr.globals;
    std::vector<FrameLight> fl = scratch_.lights;
    const bool kAnyLight = OMC_LOOK_ENV("OMC_LIGHT_FINITE_OLD") != nullptr;
    if (!kAnyLight)
        fl.erase(std::remove_if(fl.begin(), fl.end(), [](const FrameLight& f) {
            for (const float v : {f.pos.x, f.pos.y, f.pos.z, f.col.x, f.col.y, f.col.z, f.att_near, f.att_far, f.spot_dir.x, f.spot_dir.y, f.spot_dir.z,
                                  f.cos_outer, f.cone_scale, f.spec_scale, f.spec_packed})
                if (!std::isfinite(v)) return true;
            return false;
        }), fl.end());
    std::sort(fl.begin(), fl.end(), [&](const FrameLight& a, const FrameLight& b) {
        const float da = (a.pos.x - cam.center.x) * (a.pos.x - cam.center.x) + (a.pos.y - cam.center.y) * (a.pos.y - cam.center.y) + (a.pos.z - cam.center.z) * (a.pos.z - cam.center.z);
        const float db = (b.pos.x - cam.center.x) * (b.pos.x - cam.center.x) + (b.pos.y - cam.center.y) * (b.pos.y - cam.center.y) + (b.pos.z - cam.center.z) * (b.pos.z - cam.center.z);
        return std::sqrt(da) - a.att_far < std::sqrt(db) - b.att_far;
    });
    const size_t n = std::min<size_t>(fl.size(), tun_.live_quality ? std::min(kMaxFrameLights, render_quality().light_limit()) : kMaxFrameLights);
    if (OMC_LOOK_ENV("OMC_LIGHT_TRACE")) {
        const auto reach = [&](const FrameLight& a) {
            return std::sqrt((a.pos.x - cam.center.x) * (a.pos.x - cam.center.x) + (a.pos.y - cam.center.y) * (a.pos.y - cam.center.y)) - a.att_far;
        };
        std::fprintf(stderr, "frame lights kept %zu of %zu, last kept ground gap %.2f, first dropped %.2f\n", n, fl.size(), n ? double(reach(fl[n - 1])) : 0.0,
                     n < fl.size() ? double(reach(fl[n])) : 0.0);
    }
    std::fill_n(globals.lampKinds, 4, 0u);
    std::fill_n(globals.lampShade, 4, 0u);
    for (size_t i = 0; i < n; ++i) {
        globals.lightPos[i][0] = fl[i].pos.x; globals.lightPos[i][1] = fl[i].pos.y; globals.lightPos[i][2] = fl[i].pos.z; globals.lightPos[i][3] = fl[i].att_far;
        globals.lightCol[i][0] = fl[i].col.x; globals.lightCol[i][1] = fl[i].col.y; globals.lightCol[i][2] = fl[i].col.z; globals.lightCol[i][3] = fl[i].att_near;
        globals.lightSpot[i][0] = fl[i].spot_dir.x; globals.lightSpot[i][1] = fl[i].spot_dir.y; globals.lightSpot[i][2] = fl[i].spot_dir.z;
        globals.lightSpot[i][3] = fl[i].cos_outer;
        globals.lightCone[i][0] = fl[i].cone_scale;
        globals.lightCone[i][1] = fl[i].cone_scale > 0.0f && !OMC_LOOK_ENV("OMC_NO_SPOT_CONE") ? 1.0f : 0.0f;
        globals.lightCone[i][2] = fl[i].spec_scale;
        globals.lightCone[i][3] = fl[i].spec_packed;
        if (fl[i].on_solid) globals.lampKinds[i / 32] |= 1u << (i % 32);
        if (fl[i].on_clear) globals.lampKinds[2 + i / 32] |= 1u << (i % 32);
        if (fl[i].shaded && (!tun_.live_quality || render_quality().lamp_occlusion())) globals.lampShade[i / 32] |= 1u << (i % 32);
    }
    globals.lightMeta[0] = OMC_LOOK_ENV("OMC_NO_POINTLIGHTS") ? 0.0f : float(n);
    globals.lightMeta[1] = OMC_LOOK_ENV("OMC_LIGHT_FALLOFF") ? float(std::atoi(OMC_LOOK_ENV("OMC_LIGHT_FALLOFF"))) : 0.0f;
    globals.lightMeta[2] = OMC_LOOK_ENV("OMC_EMIS_LINEAR") ? 0.0f : 1.0f;
    globals.lightMeta[3] = OMC_LOOK_ENV("OMC_POINT_SPEC") ? float(std::atof(OMC_LOOK_ENV("OMC_POINT_SPEC"))) : 0.0f;
    bool own_spec = false;
    for (size_t i = 0; i < n; ++i) own_spec = own_spec || fl[i].spec_packed > 0.0f;
    if (own_spec && globals.lightMeta[3] == 0.0f) globals.lightMeta[3] = -1.0f;
    lamp_globals(fr, fl, n);
    scratch_.lights_drawn = n;
    scratch_.lights_seen = scratch_.lights.size();
}

void SceneRenderer::kernel_globals(FrameRecord& fr) {
    const Camera& cam = fr.cam;
    GlobalsUBO& globals = fr.globals;
    globals.screen[0] = float(targets_.width);
    globals.screen[1] = float(targets_.height);
    globals.screen[2] = (!cam.transparent_clear && !OMC_LOOK_ENV("OMC_NO_GLOW_MASK") && OMC_LOOK_ENV("OMC_EMISSIVE_SHARE")) ? 1.0f : 0.0f;
    if (const char* nv = OMC_LOOK_ENV("OMC_SHOW_NV")) globals.screen[2] = std::atoi(nv) == 2 ? 8.0f : 7.0f;
    if (OMC_LOOK_ENV("OMC_SHOW_COVER")) globals.screen[2] = 5.0f;
    if (const char* part = OMC_LOOK_ENV("OMC_SHOW_PART")) globals.screen[2] = 10.0f + float(std::clamp(std::atoi(part), 1, 7));
    globals.screen[3] = fr.ssao_on ? 1.0f : 0.0f;
    globals.creepParams[2] = OMC_LOOK_ENV("OMC_WATER_NO_DEPTH_TINT") ? 0.0f : cam.znear;
    globals.creepParams[3] = cam.zfar;
    {
        const float world_per_texel = (fr.box.xmx - fr.box.xmn) / float(tun_.shadow_dim);
        const float kPenScale = look_number(OMC_LOOK_ENV("OMC_SHADOW_PENUMBRA_SCALE"), 1.0f);
        float r = (tun_.shadow_penumbra > 0.0f && world_per_texel > 1e-6f) ? kPenScale * tun_.shadow_penumbra / world_per_texel : 0.0f;
        if (r > 0.0f) r = std::min(32.0f, std::max(1.0f, r));
        if (const char* sp = OMC_LOOK_ENV("OMC_SHADOW_PCF")) r = float(std::atof(sp));
        if (const char* sw = OMC_LOOK_ENV("OMC_SHADOW_PENUMBRA_WORLD"); sw && world_per_texel > 1e-6f) r = float(std::atof(sw)) / world_per_texel;
        if (OMC_LOOK_ENV("OMC_LIGHT_TRACE")) {
            static int told = 0;
            if (told++ < 2)
                std::fprintf(stderr, "shadow kernel: authored penumbra %.4f, world per texel %.5f (box %.2f over %u), radius %.2f texels = %.3f world\n",
                             double(tun_.shadow_penumbra), double(world_per_texel), double(fr.box.xmx - fr.box.xmn), unsigned(tun_.shadow_dim), double(r), double(r * world_per_texel));
        }
        if (tun_.live_quality && !render_quality().soft_shadows()) r = 0.0f;
        globals.shadowExtra[0] = r;
    }
}

void SceneRenderer::tone_globals(FrameRecord& fr) {
    GlobalsUBO& globals = fr.globals;
    globals.shadowExtra[1] = (OMC_LOOK_ENV("OMC_SHADOW_NO_SLOPE_BIAS") ? 0.0f : 1.0f) + (OMC_LOOK_ENV("OMC_NORMAL_TURN_OLD") ? 0.25f : 0.0f);
    globals.shadowExtra[2] = OMC_LOOK_ENV("OMC_TEAM_EMIS_POW") ? float(std::atof(OMC_LOOK_ENV("OMC_TEAM_EMIS_POW"))) : 0.0f;
    globals.heightFog[0] = tun_.fog_density;
    globals.heightFog[1] = tun_.fog_falloff;
    globals.heightFog[2] = tun_.fog_start;
    globals.heightFog[3] = tun_.height_fog ? (tun_.gamma_space ? 2.0f : 1.0f) : 0.0f;
    for (int k = 0; k < 3; ++k) globals.heightFogColor[k] = tun_.fog_color[k];
    const bool kAddFogOld = OMC_LOOK_ENV("OMC_ADD_FOG_OLD") != nullptr;
    globals.heightFogColor[3] = kAddFogOld ? 0.0f : 1.0f;
    globals.creepParams[0] = tun_.creep_spec_mult;
    globals.creepParams[1] = tun_.creep_spec_exp;
    globals.terrainColorize[0] = tun_.terrain_diffuse * (OMC_LOOK_ENV("OMC_HDR_DIFFUSE_ALL") ? tun_.hdr_diffuse_mult : 1.0f);
    globals.terrainColorize[1] = OMC_LOOK_ENV("OMC_NO_SPEC") || (tun_.live_quality && !render_quality().highlights()) ? 0.0f : tun_.terrain_spec;
    if (const char* tg = OMC_LOOK_ENV("OMC_TERRAIN_SPEC_GAIN")) globals.terrainColorize[1] *= float(std::atof(tg));
    if (const char* ts = OMC_LOOK_ENV("OMC_TERRAIN_SPEC")) {
        const std::string mode(ts);
        if (mode == "off") {
            globals.terrainColorize[1] = 0.0f;
        } else if (mode == "nohdr" && tun_.gamma_space && tun_.hdr_spec_mult > 0.0f) {
            globals.terrainColorize[1] = tun_.terrain_spec / tun_.hdr_spec_mult;
        }
    }
    if (tun_.gamma_space && tun_.hdr_spec_mult > 0.0f && globals.terrainColorize[1] != 0.0f &&
        !(OMC_LOOK_ENV("OMC_TERRAIN_SPEC") && (std::string(OMC_LOOK_ENV("OMC_TERRAIN_SPEC")) == "hdr" || std::string(OMC_LOOK_ENV("OMC_TERRAIN_SPEC")) == "nohdr")))
        globals.terrainColorize[1] /= tun_.hdr_spec_mult;
    const bool terrain_spec_undimmed = !(OMC_LOOK_ENV("OMC_TERRAIN_SPEC") && std::string(OMC_LOOK_ENV("OMC_TERRAIN_SPEC")) == "dimmed");
    if (OMC_LOOK_ENV("OMC_LIGHT_TRACE")) {
        std::fprintf(stderr, "terrain: HDRDiffuse %.3f HDRSpecular %.3f SpecularExp %.2f | light HDRSpecMultiplier %.3f HDRDiffuseMultiplier %.3f\n", tun_.terrain_diffuse,
            tun_.terrain_spec, tun_.terrain_spec_exp, tun_.hdr_spec_mult, tun_.hdr_diffuse_mult);
    }
    globals.terrainColorize[2] = tun_.terrain_spec_exp;
    if (const char* te = OMC_LOOK_ENV("OMC_TERRAIN_SPEC_EXP_GAIN")) globals.terrainColorize[2] *= float(std::atof(te));
    globals.terrainColorize[3] = terrain_spec_undimmed ? 1.0f : 0.0f;
    globals.terrainColorize2[0] = tun_.col_contrast;
    globals.terrainColorize2[1] = tun_.col_blend > 0.0f ? 1.0f : 0.0f;
    globals.terrainColorize2[2] = OMC_LOOK_ENV("OMC_TERRAIN_BUMP") ? float(std::atof(OMC_LOOK_ENV("OMC_TERRAIN_BUMP"))) : kTerrainBumpGain;
    globals.terrainColorize2[3] = OMC_LOOK_ENV("OMC_TERRAIN_NORMAL_LOD") ? float(std::atof(OMC_LOOK_ENV("OMC_TERRAIN_NORMAL_LOD"))) : 0.0f;
}

void SceneRenderer::record_globals(FrameRecord& fr) {
    fit_light(fr);
    view_globals(fr);
    rig_globals(fr);
    ground_globals(fr);
    light_globals(fr);
    kernel_globals(fr);
    tone_globals(fr);
}

}
