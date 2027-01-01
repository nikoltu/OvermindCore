#include "omc/render/attach_pose.hpp"

#include <algorithm>
#include <cstdlib>
#include <memory>

#include "omc/render/clip_tracks.hpp"
#include "omc/render/face_pose.hpp"
#include "omc/render/mat4_fast.hpp"

namespace omc::render {

namespace {

float clip_start(const formats::Model& m, std::uint32_t seq) {
    return seq < m.sequences.size() ? float(m.sequences[seq].start_ms) : 0.0f;
}

bool whole_pose(const HostPose& h) {
    if (h.look && !h.look->empty()) return true;
    return h.layers && std::any_of(h.layers->begin(), h.layers->end(), [](const ClipLayer& l) { return l.weight > 0.0f; });
}

void read_channel(const HostPose& h, const ClipTracks* clip, std::size_t bone, std::size_t channel,
                  const formats::M3AnimRef& a, int comps, float out[4]) {
    const formats::Model& m = *h.model;
    for (int c = 0; c < 4; ++c) out[c] = a.init[c];
    if (a.anim_flags == 0 && !m.unflagged_tracks) return;
    const formats::M3Track* tr = nullptr;
    if (clip && bone < clip->bones.size() && clip->bones[bone].anim_id[channel] == a.anim_id) tr = clip->bones[bone].track[channel];
    else tr = find_track(m, std::uint32_t(h.seq), a.anim_id);
    float at = h.time_ms + clip_start(m, std::uint32_t(h.seq));
    if (!tr && h.layers)
        for (const ClipLayer& l : *h.layers)
            if ((tr = find_track(m, l.seq, a.anim_id)) != nullptr) {
                at = l.time_ms + clip_start(m, l.seq);
                break;
            }
    if (tr) sample_track(*tr, at, a.interp, comps, out);
}

Mat4 bone_local(const HostPose& h, const ClipTracks* clip, std::size_t b) {
    static const bool kUiKeep = std::getenv("OMC_BONE_VIS_UI_KEEP") != nullptr;
    static const bool kBoneVis = std::getenv("OMC_NO_BONE_VISIBILITY") == nullptr;
    const formats::M3Bone& bone = h.model->bones[b];
    float t[4], r[4], s[4];
    read_channel(h, clip, b, 0, bone.location, 3, t);
    read_channel(h, clip, b, 1, bone.rotation, 4, r);
    read_channel(h, clip, b, 2, bone.scale, 3, s);
    if (kBoneVis && bone.visibility.anim_flags != 0 && !(kUiKeep && h.model->name.find("\\UI\\") != std::string::npos)) {
        float v[4];
        read_channel(h, clip, b, 3, bone.visibility, 1, v);
        if (v[0] < 0.5f) s[0] = s[1] = s[2] = 0.0f;
    }
    Mat4 out = place4(t, r, s);
    if (int(b) == h.turret_bone && h.turret_yaw != 0.0f) out = mul4(out, rotation_z(h.turret_yaw));
    return out;
}

}

bool point_transform(const HostPose& h, int point, Mat4& out) {
    if (!h.model || h.seq < 0 || point < 0 || std::size_t(point) >= h.model->attachments.size()) return false;
    const std::size_t count = h.model->bones.size();
    std::size_t b = h.model->attachments[std::size_t(point)].bone;
    if (b >= count) return false;
    const FaceWorn face = face_worn(*h.model, h.face);
    if (face || whole_pose(h)) {
        static thread_local std::vector<Mat4> world;
        pose_world_into(*h.model, std::uint32_t(h.seq), h.time_ms, h.turret_bone, h.turret_yaw, h.layers, h.look, world);
        if (face) face_apply(*h.model, *face.bones, *face.over, world);
        out = world[b];
        return true;
    }
    const std::shared_ptr<const ClipTracks> clip = clip_bone_tracks(*h.model, std::uint32_t(h.seq));
    out = bone_local(h, clip.get(), b);
    for (std::size_t guard = 0; guard < count; ++guard) {
        const int parent = h.model->bones[b].parent;
        if (parent < 0 || std::size_t(parent) >= count) break;
        b = std::size_t(parent);
        out = mul4(bone_local(h, clip.get(), b), out);
    }
    return true;
}

std::vector<int> attach_points(const data::AttachQuery& query, const HostPose& host, const AttachAsk& ask) {
    if (!host.model) return {};
    data::AttachPlaces places;
    places.seed = ask.seed;
    std::copy(ask.caster, ask.caster + 3, places.caster.begin());
    std::copy(ask.target, ask.target + 3, places.target.begin());
    if (query.needs_places())
        for (std::size_t i = 0; i < host.model->attachments.size(); ++i) {
            Mat4 at = Mat4::identity();
            point_transform(host, int(i), at);
            at = ask.world * at;
            places.points.push_back({at.m[12], at.m[13], at.m[14]});
        }
    return data::resolve_attach(query, host.model->attachments, places);
}

}
