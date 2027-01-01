#include "scene_internal.hpp"

#include <algorithm>
#include <cmath>

#include "omc/render/look_env.hpp"
#include "omc/data/environment.hpp"
#include "omc/core/frame_prof.hpp"

namespace omc::render {

void SceneRenderer::apply_environment(Tunables& tun, const data::EnvLight& env) {
    if (env.has_key_dir) {
        const float fx = OMC_LOOK_ENV("OMC_KEY_FLIPXY") ? -1.0f : 1.0f;
        const Vec3 d{fx * float(env.key_dir[0]), fx * float(env.key_dir[1]), float(env.key_dir[2])};
        if (d.x * d.x + d.y * d.y + d.z * d.z > 1e-9f) tun.light_dir = normalize(d);
    }
    tun.gamma_space = env.has_key_dir && !OMC_LOOK_ENV("OMC_LINEAR_PIPELINE");
    if (env.has_hdr && env.hdr_exposure > 0.0) tun.exposure = tun.gamma_space ? float(env.hdr_exposure) : 1.0f;
    if (const char* ex = OMC_LOOK_ENV("OMC_EXPOSURE")) tun.exposure = float(std::atof(ex));
    const bool kUnauthoredLinear = OMC_LOOK_ENV("OMC_HDR_UNAUTHORED_LINEAR") != nullptr;
    tun.hdr_operator = (tun.gamma_space && kUnauthoredLinear) ? 3 : 0;
    if (tun.gamma_space && !kUnauthoredLinear && !OMC_LOOK_ENV("OMC_HDR_UNAUTHORED_REINHARD")) tun.hdr_operator = 1;
    const bool operator_authored = env.params.find("OperatorHDR") != env.params.end();
    if (auto it = env.params.find("OperatorHDR"); it != env.params.end()) tun.hdr_operator = int32_t(it->second + 0.5);
    if (const char* op = OMC_LOOK_ENV("OMC_HDR_OPERATOR")) tun.hdr_operator = std::atoi(op);
    if (tun.hdr_operator == 3 && OMC_LOOK_ENV("OMC_LINEAR_CURVE_EXPOSED")) tun.hdr_operator = 5;
    const bool exposure_as_authored = env.params.count("ExposureAsAuthored") != 0;
    if (env.params.count("NoShadows") != 0 && !OMC_LOOK_ENV("OMC_CONSOLE_SHADOWS")) tun.shadow_strength = 0.0f;
    tun.spec_no_energy_dim = env.params.count("SpecNoEnergyDim") != 0 && !OMC_LOOK_ENV("OMC_CONSOLE_SPEC_DIM");
    const double kUnauthoredDiv = look_number(OMC_LOOK_ENV("OMC_HDR_UNAUTHORED_DIV"), 1.06);
    const double kFilmicDiv = look_number(OMC_LOOK_ENV("OMC_HDR_FILMIC_DIV"), 1.0);
    const double kExponentialDiv = look_number(OMC_LOOK_ENV("OMC_HDR_EXPONENTIAL_DIV"), 1.0);
    const bool unauthored_reinhard = !operator_authored && !kUnauthoredLinear && tun.hdr_operator == 0;
    if (tun.gamma_space && env.has_hdr && env.hdr_exposure > 0.0 && (tun.hdr_operator != 0 || unauthored_reinhard) && !OMC_LOOK_ENV("OMC_EXPOSURE"))
        tun.exposure = float(exposure_as_authored ? env.hdr_exposure : env.hdr_exposure / (unauthored_reinhard ? kUnauthoredDiv : tun.hdr_operator == 4 ? kFilmicDiv : kExponentialDiv));
    if (const char* es = OMC_LOOK_ENV("OMC_EXPOSURE_SCALE")) tun.exposure *= float(std::atof(es));
    if (OMC_LOOK_ENV("OMC_LIGHT_TRACE")) {
        std::fprintf(stderr, "env asks occlusion of key %d fill %d back %d\n", int(env.key.use_ambient_occlusion), int(env.fill.use_ambient_occlusion), int(env.back.use_ambient_occlusion));
        std::fprintf(stderr, "env HDRExposure=%.3f -> exposure %.3f white_point=%.3f\n", env.hdr_exposure, double(tun.exposure), env.hdr_white_point);
        for (const char* k : {"ColorizationBlend", "ColorizationContrast", "ColorizationHue", "ColorizationSaturation", "ColorizationLightness", "HDRGain", "HDRBloomThreshold", "HDRScale"})
            if (auto it = env.params.find(k); it != env.params.end()) std::fprintf(stderr, "env %s=%.4f\n", k, double(it->second));
    }
    if (env.has_hdr && env.hdr_white_point > 0.0) tun.white_point = float(env.hdr_white_point);
    auto param = [&](const char* key, float& dst) {
        auto it = env.params.find(key);
        if (it != env.params.end()) dst = float(it->second);
    };
    if (auto it = env.params.find("Colorize"); it != env.params.end() && it->second > 0.5 && tun.gamma_space) tun.col_blend = 0.5f;
    else if (tun.gamma_space && env.params.count("ColorizationSaturation") != 0 && !OMC_LOOK_ENV("OMC_COLOR_BLEND_UNSET_OLD")) tun.col_blend = 0.3f;
    param("ColorizationBlend", tun.col_blend);
    param("ColorizationContrast", tun.col_contrast);
    param("ColorizationHue", tun.col_hue);
    if (env.has_key_dir) tun.col_saturation = tun.gamma_space ? 0.0f : -100.0f;
    param("ColorizationSaturation", tun.col_saturation);
    param("ColorizationLightness", tun.col_lightness);
    if (auto it = env.params.find("Colorize"); it != env.params.end() && it->second > 0.5 && tun.gamma_space) tun.col_levels = true;
    param("ColorizationBrightness", tun.col_brightness);
    param("ColorizationInputLow", tun.col_input_low);
    param("ColorizationInputHigh", tun.col_input_high);
    param("ColorizationInputGamma", tun.col_input_gamma);
    if (const char* v = OMC_LOOK_ENV("OMC_COL_BLEND")) tun.col_blend = float(std::atof(v));
    if (const char* v = OMC_LOOK_ENV("OMC_COL_SAT")) tun.col_saturation = float(std::atof(v));
    if (const char* v = OMC_LOOK_ENV("OMC_COL_HUE")) tun.col_hue = float(std::atof(v));
    if (!exposure_as_authored && tun.gamma_space && !OMC_LOOK_ENV("OMC_SHADOW_HARD")) tun.shadow_penumbra = 0.05f;
    param("ShadowPenumbraSize", tun.shadow_penumbra);
    tun.bloom_threshold = 1.5f;
    if ((!exposure_as_authored || env.params.count("GlowAsWorld") != 0) && tun.gamma_space && !OMC_LOOK_ENV("OMC_BLOOM_OLD_DEFAULTS")) {
        tun.bloom_threshold = 1.0f;
        tun.bloom_gain = 1.0f;
        tun.bloom_scale = 1.0f;
    }
    param("HDRBloomThreshold", tun.bloom_threshold);
    const bool kHdrZeroOld = OMC_LOOK_ENV("OMC_HDR_ZERO_UNSET_OLD") != nullptr;
    if (const auto it = env.params.find("HDRGain"); it != env.params.end() && (kHdrZeroOld || it->second > 0.0)) tun.bloom_gain = float(it->second);
    if (const auto it = env.params.find("HDRScale"); it != env.params.end() && (it->second > 0.0 || !OMC_LOOK_ENV("OMC_GLOW_SCALE_ZERO_UNSET"))) tun.bloom_scale = float(it->second);
    const char* const twice = OMC_LOOK_ENV("OMC_BLOOM_DOUBLE");
    if (tun.bloom_gain > 0.0f && (twice ? std::atoi(twice) != 0 : tun.gamma_space && !OMC_LOOK_ENV("OMC_BLOOM_DOUBLE_OLD"))) tun.bloom_gain *= 2.0f;
    if (const char* v = OMC_LOOK_ENV("OMC_BLOOM_GAIN")) tun.bloom_gain = float(std::atof(v));
    if (const char* v = OMC_LOOK_ENV("OMC_BLOOM_SCALE")) tun.bloom_scale = float(std::atof(v));
    if (const char* v = OMC_LOOK_ENV("OMC_BLOOM_THRESHOLD")) tun.bloom_threshold = float(std::atof(v));
    param("CreepHDRSpecMultiplier", tun.creep_spec_mult);
    param("CreepSpecularExp", tun.creep_spec_exp);
    if (env.has_key_dir) tun.terrain_spec = 1.0f;
    if (!tun.gamma_space || !OMC_LOOK_ENV("OMC_NO_TERRAIN_DIFFUSE")) param("TerrainHDRDiffuse", tun.terrain_diffuse);
    if (const char* v = OMC_LOOK_ENV("OMC_TERRAIN_DIFFUSE")) tun.terrain_diffuse = float(std::atof(v));
    param("TerrainHDRSpecular", tun.terrain_spec);
    param("TerrainSpecularExp", tun.terrain_spec_exp);
    param("HDRAmbientMultiplier", tun.hdr_ambient_mult);
    if (env.has_ambient && tun.gamma_space) {
        const float top = float(std::max(env.ambient_color[0], std::max(env.ambient_color[1], env.ambient_color[2])));
        if (!OMC_LOOK_ENV("OMC_AMBIENT_MULT_AUTHORED") || (tun.hdr_ambient_mult > 1.0f && top * tun.hdr_ambient_mult > 1.0f)) tun.hdr_ambient_mult = 1.0f;
    }
    if (const char* v = OMC_LOOK_ENV("OMC_AMBIENT_MULT")) tun.hdr_ambient_mult = float(std::atof(v));
    param("HDRDiffuseMultiplier", tun.hdr_diffuse_mult);
    if (!exposure_as_authored && !OMC_LOOK_ENV("OMC_MODEL_HDR_DIFFUSE") && !OMC_LOOK_ENV("OMC_HDR_DIFFUSE_ALL")) tun.hdr_diffuse_mult = 1.0f;
    if (const char* v = OMC_LOOK_ENV("OMC_HDR_DIFFUSE_MULT")) tun.hdr_diffuse_mult = float(std::atof(v));
    param("HDREmisMultiplier", tun.hdr_emis_mult);
    param("AOOcclusionRadius", tun.ao_radius);
    param("AOOcclusionPower", tun.ao_power);
    param("AONoOcclusion", tun.ao_no_occlusion);
    param("AODetailOcclusionRadius", tun.ao_detail_radius);
    param("AODetailOcclusionPower", tun.ao_detail_power);
    param("AODetailNoOcclusion", tun.ao_detail_no_occlusion);
    param("HDRSpecMultiplier", tun.hdr_spec_mult);
    const SceneRenderer::Tunables usual;
    std::copy_n(usual.planar_scale, 2, tun.planar_scale);
    std::copy_n(usual.planar_offset, 2, tun.planar_offset);
    param("PlanarScaleX", tun.planar_scale[0]);
    param("PlanarScaleY", tun.planar_scale[1]);
    param("PlanarOffsetX", tun.planar_offset[0]);
    param("PlanarOffsetY", tun.planar_offset[1]);
    if (const char* v = OMC_LOOK_ENV("OMC_PLANAR_TILING"))
        std::sscanf(v, "%f,%f,%f,%f", &tun.planar_scale[0], &tun.planar_scale[1], &tun.planar_offset[0], &tun.planar_offset[1]);
    if (const char* v = OMC_LOOK_ENV("OMC_EMIS_MULT")) tun.hdr_emis_mult = float(std::atof(v));
    {
        float en = 0.0f, rgb[3] = {0, 0, 0};
        param("TerrainFogEnabled", en);
        param("TerrainFogColorR", rgb[0]);
        param("TerrainFogColorG", rgb[1]);
        param("TerrainFogColorB", rgb[2]);
        param("TerrainFogDensity", tun.fog_density);
        param("TerrainFogFalloff", tun.fog_falloff);
        param("TerrainFogStartingHeight", tun.fog_start);
        {
            float zoff = 0.0f;
            param("EngineZOffset", zoff);
            tun.fog_start -= zoff;
            const char* v = OMC_LOOK_ENV("OMC_FOG_START_ADD");
            tun.fog_start += v ? float(std::atof(v)) : 0.0f;
            if (const char* v = OMC_LOOK_ENV("OMC_FOG_DENSITY_MULT")) tun.fog_density *= float(std::atof(v));
            if (const char* v = OMC_LOOK_ENV("OMC_FOG_FALLOFF_MULT")) tun.fog_falloff *= float(std::atof(v));
            if (OMC_LOOK_ENV("OMC_LIGHT_TRACE"))
                std::fprintf(stderr, "env fog: start %.3f (engine z, offset %.3f) density %.4f falloff %.3f\n", double(tun.fog_start), double(zoff),
                             double(tun.fog_density), double(tun.fog_falloff));
        }
        tun.height_fog = en > 0.5f && tun.fog_density > 0.0f && !OMC_LOOK_ENV("OMC_NO_HEIGHT_FOG");
        for (int k = 0; k < 3; ++k) {
            const float c = std::max(0.0f, rgb[k]) / 255.0f;
            tun.fog_color[k] = tun.gamma_space ? c : std::pow(c, 2.2f);
        }
        if (OMC_LOOK_ENV("OMC_LIGHT_TRACE"))
        std::fprintf(stderr, "tun colorize blend=%.3f contrast=%.3f hue=%.3f saturation=%.3f lightness=%.3f\n", double(tun.col_blend), double(tun.col_contrast),
                     double(tun.col_hue), double(tun.col_saturation), double(tun.col_lightness));
    frame_prof_count("fog.enabled", tun.height_fog ? 1.0 : 0.0);
        frame_prof_count("fog.density", double(tun.fog_density));
    }
    if (OMC_LOOK_ENV("OMC_LIGHT_TRACE")) {
        const auto asked = [&](const char* key) {
            const auto it = env.params.find(key);
            return it == env.params.end() ? std::string("none") : std::to_string(it->second);
        };
        std::fprintf(stderr, "env '%s' curve %d of %s, exposure %.3f of %.3f, white %.3f; asked and used: ambient %s %.3f, diffuse %s %.3f, glow %s %.3f, shine %s %.3f, bloom %s %.3f over %.3f\n",
                     env.light_id.c_str(), tun.hdr_operator, asked("OperatorHDR").c_str(), double(tun.exposure), env.hdr_exposure, double(tun.white_point),
                     asked("HDRAmbientMultiplier").c_str(), double(tun.hdr_ambient_mult), asked("HDRDiffuseMultiplier").c_str(), double(tun.hdr_diffuse_mult),
                     asked("HDREmisMultiplier").c_str(), double(tun.hdr_emis_mult), asked("HDRSpecMultiplier").c_str(), double(tun.hdr_spec_mult),
                     asked("HDRGain").c_str(), double(tun.bloom_gain), double(tun.bloom_threshold));
    }
    const LightRig r = rig_from_env(env);
    if (r.present) tun.rig = r;
    frame_prof_count("light.rig_present", r.present ? 1.0 : 0.0);
}

void SceneRenderer::set_environment(const data::EnvLight& env) {
    const bool kKeepOld = OMC_LOOK_ENV("OMC_LIGHT_LEFTOVERS_OLD") != nullptr;
    if (!kKeepOld) {
        const Tunables usual;
        for (float Tunables::*value : {&Tunables::white_point, &Tunables::col_blend, &Tunables::col_contrast, &Tunables::col_hue, &Tunables::col_saturation, &Tunables::col_lightness,
                                       &Tunables::col_brightness, &Tunables::col_input_low, &Tunables::col_input_high, &Tunables::col_input_gamma, &Tunables::creep_spec_mult,
                                       &Tunables::creep_spec_exp, &Tunables::terrain_diffuse, &Tunables::terrain_spec, &Tunables::terrain_spec_exp, &Tunables::hdr_ambient_mult,
                                       &Tunables::hdr_diffuse_mult, &Tunables::hdr_emis_mult, &Tunables::hdr_spec_mult, &Tunables::ao_radius, &Tunables::ao_power,
                                       &Tunables::ao_no_occlusion, &Tunables::ao_detail_radius, &Tunables::ao_detail_power, &Tunables::ao_detail_no_occlusion, &Tunables::fog_density,
                                       &Tunables::fog_falloff, &Tunables::fog_start})
            tun_.*value = usual.*value;
        tun_.col_levels = false;
    }
    apply_environment(tun_, env);
}

}
