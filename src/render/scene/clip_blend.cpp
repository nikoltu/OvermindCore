#include "clip_blend.hpp"

#include <algorithm>
#include <cstdlib>

namespace omc::render {

ClipShares clip_shares(const SceneInstance& inst) {
    static const bool kOld = std::getenv("OMC_CLIP_VALUE_BLEND_OLD") != nullptr;
    ClipShares s;
    if (kOld || inst.clip_tail || !(inst.blend_weight > 0.0f)) return s;
    const BoneAsk ask = bone_ask(inst);
    if (!ask.blending) return s;
    s.before = std::clamp(inst.blend_weight, 0.0f, 1.0f);
    s.second = ask.second ? std::clamp(inst.blend2_weight, 0.0f, 1.0f - s.before) : 0.0f;
    s.now = 1.0f - s.before - s.second;
    s.layers_before = ask.prev_layers;
    s.layers_second = ask.prev2_layers;
    return s;
}

void material_anim_now(const SceneInstance& inst, int material, float out[4]) {
    over_clips(inst, out, 4, [&](int seq, float time_ms, const ClipLayers* layers, float* to) { material_anim(*inst.model, material, seq, time_ms, to, layers); }, kOffsetTurns);
}

void draw_anim_now(const SceneInstance& inst, int material, float out[4]) {
    material_anim_now(inst, material, out);
    out[3] = diffuse_layer_packed(*inst.model, material, out[3]);
}

bool material_uv_now(const SceneInstance& inst, int material, float out[3]) {
    over_clips(inst, out, 3, [&](int seq, float time_ms, const ClipLayers* layers, float* to) { material_uv_xform(*inst.model, material, seq, time_ms, to, layers); }, kPlaceTurns);
    return out[0] != 1.0f || out[1] != 1.0f || out[2] != 0.0f;
}

float emissive_spin_now(const SceneInstance& inst, int material) {
    float spin = 0.0f;
    over_clips(inst, &spin, 1, [&](int seq, float time_ms, const ClipLayers* layers, float* to) { *to = emissive_uv_spin(*inst.model, material, seq, time_ms, layers); }, kAngleTurns);
    return spin;
}

bool turret_lamp_old() {
    static const bool old = std::getenv("OMC_TURRET_LAMP_OLD") != nullptr;
    return old;
}

ShownPose want_shown(FramePoses& poses, const SceneInstance& inst, std::uint32_t seq, float time_ms) {
    ShownPose p;
    const bool kTurretOld = turret_lamp_old();
    const int turret = kTurretOld ? -1 : inst.turret_bone;
    const float yaw = kTurretOld ? 0.0f : inst.turret_yaw;
    const LookAims* const look = kTurretOld || inst.look.empty() ? nullptr : &inst.look;
    p.now = poses.want(*inst.model, seq, time_ms, turret, yaw, glayers(inst), look);
    if (inst.seq >= 0) p.shares = clip_shares(inst);
    if (p.shares.before > 0.0f) p.before = poses.want(*inst.model, std::uint32_t(inst.blend_seq), inst.blend_time_ms, turret, yaw, p.shares.layers_before, look);
    if (p.shares.second > 0.0f) p.second = poses.want(*inst.model, std::uint32_t(inst.blend2_seq), inst.blend2_time_ms, turret, yaw, p.shares.layers_second, look);
    return p;
}

void shown_bones_at(const FramePoses& poses, const ShownPose& pose, const SceneInstance& inst, std::vector<Mat4>& out) {
    const std::vector<Mat4>& now = poses.at(pose.now);
    if (pose.before < 0 && pose.second < 0) return instance_bones_world_into(inst, now, out);
    thread_local std::vector<Mat4> mixed;
    mixed = now;
    for (Mat4& b : mixed)
        for (float& v : b.m) v *= pose.shares.now;
    const auto add = [&](int entry, float share) {
        if (entry < 0) return;
        const std::vector<Mat4>& other = poses.at(entry);
        for (std::size_t b = 0; b < mixed.size() && b < other.size(); ++b)
            for (std::size_t k = 0; k < 16; ++k) mixed[b].m[k] += share * other[b].m[k];
    };
    add(pose.before, pose.shares.before);
    add(pose.second, pose.shares.second);
    instance_bones_world_into(inst, mixed, out);
}

void shown_bones(FramePoses& poses, const SceneInstance& inst, std::uint32_t seq, float time_ms, std::vector<Mat4>& out) {
    const ShownPose pose = want_shown(poses, inst, seq, time_ms);
    poses.solve();
    shown_bones_at(poses, pose, inst, out);
}

}
