#include "scene_internal.hpp"
#include "draw_boxes.hpp"

#include <algorithm>
#include <cmath>

#include "omc/core/par_rows.hpp"
#include "omc/render/anim.hpp"
#include "omc/render/face_pose.hpp"
#include "omc/render/frame_poses.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/mat4_fast.hpp"

namespace omc::render {

namespace {

std::vector<Mat4> reach_bone_deltas(const SceneInstance& inst, const std::vector<Mat4>& bwm) {
    const formats::Model& m = *inst.model;
    const size_t n = m.bones.size();
    if (inst.reach_tip_bone < 0 || inst.reach_root_bone < 0 || bwm.size() != n || size_t(inst.reach_tip_bone) >= n ||
        size_t(inst.reach_root_bone) >= n)
        return {};
    std::vector<int> chain;
    for (int p = inst.reach_tip_bone, guard = 0; p >= 0 && guard <= int(n); ++guard) {
        chain.push_back(p);
        if (p == inst.reach_root_bone) break;
        p = m.bones[size_t(p)].parent;
    }
    if (chain.empty() || chain.back() != inst.reach_root_bone) return {};
    auto at = [&](int b) { const Mat4& w = bwm[size_t(b)]; return Vec3{w.m[12], w.m[13], w.m[14]}; };
    const Vec3 dw{inst.reach_target[0] - inst.world.m[12], inst.reach_target[1] - inst.world.m[13], inst.reach_target[2] - inst.world.m[14]};
    float tm[3];
    for (int c = 0; c < 3; ++c) {
        const float* col = &inst.world.m[size_t(c) * 4];
        const float l2 = col[0] * col[0] + col[1] * col[1] + col[2] * col[2];
        tm[c] = l2 > 1e-12f ? (col[0] * dw.x + col[1] * dw.y + col[2] * dw.z) / l2 : 0.0f;
    }
    const Vec3 p0 = at(inst.reach_root_bone), p1 = at(inst.reach_tip_bone), tgt{tm[0], tm[1], tm[2]};
    const Vec3 dp = sub(p1, p0), dl = sub(tgt, p0);
    const float lp2 = dot(dp, dp), ll = std::sqrt(dot(dl, dl));
    if (!(lp2 > 1e-8f && ll > 1e-4f)) return {};
    const Vec3 a = normalize(dp);
    const auto turn = [&](const Vec3& to) {
        const Vec3 ax = cross(a, to);
        const float s = std::sqrt(dot(ax, ax)), c = dot(a, to);
        Mat4 R = Mat4::identity();
        if (s > 1e-6f) {
            const Vec3 k{ax.x / s, ax.y / s, ax.z / s};
            const float t = 1.0f - c;
            const float r[9] = {t * k.x * k.x + c, t * k.x * k.y - s * k.z, t * k.x * k.z + s * k.y,
                                t * k.x * k.y + s * k.z, t * k.y * k.y + c, t * k.y * k.z - s * k.x,
                                t * k.x * k.z - s * k.y, t * k.y * k.z + s * k.x, t * k.z * k.z + c};
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 3; ++col) R.m[size_t(col) * 4 + size_t(row)] = r[row * 3 + col];
        } else if (c < 0.0f) {
            R = scaling(-1.0f, -1.0f, 1.0f);
        }
        return R;
    };
    const Mat4 R = turn(normalize(dl));
    static const float kArch = std::getenv("OMC_TENTACLE_ARCH") ? float(std::atof(std::getenv("OMC_TENTACLE_ARCH"))) : 0.0f;
    std::vector<Mat4> delta(n, Mat4::identity());
    std::vector<char> moved(n, 0);
    for (int b : chain) {
        if (b == inst.reach_root_bone) continue;
        const Vec3 pk = at(b);
        const float tk = std::clamp(dot(sub(pk, p0), dp) / lp2, 0.0f, 1.0f);
        Vec3 np{p0.x + dl.x * tk, p0.y + dl.y * tk, p0.z + dl.z * tk};
        Mat4 Rk = R;
        if (kArch != 0.0f) {
            const float h = kArch * ll;
            np.z += 4.0f * h * tk * (1.0f - tk);
            Rk = turn(normalize(Vec3{dl.x, dl.y, dl.z + 4.0f * h * (1.0f - 2.0f * tk)}));
        }
        delta[size_t(b)] = translation(np.x, np.y, np.z) * Rk * translation(-pk.x, -pk.y, -pk.z);
        moved[size_t(b)] = 1;
    }
    static const bool kRibbonRootStays = std::getenv("OMC_REACH_RIBBON_ROOT_STAYS") != nullptr;
    if (!kRibbonRootStays && chain.size() >= 2) {
        for (const formats::M3Ribbon& rb : m.ribbons)
            if (rb.bone < n && m.bones[rb.bone].parent == inst.reach_root_bone && !moved[rb.bone]) {
                const Vec3 pr = at(int(rb.bone));
                delta[rb.bone] = translation(p0.x, p0.y, pr.z) * R * translation(-pr.x, -pr.y, -pr.z);
                moved[rb.bone] = 1;
            }
    }
    if (inst.reach_weapon_bone >= 0 && size_t(inst.reach_weapon_bone) < n) {
        const Vec3 pw = at(inst.reach_weapon_bone);
        delta[size_t(inst.reach_weapon_bone)] = translation(tgt.x - pw.x, tgt.y - pw.y, tgt.z - pw.z);
        moved[size_t(inst.reach_weapon_bone)] = 1;
    }
    std::vector<Mat4> out(n, Mat4::identity());
    for (size_t b = 0; b < n; ++b)
        for (int p = int(b), guard = 0; p >= 0 && guard <= int(n); ++guard, p = m.bones[size_t(p)].parent)
            if (moved[size_t(p)]) { out[b] = delta[size_t(p)]; break; }
    return out;
}

}

