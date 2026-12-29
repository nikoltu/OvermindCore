#include "omc/render/bone_mix.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_map>

#include "omc/render/anim.hpp"

namespace omc::render {

namespace {

constexpr int kComps[] = {3, 4, 3, 1};

void mix(float* v, const float* o, int channel, float f) {
    if (f >= 1.0f) {
        std::memcpy(v, o, sizeof(float) * std::size_t(kComps[channel]));
        return;
    }
    if (f <= 0.0f) return;
    if (channel != 1) {
        for (int c = 0; c < kComps[channel]; ++c) v[c] += f * (o[c] - v[c]);
        return;
    }
    const float s = v[0] * o[0] + v[1] * o[1] + v[2] * o[2] + v[3] * o[3] < 0.0f ? -1.0f : 1.0f;
    float len = 0.0f;
    for (int c = 0; c < 4; ++c) {
        v[c] += f * (s * o[c] - v[c]);
        len += v[c] * v[c];
    }
    len = std::sqrt(len);
    if (len > 1e-8f)
        for (int c = 0; c < 4; ++c) v[c] /= len;
}

Mat4 about(float x, float y, float z, float rad) {
    const float c = std::cos(rad), s = std::sin(rad), t = 1.0f - c;
    Mat4 r = Mat4::identity();
    r.m[0] = t * x * x + c;
    r.m[1] = t * x * y + s * z;
    r.m[2] = t * x * z - s * y;
    r.m[4] = t * x * y - s * z;
    r.m[5] = t * y * y + c;
    r.m[6] = t * y * z + s * x;
    r.m[8] = t * x * z + s * y;
    r.m[9] = t * y * z - s * x;
    r.m[10] = t * z * z + c;
    return r;
}

}

BoneMixer::BoneMixer(const formats::Model& model) : model_(model) {
    const std::size_t n = model.bones.size();
    parent_.assign(n, -1);
    std::vector<char> done(n, 0);
    std::vector<int> chain;
    for (std::size_t b = 0; b < n; ++b) {
        chain.clear();
        for (int at = int(b); at >= 0 && std::size_t(at) < n && !done[std::size_t(at)] && chain.size() <= n; at = model.bones[std::size_t(at)].parent)
            chain.push_back(at);
        if (chain.size() > n) continue;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            const int p = model.bones[std::size_t(*it)].parent;
            if (p >= 0 && std::size_t(p) < n) parent_[std::size_t(*it)] = p;
            done[std::size_t(*it)] = 1;
            order_.push_back(*it);
        }
    }
    for (std::size_t b = 0; b < n; ++b)
        if (!done[b]) order_.push_back(int(b));
    visibility_ = std::getenv("OMC_NO_BONE_VISIBILITY") == nullptr &&
                  !(std::getenv("OMC_BONE_VIS_UI_KEEP") != nullptr && model.name.find("\\UI\\") != std::string::npos);
}

const formats::M3AnimRef& BoneMixer::ref(std::size_t bone, int channel) const {
    const formats::M3Bone& b = model_.bones[bone];
    return channel == Place ? b.location : channel == Turn ? b.rotation : channel == Size ? b.scale : b.visibility;
}

const BoneMixer::Tracks& BoneMixer::tracks(std::uint32_t seq) {
    const auto [it, added] = tracks_.try_emplace(seq);
    if (!added) return it->second;
    std::unordered_map<std::uint32_t, const formats::M3Track*> by_id;
    if (seq < model_.stg.size())
        for (const std::uint32_t i : model_.stg[seq].stc_indices) {
            if (i >= model_.stc.size()) continue;
            const formats::M3STC& c = model_.stc[i];
            for (std::size_t k = 0; k < c.anim_ids.size() && k < c.anim_refs.size(); ++k) {
                const std::uint32_t slot = c.anim_refs[k] >> 16, at = c.anim_refs[k] & 0xFFFF;
                if (slot < 13 && at < c.sd[slot].size()) by_id.emplace(c.anim_ids[k], &c.sd[slot][at]);
            }
        }
    Tracks& out = it->second;
    out.resize(model_.bones.size());
    for (std::size_t b = 0; b < out.size(); ++b)
        for (int c = 0; c < kChannels; ++c) {
            out[b][std::size_t(c)] = nullptr;
            const formats::M3AnimRef& a = ref(b, c);
            if (a.anim_flags == 0 && !model_.unflagged_tracks) continue;
            const auto found = by_id.find(a.anim_id);
            if (found != by_id.end()) out[b][std::size_t(c)] = found->second;
        }
    return out;
}

