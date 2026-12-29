#include "omc/core/env_once.hpp"
#include "frame_record.hpp"
#include "material_trace.hpp"
#include "mesh_materials.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace omc::render {

bool box_outside_light(const Mat4& lw, const std::array<Vec3, 2>& box) {
    const Vec3 mn = box[0], mx = box[1];
    const float* m = lw.m.data();
    int out[4] = {0, 0, 0, 0};
    for (int c = 0; c < 8; ++c) {
        const Vec3 p{(c & 1) ? mx.x : mn.x, (c & 2) ? mx.y : mn.y, (c & 4) ? mx.z : mn.z};
        const float cx = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
        const float cy = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
        const float cw = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
        if (!(cw > 0.0f)) return false;
        const float lim = cw * 1.001f + 1e-3f;
        if (cx < -lim) ++out[0];
        if (cx > lim) ++out[1];
        if (cy < -lim) ++out[2];
        if (cy > lim) ++out[3];
    }
    return out[0] == 8 || out[1] == 8 || out[2] == 8 || out[3] == 8;
}

static bool box_outside_view(const Mat4& vp, const std::array<Vec3, 2>& box) {
    const Vec3 mn = box[0], mx = box[1];
    int out[6] = {0, 0, 0, 0, 0, 0};
    for (int c = 0; c < 8; ++c) {
        const Vec3 p{(c & 1) ? mx.x : mn.x, (c & 2) ? mx.y : mn.y, (c & 4) ? mx.z : mn.z};
        const float* m = vp.m.data();
        const float cx = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12];
        const float cy = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
        const float cz = m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14];
        const float cw = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
        if (cx < -cw) ++out[0];
        if (cx > cw) ++out[1];
        if (cy < -cw) ++out[2];
        if (cy > cw) ++out[3];
        if (cz < 0.0f) ++out[4];
        if (cz > cw) ++out[5];
    }
    for (int k = 0; k < 6; ++k)
        if (out[k] == 8) return true;
    return false;
}

void SceneRenderer::cull_instances(FrameRecord& fr) {
    const std::vector<const SceneInstance*>& live = fr.live;
    const auto outside_light_box = [&](size_t li) -> bool {
        if (record_switches().shadow_cull_old || li >= scratch_.inst_aabb.size()) return false;
        const Vec3 mn = scratch_.inst_aabb[li][0], mx = scratch_.inst_aabb[li][1];
        if (!(mn.x <= mx.x && mn.y <= mx.y && mn.z <= mx.z)) return false;
        return box_outside_light(fr.light_vp, scratch_.inst_aabb[li]);
    };
    const auto outside_frustum = [&](size_t li) -> bool { return li < scratch_.inst_aabb.size() && box_outside_view(fr.view_proj, scratch_.inst_aabb[li]); };
    std::vector<std::size_t>& close = scratch_.box_list;
    close.clear();
    for (std::size_t i = 0; i < live.size() && i < scratch_.rough_box.size(); ++i)
        if (scratch_.rough_box[i] && !(outside_frustum(i) && outside_light_box(i) && fr.lamp_vp.empty())) close.push_back(i);
    settle_boxes(live, close);
    frame_prof_count("boxes_without_pose", double(std::count(scratch_.rough_box.begin(), scratch_.rough_box.end(), 1)));
    scratch_.in_view.resize(live.size());
    scratch_.in_light.resize(live.size());
    for (size_t i = 0; i < live.size(); ++i) {
        scratch_.in_view[i] = !outside_frustum(i);
        scratch_.in_light[i] = !outside_light_box(i);
    }
    scratch_.in_lamp.assign(live.size(), 0);
    for (std::size_t i = 0; i < live.size() && !fr.lamp_vp.empty(); ++i)
        for (const Mat4& vp : fr.lamp_vp)
            if (i >= scratch_.inst_aabb.size() || !box_outside_light(vp, scratch_.inst_aabb[i])) scratch_.in_lamp[i] = 1;
    static const bool kWideBoxOld = std::getenv("OMC_WIDE_BOX_OLD") != nullptr;
    if (!kWideBoxOld) {
        scratch_.box_list.clear();
        for (std::size_t i = 0; i < live.size() && i < scratch_.inst_aabb.size(); ++i) {
            if ((scratch_.in_view[i] && scratch_.in_light[i]) || !moves_past_box(*live[i])) continue;
            const std::array<Vec3, 2> own = scratch_.inst_aabb[i];
            scratch_.inst_aabb[i] = farthest_box(*live[i]);
            if ((!scratch_.in_view[i] && !outside_frustum(i)) || (!scratch_.in_light[i] && !outside_light_box(i))) scratch_.box_list.push_back(i);
            scratch_.inst_aabb[i] = own;
        }
        want_moved(live, scratch_.box_list);
        for (const std::size_t i : scratch_.box_list) {
            scratch_.inst_aabb[i] = moved_box(*live[i]);
            scratch_.in_view[i] = scratch_.in_view[i] || !outside_frustum(i);
            scratch_.in_light[i] = scratch_.in_light[i] || !outside_light_box(i);
        }
        frame_prof_count("boxes_widened", double(scratch_.box_list.size()));
    }
}