std::vector<Mat4> instance_bones_world(const SceneInstance& inst, const std::vector<Mat4>& bw) {
    std::vector<Mat4> out(bw.size());
    static const bool kReachRibbons = std::getenv("OMC_NO_REACH_RIBBONS") == nullptr;
    const std::vector<Mat4> rd = kReachRibbons && inst.reach_tip_bone >= 0 ? reach_bone_deltas(inst, bw) : std::vector<Mat4>{};
    for (size_t i = 0; i < bw.size(); ++i) out[i] = i < rd.size() ? inst.world * rd[i] * bw[i] : inst.world * bw[i];
    const formats::Model& m = *inst.model;
    if (inst.beam_bone >= 0 && size_t(inst.beam_bone) < out.size() && m.bones.size() == out.size()) {
        const Mat4& a = out[size_t(inst.beam_bone)];
        const float d[3] = {inst.beam_target[0] - a.m[12], inst.beam_target[1] - a.m[13], inst.beam_target[2] - a.m[14]};
        for (size_t i = 0; i < out.size(); ++i) {
            int p = int(i);
            for (size_t guard = 0; p >= 0 && guard <= out.size(); ++guard) {
                if (p == inst.beam_bone) {
                    out[i].m[12] += d[0]; out[i].m[13] += d[1]; out[i].m[14] += d[2];
                    break;
                }
                p = size_t(p) < m.bones.size() ? m.bones[size_t(p)].parent : -1;
            }
        }
    }
    return out;
}

void instance_bones_world_into(const SceneInstance& inst, const std::vector<Mat4>& bw, std::vector<Mat4>& out) {
    if (inst.reach_tip_bone >= 0 || inst.beam_bone >= 0) {
        out = instance_bones_world(inst, bw);
        return;
    }
    out.resize(bw.size());
    for (size_t i = 0; i < bw.size(); ++i) out[i] = mul4(inst.world, bw[i]);
}

BoneAsk bone_ask(const SceneInstance& inst) {
    static const bool kBlendFromOld = std::getenv("OMC_ANIM_BLEND_FROM_OLD") != nullptr;
    static const bool kBillboards = std::getenv("OMC_NO_BILLBOARDS") == nullptr;
    static const bool kGlBones = std::getenv("OMC_NO_GLOBAL_LAYER_BONES") == nullptr;
    static const bool kPoseCacheOld = std::getenv("OMC_ANIM_POSE_CACHE_OLD") != nullptr;
    BoneAsk a;
    a.blending = inst.blend_weight > 0.0f && inst.blend_seq >= 0 && (inst.blend_seq != inst.seq || !kBlendFromOld);
    a.second = a.blending && !kBlendFromOld && inst.blend2_weight > 0.0f && inst.blend2_seq >= 0;
    a.billboarded = kBillboards && !inst.model->billboards.empty();
    a.global = kGlBones && !inst.global_layers.empty() ? &inst.global_layers : nullptr;
    a.prev_layers = kBlendFromOld || !kGlBones || inst.blend_layers.empty() ? nullptr : &inst.blend_layers;
    a.prev2_layers = !kGlBones || inst.blend2_layers.empty() ? nullptr : &inst.blend2_layers;
    a.look = inst.look.empty() ? nullptr : &inst.look;
    a.shareable = inst.beam_bone < 0 && inst.reach_tip_bone < 0 && !a.billboarded && !a.look && (kPoseCacheOld ? (!a.blending && !a.global) : true);
    return a;
}