std::vector<Mat4> BoneMixer::world(const std::vector<BoneClip>& clips, const BoneSets& sets, const std::vector<BoneTurn>& turns, const BoneOwn& own) {
    const std::size_t n = model_.bones.size();
    std::vector<Mat4> out(n);
    if (n == 0) return out;

    struct Use {
        const Tracks* tracks;
        const BoneSet* set;
        float time;
        float part;
        bool base, opens;
    };
    std::vector<Use> uses;
    uses.reserve(clips.size() + 1);
    const auto start = [&](int seq) { return std::size_t(seq) < model_.sequences.size() ? float(model_.sequences[std::size_t(seq)].start_ms) : 0.0f; };
    if (own.seq >= 0) uses.push_back({&tracks(std::uint32_t(own.seq)), nullptr, own.time_ms + start(own.seq), 1.0f, true, true});
    for (std::size_t i = 0; i < clips.size();) {
        std::size_t end = i;
        float sum = 0.0f;
        for (; end < clips.size() && clips[end].layer == clips[i].layer; ++end)
            if (clips[end].seq >= 0) sum += std::max(0.0f, clips[end].weight);
        const auto set = sets.find(clips[i].layer);
        float before = clips[i].base && own.seq < 0 ? 0.0f : std::max(0.0f, 1.0f - sum);
        bool opens = true;
        for (; i < end; ++i) {
            const BoneClip& c = clips[i];
            if (c.seq < 0 || !(c.weight > 0.0f)) continue;
            before += c.weight;
            uses.push_back({&tracks(std::uint32_t(c.seq)), set == sets.end() || set->second.empty() ? nullptr : &set->second, c.time_ms + start(c.seq),
                            c.weight / before, c.base, opens});
            opens = false;
        }
    }

    std::vector<Mat4> local(n);
    for (std::size_t b = 0; b < n; ++b) {
        Part now;
        for (int c = 0; c < kChannels; ++c) {
            const formats::M3AnimRef& a = ref(b, c);
            std::memcpy(now.v[c], a.init, sizeof(a.init));
            float below[4] = {};
            for (const Use& u : uses) {
                if (u.set && (b >= u.set->size() || !(*u.set)[b])) continue;
                if (u.opens) std::memcpy(below, now.v[c], sizeof(below));
                float one[4];
                std::memcpy(one, u.base ? a.init : below, sizeof(one));
                if (const formats::M3Track* t = (*u.tracks)[b][std::size_t(c)]) sample_track(*t, u.time, a.interp, kComps[c], one);
                mix(now.v[c], one, c, u.part);
            }
        }
        if (visibility_ && ref(b, Seen).anim_flags != 0 && now.v[Seen][0] < 0.5f) now.v[Size][0] = now.v[Size][1] = now.v[Size][2] = 0.0f;
        const float* T = now.v[Place];
        const float* R = now.v[Turn];
        const float* S = now.v[Size];
        local[b] = translation(T[0], T[1], T[2]) * from_quat(R[0], R[1], R[2], R[3]) * scaling(S[0], S[1], S[2]);
        if (int(b) == own.yaw_bone && own.yaw_rad != 0.0f) local[b] = local[b] * rotation_z(own.yaw_rad);
    }

    std::vector<Mat4> extra;
    std::vector<char> turned;
    const auto turn_of = [&](const BoneTurn& t) {
        const float yaw = std::clamp(t.yaw, -t.yaw_limit, t.yaw_limit), pitch = std::clamp(t.pitch, -t.pitch_limit, t.pitch_limit);
        return rotation_z(yaw) * about(std::sin(t.front), -std::cos(t.front), 0.0f, pitch);
    };
    if (!turns.empty()) {
        extra.assign(n, Mat4::identity());
        turned.assign(n, 0);
        for (const BoneTurn& t : turns) {
            if (t.bone < 0 || std::size_t(t.bone) >= n || (t.yaw == 0.0f && t.pitch == 0.0f)) continue;
            extra[std::size_t(t.bone)] = turn_of(t) * extra[std::size_t(t.bone)];
            turned[std::size_t(t.bone)] = 1;
        }
    }
    for (const int at : order_) {
        const std::size_t b = std::size_t(at);
        const int p = parent_[b];
        out[b] = p < 0 ? local[b] : out[std::size_t(p)] * local[b];
        if (turned.empty() || !turned[b]) continue;
        const float x = out[b].m[12], y = out[b].m[13], z = out[b].m[14];
        out[b] = extra[b] * out[b];
        out[b].m[12] = x;
        out[b].m[13] = y;
        out[b].m[14] = z;
    }
    return out;
}

std::vector<Mat4> BoneMixer::skin(const std::vector<Mat4>& world) const {
    std::vector<Mat4> out(world.size());
    for (std::size_t b = 0; b < world.size(); ++b) {
        Mat4 bind = Mat4::identity();
        if ((b + 1) * 16 <= model_.inverse_bind.size()) std::copy_n(model_.inverse_bind.begin() + std::ptrdiff_t(b * 16), 16, bind.m.begin());
        out[b] = world[b] * bind;
    }
    return out;
}

BoneSet BoneMixer::under(const std::vector<int>& roots) const {
    BoneSet out(model_.bones.size(), 0);
    for (const int at : order_) {
        const int p = parent_[std::size_t(at)];
        if (std::find(roots.begin(), roots.end(), at) != roots.end() || (p >= 0 && out[std::size_t(p)])) out[std::size_t(at)] = 1;
    }
    return out;
}

int BoneMixer::bone(const std::string& name) const {
    for (std::size_t b = 0; b < model_.bones.size(); ++b)
        if (model_.bones[b].name == name) return int(b);
    return -1;
}

}