bool SceneRenderer::instance_shows(const FrameRecord& fr, std::size_t i, bool displacing) {
    const std::vector<const SceneInstance*>& live = fr.live;
    const SceneInstance& inst = *live[i];
    const formats::Model& m = *inst.model;
    if (!scratch_.in_view[i] || inst.emit_end_ms >= 0.0f || (m.vertex_count == 0 && !m.has_splat_payload())) return false;
    const SceneMesh& mesh = ensure_mesh(m, inst.mesh_version);
    const Mat4 clip = fr.view_proj * inst.world;
    for (std::size_t d = 0; d < mesh.draws.size(); ++d) {
        const int mi = mesh.draws[d].material;
        if (displacing && (mi < 0 || std::size_t(mi) >= m.materials.size() || !(m.materials[std::size_t(mi)].displace > 0.0f))) continue;
        if (!mesh_draw_outside(mesh, clip, d) && region_visible(m, inst.seq, inst.time_ms, d, glayers(inst))) return true;
    }
    return false;
}

namespace {

struct DrawExtras {
    float uvx[3] = {1.0f, 1.0f, 0.0f};
    std::array<float, 2> lv{0.0f, 0.0f};
    float fb_code = 0.0f, fb_frame = 0.0f;
    float e2[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float e2f[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float e2xf[2] = {0.0f, 0.0f};
    float euvo[2] = {0.0f, 0.0f};
    float euva = 0.0f;
    float glow_add = 0.0f;
    float plane[2] = {0.0f, 0.0f};
    std::uint32_t rules = 0;
    std::uint16_t uvsrc = 0;
    std::uint8_t axc = 0;
    bool has_uvx = false, has_lv = false, has_sm = false, has_env = false, has_mx = false, has_fr = false, has_fb = false, has_e2 = false, has_eu = false;

    bool any() const { return has_uvx || has_lv || has_sm || has_env || uvsrc || has_mx || has_fr || has_fb || has_e2 || has_eu || axc || rules; }
};

}

static std::uint32_t push_fx(FrameRecord& fr, std::vector<float>& rows, const InstanceFX& f) {
    const FxRecord rec = fx_record_of(f);
    const std::size_t at = rows.size();
    rows.resize(at + sizeof(FxRecord) / sizeof(float));
    std::memcpy(&rows[at], &rec, sizeof(FxRecord));
    return fr.fx_count++;
}

static void cloak_row(InstanceFX& f) {
    if (record_switches().cloak_light_old || f.kind != FxKind::Cloak) return;
    for (int k = 0; k < 3; ++k) f.cloak[k] = f.p0[k];
    f.cloak[3] = 1.0f;
    for (float& v : f.p0) v = 0.0f;
}

static void mask_levels_now(DrawExtras& x, const FrameRecord& fr, const SceneInstance& inst, const SceneMesh& mesh, std::size_t d) {
    x.lv = d < mesh.draw_masklv.size() ? mesh.draw_masklv[d] : std::array<float, 2>{0.0f, 0.0f};
    if (inst.seq >= 0 && d < mesh.draw_masklv_anim.size() && mesh.draw_masklv_anim[d]) {
        const int lmi = mesh.draws[d].material;
        if (const formats::M3Layer* L = formats::material_alpha_mask(inst.model->materials[std::size_t(lmi)])) {
            const formats::M3Layer::AnimRefs& a = L->anim;
            float mul = a.bright_mult, add = a.midtone_offset;
            animated_layer_field(*inst.model, std::uint32_t(inst.seq), a.bright_mult_interp, a.bright_mult_flags, a.bright_mult_id, inst.time_ms, 1, &a.bright_mult, &mul,
                                 &inst.global_layers);
            animated_layer_field(*inst.model, std::uint32_t(inst.seq), a.midtone_interp, a.midtone_flags, a.midtone_id, inst.time_ms, 1, &a.midtone_offset, &add,
                                 &inst.global_layers);
            if (!fr.env.alpha_mask_no_invert && (L->word36 & 0x10u) != 0) {
                add = mul + add;
                mul = -mul;
            }
            x.lv = {mul - 1.0f, add};
        }
    }
}

static void flipbook_now(DrawExtras& x, const SceneInstance& inst, const SceneMesh& mesh, std::size_t d) {
    const int fmi = mesh.draws[d].material;
    if (fmi >= 0 && std::size_t(fmi) < inst.model->materials.size())
        for (const formats::M3Layer& L : inst.model->materials[std::size_t(fmi)].layers)
            if (L.usage == "Emissive" && L.anim.flipbook_rows > 0) {
                x.fb_code = -float(L.anim.flipbook_cols + 64u * L.anim.flipbook_rows);
                x.fb_frame = L.anim.flipbook_frame;
                if (inst.seq >= 0 && L.anim.flipbook_frame_flags)
                    animated_layer_field(*inst.model, std::uint32_t(inst.seq), L.anim.flipbook_frame_interp, L.anim.flipbook_frame_flags, L.anim.flipbook_frame_id,
                                         inst.time_ms, 1, &L.anim.flipbook_frame, &x.fb_frame, &inst.global_layers);
                break;
            }
    x.has_fb = x.fb_code < 0.0f;
}

static void first_emissive_now(DrawExtras& x, const SceneInstance& inst, const formats::M3Material& mat) {
    for (const formats::M3Layer& L : mat.layers) {
        if (L.usage != "Emissive") continue;
        const formats::M3Layer::AnimRefs& a = L.anim;
        if (weighted_glow(mat)) x.rules |= 1024u | (L.word44 == 1 ? 64u : 0u);
        if (glow_on_surface(mat)) {
            float add = a.midtone_offset, br = a.brightness;
            if (inst.seq >= 0) {
                const std::uint32_t s = std::uint32_t(inst.seq);
                animated_layer_field(*inst.model, s, a.midtone_interp, a.midtone_flags, a.midtone_id, inst.time_ms, 1, &a.midtone_offset, &add, &inst.global_layers);
                animated_layer_field(*inst.model, s, a.brightness_interp, a.brightness_flags, a.brightness_id, inst.time_ms, 1, &a.brightness, &br, &inst.global_layers);
            }
            x.glow_add = add * br;
            x.rules |= 2u | (mat.emis_op << 4) | (L.word44 == 1 ? 64u : 0u) | ((L.word36 & 0x10u) ? 128u : 0u) | ((L.word36 & 0x20u) ? 256u : 0u);
        }
        break;
    }
}

static void second_role(DrawExtras& x, const formats::M3Material& mat, const formats::M3Layer& L, float br, bool first_bound) {
    if (emis_op_old() || !changes_surface(mat.emis2_op) || (L.const_colour && formats::unshaded_add_emis2_const(mat))) {
        x.rules |= 1u;
        return;
    }
    x.rules |= (first_bound && !changes_surface(mat.emis_op) ? 8u : 4u) | ((L.word36 & 0x10u) ? 32768u : 0u) | ((L.word36 & 0x20u) ? 65536u : 0u);
    x.e2[0] *= br;
    x.e2[1] *= br;
    x.e2[2] = mat.emis_mult;
}

static void second_emissive_now(DrawExtras& x, const FrameRecord& fr, const SceneInstance& inst, const SceneMesh& mesh, std::size_t d, bool first_bound) {
    const int emi = mesh.draws[d].material;
    if (emi >= 0 && std::size_t(emi) < inst.model->materials.size()) {
        const formats::M3Material& em = inst.model->materials[std::size_t(emi)];
        for (const formats::M3Layer& L : em.layers) {
            if (L.usage != "Emissive2" || L.raw_record.empty()) continue;
            const formats::M3Layer::AnimRefs& a = L.anim;
            float mul = a.bright_mult, add = a.midtone_offset, br = a.brightness;
            if (inst.seq >= 0) {
                const std::uint32_t s = std::uint32_t(inst.seq);
                animated_layer_field(*inst.model, s, a.bright_mult_interp, a.bright_mult_flags, a.bright_mult_id, inst.time_ms, 1, &a.bright_mult, &mul, &inst.global_layers);
                animated_layer_field(*inst.model, s, a.midtone_interp, a.midtone_flags, a.midtone_id, inst.time_ms, 1, &a.midtone_offset, &add, &inst.global_layers);
                animated_layer_field(*inst.model, s, a.brightness_interp, a.brightness_flags, a.brightness_id, inst.time_ms, 1, &a.brightness, &br, &inst.global_layers);
            }
            const std::uint32_t sel = (L.word44 >= 2 && L.word44 <= 5) ? L.word44 - 1 : (L.word44 == 1 ? 5u : 0u);
            x.e2[0] = mul;
            x.e2[1] = add;
            x.e2[2] = (L.const_colour && formats::unshaded_add_emis2_const(em)) ? 0.0f : br * em.emis_mult;
            x.e2[3] = float(em.emis2_op + 16u * sel + (L.word40 == 1 ? 256u : 0u));
            x.has_e2 = true;
            second_role(x, em, L, br, first_bound);
            if (inst.fx.uv_clamp[2] > 0.5f) {
                x.e2xf[0] = a.uv_tiling[0] > 1.0e-3f ? a.uv_tiling[0] : 1.0f;
                x.e2xf[1] = a.uv_angle[2];
            }
            static const bool kE2FresOld = std::getenv("OMC_EMIS2_FRESNEL_OLD") != nullptr;
            std::uint32_t fm = 0;
            float fe = 0.0f, fb = 0.0f, fs = 0.0f;
            if (!kE2FresOld && formats::layer_fresnel(L, fm, fe, fb, fs)) {
                x.e2f[0] = fe;
                x.e2f[1] = fb;
                x.e2f[2] = fs;
                x.e2f[3] = float(fm);
                static const bool kE2AlphaOld = std::getenv("OMC_EMIS2_FRESNEL_ALPHA_OLD") != nullptr;
                if (!kE2AlphaOld && em.emis2_op == 2) x.e2f[3] += 10.0f;
            }
            if (const char* dt = fr.env.draw_trace; dt && em.name.find(dt) != std::string::npos) {
                static int ne2 = 0;
                if (ne2++ < 6)
                    std::fprintf(stderr, "[drawtrace] '%s' emissive2 '%s' mult %.3f add %.3f brightness %.3f emisMult %.2f op %u (emissive op %u) select %u seq %d t %.0f\n", em.name.c_str(),
                                 L.image_path.c_str(), double(mul), double(add), double(br), double(em.emis_mult), em.emis2_op, em.emis_op, sel, inst.seq, double(inst.time_ms));
            }
            break;
        }
    }
}

static void emissive_shift_now(DrawExtras& x, const SceneInstance& inst, const SceneMesh& mesh, std::size_t d) {
    static const bool kEmisUvAnim = std::getenv("OMC_NO_EMIS_UV_ANIM") == nullptr;
    if (kEmisUvAnim && inst.seq >= 0) {
        const int emi = mesh.draws[d].material;
        if (emi >= 0 && std::size_t(emi) < inst.model->materials.size())
            for (const formats::M3Layer& L : inst.model->materials[std::size_t(emi)].layers) {
                if (L.usage != "Emissive") continue;
                animated_layer_field(*inst.model, std::uint32_t(inst.seq), L.anim.uv_offset_interp, L.anim.uv_offset_flags, L.anim.uv_offset_id, inst.time_ms, 2,
                                     L.anim.uv_offset, x.euvo, &inst.global_layers);
                x.euva = emissive_uv_spin(*inst.model, emi, inst.seq, inst.time_ms, &inst.global_layers);
                if (layer_uv_centred() && mesh.any_maskx && d < mesh.draw_maskx.size() && mesh.draw_maskx[d][10] > 0.0f && mesh.draw_maskx[d][10] < 16.0f) {
                    const float one[2] = {1.0f, 1.0f}, none[2] = {0.0f, 0.0f}, off[2] = {x.euvo[0], x.euvo[1]};
                    float middle[2];
                    layer_uv_shift(one, x.euva, none, middle);
                    layer_uv_shift(&mesh.draw_maskx[d][10], x.euva, off, x.euvo);
                    x.euvo[0] -= middle[0];
                    x.euvo[1] -= middle[1];
                }
                x.has_eu = x.euvo[0] != 0.0f || x.euvo[1] != 0.0f;
                if (x.euva != 0.0f) x.has_eu = true;
                break;
            }
    }
}

static void planar_glow_now(DrawExtras& x, const SceneRenderer::Tunables& tun, const formats::M3Material& mat) {
    for (const formats::M3Layer& L : mat.layers) {
        if (L.usage != "Emissive") continue;
        const formats::M3Layer::AnimRefs& a = L.anim;
        if (const int plane = glow_plane(L); plane >= 0 && x.e2xf[0] <= 0.0f) {
            const bool world = plane < 4;
            float til[2] = {a.uv_tiling[0], a.uv_tiling[1]};
            if (til[0] == 0.0f && til[1] == 0.0f) til[0] = til[1] = 1.0f;
            const float from[2] = {(world ? tun.planar_offset[0] : 0.0f) * til[0], (1.0f - (world ? tun.planar_offset[1] : 0.0f)) * til[1]};
            const float c = std::cos(x.euva), s = std::sin(x.euva);
            x.plane[0] = (world ? tun.planar_scale[0] : 0.09375f) * til[0];
            x.plane[1] = -(world ? tun.planar_scale[1] : 0.09375f) * til[1];
            x.euvo[0] += c * from[0] - s * from[1];
            x.euvo[1] += s * from[0] + c * from[1];
            x.has_eu = true;
            x.rules |= 2048u | (std::uint32_t(plane) << 12);
        }
        break;
    }
}

static void draw_flags(DrawExtras& x, const FrameRecord& fr, const SceneInstance& inst, const SceneMesh& mesh, std::size_t d, bool ext_free) {
    x.has_lv = ext_free && mesh.any_masklv && (x.lv[0] != 0.0f || x.lv[1] != 0.0f);
    x.has_sm = ext_free && mesh.any_specm && d < mesh.draw_specm.size() && mesh.draw_specm[d] != 0.0f;
    if (const char* st = fr.env.specm_trace; st && mesh.draws[d].material >= 0 &&
        inst.model->materials[std::size_t(mesh.draws[d].material)].name == st) {
        static int nst = 0;
        if (nst++ < 200)
            std::fprintf(stderr, "[specm] '%s' verts %u draw %zu specm %.4f has_sm %d ext_free %d any_specm %d\n", st, inst.model->vertex_count, d,
                         d < mesh.draw_specm.size() ? double(mesh.draw_specm[d]) : -9.0, int(x.has_sm), int(ext_free), int(mesh.any_specm));
    }
    x.has_env = ext_free && mesh.any_env && d < mesh.draw_env.size() && mesh.draw_env[d][0] > 0.0f &&
                         !fr.env.no_envio;
    x.uvsrc = mesh.any_uvsrc && d < mesh.draw_uvsrc.size() ? mesh.draw_uvsrc[d] : std::uint16_t(0);
    x.has_mx = mesh.any_maskx && d < mesh.draw_maskx.size() && (mesh.draw_maskx[d][3] > 0.5f || mesh.draw_maskx[d][7] > 0.5f || mesh.draw_maskx[d][10] > 0.0f);
    x.has_fr = mesh.any_fres && d < mesh.draw_fres.size() &&
                        (mesh.draw_fres[d][3] > 0.5f || mesh.draw_fres[d][7] > 0.5f || mesh.draw_fres[d][11] > 0.5f ||
                         mesh.draw_fres[d][15] > 0.5f || mesh.draw_fres[d][19] > 0.5f || mesh.draw_fres[d][23] > 0.5f);
}

static void fill_masks(InstanceFX& f, const DrawExtras& x, const SceneInstance& inst, const SceneMesh& mesh, std::size_t d) {
    if (x.axc) {
        f.uv_clamp[0] = float(x.axc & 3u);
        f.uv_clamp[1] = float(x.axc >> 2);
    }
    if (x.has_uvx) {
        f.uv_tiling[0] = x.uvx[0];
        f.uv_tiling[1] = x.uvx[1];
        f.uv_angle = x.uvx[2];
    }
    if (x.has_mx) {
        const std::array<float, 16>& mx = mesh.draw_maskx[d];
        for (int k = 0; k < 4; ++k) f.mask2_x[k] = mx[std::size_t(4 + k)];
        mask_place_now(inst, mesh, d, f.mask_x, f.mask_o);
        mask2_place_now(inst, mesh, d, f.mask2_o);
        f.mask2_lv[0] = mx[8];
        f.mask2_lv[1] = mx[9];
        f.mask2_lv[2] = mx[10];
        f.mask2_lv[3] = mx[11];
    }
}

static void fill_emissive(InstanceFX& f, const DrawExtras& x, const SceneInstance& inst, const SceneMesh& mesh, std::size_t d, bool ext_free) {
    if (x.has_eu) { f.emis_uv[0] = x.euvo[0]; f.emis_uv[1] = x.euvo[1]; f.emis_uv[3] = x.euva; }
    if (x.has_fb) {
        f.mask2_lv[2] = x.fb_code;
        f.mask2_lv[3] = std::max(x.fb_frame, 0.0f);
    }
    if (x.has_fr)
        for (int k = 0; k < 4; ++k) {
            f.fres_d[k] = mesh.draw_fres[d][std::size_t(k)];
            f.fres_m[k] = mesh.draw_fres[d][std::size_t(4 + k)];
            f.fres_m2[k] = mesh.draw_fres[d][std::size_t(8 + k)];
            f.fres_s[k] = mesh.draw_fres[d][std::size_t(12 + k)];
            f.fres_e[k] = mesh.draw_fres[d][std::size_t(16 + k)];
            f.fres_em[k] = mesh.draw_fres[d][std::size_t(20 + k)];
        }
    if (x.has_lv) {
        f.ext[0] = x.lv[0];
        f.ext[1] = x.lv[1];
    }
    static const bool kTeamClampOld = std::getenv("OMC_EMIS_TEAM_CLAMP_AFTER_MULT") != nullptr;
    if ((x.uvsrc & 64) != 0 && ext_free && (inst.team_emissive[3] >= 0.0f || !kTeamClampOld)) {
        const int tmi = mesh.draws[d].material;
        const float em = (!kTeamClampOld && tmi >= 0 && std::size_t(tmi) < inst.model->materials.size())
                             ? inst.model->materials[std::size_t(tmi)].emis_mult : 1.0f;
        const bool role = inst.team_emissive[3] >= 0.0f;
        const bool body = inst.team[3] > 0.0f && inst.team[3] < 1.5f;
        for (int k = 0; k < 3; ++k) f.team_emissive[k] = (role ? inst.team_emissive[k] : body ? inst.team[k] : 0.0f) * em;
        f.team_emissive[3] = 2.0f;
    }
    if (x.has_e2) {
        f.uv_clamp[2] = x.e2xf[0];
        f.uv_clamp[3] = x.e2xf[1];
        for (int k = 0; k < 4; ++k) f.emis2[k] = x.e2[k];
        for (int k = 0; k < 4; ++k) f.fres_e2[k] = x.e2f[k];
        const bool role = inst.team_emissive[3] >= 0.0f;
        const bool body = inst.team[3] > 0.0f && inst.team[3] < 1.5f;
        for (int k = 0; k < 3; ++k) f.emis2_t[k] = role ? inst.team_emissive[k] : body ? inst.team[k] : 0.0f;
    }
    if (x.rules) f.emis2_t[3] = float(x.rules);
    if (x.rules & 2u) f.emis_uv[2] = x.glow_add;
    if (x.rules & 2048u) {
        f.mask2_lv[2] = 0.0f;
        f.mask2_lv[3] = x.plane[0];
        f.uv_clamp[3] = x.plane[1];
    }
    if ((x.uvsrc & 2048) != 0 && ext_free && f.team_emissive[3] < 1.5f) {
        const int fmi = mesh.draws[d].material;
        if (fmi >= 0 && std::size_t(fmi) < inst.model->materials.size())
            for (const formats::M3Layer& L : inst.model->materials[std::size_t(fmi)].layers) {
                std::uint32_t fm = 0;
                float fe = 0.0f, fb = 0.0f, fs = 0.0f;
                if (L.usage != "Emissive" || !formats::layer_fresnel(L, fm, fe, fb, fs)) continue;
                f.team_emissive[0] = fe;
                f.team_emissive[1] = fb;
                f.team_emissive[2] = fs;
                f.team_emissive[3] = fm == 2 ? 4.0f : 3.0f;
                static const bool kOnce = std::getenv("OMC_EMIS_FRESNEL_ONCE") != nullptr;
                if (!kOnce && inst.model->materials[std::size_t(fmi)].emis_op == 2) f.team_emissive[3] += 2.0f;
                static const bool kOrderOld = std::getenv("OMC_EMIS_ORDER_OLD") != nullptr;
                if (!kOrderOld && L.anim.midtone_offset != 0.0f) f.team_emissive[3] += 4.0f;
            }
    }
}

static void fill_sources(InstanceFX& f, const DrawExtras& x, const SceneRenderer::Tunables& tun, std::size_t i, const SceneMesh& mesh, std::size_t d) {
    if (x.uvsrc) {
        f.uv_src = (((x.uvsrc & 4) ? 1.0f : 0.0f) + ((x.uvsrc & 1) ? 2.0f : 0.0f) + ((x.uvsrc & 2) ? 4.0f : 0.0f) + ((x.uvsrc & 8) ? 8.0f : 0.0f) +
                    ((x.uvsrc & 16) ? 16.0f : 0.0f) + float(x.uvsrc & 0x7e0u) + ((x.uvsrc & 4096) ? 2048.0f : 0.0f) + float((x.uvsrc >> 13) & 3u) * 4096.0f) / 16384.0f;
        static const bool kUvSrcTrace = std::getenv("OMC_UVSRC_TRACE") != nullptr;
        if (kUvSrcTrace)
            std::fprintf(stderr, "uvsrc inst %zu draw %zu bits %u kind %u tiling %.3f %.3f\n", i, d, unsigned(x.uvsrc), unsigned(f.kind),
                         double(f.uv_tiling[0]), double(f.uv_tiling[1]));
        if (x.uvsrc & 2) {
            static const char* const kScale = OMC_ENV_ONCE("OMC_PLANAR_UV_SCALE");
            static const bool kPlanarFlip = std::getenv("OMC_PLANAR_V_FLIPPED") != nullptr;
            const bool old = planar_map_old();
            const float fixed = kScale ? float(std::atof(kScale)) : 0.09375f;
            f.uv_angle = old ? 0.0f : tun.planar_offset[0] * f.uv_tiling[0];
            f.uv_clamp[0] = old ? 0.0f : (1.0f - tun.planar_offset[1]) * f.uv_tiling[1];
            f.uv_tiling[0] *= old || kScale ? fixed : tun.planar_scale[0];
            f.uv_tiling[1] *= (old || kScale ? fixed : tun.planar_scale[1]) * (!old || kPlanarFlip ? -1.0f : 1.0f);
        }
    }
    if (d < mesh.draw_tri.size() && mesh.draw_tri[d][0] > 0.0f) {
        f.uv_tiling[0] = -mesh.draw_tri[d][0];
        f.uv_tiling[1] = mesh.draw_tri[d][1];
        f.uv_angle = mesh.draw_tri[d][2];
    }
}

static void fill_specular(InstanceFX& f, const DrawExtras& x, const SceneInstance& inst, const SceneMesh& mesh, std::size_t d) {
    if (x.has_sm) f.aux = mesh.draw_specm[d];
    if (x.has_sm && inst.seq >= 0 && d < mesh.draw_spec_anim.size() && mesh.draw_spec_anim[d] > 0.0f) {
        const int smi = mesh.draws[d].material;
        if (smi >= 0 && std::size_t(smi) < inst.model->materials.size())
            for (const formats::M3Layer& L : inst.model->materials[std::size_t(smi)].layers) {
                if (L.usage != "Specular" || L.raw_record.empty()) continue;
                float sb = L.anim.bright_mult;
                animated_layer_field(*inst.model, std::uint32_t(inst.seq), L.anim.bright_mult_interp, L.anim.bright_mult_flags, L.anim.bright_mult_id, inst.time_ms, 1,
                                     &L.anim.bright_mult, &sb, &inst.global_layers);
                f.aux = mesh.draw_spec_anim[d] * std::max(sb, 0.0f) - 1.0f;
                break;
            }
    }
    if (x.has_sm && (inst.fx.kind == FxKind::None || (!record_switches().cloak_light_old && inst.fx.kind == FxKind::Cloak)) && d < mesh.draw_specl.size() && mesh.draw_specl[d][1] != 0.0f) {
        f.p0[0] = mesh.draw_specl[d][0];
        f.p0[1] = mesh.draw_specl[d][1];
        f.p0[2] = mesh.draw_specl[d][2];
        static const bool kSpecAddByte = std::getenv("OMC_SPEC_LAYER_ADD_BYTE") != nullptr;
        f.p0[3] = kSpecAddByte ? 2.0f : 1.0f;
        if (d < mesh.draw_specluma.size() && mesh.draw_specluma[d]) {
            f.p0[0] = 1.0f;
            f.p0[1] = 0.0f;
            f.p0[2] = 1.0f + mesh.draw_specm[d];
            f.p0[3] = 3.0f;
        }
    }
    if (x.has_env)
        for (int k = 0; k < 4; ++k) f.p1[k] = mesh.draw_env[d][std::size_t(k)];
}

void SceneRenderer::fill_draw_fx(FrameRecord& fr, std::size_t i, std::size_t d, const SceneMesh& mesh, bool ext_free) {
    const std::vector<const SceneInstance*>& live = fr.live;
    const SceneInstance& inst = *live[i];
    DrawExtras x;
    x.has_uvx = mesh.any_uvx && mesh.draw_uvx[d] &&
                         material_uv_xform(*inst.model, mesh.draws[d].material, inst.seq, inst.time_ms, x.uvx, &inst.global_layers);
    mask_levels_now(x, fr, inst, mesh, d);
    draw_flags(x, fr, inst, mesh, d, ext_free);
    flipbook_now(x, inst, mesh, d);
    const bool first_bound = d < mesh.draw_tex.size() && mesh.draw_tex[d][2] != textures_.emissive_none;
    if (d < mesh.draw_tex.size() && mesh.draw_tex[d][10] != textures_.emissive_none) second_emissive_now(x, fr, inst, mesh, d, first_bound);
    if ((x.uvsrc & 0x8000u) != 0 && ext_free) {
        const int mi = mesh.draws[d].material;
        if (first_bound) first_emissive_now(x, inst, inst.model->materials[std::size_t(mi)]);
        if (d < mesh.draw_tex.size() && mesh.draw_tex[d][9] != textures_.white && occlusion_layer(*inst.model, mi)) x.rules |= 512u;
    }
    emissive_shift_now(x, inst, mesh, d);
    if ((x.uvsrc & 0x8000u) != 0 && ext_free && first_bound) planar_glow_now(x, tun_, inst.model->materials[std::size_t(mesh.draws[d].material)]);
    x.axc = ext_free && mesh.any_axis_clamp && d < mesh.draw_axis_clamp.size() ? mesh.draw_axis_clamp[d] : std::uint8_t(0);
    if (!x.any()) return;
    if (scratch_.draw_fx_at[i] == UINT32_MAX) {
        scratch_.draw_fx_at[i] = uint32_t(scratch_.draw_fx.size());
        scratch_.draw_fx.resize(scratch_.draw_fx.size() + mesh.draws.size(), scratch_.fx_index[i]);
    }
    InstanceFX f = inst.fx;
    cloak_row(f);
    fill_masks(f, x, inst, mesh, d);
    fill_emissive(f, x, inst, mesh, d, ext_free);
    fill_sources(f, x, tun_, i, mesh, d);
    fill_specular(f, x, inst, mesh, d);
    scratch_.draw_fx[scratch_.draw_fx_at[i] + d] = push_fx(fr, scratch_.fx_floats, f);
}

void SceneRenderer::fill_fx_records(FrameRecord& fr) {
    const std::vector<const SceneInstance*>& live = fr.live;
    static_assert(sizeof(FxRecord) % sizeof(float) == 0);
    scratch_.fx_floats.assign(sizeof(FxRecord) / sizeof(float), 0.0f);
    {
        const FxRecord none{};
        std::memcpy(scratch_.fx_floats.data(), &none, sizeof(none));
    }
    scratch_.fx_index.assign(live.size(), 0u);
    static const bool kWaterDepthTint = std::getenv("OMC_WATER_NO_DEPTH_TINT") == nullptr;
    for (size_t i = 0; i < live.size(); ++i) {
        InstanceFX f = live[i]->fx;
        if (!fr.displace_live && live[i]->model && live[i]->model->vertex_count && ensure_mesh(*live[i]->model, live[i]->mesh_version).any_displace && (record_switches().pass_cut_old || instance_shows(fr, i, true)))
            fr.need_copy = fr.displace_live = true;
        if (f.is_default()) continue;
        cloak_row(f);
        if (scratch_.in_view[i] || record_switches().fx_records_old) scratch_.fx_index[i] = push_fx(fr, scratch_.fx_floats, f);
        if ((f.kind == FxKind::Cloak || f.kind == FxKind::Water) && (record_switches().pass_cut_old || instance_shows(fr, i, false))) {
            fr.need_copy = fr.refracts = true;
            if (f.kind == FxKind::Water && kWaterDepthTint) fr.water_depth = true;
        }
    }
    scratch_.draw_fx.clear();
    scratch_.draw_fx_at.assign(live.size(), UINT32_MAX);
    for (size_t i = 0; i < live.size(); ++i) {
        const SceneInstance& inst = *live[i];
        if (!inst.model || (inst.model->vertex_count == 0)) continue;
        const SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
        if (!scratch_.in_view[i] && !record_switches().fx_records_old) continue;
        if (!mesh.any_uvx && !(mesh.any_maskx && layer_uv_centred()) && !mesh.any_masklv && !mesh.any_specm && !mesh.any_env && !mesh.any_uvsrc && !mesh.any_axis_clamp) continue;
        const bool ext_free = inst.fx.kind != FxKind::Water && inst.fx.kind != FxKind::Creep;
        for (size_t d = 0; d < mesh.draws.size(); ++d) fill_draw_fx(fr, i, d, mesh, ext_free);
    }
    if (!material_trace()) return;
    for (size_t i = 0; i < live.size(); ++i) {
        if (!live[i]->model || live[i]->model->vertex_count == 0 || !scratch_.in_view[i]) continue;
        const SceneMesh& mesh = ensure_mesh(*live[i]->model, live[i]->mesh_version);
        for (size_t d = 0; d < mesh.draws.size(); ++d) {
            const std::uint32_t at = scratch_.draw_fx_at[i] == UINT32_MAX ? scratch_.fx_index[i] : scratch_.draw_fx[scratch_.draw_fx_at[i] + d];
            FxRecord rec;
            std::memcpy(&rec, &scratch_.fx_floats[std::size_t(at) * sizeof(FxRecord) / sizeof(float)], sizeof(rec));
            trace_material(*live[i], mesh, d, rec);
        }
    }
}

void SceneRenderer::upload_records(FrameRecord& fr) {
    GlobalsUBO& globals = fr.globals;
    fr.frame.fit_fx(gpu_, fr.fx_count);
    {
        void* fp = nullptr;
        const VkDeviceSize fbytes = VkDeviceSize(fr.fx_count) * sizeof(FxRecord);
        check(vkMapMemory(gpu_.dev, fr.frame.fx.mem.get(), 0, fbytes, 0, &fp), "vkMapMemory(fx)");
        std::memcpy(fp, scratch_.fx_floats.data(), size_t(fbytes));
        vkUnmapMemory(gpu_.dev, fr.frame.fx.mem.get());
    }
    void* gp = nullptr;
    check(vkMapMemory(gpu_.dev, fr.frame.globals.mem.get(), 0, sizeof(GlobalsUBO), 0, &gp), "vkMapMemory(globals)");
    std::memcpy(gp, &globals, sizeof(GlobalsUBO));
    vkUnmapMemory(gpu_.dev, fr.frame.globals.mem.get());
}

}