void skin_instance(const SceneInstance& inst, const Camera& cam, const BoneAsk& ask, const BoneWorlds& clip, std::vector<Mat4>& bone_mats, const FaceWorn* face) {
    BoneWorlds w = clip;
    if (face && *face) {
        thread_local std::vector<Mat4> worn[3];
        const auto wear = [&](const std::vector<Mat4>*& world, std::vector<Mat4>& to) {
            if (!world) return;
            to = *world;
            face_apply(*inst.model, *face->bones, *face->over, to);
            world = &to;
        };
        wear(w.main, worn[0]);
        wear(w.prev, worn[1]);
        wear(w.prev2, worn[2]);
    }
    skin_into(*inst.model, *w.main, bone_mats);
    if (bone_mats.empty()) bone_mats.push_back(Mat4::identity());
    if (inst.beam_bone >= 0 && size_t(inst.beam_bone) < bone_mats.size() &&
        inst.model->bones.size() == bone_mats.size()) {
        const std::vector<Mat4>& bwm = *w.plain;
        if (size_t(inst.beam_bone) < bwm.size()) {
            const Mat4& b0 = bwm[size_t(inst.beam_bone)];
            const Vec3 a = mul_point(inst.world, Vec3{b0.m[12], b0.m[13], b0.m[14]});
            const Vec3 dw{inst.beam_target[0] - a.x, inst.beam_target[1] - a.y, inst.beam_target[2] - a.z};
            float dm[3];
            for (int c = 0; c < 3; ++c) {
                const float* col = &inst.world.m[size_t(c) * 4];
                const float l2 = col[0] * col[0] + col[1] * col[1] + col[2] * col[2];
                dm[c] = l2 > 1e-12f ? (col[0] * dw.x + col[1] * dw.y + col[2] * dw.z) / l2 : 0.0f;
            }
            const Mat4 shift = translation(dm[0], dm[1], dm[2]);
            for (size_t b = 0; b < bone_mats.size(); ++b) {
                int p = int(b);
                for (size_t guard = 0; p >= 0 && guard <= bone_mats.size(); ++guard) {
                    if (p == inst.beam_bone) { bone_mats[b] = shift * bone_mats[b]; break; }
                    p = inst.model->bones[size_t(p)].parent;
                }
            }
        }
    }
    if (inst.reach_tip_bone >= 0) {
        const std::vector<Mat4> rd = reach_bone_deltas(inst, *w.reach);
        for (size_t b = 0; b < bone_mats.size() && b < rd.size(); ++b) bone_mats[b] = rd[b] * bone_mats[b];
    }
    if (ask.billboarded && inst.model->bones.size() == bone_mats.size()) {
        const std::vector<Mat4>& bwm = *w.main;
        static const bool kLookOld = std::getenv("OMC_BILLBOARD_LOOK_OLD") != nullptr;
        const Vec3 view = normalize(sub(cam.center, cam.eye));
        const Vec3 cam_up = cross(normalize(cross(view, cam.up)), view);
        for (const formats::Model::Billboard& bb : inst.model->billboards) {
            if ((bb.type & 0xffu) != 6u || size_t(bb.bone) >= bwm.size()) continue;
            const Mat4& wb = bwm[size_t(bb.bone)];
            const Mat4 ww = inst.world * wb;
            const Vec3 ray = sub({ww.m[12], ww.m[13], ww.m[14]}, cam.eye);
            const bool at_eye = !kLookOld && (bb.type >> 8) != 0 && dot(ray, ray) > 1e-6f;
            const Vec3 fwd = at_eye ? normalize(ray) : view;
            const Vec3 right = normalize(cross(fwd, cam_up));
            const Vec3 upv = cross(right, fwd);
            float s[3];
            for (int c = 0; c < 3; ++c) {
                const float* col = &ww.m[size_t(c) * 4];
                s[c] = std::sqrt(col[0] * col[0] + col[1] * col[1] + col[2] * col[2]);
            }
            Mat4 target = Mat4::identity();
            const Vec3 axes[3] = {right, fwd, upv};
            for (int c = 0; c < 3; ++c) {
                target.m[size_t(c) * 4 + 0] = axes[c].x * s[c];
                target.m[size_t(c) * 4 + 1] = axes[c].y * s[c];
                target.m[size_t(c) * 4 + 2] = axes[c].z * s[c];
            }
            Mat4 lin = inst.world;
            lin.m[12] = lin.m[13] = lin.m[14] = 0.0f;
            Mat4 lin_inv, wb_inv;
            if (!invert4(lin.m.data(), lin_inv.m.data()) || !invert4(wb.m.data(), wb_inv.m.data())) continue;
            Mat4 turned = lin_inv * target;
            turned.m[12] = wb.m[12];
            turned.m[13] = wb.m[13];
            turned.m[14] = wb.m[14];
            const Mat4 delta = turned * wb_inv;
            for (size_t b = 0; b < bone_mats.size(); ++b) {
                int p = int(b);
                for (size_t guard = 0; p >= 0 && guard <= bone_mats.size(); ++guard) {
                    if (p == int(bb.bone)) { bone_mats[b] = delta * bone_mats[b]; break; }
                    p = inst.model->bones[size_t(p)].parent;
                }
            }
        }
    }
    if (ask.blending) {
        thread_local std::vector<Mat4> prev, prev2;
        skin_into(*inst.model, *w.prev, prev);
        prev2.clear();
        if (ask.second) skin_into(*inst.model, *w.prev2, prev2);
        const float w1 = std::min(1.0f, std::max(0.0f, inst.blend_weight));
        const float w2 = ask.second ? std::min(1.0f - w1, std::max(0.0f, inst.blend2_weight)) : 0.0f;
        for (size_t b = 0; b < bone_mats.size() && b < prev.size(); ++b)
            for (int k = 0; k < 16; ++k) {
                float v = bone_mats[b].m[k] * (1.0f - w1 - w2) + prev[b].m[k] * w1;
                if (b < prev2.size()) v += prev2[b].m[k] * w2;
                else v += bone_mats[b].m[k] * w2;
                bone_mats[b].m[k] = v;
            }
    }
}

