#pragma once

#include <vector>

#include "scene_internal.hpp"

namespace omc::render {

struct ClipShares {
    float now = 1.0f, before = 0.0f, second = 0.0f;
    const ClipLayers *layers_before = nullptr, *layers_second = nullptr;
};

ClipShares clip_shares(const SceneInstance& inst);

inline constexpr float kOffsetTurns[4] = {1.0f, 1.0f, 0.0f, 0.0f}, kPlaceTurns[4] = {0.0f, 0.0f, 6.2831853f, 0.0f}, kAngleTurns[4] = {6.2831853f, 0.0f, 0.0f, 0.0f};

template <class Take>
void over_clips(const SceneInstance& inst, float* value, int comps, const Take& take, const float* turn = nullptr) {
    take(inst.seq, inst.time_ms, &inst.global_layers, value);
    const ClipShares s = clip_shares(inst);
    if (s.now >= 1.0f || inst.seq < 0) return;
    float total[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    const auto add = [&](int seq, float time_ms, const ClipLayers* layers, float share) {
        if (!(share > 0.0f)) return;
        float other[4] = {value[0], comps > 1 ? value[1] : 0.0f, comps > 2 ? value[2] : 0.0f, comps > 3 ? value[3] : 0.0f};
        take(seq, time_ms, layers, other);
        for (int c = 0; c < comps; ++c) {
            float apart = other[c] - value[c];
            if (turn && turn[c] > 0.0f) apart -= turn[c] * std::round(apart / turn[c]);
            total[c] += share * apart;
        }
    };
    add(inst.blend_seq, inst.blend_time_ms, s.layers_before, s.before);
    add(inst.blend2_seq, inst.blend2_time_ms, s.layers_second, s.second);
    for (int c = 0; c < comps; ++c) value[c] += total[c];
}

inline void layer_field_now(const SceneInstance& inst, std::uint16_t interp, std::uint16_t flags, std::uint32_t id, int comps, const float* still, float* out, const float* turn = nullptr) {
    if (flags == 0) {
        for (int c = 0; c < comps; ++c) out[c] = still[c];
        return;
    }
    over_clips(inst, out, comps, [&](int seq, float time_ms, const ClipLayers* layers, float* to) {
        animated_layer_field(*inst.model, std::uint32_t(seq), interp, flags, id, time_ms, comps, still, to, layers);
    }, turn);
}

void material_anim_now(const SceneInstance& inst, int material, float out[4]);
void draw_anim_now(const SceneInstance& inst, int material, float out[4]);
bool material_uv_now(const SceneInstance& inst, int material, float out[3]);
float emissive_spin_now(const SceneInstance& inst, int material);
struct ShownPose {
    int now = -1, before = -1, second = -1;
    ClipShares shares;
};

bool turret_lamp_old();
ShownPose want_shown(FramePoses& poses, const SceneInstance& inst, std::uint32_t seq, float time_ms);
void shown_bones_at(const FramePoses& poses, const ShownPose& pose, const SceneInstance& inst, std::vector<Mat4>& out);
void shown_bones(FramePoses& poses, const SceneInstance& inst, std::uint32_t seq, float time_ms, std::vector<Mat4>& out);

}
