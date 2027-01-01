#include "scene_internal.hpp"
#include "clip_blend.hpp"

#include <algorithm>
#include <cmath>

#include "omc/core/env_once.hpp"
#include "omc/render/anim.hpp"
#include "omc/render/frame_poses.hpp"
#include "omc/render/gpu_ledger.hpp"
#include "omc/render/gpu_report.hpp"
#include "omc/render/mat4_fast.hpp"
#include "omc/render/surface_pictures.hpp"

namespace omc::render {

static float widest_axis(const Mat4& world) {
    float scale = 0.0f;
    for (std::size_t c = 0; c < 3; ++c) {
        const float* col = &world.m[c * 4];
        scale = std::max(scale, std::sqrt(col[0] * col[0] + col[1] * col[1] + col[2] * col[2]));
    }
    return scale;
}

static void lamp_value(const SceneInstance& inst, std::uint16_t interp, std::uint16_t flags, std::uint32_t id, int comps, float* value) {
    if (!flags || inst.seq < 0) return;
    const formats::Model& m = *inst.model;
    const float still[3] = {value[0], comps > 1 ? value[1] : 0.0f, comps > 2 ? value[2] : 0.0f};
    if (const ClipLayers* layers = glayers(inst))
        for (const ClipLayer& layer : *layers)
            if (layer.weight <= 0.0f && find_track(m, layer.seq, id))
                return animated_layer_field(m, layer.seq, interp, flags, id, layer.time_ms, comps, still, value, nullptr);
    over_clips(inst, value, comps, [&](int seq, float time_ms, const ClipLayers*, float* to) {
        animated_layer_field(m, std::uint32_t(seq), interp, flags, id, time_ms, comps, still, to, nullptr);
    });
}

static formats::M3Light lamp_now(const SceneInstance& inst, const formats::M3Light& at_rest) {
    formats::M3Light lamp = at_rest;
    lamp_value(inst, lamp.intensity_interp, lamp.intensity_flags, lamp.intensity_id, 1, &lamp.intensity);
    static const bool kOld = std::getenv("OMC_LAMP_TRACKS_OLD") != nullptr;
    if (kOld) return lamp;
    lamp_value(inst, lamp.color_interp, lamp.color_flags, lamp.color_id, 3, lamp.color);
    lamp_value(inst, lamp.far_interp, lamp.far_flags, lamp.far_id, 1, &lamp.attenuation_far);
    lamp_value(inst, lamp.near_interp, lamp.near_flags, lamp.near_id, 1, &lamp.attenuation_near);
    lamp_value(inst, lamp.hotspot_interp, lamp.hotspot_flags, lamp.hotspot_id, 1, &lamp.hotspot);
    lamp_value(inst, lamp.falloff_interp, lamp.falloff_flags, lamp.falloff_id, 1, &lamp.falloff);
    lamp_value(inst, lamp.spec_color_interp, lamp.spec_color_flags, lamp.spec_color_id, 3, lamp.spec_color);
    lamp_value(inst, lamp.spec_intensity_interp, lamp.spec_intensity_flags, lamp.spec_intensity_id, 1, &lamp.spec_intensity);
    return lamp;
}

static float packed_shine(float r, float g, float b) {
    const auto q = [](float v) { return std::floor(std::min(std::max(v, 0.0f), 1.0f) * 255.0f + 0.5f); };
    return 1.0f + q(r) + q(g) * 256.0f + q(b) * 65536.0f;
}

static bool effect_poses_old() {
    static const bool old = std::getenv("OMC_EFFECT_POSES_OLD") != nullptr;
    return old;
}

bool SceneRenderer::boxed_without_pose(const SceneInstance& inst) {
    static const bool kOld = std::getenv("OMC_BOX_POSE_OLD") != nullptr;
    const formats::Model& m = *inst.model;
    const float reach = ensure_mesh(m, inst.mesh_version).reach;
    if (kOld || frame_pose_old() || inst.seq < 0 || m.bones.empty() || m.has_splat_payload() ||
        (effect_poses_old() && (!m.lights.empty() || !m.particles.empty() || !m.ribbons.empty())))
        return false;
    return reach >= 0.0f;
}

std::array<Vec3, 2> SceneRenderer::still_box(const SceneInstance& inst) {
    const SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
    const Vec3 lmn = mesh.lmin, lmx = mesh.lmax;
    Vec3 imn{1e30f, 1e30f, 1e30f}, imx{-1e30f, -1e30f, -1e30f};
    for (int cx = 0; cx < 2; ++cx)
        for (int cy = 0; cy < 2; ++cy)
            for (int cz = 0; cz < 2; ++cz) {
                const Vec3 corner{cx ? lmx.x : lmn.x, cy ? lmx.y : lmn.y, cz ? lmx.z : lmn.z};
                const Vec3 w = mul_point(inst.world, corner);
                for (int a = 0; a < 3; ++a) {
                    axis(imn, a) = std::min(axis(imn, a), axis(w, a));
                    axis(imx, a) = std::max(axis(imx, a), axis(w, a));
                }
            }
    return {imn, imx};
}

static float mesh_diagonal(const Vec3& mn, const Vec3& mx) {
    const float dx = mx.x - mn.x, dy = mx.y - mn.y, dz = mx.z - mn.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

std::array<Vec3, 2> SceneRenderer::rough_box(const SceneInstance& inst) {
    const SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
    std::array<Vec3, 2> box = still_box(inst);
    const float* w = inst.world.m.data();
    const float scale = widest_axis(inst.world);
    float lean = 0.0f;
    for (const auto& [a, b] : {std::pair<int, int>{0, 4}, {0, 8}, {4, 8}}) lean = std::max(lean, std::fabs(w[a] * w[b] + w[a + 1] * w[b + 1] + w[a + 2] * w[b + 2]));
    const float stretch = lean <= 1e-4f * scale * scale ? 1.001f : 1.7321f;
    const float room = (mesh.reach * stretch + mesh_diagonal(mesh.lmin, mesh.lmax)) * scale * 1.001f + 1e-2f;
    const Vec3 o = mul_point(inst.world, Vec3{0, 0, 0});
    for (int a = 0; a < 3; ++a) {
        axis(box[0], a) = std::min(axis(box[0], a), axis(o, a) - room);
        axis(box[1], a) = std::max(axis(box[1], a), axis(o, a) + room);
    }
    return box;
}

std::array<Vec3, 2> SceneRenderer::posed_box(const SceneInstance& inst) {
    const formats::Model& m = *inst.model;
    std::array<Vec3, 2> box = still_box(inst);
    if (inst.seq < 0 || m.bones.empty()) return box;
    const SceneMesh& mesh = ensure_mesh(m, inst.mesh_version);
    std::vector<Mat4> own;
    if (frame_pose_old()) own = pose_world(m, uint32_t(inst.seq), inst.time_ms, -1, 0.0f, glayers(inst));
    const std::vector<Mat4>& bw = frame_pose_old() ? own : scratch_.poses.get(m, uint32_t(inst.seq), drawn_time(inst), -1, 0.0f, glayers(inst), nullptr);
    const float r = mesh_diagonal(mesh.lmin, mesh.lmax) * widest_axis(inst.world);
    Vec3 &imn = box[0], &imx = box[1];
    for (const Mat4& b : bw) {
        const Vec3 o = mul_point(inst.world, Vec3{b.m[12], b.m[13], b.m[14]});
        imn = {std::min(imn.x, o.x - r), std::min(imn.y, o.y - r), std::min(imn.z, o.z - r)};
        imx = {std::max(imx.x, o.x + r), std::max(imx.y, o.y + r), std::max(imx.z, o.z + r)};
    }
    return box;
}

float SceneRenderer::drawn_time(const SceneInstance& inst) {
    const formats::Model& m = *inst.model;
    if (scratch_.half_share <= 0.0f || inst.seq < 0 || !(inst.time_ms > 0.0f) || !inst.global_layers.empty() || !m.lights.empty() || !m.particles.empty() ||
        !m.ribbons.empty() || m.has_splat_payload() || moves_past_box(inst))
        return inst.time_ms;
    const SceneMesh& mesh = ensure_mesh(m, inst.mesh_version);
    const Vec3 to = sub(Vec3{inst.world.m[12], inst.world.m[13], inst.world.m[14]}, scratch_.half_eye);
    const float size = mesh_diagonal(mesh.lmin, mesh.lmax) * widest_axis(inst.world);
    if (size * size >= dot(to, to) * scratch_.half_share * scratch_.half_share) return inst.time_ms;
    constexpr float kStep = 1000.0f / 30.0f;
    return std::floor(inst.time_ms / kStep) * kStep;
}

void SceneRenderer::settle_boxes(const std::vector<const SceneInstance*>& live, const std::vector<std::size_t>& which) {
    for (const std::size_t i : which) scratch_.poses.want(*live[i]->model, uint32_t(live[i]->seq), drawn_time(*live[i]), -1, 0.0f, glayers(*live[i]), nullptr);
    if (!which.empty()) scratch_.poses.solve();
    for (const std::size_t i : which) {
        scratch_.inst_aabb[i] = posed_box(*live[i]);
        scratch_.rough_box[i] = 0;
    }
}

void SceneRenderer::find_lamps(const std::vector<const SceneInstance*>& lit) {
    scratch_.lamps_now.clear();
    for (const SceneInstance* inst : lit) {
        if (!inst->model) continue;
        bool shines = false;
        for (const formats::M3Light& at_rest : inst->model->lights) {
            if (at_rest.type != formats::kLightPoint && at_rest.type != formats::kLightSpot) continue;
            scratch_.lamps_now.push_back(lamp_now(*inst, at_rest));
            const formats::M3Light& now = scratch_.lamps_now.back();
            shines = shines || !(now.intensity <= 0.0f || now.attenuation_far <= 0.0f);
        }
        if (shines && !frame_pose_old() && !effect_poses_old())
            want_shown(scratch_.poses, *inst, inst->seq >= 0 ? std::uint32_t(inst->seq) : UINT32_MAX, inst->seq >= 0 ? inst->time_ms : 0.0f);
    }
    if (!frame_pose_old()) scratch_.poses.solve();
}

void SceneRenderer::prepare(const std::vector<const SceneInstance*>& live, const std::vector<const SceneInstance*>* light_only) {
    uploads_.retire(false);
    scratch_.poses.begin();
    if (meshes_.drop_dead(uploads_, frames_, slots_, textures_)) drop_unused(live);
    if (tun_.live_quality) follow_texture_level();
    ++textures_.round;
    if (tun_.live_quality) meshes_.limit_pictures(uploads_, frames_, slots_, textures_, std::size_t(picture_limit_mb(gpu_.pd)) << 20);
    textures_.show_moving(gpu_, uploads_, scene_surface_pictures());
    if (tun_.live_quality) {
        report_gpu_memory(gpu_.pd, pipes_.shared.use_count());
        report_gpu_table(gpu_.pd, uploads_.bytes());
    }
    for (const SceneInstance* p : live)
        if (p->fx.kind == FxKind::Creep && p->coverage && p->coverage->w && p->coverage->h &&
            p->coverage->alpha.size() == size_t(p->coverage->w) * p->coverage->h) {
            if (p->coverage->w != fog_.creep_w || p->coverage->h != fog_.creep_h || p->coverage->alpha != fog_.creep_last) {
                fog_.creep_last = p->coverage->alpha;
                fog_.upload_creep(gpu_, uploads_, frames_, slots_, p->coverage->w, p->coverage->h, fog_.creep_last);
            }
            break;
        }
    scratch_.lights.clear();
    const bool env_light_trace = OMC_ENV_ONCE("OMC_LIGHT_TRACE") != nullptr;
    const bool env_light_no_scale = OMC_ENV_ONCE("OMC_LIGHT_NO_SCALE") != nullptr;
    std::vector<const SceneInstance*>& lit = scratch_.lit;
    lit.assign(live.begin(), live.end());
    if (light_only) lit.insert(lit.end(), light_only->begin(), light_only->end());
    std::vector<Mat4>& bw = scratch_.lamp_bones;
    scratch_.rough_box.assign(live.size(), 0);
    for (std::size_t i = 0; i < live.size(); ++i) scratch_.rough_box[i] = boxed_without_pose(*live[i]);
    if (!frame_pose_old()) {
        for (std::size_t i = 0; i < live.size(); ++i)
            if (const SceneInstance* p = live[i]; !scratch_.rough_box[i] && p->seq >= 0 && !p->model->bones.empty()) scratch_.poses.want(*p->model, uint32_t(p->seq), drawn_time(*p), -1, 0.0f, glayers(*p), nullptr);
        scratch_.poses.solve();
    }
    find_lamps(lit);
    std::size_t next_lamp = 0;
    for (const SceneInstance* instp : lit) {
        const SceneInstance& inst = *instp;
        if (!inst.model || inst.model->lights.empty() || inst.clip_tail) continue;
        const formats::Model& m = *inst.model;
        const uint32_t seq = inst.seq >= 0 ? uint32_t(inst.seq) : UINT32_MAX;
        bw.clear();
        bool posed = false;
        for (const formats::M3Light& at_rest : m.lights) {
            if (at_rest.type != formats::kLightPoint && at_rest.type != formats::kLightSpot) continue;
            const formats::M3Light& L = scratch_.lamps_now[next_lamp++];
            float intensity = L.intensity;
            if (env_light_trace && L.intensity_flags && inst.seq >= 0) {
                formats::M3AnimRef ref;
                ref.interp = L.intensity_interp;
                ref.anim_flags = L.intensity_flags;
                ref.anim_id = L.intensity_id;
                float lo = 1e30f, hi = -1e30f, sum = 0.0f;
                for (int k = 0; k < 64; ++k) {
                    const float v = animated_scalar(m, seq, ref, float(k) * 125.0f, L.intensity);
                    lo = std::min(lo, v); hi = std::max(hi, v); sum += v;
                }
                std::fprintf(stderr, "light track init %.2f now %.2f (t %.0f) over 8 s min %.2f max %.2f mean %.2f col=%.2f,%.2f,%.2f\n", double(L.intensity), double(intensity),
                             double(inst.time_ms), double(lo), double(hi), double(sum / 64.0f), double(L.color[0]), double(L.color[1]), double(L.color[2]));
            }
            if (intensity <= 0.0f || L.attenuation_far <= 0.0f) continue;
            if (!posed) {
                if (frame_pose_old()) bw = instance_bones_world(inst, pose_world(m, seq, inst.seq >= 0 ? inst.time_ms : 0.0f, -1, 0.0f, glayers(inst)));
                else shown_bones(scratch_.poses, inst, seq, inst.seq >= 0 ? inst.time_ms : 0.0f, bw);
                posed = true;
            }
            const Mat4 mb = (L.bone >= 0 && size_t(L.bone) < bw.size()) ? bw[size_t(L.bone)] : inst.world;
            FrameLight f;
            f.pos = {mb.m[12], mb.m[13], mb.m[14]};
            static const float kLightGain = std::getenv("OMC_LIGHT_GAIN") ? float(std::atof(std::getenv("OMC_LIGHT_GAIN"))) : 1.0f;
            intensity *= kLightGain;
            f.col = {L.color[0] * intensity, L.color[1] * intensity, L.color[2] * intensity};
            float lscale = 1.0f;
            if (!env_light_no_scale) {
                const float sx = std::sqrt(mb.m[0] * mb.m[0] + mb.m[1] * mb.m[1] + mb.m[2] * mb.m[2]);
                const float sy = std::sqrt(mb.m[4] * mb.m[4] + mb.m[5] * mb.m[5] + mb.m[6] * mb.m[6]);
                const float sz = std::sqrt(mb.m[8] * mb.m[8] + mb.m[9] * mb.m[9] + mb.m[10] * mb.m[10]);
                const float sm = (sx + sy + sz) / 3.0f;
                if (sm > 1e-4f) lscale = sm;
            }
            f.att_near = L.attenuation_near * lscale;
            f.casts = (L.flags & 1u) != 0;
            static const bool kShadeOld = std::getenv("OMC_LAMP_SHADE_OLD") != nullptr;
            f.shaded = !kShadeOld && (L.flags & formats::kLightAffectedByAO) != 0;
            static const bool kKindsOld = std::getenv("OMC_LAMP_KINDS_OLD") != nullptr;
            if (const std::uint32_t kinds = L.flags & (formats::kLightOpaqueObjects | formats::kLightTransparentObjects); kinds && !kKindsOld) {
                f.on_solid = (kinds & formats::kLightOpaqueObjects) != 0;
                f.on_clear = (kinds & formats::kLightTransparentObjects) != 0;
            }
            static const bool kDullLamps = std::getenv("OMC_LAMP_SHINE_OLD") != nullptr;
            if (!kDullLamps && (L.flags & formats::kLightSpecular) != 0 && L.spec_intensity > 0.0f) {
                f.spec_scale = L.spec_intensity * tun_.hdr_spec_mult;
                f.spec_packed = packed_shine(L.spec_color[0], L.spec_color[1], L.spec_color[2]);
            }
            f.att_far = L.attenuation_far * lscale;
            if (L.type == formats::kLightSpot && L.falloff > 1e-3f) {
                Vec3 z{-mb.m[8], -mb.m[9], -mb.m[10]};
                const float zl = std::sqrt(z.x * z.x + z.y * z.y + z.z * z.z);
                if (zl > 1e-6f) {
                    f.spot_dir = {z.x / zl, z.y / zl, z.z / zl};
                    static const float kCone = std::getenv("OMC_SPOT_CONE_FACTOR") ? float(std::atof(std::getenv("OMC_SPOT_CONE_FACTOR"))) : 0.5f;
                    f.cos_outer = std::cos(std::min(kCone * L.falloff, 1.5607f));
                    const float ci = std::cos(std::min(kCone * std::min(L.hotspot, L.falloff), 1.5607f));
                    f.cone_scale = 1.0f / std::max(ci - f.cos_outer, 1e-3f);
                }
            }
            if (env_light_trace) std::fprintf(stderr, "light type=%u hot=%.3f fall=%.3f X=(%.2f,%.2f,%.2f) Y=(%.2f,%.2f,%.2f) Z=(%.2f,%.2f,%.2f) flags=%08x col=%.2f,%.2f,%.2f int=%.2f near=%.2f far=%.2f z=%.2f at %.2f %.2f init %.2f animflags %u seq %d t %.0f shine %.2f %.2f %.2f x %.2f\n", L.type, double(L.hotspot), double(L.falloff), mb.m[0], mb.m[1], mb.m[2], mb.m[4], mb.m[5], mb.m[6], mb.m[8], mb.m[9], mb.m[10], L.flags, L.color[0], L.color[1], L.color[2], intensity, L.attenuation_near, L.attenuation_far, f.pos.z, double(f.pos.x), double(f.pos.y), double(L.intensity), unsigned(L.intensity_flags), inst.seq, double(inst.time_ms), double(L.spec_color[0]), double(L.spec_color[1]), double(L.spec_color[2]), double(L.spec_intensity));
                        scratch_.lights.push_back(f);
        }
    }
    for (const ExtraLight& x : scene_extra_lights()) {
        FrameLight f;
        f.pos = x.pos;
        f.col = x.col;
        f.att_near = x.att_near;
        f.att_far = x.att_far;
        f.spot_dir = x.spot_dir;
        f.cos_outer = x.cos_outer;
        f.cone_scale = x.cone_scale;
        if (x.spec_scale > 0.0f) {
            f.spec_scale = x.spec_scale;
            f.spec_packed = packed_shine(x.spec.x, x.spec.y, x.spec.z);
        }
        scratch_.lights.push_back(f);
    }
    Vec3 wmn{1e30f, 1e30f, 1e30f}, wmx{-1e30f, -1e30f, -1e30f};
    Vec3 gmn{1e30f, 1e30f, 1e30f}, gmx{-1e30f, -1e30f, -1e30f};
    scratch_.inst_aabb.assign(live.size(), {Vec3{0, 0, 0}, Vec3{0, 0, 0}});
    const auto take = [&](const std::array<Vec3, 2>& box) {
        for (int a = 0; a < 3; ++a) {
            axis(wmn, a) = std::min(axis(wmn, a), axis(box[0], a));
            axis(wmx, a) = std::max(axis(wmx, a), axis(box[1], a));
        }
    };
    for (size_t li = 0; li < live.size(); ++li) {
        const SceneInstance* inst = live[li];
        const formats::Model& m = *inst->model;
        if (scratch_.rough_box[li]) {
            scratch_.inst_aabb[li] = rough_box(*inst);
            continue;
        }
        const auto [imn, imx] = posed_box(*inst);
        const Vec3 lmn = ensure_mesh(m, inst->mesh_version).lmin, lmx = ensure_mesh(m, inst->mesh_version).lmax;
        scratch_.inst_aabb[li] = {imn, imx};
        if (env_light_trace && (imx.x - imn.x > 300.0f || imx.z - imn.z > 300.0f))
            std::fprintf(stderr, "huge instance: %s verts=%u seq=%d local (%.1f,%.1f,%.1f)-(%.1f,%.1f,%.1f) world (%.1f,%.1f,%.1f)-(%.1f,%.1f,%.1f)\n",
                         m.name.c_str(), m.vertex_count, inst->seq, lmn.x, lmn.y, lmn.z, lmx.x, lmx.y, lmx.z, imn.x, imn.y, imn.z, imx.x, imx.y, imx.z);
        if (inst->backdrop) continue;
        take(scratch_.inst_aabb[li]);
        if (m.has_splat_payload())
            for (int a = 0; a < 3; ++a) {
                axis(gmn, a) = std::min(axis(gmn, a), axis(imn, a));
                axis(gmx, a) = std::max(axis(gmx, a), axis(imx, a));
            }
    }
    const bool ground = gmn.x <= gmx.x;
    const float below[3] = {gmn.x - 10.0f, gmn.y - 10.0f, gmn.z - 5.0f}, above[3] = {gmx.x + 10.0f, gmx.y + 10.0f, gmx.z + 40.0f};
    std::vector<std::size_t>& widest = scratch_.box_list;
    for (int turn = 0; turn < 7; ++turn) {
        const bool all = turn == 6 || effect_poses_old();
        std::array<float, 6> past{};
        std::array<std::size_t, 6> farthest;
        farthest.fill(live.size());
        widest.clear();
        for (std::size_t i = 0; i < live.size(); ++i) {
            if (!scratch_.rough_box[i] || live[i]->backdrop) continue;
            const std::array<Vec3, 2>& box = scratch_.inst_aabb[i];
            bool inside = true;
            for (int a = 0; a < 3; ++a) {
                const float lo = axis(wmn, a), hi = axis(wmx, a);
                const bool in_low = axis(box[0], a) >= lo || (ground && lo <= below[a]), in_high = axis(box[1], a) <= hi || (ground && hi >= above[a]);
                inside = inside && in_low && in_high;
                const std::size_t low = std::size_t(a) * 2;
                if (!in_low && !(lo - axis(box[0], a) <= past[low])) past[low] = lo - axis(box[0], a), farthest[low] = i;
                if (!in_high && !(axis(box[1], a) - hi <= past[low + 1])) past[low + 1] = axis(box[1], a) - hi, farthest[low + 1] = i;
            }
            if (!inside) widest.push_back(i);
        }
        if (widest.empty()) break;
        if (!all && widest.size() > farthest.size()) {
            widest.clear();
            for (const std::size_t i : farthest)
                if (i < live.size() && std::find(widest.begin(), widest.end(), i) == widest.end()) widest.push_back(i);
        }
        settle_boxes(live, widest);
        for (const std::size_t i : widest) take(scratch_.inst_aabb[i]);
    }
    if (ground) {
        wmn = {std::max(wmn.x, gmn.x - 10.0f), std::max(wmn.y, gmn.y - 10.0f), std::max(wmn.z, gmn.z - 5.0f)};
        wmx = {std::min(wmx.x, gmx.x + 10.0f), std::min(wmx.y, gmx.y + 10.0f), std::min(wmx.z, gmx.z + 40.0f)};
    }
    if (wmn.x > wmx.x) { wmn = {0, 0, 0}; wmx = {0, 0, 0}; }
    scratch_.aabb_min = wmn;
    scratch_.aabb_max = wmx;
}

bool SceneRenderer::moves_past_box(const SceneInstance& inst) const {
    if (inst.seq < 0 || inst.model->bones.empty()) return false;
    const BoneAsk ask = bone_ask(inst);
    return ask.blending || ask.look || inst.beam_bone >= 0 || inst.reach_tip_bone >= 0 || (inst.turret_bone >= 0 && inst.turret_yaw != 0.0f);
}

std::array<Vec3, 2> SceneRenderer::farthest_box(const SceneInstance& inst) {
    const float reach = ensure_mesh(*inst.model, inst.mesh_version).reach;
    if (!(reach >= 0.0f)) return {Vec3{1e30f, 1e30f, 1e30f}, Vec3{-1e30f, -1e30f, -1e30f}};
    std::array<Vec3, 2> box = rough_box(inst);
    const Vec3 wide = sub(box[1], box[0]);
    const auto take = [&](const std::array<float, 3>& at) {
        for (std::size_t a = 0; a < 3; ++a) {
            axis(box[0], a) = std::min(axis(box[0], a), at[a] - axis(wide, a));
            axis(box[1], a) = std::max(axis(box[1], a), at[a] + axis(wide, a));
        }
    };
    if (inst.beam_bone >= 0) take(inst.beam_target);
    if (inst.reach_tip_bone >= 0) take(inst.reach_target);
    return box;
}

void SceneRenderer::want_moved(const std::vector<const SceneInstance*>& live, const std::vector<std::size_t>& which) {
    for (const std::size_t i : which) {
        const SceneInstance& inst = *live[i];
        const BoneAsk ask = bone_ask(inst);
        scratch_.poses.want(*inst.model, std::uint32_t(inst.seq), inst.time_ms, inst.turret_bone, inst.turret_yaw, ask.global, ask.look);
        if (ask.blending) scratch_.poses.want(*inst.model, std::uint32_t(inst.blend_seq), inst.blend_time_ms, inst.turret_bone, inst.turret_yaw, ask.prev_layers, ask.look);
        if (ask.second) scratch_.poses.want(*inst.model, std::uint32_t(inst.blend2_seq), inst.blend2_time_ms, inst.turret_bone, inst.turret_yaw, ask.prev2_layers, ask.look);
    }
    if (!which.empty()) scratch_.poses.solve();
}

std::array<Vec3, 2> SceneRenderer::moved_box(const SceneInstance& inst) {
    std::array<Vec3, 2> box = still_box(inst);
    const formats::Model& m = *inst.model;
    const SceneMesh& mesh = ensure_mesh(m, inst.mesh_version);
    const BoneAsk ask = bone_ask(inst);
    const float r = mesh_diagonal(mesh.lmin, mesh.lmax) * widest_axis(inst.world);
    const auto take = [&](const Vec3& at) {
        for (int a = 0; a < 3; ++a) {
            axis(box[0], a) = std::min(axis(box[0], a), axis(at, a) - r);
            axis(box[1], a) = std::max(axis(box[1], a), axis(at, a) + r);
        }
    };
    const auto take_pose = [&](const std::vector<Mat4>& pose) {
        for (const Mat4& b : pose) take(mul_point(inst.world, Vec3{b.m[12], b.m[13], b.m[14]}));
    };
    take_pose(scratch_.poses.get(m, std::uint32_t(inst.seq), inst.time_ms, inst.turret_bone, inst.turret_yaw, ask.global, ask.look));
    if (ask.blending) take_pose(scratch_.poses.get(m, std::uint32_t(inst.blend_seq), inst.blend_time_ms, inst.turret_bone, inst.turret_yaw, ask.prev_layers, ask.look));
    if (ask.second) take_pose(scratch_.poses.get(m, std::uint32_t(inst.blend2_seq), inst.blend2_time_ms, inst.turret_bone, inst.turret_yaw, ask.prev2_layers, ask.look));
    const Vec3 wide = sub(box[1], box[0]);
    const auto take_end = [&](const std::array<float, 3>& at) {
        for (std::size_t a = 0; a < 3; ++a) {
            axis(box[0], a) = std::min(axis(box[0], a), at[a] - axis(wide, a));
            axis(box[1], a) = std::max(axis(box[1], a), at[a] + axis(wide, a));
        }
    };
    if (inst.beam_bone >= 0) take_end(inst.beam_target);
    if (inst.reach_tip_bone >= 0) take_end(inst.reach_target);
    return box;
}

}