void SceneRenderer::upload_bones(const std::vector<const SceneInstance*>& live, const Camera& cam) {
    std::vector<BoneSlot>& slots = now().bone_slots;
    BoneSlot& still_bones = now().still_bones;
    BoneHomes& homes = now().bone_homes;
    const bool old_homes = FrameSlot::bone_homes_old();
    homes.begin();
    std::size_t still = 1;
    scratch_.bone_jobs.clear();
    scratch_.bone_first.clear();
    scratch_.pose_of.assign(live.size(), -1);
    std::size_t posed = 0, shared = 0, layered = 0;
    std::vector<FaceWorn> faces;
    for (std::size_t i = 0; i < live.size(); ++i) {
        const SceneInstance& inst = *live[i];
        if (!(inst.seq >= 0 && !inst.model->bones.empty())) {
            still = std::max(still, inst.model->bones.size());
            continue;
        }
        if (!scratch_.seen[i]) continue;
        ++posed;
        BoneAsk ask = bone_ask(inst);
        FaceWorn face = face_worn(*inst.model, inst.trail_id);
        if (face) ask.shareable = false;
        BoneJob job;
        job.inst = i;
        const std::uint32_t seq = std::uint32_t(inst.seq);
        job.main = scratch_.poses.want(*inst.model, seq, drawn_time(inst), inst.turret_bone, inst.turret_yaw, ask.global, ask.look);
        if (inst.beam_bone >= 0) job.plain = scratch_.poses.want(*inst.model, seq, inst.time_ms, -1, 0.0f, nullptr, nullptr);
        if (inst.reach_tip_bone >= 0) job.reach = scratch_.poses.want(*inst.model, seq, inst.time_ms, inst.turret_bone, inst.turret_yaw, ask.global, nullptr);
        if (ask.blending) {
            job.prev = scratch_.poses.want(*inst.model, std::uint32_t(inst.blend_seq), inst.blend_time_ms, inst.turret_bone, inst.turret_yaw, ask.prev_layers, ask.look);
            job.weight = float_bits(inst.blend_weight);
        }
        if (ask.second) {
            job.prev2 = scratch_.poses.want(*inst.model, std::uint32_t(inst.blend2_seq), inst.blend2_time_ms, inst.turret_bone, inst.turret_yaw, ask.prev2_layers, ask.look);
            job.weight2 = float_bits(inst.blend2_weight);
        }
        const std::uint64_t name = old_homes ? 0 : homes.name(model_key(*inst.model) ^ (inst.source_id * 0x9e3779b97f4a7c15ull));
        int at = -1;
        if (ask.shareable) {
            if (std::size_t(job.main) >= scratch_.bone_first.size()) scratch_.bone_first.resize(std::size_t(job.main) + 1, -1);
            for (at = scratch_.bone_first[std::size_t(job.main)]; at >= 0; at = scratch_.bone_jobs[std::size_t(at)].next) {
                const BoneJob& o = scratch_.bone_jobs[std::size_t(at)];
                if (o.prev == job.prev && o.prev2 == job.prev2 && o.weight == job.weight && o.weight2 == job.weight2) break;
            }
        }
        if (at < 0) {
            at = int(scratch_.bone_jobs.size());
            if (ask.shareable) {
                job.next = scratch_.bone_first[std::size_t(job.main)];
                scratch_.bone_first[std::size_t(job.main)] = at;
            }
            if (const SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version); !mesh.bone_box.empty()) {
                job.boxes = &mesh.bone_box;
                job.draws = mesh.draws.size();
            }
            job.slot = old_homes ? std::size_t(at) : homes.take(name, inst.model->bones.size());
            scratch_.bone_jobs.push_back(job);
            if (face) {
                faces.resize(scratch_.bone_jobs.size());
                faces.back() = std::move(face);
            }
            if (slots.size() <= job.slot) slots.resize(job.slot + 1);
            now().fit_bones(gpu_, pipes_.bone_layout.get(), slots[job.slot], inst.model->bones.size());
        } else {
            ++shared;
            if (ask.blending || ask.global) ++layered;
        }
        const std::size_t slot = scratch_.bone_jobs[std::size_t(at)].slot;
        if (!old_homes) homes.stay(name, slot);
        scratch_.bone_set[i] = slots[slot].set;
        if (scratch_.bone_jobs[std::size_t(at)].boxes) scratch_.pose_of[i] = at;
    }
    if (still > still_bones.bones || !still_bones.buf.at) {
        now().fit_bones(gpu_, pipes_.bone_layout.get(), still_bones, still);
        const std::vector<Mat4> same(still_bones.bones, Mat4::identity());
        std::memcpy(still_bones.buf.at, same.data(), same.size() * sizeof(Mat4));
    }
    for (std::size_t i = 0; i < live.size(); ++i)
        if (!(live[i]->seq >= 0 && !live[i]->model->bones.empty())) scratch_.bone_set[i] = still_bones.set;
    scratch_.poses.solve();
    if (scratch_.pose_box.size() < scratch_.bone_jobs.size()) scratch_.pose_box.resize(scratch_.bone_jobs.size());
    const struct Work {
        SceneRenderer& r;
        const std::vector<const SceneInstance*>& live;
        const Camera& cam;
        std::vector<BoneSlot>& slots;
        const std::vector<FaceWorn>& faces;
        void run(int a, int b) const {
            thread_local std::vector<Mat4> skin;
            for (int k = a; k < b; ++k) {
                const BoneJob& j = r.scratch_.bone_jobs[std::size_t(k)];
                const SceneInstance& inst = *live[j.inst];
                const auto world = [&](int e) { return e < 0 ? nullptr : &r.scratch_.poses.at(e); };
                const BoneWorlds w{world(j.main), world(j.plain), world(j.reach), world(j.prev), world(j.prev2)};
                skin_instance(inst, cam, bone_ask(inst), w, skin, std::size_t(k) < faces.size() ? &faces[std::size_t(k)] : nullptr);
                if (j.boxes) pose_boxes(*j.boxes, j.draws, skin, r.scratch_.pose_box[std::size_t(k)]);
                std::memcpy(slots[j.slot].buf.at, skin.data(), skin.size() * sizeof(Mat4));
            }
        }
    } work{*this, live, cam, slots, faces};
    const int jobs = int(scratch_.bone_jobs.size());
    if (jobs < 48) work.run(0, jobs);
    else core::RowPool::instance().run(0, jobs, 8, [&work](int a, int b) { work.run(a, b); });
    frame_prof_count("bone.posed_instances", double(posed));
    frame_prof_count("bone.pose_hits", double(shared));
    frame_prof_count("bone.layered_hits", double(layered));
    frame_prof_count("bone.distinct_poses", double(jobs));
    frame_prof_count("bone.poses_computed", double(scratch_.poses.computed()));
}

}
