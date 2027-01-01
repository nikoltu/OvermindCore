#include "mesh_materials.hpp"
#include "clip_blend.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>

#include "omc/core/env_once.hpp"
#include "omc/render/soft_edge.hpp"
#include "scene_internal.hpp"

namespace omc::render {

void mesh_mask_rows(SceneMesh& mesh, const formats::Model& m, const TextureCache& textures) {
    mesh.draw_maskx.assign(mesh.draws.size(), {1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f});
    mesh.draw_mask2_shift.assign(mesh.draws.size(), {0.0f, 0.0f});
    if (!OMC_ENV_ONCE("OMC_NO_MASK2"))
        for (size_t i = 0; i < mesh.draws.size(); ++i) {
            const int mat = mesh.draws[i].material;
            if (mat < 0 || std::size_t(mat) >= m.materials.size()) continue;
            std::array<float, 16>& mx = mesh.draw_maskx[i];
            for (const formats::M3Layer& L : m.materials[std::size_t(mat)].layers) {
                if (L.raw_record.empty()) continue;
                const formats::M3Layer::AnimRefs& a = L.anim;
                const bool moved = a.uv_tiling[0] != 1.0f || a.uv_tiling[1] != 1.0f || a.uv_angle[2] != 0.0f;
                static const bool kMaskScreen = std::getenv("OMC_NO_MASK_SCREEN_UV") == nullptr;
                const bool screen = kMaskScreen && L.usage == "AlphaMask" && L.word40 == 15;
                static const bool kMaskClamp = std::getenv("OMC_MASK_ALWAYS_TILED") == nullptr;
                const bool untiled = kMaskClamp && L.usage == "AlphaMask" && !screen && (L.word36 & 0xcu) == 0 && !L.image_path.empty();
                static const bool kMaskOffset = std::getenv("OMC_MASK_NO_OFFSET") == nullptr;
                const bool one_axis = kMaskOffset && L.usage == "AlphaMask" && !screen && !untiled && !L.image_path.empty() && (L.word36 & 0xcu) != 0xcu;
                static const bool kMaskSweepMeshOld = std::getenv("OMC_ACTOR_VISUALS_OLD") != nullptr;
                const bool offset = kMaskOffset && L.usage == "AlphaMask" && !screen &&
                                    (a.uv_offset[0] != 0.0f || a.uv_offset[1] != 0.0f || (!kMaskSweepMeshOld && a.uv_offset_flags != 0));
                if (L.usage == "AlphaMask" && (moved || screen || untiled || one_axis || offset) && a.uv_tiling[0] != 0.0f && a.uv_tiling[1] != 0.0f) {
                    mx[0] = a.uv_tiling[0];
                    mx[1] = a.uv_tiling[1];
                    mx[2] = a.uv_angle[2];
                    mx[3] = screen ? 2.0f : untiled ? 3.0f : 1.0f;
                    if (!screen && layer_uv_centred()) layer_uv_shift(a.uv_tiling, a.uv_angle[2], a.uv_offset, &mx[12]);
                    else if (offset) { mx[12] = a.uv_offset[0]; mx[13] = a.uv_offset[1]; }
                    if (one_axis) { mx[14] = (L.word36 & 0x4u) ? 0.0f : 1.0f; mx[15] = (L.word36 & 0x8u) ? 0.0f : 1.0f; }
                    mesh.any_maskx = true;
                }
                if (L.usage == "AlphaMask2" && L.word44 >= 2 && L.word44 <= 5 && mesh.draw_tex[i][9] != textures.white &&
                    !(a.midtone_offset >= 1.0f && a.bright_mult >= 0.0f)) {
                    mx[4] = a.uv_tiling[0] != 0.0f ? a.uv_tiling[0] : 1.0f;
                    mx[5] = a.uv_tiling[1] != 0.0f ? a.uv_tiling[1] : 1.0f;
                    mx[6] = a.uv_angle[2];
                    mx[7] = float(L.word44 - 1);
                    mx[8] = a.bright_mult;
                    mx[9] = a.midtone_offset;
                    static const bool kPlaceOld = std::getenv("OMC_MASK2_UV_OLD") != nullptr;
                    if (!kPlaceOld) layer_uv_place(&mx[4], mx[6], a.uv_offset, mesh.draw_mask2_shift[i].data());
                    mesh.any_maskx = true;
                }
                static const bool kEmisSrc = std::getenv("OMC_NO_EMIS_UV_SOURCE") == nullptr;
                static const bool kZeroTilingOld = std::getenv("OMC_EMIS_ZERO_TILING_OLD") != nullptr;
                const bool tiled = kZeroTilingOld ? a.uv_tiling[0] > 0.0f && a.uv_tiling[1] > 0.0f
                                                  : a.uv_tiling[0] >= 0.0f && a.uv_tiling[1] >= 0.0f && a.uv_tiling[0] + a.uv_tiling[1] > 0.0f;
                if (kEmisSrc && L.usage == "Emissive" && glow_plane(L) < 0 && tiled && a.uv_tiling[0] < 100.0f) {
                    const float plane = L.word40 == 13 ? 1.0f : L.word40 == 14 ? 2.0f : L.word40 == 5 ? 3.0f : 0.0f;
                    const float k = plane > 0.0f ? 0.09375f : 1.0f;
                    if (plane > 0.0f || a.uv_tiling[0] != 1.0f || a.uv_tiling[1] != 1.0f) {
                        mx[10] = std::max(a.uv_tiling[0] * k, 1e-4f) + 16.0f * plane;
                        mx[11] = a.uv_tiling[1] * k;
                        mesh.any_maskx = true;
                    }
                }
            }
        }
}

static bool offset_now(const SceneInstance& inst, const formats::M3Layer& L, float out[2]) {
    const formats::M3Layer::AnimRefs& a = L.anim;
    if (inst.seq < 0 || a.uv_offset_flags == 0) return false;
    out[0] = a.uv_offset[0];
    out[1] = a.uv_offset[1];
    layer_field_now(inst, a.uv_offset_interp, a.uv_offset_flags, a.uv_offset_id, 2, a.uv_offset, out, kOffsetTurns);
    return true;
}

bool mask_place_now(const SceneInstance& inst, const SceneMesh& mesh, std::size_t d, float xf[4], float at[4]) {
    if (d >= mesh.draw_maskx.size()) return false;
    const std::array<float, 16>& mx = mesh.draw_maskx[d];
    for (std::size_t k = 0; k < 4; ++k) {
        xf[k] = mx[k];
        at[k] = mx[12 + k];
    }
    static const bool kMaskSweepOld = std::getenv("OMC_ACTOR_VISUALS_OLD") != nullptr;
    const int mat = mesh.draws[d].material;
    if (kMaskSweepOld || mat < 0 || std::size_t(mat) >= inst.model->materials.size()) return false;
    const formats::M3Layer* L = formats::material_alpha_mask(inst.model->materials[std::size_t(mat)]);
    float off[2];
    if (!L || L->usage != "AlphaMask" || !offset_now(inst, *L, off)) return false;
    if (mx[3] != 2.0f) layer_uv_place(mx.data(), mx[2], off, at);
    else {
        at[0] = off[0];
        at[1] = off[1];
    }
    return true;
}

void mask2_place_now(const SceneInstance& inst, const SceneMesh& mesh, std::size_t d, float at[2]) {
    if (d >= mesh.draw_mask2_shift.size()) return;
    at[0] = mesh.draw_mask2_shift[d][0];
    at[1] = mesh.draw_mask2_shift[d][1];
    static const bool kPlaceOld = std::getenv("OMC_MASK2_UV_OLD") != nullptr;
    const std::array<float, 16>& mx = mesh.draw_maskx[d];
    const int mat = mesh.draws[d].material;
    if (kPlaceOld || mx[7] < 0.5f || mat < 0 || std::size_t(mat) >= inst.model->materials.size()) return;
    for (const formats::M3Layer& L : inst.model->materials[std::size_t(mat)].layers) {
        float off[2];
        if (L.usage == "AlphaMask2" && offset_now(inst, L, off)) layer_uv_place(&mx[4], mx[6], off, at);
    }
}

void mesh_fresnel_rows(SceneMesh& mesh, const formats::Model& m) {
    static const bool kFresSE = std::getenv("OMC_NO_LAYER_FRESNEL_SE") == nullptr;
    mesh.draw_fres.assign(mesh.draws.size(), std::array<float, 24>{});
    if (!OMC_ENV_ONCE("OMC_NO_LAYER_FRESNEL_DM"))
        for (size_t i = 0; i < mesh.draws.size(); ++i) {
            const int mat = mesh.draws[i].material;
            if (mat < 0 || std::size_t(mat) >= m.materials.size()) continue;
            for (const formats::M3Layer& L : m.materials[std::size_t(mat)].layers) {
                const std::size_t slot = L.usage == "Diffuse" ? 0 : L.usage == "AlphaMask" ? 4 : L.usage == "AlphaMask2" ? 8
                                         : !kFresSE ? 24 : L.usage == "Specular" ? 12 : L.usage == "EnvironmentVIO" ? 16
                                         : L.usage == "EnvironmentVIOMask" ? 20 : 24;
                if (slot > 20 || L.raw_record.empty()) continue;
                std::uint32_t fm = 0;
                float fe = 0.0f, fb = 0.0f, fs = 0.0f;
                if (!formats::layer_fresnel(L, fm, fe, fb, fs)) continue;
                mesh.draw_fres[i][slot] = fe;
                mesh.draw_fres[i][slot + 1] = fb;
                mesh.draw_fres[i][slot + 2] = fs;
                mesh.draw_fres[i][slot + 3] = float(fm);
                mesh.any_fres = true;
            }
        }
}

void mesh_uv_rows(SceneMesh& mesh, const formats::Model& m) {
    mesh.draw_uvx.assign(mesh.draws.size(), 0);
    static const bool kStillOld = std::getenv("OMC_EMIS_UV_STILL_OLD") != nullptr;
    for (const auto& dr : mesh.draws)
        if (!kStillOld && dr.material >= 0 && std::size_t(dr.material) < m.materials.size())
            for (const formats::M3Layer& L : m.materials[std::size_t(dr.material)].layers) {
                if (L.usage == "Decal") mesh.any_glow_moved = mesh.any_glow_moved || decal_rules(m, dr.material) != 0;
                if (L.usage == "Emissive")
                    mesh.any_glow_moved = mesh.any_glow_moved || L.anim.uv_offset[0] != 0.0f || L.anim.uv_offset[1] != 0.0f || L.anim.uv_angle[2] != 0.0f ||
                                          L.anim.uv_offset_flags || L.anim.uv_angle_flags;
            }
    static const bool kAloneOld = std::getenv("OMC_PAGE_GLOW_ALONE_OLD") != nullptr;
    for (const auto& dr : mesh.draws)
        if (!kAloneOld && dr.material >= 0 && std::size_t(dr.material) < m.materials.size())
            for (const formats::M3Layer& L : m.materials[std::size_t(dr.material)].layers) mesh.any_glow_moved = mesh.any_glow_moved || (L.usage == "Emissive" && L.anim.flipbook_rows > 0);
    mesh.any_glow_moved = mesh.any_glow_moved || (!kAloneOld && mesh.any_fres);
    for (size_t i = 0; i < mesh.draws.size(); ++i) {
        const int mat = mesh.draws[i].material;
        if (mat < 0 || std::size_t(mat) >= m.materials.size()) continue;
        for (const formats::M3Layer& L : m.materials[std::size_t(mat)].layers)
            if (L.usage == "Diffuse") {
                const formats::M3Layer::AnimRefs& a = L.anim;
                const bool stat = a.uv_tiling[0] != 1.0f || a.uv_tiling[1] != 1.0f || a.uv_angle[2] != 0.0f;
                if (stat || a.uv_tiling_flags || a.uv_angle_flags) { mesh.draw_uvx[i] = 1; mesh.any_uvx = true; }
                break;
            }
    }
}

void mesh_mask_levels(SceneMesh& mesh, const formats::Model& m) {
    mesh.draw_masklv.assign(mesh.draws.size(), {0.0f, 0.0f});
    mesh.draw_masklv_anim.assign(mesh.draws.size(), 0);
    for (size_t i = 0; i < mesh.draws.size(); ++i) {
        const int mat = mesh.draws[i].material;
        if (mat < 0 || std::size_t(mat) >= m.materials.size()) continue;
        if (mesh.layer_gone(i, 4)) continue;
        const formats::M3Layer* L = formats::material_alpha_mask(m.materials[std::size_t(mat)]);
        static const bool kMaskAnim = std::getenv("OMC_SHIELD_FLARE_OLD") == nullptr;
        if (kMaskAnim && L && L->usage == "AlphaMask" && !L->raw_record.empty() && (L->anim.bright_mult_flags != 0 || L->anim.midtone_flags != 0)) {
            mesh.draw_masklv_anim[i] = 1;
            mesh.any_masklv = true;
        }
        if (!L) L = formats::material_const_alpha_layer(m.materials[std::size_t(mat)]);
        if (L && !L->raw_record.empty()) {
            float mul = L->anim.bright_mult;
            float add = L->anim.midtone_offset;
            static const bool kMaskInvert = std::getenv("OMC_ALPHA_MASK_NO_INVERT") == nullptr;
            if (kMaskInvert && L->usage == "AlphaMask" && (L->word36 & 0x10u) != 0) {
                add = mul + add;
                mul = -mul;
            }
            if (const char* k = OMC_ENV_ONCE("OMC_PREPASS_MASK_ADD"); k && (m.materials[std::size_t(mat)].flags & 0x100u)) add *= float(std::atof(k));
            if (mul != 1.0f || add != 0.0f) {
                mesh.draw_masklv[i] = {mul - 1.0f, add};
                mesh.any_masklv = true;
            }
        }
    }
}

void mesh_env_rows(SceneMesh& mesh, const formats::Model& m, const TextureCache& textures) {
    mesh.draw_env.assign(mesh.draws.size(), {0.0f, 0.0f, 1.0f, 0.0f});
    for (size_t i = 0; i < mesh.draws.size(); ++i) {
        const int mat = mesh.draws[i].material;
        if (mat < 0 || std::size_t(mat) >= m.materials.size()) continue;
        if (mesh.draw_tex[i][5] == textures.emissive_none) {
            if (OMC_ENV_ONCE("OMC_TEX_TRACE") && !layer_of(m, mat, "EnvironmentVIO").empty())
                std::fprintf(stderr, "envnone %s material '%s' (image not bound)\n", layer_of(m, mat, "EnvironmentVIO").c_str(), m.materials[std::size_t(mat)].name.c_str());
            continue;
        }
        const formats::M3Layer* env = nullptr;
        const formats::M3Layer* mask = nullptr;
        for (const formats::M3Layer& L : m.materials[std::size_t(mat)].layers) {
            if (L.usage == "EnvironmentVIO") env = &L;
            if (L.usage == "EnvironmentVIOMask") mask = &L;
        }
        if (!env || env->anim.bright_mult <= 0.0f) continue;
        float code = 0.0f, mul = 1.0f, add = 0.0f;
        if (mask) {
            static const float kCode[6] = {5.0f, 6.0f, 1.0f, 2.0f, 3.0f, 4.0f};
            code = kCode[mask->word44 < 6 ? mask->word44 : 0];
            mul = mask->anim.bright_mult;
            add = mask->anim.midtone_offset;
        }
        const float strength = env->anim.bright_mult * env->anim.brightness;
        if (strength <= 0.0f) continue;
        const float mode = env->word40 == 3 ? 1.0f : env->word40 == 8 ? 2.0f : env->word40 == 7 ? 3.0f : 0.0f;
        const bool sphere_img = textures.env_spheres.count(mesh.draw_tex[i][5]) != 0;
        if (sphere_img && !(mode == 1.0f || mode == 2.0f)) {
            if (std::getenv("OMC_TEX_TRACE")) std::fprintf(stderr, "envskip %s source %u image 2D\n", env->image_path.c_str(), unsigned(env->word40));
            continue;
        }
        if (sphere_img && std::getenv("OMC_TEX_TRACE"))
            std::fprintf(stderr, "[envll] sphere %s source %u strength %.3f (mult %.3f brightness %.3f add %.3f) w36 %x w44 %u mask %s code %.0f x%.2f +%.2f material '%s' blend %u flags %08x\n",
                         env->image_path.c_str(), unsigned(env->word40), double(strength), double(env->anim.bright_mult), double(env->anim.brightness), double(env->anim.midtone_offset),
                         unsigned(env->word36), unsigned(env->word44), mask ? mask->image_path.c_str() : "-", double(code), double(mul), double(add),
                         m.materials[std::size_t(mat)].name.c_str(), unsigned(m.materials[std::size_t(mat)].blend_mode), unsigned(m.materials[std::size_t(mat)].flags));
        const bool strength_old = OMC_ENV_ONCE("OMC_REFLECT_STRENGTH_ONCE_OLD") != nullptr;
        code += 16.0f * (sphere_img ? mode : (mode == 3.0f ? 3.0f : 0.0f));
        if (mask && !std::getenv("OMC_ENV_MASK_NO_BITS")) {
            if ((mask->word36 & 0x10u) && !mesh.layer_gone(i, 6)) code += 64.0f;
            if (mask->word36 & 0x20u) code += 128.0f;
        }
        if (mask && mask->word40 == 1 && !OMC_ENV_ONCE("OMC_REFLECT_MASK_UV_OLD")) code += 256.0f;
        if (!strength_old) code += 512.0f + ((env->word36 & 0x20u) != 0 ? 1024.0f : 0.0f) + 2048.0f * std::round(std::clamp(env->anim.brightness, 0.0f, 16.0f) * 64.0f);
        mesh.draw_env[i] = {strength_old ? strength : env->anim.bright_mult, code, mul, add};
        mesh.any_env = true;
    }
}

void mesh_uv_sources(SceneMesh& mesh, const formats::Model& m) {
    mesh.draw_uvsrc.assign(mesh.draws.size(), 0);
    if (!OMC_ENV_ONCE("OMC_NO_UV_SOURCE"))
        for (size_t i = 0; i < mesh.draws.size(); ++i) {
            const int mat = mesh.draws[i].material;
            if (mat < 0 || std::size_t(mat) >= m.materials.size()) continue;
            for (const formats::M3Layer& L : m.materials[std::size_t(mat)].layers) {
                if (L.raw_record.empty()) continue;
                if (L.usage == "AlphaMask" && L.word40 == 1) mesh.draw_uvsrc[i] |= 1;
                if (L.usage == "Diffuse" && L.word40 == 5) mesh.draw_uvsrc[i] |= 2;
                if (L.usage == "Diffuse" && L.word40 >= 16 && L.word40 <= 18 && L.raw_record.size() >= 396 && !std::getenv("OMC_NO_TRIPLANAR")) {
                    float sc = 0.0f, oz = 0.0f;
                    std::memcpy(&sc, &L.raw_record[384], 4);
                    std::memcpy(&oz, &L.raw_record[356], 4);
                    if (std::isfinite(sc) && sc > 1e-5f && sc < 100.0f && std::isfinite(oz)) {
                        if (mesh.draw_tri.size() != mesh.draws.size()) mesh.draw_tri.assign(mesh.draws.size(), {0.0f, 0.0f, 0.0f});
                        bool tri_normal = false;
                        if (std::getenv("OMC_TRIPLANAR_NORMAL") && !std::getenv("OMC_TRIPLANAR_DIFFUSE_ONLY"))
                            for (const formats::M3Layer& NL : m.materials[std::size_t(mat)].layers)
                                if (NL.usage == "Normal" && !NL.raw_record.empty() && NL.word40 >= 16 && NL.word40 <= 18 && !NL.image_path.empty()) tri_normal = true;
                        if (!std::getenv("OMC_TRIPLANAR_OFFSET_ADD")) oz = -oz;
                        mesh.draw_tri[i] = {sc, oz, float(L.word40) + (tri_normal ? 0.5f : 0.0f) + (std::getenv("OMC_TRIPLANAR_VFLIP") ? 0.25f : 0.0f)};
                        mesh.draw_uvsrc[i] |= 2;
                    }
                }
                static const bool kSpecSel = std::getenv("OMC_NO_SPEC_SELECT") == nullptr;
                if (kSpecSel && L.usage == "Specular" && L.word44 == 2) mesh.draw_uvsrc[i] |= 8;
                static const bool kSpecChannelOld = std::getenv("OMC_SPEC_CHANNEL_OLD") != nullptr;
                if (kSpecSel && !kSpecChannelOld && L.usage == "Specular" && L.word44 >= 3 && L.word44 <= 5) mesh.draw_uvsrc[i] |= std::uint16_t((L.word44 - 2) << 13);
                static const bool kEmisSel = std::getenv("OMC_NO_EMIS_SELECT") == nullptr;
                if (kEmisSel && L.usage == "Emissive") {
                    if (L.word40 == 1) mesh.draw_uvsrc[i] |= 32;
                    if (L.word44 >= 2 && L.word44 <= 5) mesh.draw_uvsrc[i] |= std::uint16_t((L.word44 - 1) << 7);
                    if ((L.word36 & 0xcu) == 0) mesh.draw_uvsrc[i] |= 1024;
                    if (glow_plane(L) >= 0) mesh.draw_uvsrc[i] |= 0x8000;
                }
            }
            static const bool kMatDbl = std::getenv("OMC_NO_MAT_DBL_LAMBERT") == nullptr;
            if (kMatDbl && (m.materials[std::size_t(mat)].flags & 0x80000u) != 0) mesh.draw_uvsrc[i] |= 4;
            static const bool kCliffDbl = std::getenv("OMC_NO_CLIFF_DBL_LAMBERT") == nullptr;
            if (kCliffDbl && m.vertex_alpha_coverage) mesh.draw_uvsrc[i] |= 4;
            static const bool kNoLocal = std::getenv("OMC_BLENDED_LOCAL_LIGHTS") == nullptr;
            if (kNoLocal && !m.material_refs.empty() && m.materials[std::size_t(mat)].blend_mode != formats::kBlendOpaque &&
                (m.materials[std::size_t(mat)].flags & 0x20000u) == 0)
                mesh.draw_uvsrc[i] |= 16;
            static const bool kLayerFresnel = std::getenv("OMC_NO_LAYER_FRESNEL") == nullptr;
            if (kLayerFresnel)
                for (const formats::M3Layer& L : m.materials[std::size_t(mat)].layers) {
                    std::uint32_t fm = 0;
                    float fe = 0.0f, fb = 0.0f, fs = 0.0f;
                    if (L.usage == "Emissive" && formats::layer_fresnel(L, fm, fe, fb, fs)) mesh.draw_uvsrc[i] |= 2048;
                }
            static const bool kEmisTeam = std::getenv("OMC_NO_EMIS_SELECT") == nullptr;
            if (kEmisTeam && m.materials[std::size_t(mat)].emis_op == 4) mesh.draw_uvsrc[i] |= 64;
            static const bool kMatUnfogged = std::getenv("OMC_MAT_UNFOGGED") != nullptr;
            if (glow_on_surface(m.materials[std::size_t(mat)]) || weighted_glow(m.materials[std::size_t(mat)]) || has_second_glow(m.materials[std::size_t(mat)]) || occlusion_layer(m, mat)) mesh.draw_uvsrc[i] |= 0x8000;
            if (kMatUnfogged && !m.material_refs.empty() && (m.materials[std::size_t(mat)].flags & 0x4u) != 0) mesh.draw_uvsrc[i] |= 4096;
            if (mesh.draw_uvsrc[i]) mesh.any_uvsrc = true;
        }
}

void mesh_axis_clamps(SceneMesh& mesh, const formats::Model& m) {
    mesh.draw_axis_clamp.assign(mesh.draws.size(), 0);
    for (size_t i = 0; i < mesh.draws.size(); ++i) {
        const int mat = mesh.draws[i].material;
        if (mat < 0 || std::size_t(mat) >= m.materials.size()) continue;
        if (soft_edge_reach(m.materials[std::size_t(mat)]) > 0.0f) mesh.any_soft = true;
        mesh.draw_axis_clamp[i] = formats::material_axis_clamp(m.materials[std::size_t(mat)]);
        if (mesh.draw_axis_clamp[i]) mesh.any_axis_clamp = true;
    }
}

void mesh_specular_rows(SceneMesh& mesh, const formats::Model& m) {
    for (size_t i = 0; i < mesh.draws.size(); ++i) {
        const int mat = mesh.draws[i].material;
        if (mat < 0 || std::size_t(mat) >= m.materials.size()) continue;
        float spec_add = 0.0f;
        float spec_layer = 1.0f;
        float spec_alpha = 1.0f;
        static const bool kSpecAlphaOne = std::getenv("OMC_SPEC_RGB_ALPHA_MULT") == nullptr;
        static const bool kSpecAnimOld = std::getenv("OMC_SPEC_LAYER_ANIM_OLD") != nullptr;
        bool spec_anim = false;
        float spec_static = 0.0f;
        if (!OMC_ENV_ONCE("OMC_NO_SPEC_LAYER_BRIGHT"))
            for (const formats::M3Layer& L : m.materials[std::size_t(mat)].layers)
                if (L.usage == "Specular" && !L.raw_record.empty()) {
                    spec_layer = L.anim.bright_mult;
                    spec_add = L.anim.midtone_offset;
                    if (!kSpecAnimOld && kSpecAlphaOne && L.anim.bright_mult_flags != 0 && spec_add == 0.0f && !m.materials[std::size_t(mat)].spec_luma) {
                        spec_anim = true;
                        spec_static = spec_layer;
                        spec_layer = 1.0f;
                    }
                    if (!kSpecAlphaOne && L.word44 == 0 && !L.image_path.empty())
                        spec_alpha = (L.word36 & 0x20u) ? 1.0f : std::max(L.anim.bright_mult + L.anim.midtone_offset, 0.0f);
                    if (spec_alpha != 1.0f && std::getenv("OMC_SPEC_ALPHA_TRACE")) {
                        static std::set<std::string> told;
                        const formats::M3Material& tm = m.materials[std::size_t(mat)];
                        if (told.insert(tm.name).second)
                            std::fprintf(stderr, "[specalpha] '%s' flags %#x spec %.0f specMult %.2f layer x %.3f + %.3f @36 %#x alpha %.3f '%s'\n", tm.name.c_str(), unsigned(tm.flags),
                                         double(tm.specularity), double(tm.spec_mult), double(L.anim.bright_mult), double(L.anim.midtone_offset), unsigned(L.word36), double(spec_alpha), L.image_path.c_str());
                    }
                    break;
                }
        if (m.materials[std::size_t(mat)].spec_mult * spec_layer * spec_alpha != 1.0f) {
            mesh.draw_specm[i] = m.materials[std::size_t(mat)].spec_mult * spec_layer * spec_alpha - 1.0f;
            mesh.any_specm = true;
        }
        if (spec_add != 0.0f && !std::getenv("OMC_NO_SPEC_LAYER_ADD")) {
            mesh.draw_specl[i] = {spec_layer, spec_add, m.materials[std::size_t(mat)].spec_mult * spec_alpha};
            if (mesh.draw_specm[i] == 0.0f) mesh.draw_specm[i] = 1e-6f;
            mesh.any_specm = true;
        }
        if (m.materials[std::size_t(mat)].spec_luma) {
            if (mesh.draw_specl[i][1] == 0.0f) mesh.draw_specl[i] = {spec_layer, 1e-9f, m.materials[std::size_t(mat)].spec_mult};
            mesh.draw_specluma[i] = 1;
            if (mesh.draw_specm[i] == 0.0f) mesh.draw_specm[i] = 1e-6f;
            mesh.any_specm = true;
        }
        static const struct UndimRule {
            bool on = false;
            std::uint32_t mask = 0, value = 0;
            UndimRule() {
                if (const char* e = std::getenv("OMC_SPEC_UNDIM")) {
                    unsigned mk = 0, vl = 0;
                    if (std::sscanf(e, "%x:%x", &mk, &vl) == 2) { on = true; mask = mk; value = vl; }
                }
            }
        } undim;
        static const bool kDimAll = std::getenv("OMC_SPEC_DIM_ALL") != nullptr;
        static const bool kDimFoliage = std::getenv("OMC_SPEC_DIM_FOLIAGE") != nullptr;
        static const bool kUndim800000 = std::getenv("OMC_SPEC_DIM_800000") == nullptr;
        static const bool kDim800000Any = std::getenv("OMC_SPEC_DIM_800000_ANY") != nullptr;
        const std::uint32_t mflags = m.materials[std::size_t(mat)].flags;
        const bool dim800000 = (mflags & 0x800000u) != 0 && (kDim800000Any || (mflags & 0x4u) != 0);
        const bool undim_rule = undim.on ? (mflags & undim.mask) == undim.value
                                         : (!kDimAll && (!kDimFoliage || (mflags & 0x8u) == 0) && (kUndim800000 || !dim800000));
        if ((undim_rule || m.materials[std::size_t(mat)].spec_undimmed) &&
            m.materials[std::size_t(mat)].specularity > 0.0f) {
            const float pw = std::min(512.0f, std::max(1.0f, m.materials[std::size_t(mat)].specularity));
            const float dim = std::min(1.0f, std::max(0.0f, -0.000004444f * pw * pw + 0.004333f * pw + 0.0020834f));
            if (dim > 0.001f) {
                mesh.draw_specm[i] = m.materials[std::size_t(mat)].spec_mult * spec_layer * spec_alpha / dim - 1.0f;
                mesh.any_specm = true;
                static const bool kLevelledDimmed = std::getenv("OMC_SPEC_LEVELLED_DIMMED") != nullptr;
                if (!kLevelledDimmed && i < mesh.draw_specl.size() && mesh.draw_specl[i][1] != 0.0f)
                    mesh.draw_specl[i][2] = m.materials[std::size_t(mat)].spec_mult * spec_alpha / dim;
            }
        }
        if (const char* k = OMC_ENV_ONCE("OMC_PREPASS_SPEC_SCALE"); k && (m.materials[std::size_t(mat)].flags & 0x100u)) {
            mesh.draw_specm[i] = m.materials[std::size_t(mat)].spec_mult * spec_layer * float(std::atof(k)) - 1.0f;
            mesh.any_specm = true;
        }
        if (const char* e = OMC_ENV_ONCE("OMC_SPEC_SCALE_MATERIAL")) {
            const std::string spec(e);
            const std::size_t colon = spec.rfind(':');
            const formats::M3Material& mm = m.materials[std::size_t(mat)];
            if (colon != std::string::npos && mm.name.find(spec.substr(0, colon)) != std::string::npos) {
                const float k = float(std::atof(spec.c_str() + colon + 1));
                std::printf("[specscale] '%s' flags %#x specularity %.1f specMult %.2f layer x %.2f + %.3f, carried %.3f -> x %.3f\n", mm.name.c_str(), unsigned(mm.flags),
                            double(mm.specularity), double(mm.spec_mult), double(spec_layer), double(spec_add), double(mesh.draw_specm[i] + 1.0f), double(k));
                mesh.draw_specm[i] = (mesh.draw_specm[i] + 1.0f) * k - 1.0f;
                if (i < mesh.draw_specl.size() && mesh.draw_specl[i][1] != 0.0f) mesh.draw_specl[i][2] *= k;
                mesh.any_specm = true;
            }
        }
        if (spec_anim) {
            const float unit = mesh.draw_specm[i] + 1.0f;
            mesh.draw_spec_anim[i] = unit;
            mesh.draw_specm[i] = unit * spec_static - 1.0f;
            if (mesh.draw_specm[i] == 0.0f) mesh.draw_specm[i] = 1e-6f;
            mesh.any_specm = true;
        }
    }
}

}
