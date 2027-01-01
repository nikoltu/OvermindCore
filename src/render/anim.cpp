#include "omc/render/anim.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sstream>
#include <string>

#include "omc/render/attach_pose.hpp"
#include "omc/render/clip_tracks.hpp"
#include "omc/render/mat4_fast.hpp"

namespace omc::render {

namespace {

std::vector<std::string> tokenize(const std::string& name) {
    std::vector<std::string> out;
    std::istringstream ss(name);
    std::string tok;
    while (ss >> tok) out.push_back(tok);
    return out;
}
bool has_all(const std::vector<std::string>& hay,
             const std::vector<std::string>& need) {
    for (const std::string& n : need) {
        bool found = false;
        for (const std::string& h : hay)
            if (h == n) { found = true; break; }
        if (!found) return false;
    }
    return true;
}

}

const formats::M3Track* find_track(const formats::Model& m, uint32_t seq,
                                   uint32_t anim_id) {
    return clip_tracks_old().load(std::memory_order_relaxed) ? find_track_slow(m, seq, anim_id) : find_track_fast(m, seq, anim_id);
}

namespace {

bool sample(const formats::M3Track& tr, float t, uint16_t interp, int comps,
            float* out, bool ordered = false) {
    size_t n = tr.keys.size();
    if (n == 0 || tr.values.size() < n * comps) return false;
    if (t <= tr.keys.front() || n == 1) {
        for (int c = 0; c < comps; ++c) out[c] = tr.values[c];
        return true;
    }
    if (t >= tr.keys.back()) {
        for (int c = 0; c < comps; ++c) out[c] = tr.values[(n - 1) * comps + c];
        return true;
    }
    size_t j = 0;
    if (ordered) {
        for (size_t left = n - 1; left > 0;) {
            const size_t half = (left + 1) / 2;
            if (tr.keys[j + half] <= t) j += half, left -= half;
            else left = half - 1;
        }
    } else {
        while (j + 1 < n && tr.keys[j + 1] <= t) ++j;
    }
    if (interp == 0 || j + 1 >= n) {
        for (int c = 0; c < comps; ++c) out[c] = tr.values[j * comps + c];
        return true;
    }
    float k0 = float(tr.keys[j]), k1 = float(tr.keys[j + 1]);
    float f = k1 > k0 ? (t - k0) / (k1 - k0) : 0.0f;
    const float* a = &tr.values[j * comps];
    const float* b = &tr.values[(j + 1) * comps];
    if (comps == 4 && tr.slot == 3) {
        float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
        float s = dot < 0 ? -1.0f : 1.0f;
        float len = 0;
        for (int c = 0; c < 4; ++c) { out[c] = a[c] + f * (s * b[c] - a[c]); len += out[c] * out[c]; }
        len = std::sqrt(len);
        if (len > 1e-8f) for (int c = 0; c < 4; ++c) out[c] /= len;
        return true;
    }
    for (int c = 0; c < comps; ++c) out[c] = a[c] + f * (b[c] - a[c]);
    return true;
}

}

bool sample_track(const formats::M3Track& track, float t, uint16_t interp, int comps, float* out) { return sample(track, t, interp, comps, out); }

namespace {

void field(const formats::Model& m, uint32_t seq, const formats::M3AnimRef& a,
           float t, int comps, float* out, const ClipLayers* global = nullptr) {
    for (int c = 0; c < comps; ++c) out[c] = a.init[c];
    if (a.anim_flags == 0 && !m.unflagged_tracks) return;
    const formats::M3Track* tr = find_track(m, seq, a.anim_id);
    if (!tr && global)
        for (const ClipLayer& L : *global)
            if (L.weight <= 0.0f && (tr = find_track(m, L.seq, a.anim_id)) != nullptr) {
                t = L.time_ms + (L.seq < m.sequences.size() ? float(m.sequences[L.seq].start_ms) : 0.0f);
                break;
            }
    if (tr) sample(*tr, t, a.interp, comps, out);
}

Mat4 bind_matrix(const formats::Model& m, size_t b) {
    Mat4 r;
    if ((b + 1) * 16 <= m.inverse_bind.size())
        for (int i = 0; i < 16; ++i) r.m[i] = m.inverse_bind[b * 16 + i];
    else
        r = Mat4::identity();
    return r;
}

}

bool region_visible(const formats::Model& m, int seq, float time_ms, std::size_t region, const ClipLayers* global) {
    static const bool kOff = std::getenv("OMC_NO_BATCH_BONE_VISIBILITY") != nullptr || std::getenv("OMC_NO_BONE_VISIBILITY") != nullptr;
    if (kOff || seq < 0 || region >= m.region_bone.size()) return true;
    const int b = m.region_bone[region];
    if (b < 0 || std::size_t(b) >= m.bones.size()) return true;
    const formats::M3Bone& bone = m.bones[std::size_t(b)];
    if (bone.visibility.anim_flags == 0) return true;
    float V[1] = {bone.visibility.init[0]};
    field(m, std::uint32_t(seq), bone.visibility, time_ms, 1, V, global);
    return V[0] >= 0.5f;
}


namespace {

float wrap_pi(float a) {
    const float two_pi = 6.2831853f;
    while (a > 3.1415927f) a -= two_pi;
    while (a < -3.1415927f) a += two_pi;
    return a;
}

Mat4 axis_rotation(float x, float y, float z, float rad) {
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

int bone_depth(const formats::Model& m, int b) {
    int d = 0;
    for (int g = 0; g < int(m.bones.size()) && b >= 0 && size_t(b) < m.bones.size(); ++g) {
        b = m.bones[size_t(b)].parent;
        if (b < 0) break;
        ++d;
    }
    return d;
}

bool bone_under(const formats::Model& m, int child, int anc) {
    for (int g = 0; g <= int(m.bones.size()) && child >= 0 && size_t(child) < m.bones.size(); ++g) {
        if (child == anc) return true;
        child = m.bones[size_t(child)].parent;
    }
    return false;
}

template <class Compose>
void apply_look_aims(const formats::Model& m, const LookAims& look, int yaw_bone, float yaw_rad, std::vector<Mat4>& local,
                     std::vector<Mat4>& world, const Compose& compose) {
    for (const LookAim& la : look) {
        if (la.weight <= 0.0f || la.group < 0 || size_t(la.group) >= m.turret_groups.size()) continue;
        std::vector<const formats::M3TurretPart*> parts;
        for (uint32_t pi : m.turret_groups[size_t(la.group)].parts)
            if (pi < m.turret_parts.size() && m.turret_parts[pi].bone >= 0 && size_t(m.turret_parts[pi].bone) < local.size())
                parts.push_back(&m.turret_parts[pi]);
        std::stable_sort(parts.begin(), parts.end(), [&](const formats::M3TurretPart* a, const formats::M3TurretPart* b) {
            return bone_depth(m, a->bone) < bone_depth(m, b->bone);
        });
        static const bool kChainOld = std::getenv("OMC_LOOKAT_CHAIN_OLD") != nullptr;
        for (const formats::M3TurretPart* part : parts) {
            const float w = std::min(la.weight, 1.0f) * (kChainOld ? 1.0f : part->share);
            const size_t b = size_t(part->bone);
            const float ax = part->frame[0], ay = part->frame[1];
            const auto target_in_bone = [&](float out[3]) {
                const float* a = world[b].m.data();
                const float d[3] = {la.target[0] - a[12], la.target[1] - a[13], la.target[2] - a[14]};
                static const bool kPivotOld = std::getenv("OMC_LOOKAT_PIVOT_OLD") != nullptr;
                for (int c = 0; c < 3; ++c) {
                    const float* col = a + c * 4;
                    const float n2 = col[0] * col[0] + col[1] * col[1] + col[2] * col[2];
                    out[c] = n2 > 1e-12f ? (d[0] * col[0] + d[1] * col[1] + d[2] * col[2]) / n2 : 0.0f;
                    if (!kPivotOld) out[c] -= part->pivot[c];
                }
            };
            if (part->yaw_max > part->yaw_min) {
                float d[3];
                target_in_bone(d);
                if (d[0] * d[0] + d[1] * d[1] > 1e-10f) {
                    float dy = wrap_pi(std::atan2(d[1], d[0]) - std::atan2(ay, ax));
                    dy = std::max(part->yaw_min, std::min(part->yaw_max, dy));
                    float turn = w * dy;
                    if (yaw_bone >= 0 && int(b) != yaw_bone && bone_under(m, yaw_bone, int(b))) turn = w * (dy - yaw_rad);
                    local[b] = local[b] * rotation_z(turn);
                    compose();
                }
            }
            if (part->pitch_max > part->pitch_min) {
                float d[3];
                target_in_bone(d);
                const float hz = std::sqrt(d[0] * d[0] + d[1] * d[1]);
                if (hz > 1e-6f || std::fabs(d[2]) > 1e-6f) {
                    float up = std::atan2(d[2], hz);
                    up = std::max(part->pitch_min, std::min(part->pitch_max, up));
                    local[b] = local[b] * axis_rotation(ay, -ax, 0.0f, w * up);
                    compose();
                }
            }
        }
    }
}

}

std::vector<Mat4> pose_world(const formats::Model& m, uint32_t seq, float time_ms) {
    return pose_world(m, seq, time_ms, -1, 0.0f);
}

namespace {

const char* bone_vis_trace() {
    static const std::string kept = std::getenv("OMC_BONE_VIS_TRACE") ? std::getenv("OMC_BONE_VIS_TRACE") : "";
    static const char* const at = std::getenv("OMC_BONE_VIS_TRACE") ? kept.c_str() : nullptr;
    return at;
}

struct ClipAt {
    std::shared_ptr<const ClipTracks> clip;
    float time = 0.0f, weight = 0.0f;
};

bool track_holds(const formats::M3Track& t, int comps, std::uint16_t interp) {
    const std::size_t n = t.keys.size();
    if (n == 0 || t.values.size() < n * std::size_t(comps) || n == 1) return true;
    for (std::size_t k = std::size_t(comps); k < n * std::size_t(comps); ++k)
        if (std::memcmp(&t.values[k], &t.values[k - std::size_t(comps)], sizeof(float)) != 0) return false;
    float first[4] = {}, between[4] = {};
    if (interp == 0 || !(t.keys[0] < t.keys[1])) return interp == 0;
    sample(t, float(t.keys[0]), interp, comps, first);
    sample(t, 0.5f * (float(t.keys[0]) + float(t.keys[1])), interp, comps, between);
    return std::memcmp(first, between, sizeof(float) * std::size_t(comps)) == 0;
}

const formats::M3Track* bone_track(const formats::Model& m, uint32_t seq, const ClipTracks* clip, size_t bone, size_t channel, const formats::M3AnimRef& a,
                                   bool& ordered) {
    ordered = false;
    if (!clip) return nullptr;
    const BoneTracks& t = clip->bones[bone];
    if (t.anim_id[channel] != a.anim_id) return find_track(m, seq, a.anim_id);
    ordered = (t.ordered >> channel & 1) != 0;
    return t.track[channel];
}

void turn_mix(float* v, const float* o, float w) {
    const float s = v[0] * o[0] + v[1] * o[1] + v[2] * o[2] + v[3] * o[3] < 0.0f ? -1.0f : 1.0f;
    float len = 0.0f;
    for (int c = 0; c < 4; ++c) {
        v[c] = v[c] + w * (s * o[c] - v[c]);
        len += v[c] * v[c];
    }
    len = std::sqrt(len);
    if (len > 1e-8f)
        for (int c = 0; c < 4; ++c) v[c] /= len;
}

void pose_world_fast(const formats::Model& m, uint32_t seq, float time_ms, int yaw_bone, float yaw_rad, const ClipLayers* global, const LookAims* look,
                     std::vector<Mat4>& world) {
    const size_t n = m.bones.size();
    world.resize(n);
    if (n == 0) return;
    static const bool kUiKeep = std::getenv("OMC_BONE_VIS_UI_KEEP") != nullptr;
    static const bool kBoneVis = std::getenv("OMC_NO_BONE_VISIBILITY") == nullptr;
    const bool hides = kBoneVis && !(kUiKeep && m.name.find("\\UI\\") != std::string::npos);
    static thread_local std::vector<Mat4> local;
    static thread_local std::vector<ClipAt> layers;
    local.resize(n);
    layers.clear();
    const auto start = [&](uint32_t s) { return s < m.sequences.size() ? float(m.sequences[s].start_ms) : 0.0f; };
    const float t = seq < m.sequences.size() ? time_ms + start(seq) : time_ms;
    const std::shared_ptr<const ClipTracks> base = clip_bone_tracks(m, seq);
    if (global)
        for (const ClipLayer& L : *global) layers.push_back({clip_bone_tracks(m, L.seq), L.time_ms + start(L.seq), L.weight});
    static constexpr int kComps[] = {3, 4, 3, 1};
    for (size_t b = 0; b < n; ++b) {
        const formats::M3Bone& bone = m.bones[b];
        const formats::M3AnimRef* const refs[] = {&bone.location, &bone.rotation, &bone.scale, &bone.visibility};
        float v[4][4];
        const size_t channels = hides && bone.visibility.anim_flags != 0 ? 4 : 3;
        for (size_t c = 0; c < channels; ++c) {
            const formats::M3AnimRef& a = *refs[c];
            std::memcpy(v[c], a.init, sizeof(a.init));
            if (a.anim_flags == 0 && !m.unflagged_tracks) continue;
            bool ordered = false;
            float at = t;
            const formats::M3Track* tr = bone_track(m, seq, base.get(), b, c, a, ordered);
            for (size_t l = 0; !tr && l < layers.size(); ++l) {
                if (layers[l].weight > 0.0f) continue;
                tr = bone_track(m, (*global)[l].seq, layers[l].clip.get(), b, c, a, ordered);
                at = layers[l].time;
            }
            if (tr) sample(*tr, at, a.interp, kComps[c], v[c], ordered);
        }
        for (size_t l = 0; l < layers.size(); ++l) {
            if (layers[l].weight <= 0.0f || (*global)[l].seq >= m.sequences.size()) continue;
            const float w = std::min(layers[l].weight, 1.0f);
            for (size_t c = 0; c < 3; ++c) {
                const formats::M3AnimRef& a = *refs[c];
                if (a.anim_flags == 0 && !m.unflagged_tracks) continue;
                bool ordered = false;
                const formats::M3Track* tr = bone_track(m, (*global)[l].seq, layers[l].clip.get(), b, c, a, ordered);
                float o[4] = {v[c][0], v[c][1], v[c][2], c == 1 ? v[c][3] : 0.0f};
                if (!tr || !sample(*tr, layers[l].time, a.interp, kComps[c], o, ordered)) continue;
                if (c == 1) turn_mix(v[c], o, w);
                else
                    for (int k = 0; k < 3; ++k) v[c][k] = v[c][k] + w * (o[k] - v[c][k]);
            }
        }
        if (channels == 4 && v[3][0] < 0.5f) v[2][0] = v[2][1] = v[2][2] = 0.0f;
        local[b] = place4(v[0], v[1], v[2]);
        if (int(b) == yaw_bone && yaw_rad != 0.0f) local[b] = mul4(local[b], rotation_z(yaw_rad));
    }
    layers.clear();
    const std::shared_ptr<const BoneOrder> order = bone_order(m);
    const auto compose = [&]() {
        if (order->order.size() < n) std::copy(local.begin(), local.end(), world.begin());
        for (const int i : order->order) {
            const size_t b = size_t(i);
            const int p = order->parent[b];
            world[b] = p < 0 || size_t(p) >= n ? local[b] : mul4(world[size_t(p)], local[b]);
        }
    };
    compose();
    if (look && !look->empty()) apply_look_aims(m, *look, yaw_bone, yaw_rad, local, world, compose);
}

bool holds(const formats::Model& m, std::uint32_t seq, const ClipTracks* clip) {
    static constexpr int kComps[] = {3, 4, 3, 1};
    for (std::size_t b = 0; b < m.bones.size(); ++b) {
        const formats::M3Bone& bone = m.bones[b];
        const formats::M3AnimRef* const refs[] = {&bone.location, &bone.rotation, &bone.scale, &bone.visibility};
        for (std::size_t c = 0; c < 4; ++c) {
            if (refs[c]->anim_flags == 0 && !m.unflagged_tracks) continue;
            bool ordered = false;
            const formats::M3Track* t = bone_track(m, seq, clip, b, c, *refs[c], ordered);
            if (t && !track_holds(*t, kComps[c], refs[c]->interp)) return false;
        }
    }
    return true;
}

}

bool pose_holds(const formats::Model& m, std::uint32_t seq) {
    struct Known {
        std::shared_ptr<const ClipTracks> clip;
        std::uint64_t model = 0;
        bool holds = false;
    };
    static thread_local std::array<Known, 512> known;
    const std::shared_ptr<const ClipTracks> clip = clip_bone_tracks(m, seq);
    if (!clip) return true;
    const std::uint64_t id = m.identity.value();
    Known& k = known[std::size_t((id * 31 + seq) & 511)];
    if (k.clip != clip || k.model != id) k = {clip, id, holds(m, seq, clip.get())};
    return k.holds;
}

void pose_world_into(const formats::Model& m, uint32_t seq, float time_ms, int yaw_bone, float yaw_rad, const ClipLayers* global, const LookAims* look,
                     std::vector<Mat4>& world) {
    if (clip_tracks_old().load(std::memory_order_relaxed) || bone_vis_trace()) world = pose_world(m, seq, time_ms, yaw_bone, yaw_rad, global, look);
    else pose_world_fast(m, seq, time_ms, yaw_bone, yaw_rad, global, look, world);
}

void skin_into(const formats::Model& m, const std::vector<Mat4>& world, std::vector<Mat4>& skin) {
    const size_t n = world.size();
    skin.resize(n);
    for (size_t b = 0; b < n; ++b) skin[b] = mul4(world[b], bind_matrix(m, b));
}

std::vector<Mat4> pose_world(const formats::Model& m, uint32_t seq, float time_ms, int yaw_bone, float yaw_rad,
                             const ClipLayers* global, const LookAims* look) {
    if (!clip_tracks_old().load(std::memory_order_relaxed) && !bone_vis_trace()) {
        std::vector<Mat4> out;
        pose_world_fast(m, seq, time_ms, yaw_bone, yaw_rad, global, look, out);
        return out;
    }
    size_t n = m.bones.size();
    std::vector<Mat4> world(n);
    if (n == 0) return world;

    float t = time_ms;
    if (seq < m.sequences.size()) t += float(m.sequences[seq].start_ms);

    static const bool kUiKeep = std::getenv("OMC_BONE_VIS_UI_KEEP") != nullptr;
    const bool ui_model = kUiKeep && m.name.find("\\UI\\") != std::string::npos;
    static const char* const kBoneVisTrace = bone_vis_trace();
    std::vector<Mat4> local(n);
    for (size_t b = 0; b < n; ++b) {
        const formats::M3Bone& bone = m.bones[b];
        float T[3], R[4] = {0, 0, 0, 1}, S[3] = {1, 1, 1};
        field(m, seq, bone.location, t, 3, T, global);
        field(m, seq, bone.rotation, t, 4, R, global);
        field(m, seq, bone.scale, t, 3, S, global);
        if (global)
            for (const ClipLayer& L : *global) {
                if (L.weight <= 0.0f || L.seq >= m.sequences.size()) continue;
                const float w = std::min(L.weight, 1.0f);
                const float tl = L.time_ms + float(m.sequences[L.seq].start_ms);
                const auto over = [&](const formats::M3AnimRef& a, int comps, float* v) {
                    if (a.anim_flags == 0 && !m.unflagged_tracks) return;
                    const formats::M3Track* tr = find_track(m, L.seq, a.anim_id);
                    float o[4] = {v[0], v[1], v[2], comps == 4 ? v[3] : 0.0f};
                    if (!tr || !sample(*tr, tl, a.interp, comps, o)) return;
                    if (comps == 4) {
                        const float s = v[0] * o[0] + v[1] * o[1] + v[2] * o[2] + v[3] * o[3] < 0.0f ? -1.0f : 1.0f;
                        float len = 0.0f;
                        for (int c = 0; c < 4; ++c) {
                            v[c] = v[c] + w * (s * o[c] - v[c]);
                            len += v[c] * v[c];
                        }
                        len = std::sqrt(len);
                        if (len > 1e-8f)
                            for (int c = 0; c < 4; ++c) v[c] /= len;
                        return;
                    }
                    for (int c = 0; c < comps; ++c) v[c] = v[c] + w * (o[c] - v[c]);
                };
                over(bone.location, 3, T);
                over(bone.rotation, 4, R);
                over(bone.scale, 3, S);
            }
        static const bool kBoneVis = std::getenv("OMC_NO_BONE_VISIBILITY") == nullptr;
        if (kBoneVisTrace && bone.visibility.anim_flags == 0) {
            static int told_static = 0;
            const char* want = std::getenv("OMC_BONE_VIS_MODEL");
            if (want && m.name.find(want) != std::string::npos && told_static++ < 600)
                std::fprintf(stderr, "[bonevis-static] %s parent %d model %s init %.0f\n", bone.name.c_str(), int(bone.parent), m.name.c_str(), double(bone.visibility.init[0]));
        }
        if (kBoneVis && !ui_model && bone.visibility.anim_flags != 0) {
            float V[1] = {bone.visibility.init[0]};
            field(m, seq, bone.visibility, t, 1, V, global);
            if (kBoneVisTrace) {
                static std::map<std::string, std::string> last;
                static int told = 0;
                if (told < 400 && (std::string(kBoneVisTrace) == "1" || bone.name.find(kBoneVisTrace) != std::string::npos)) {
                    const std::string clip = seq < m.sequences.size() ? m.sequences[seq].name : std::string("none");
                    const std::string now = clip + (V[0] < 0.5f ? " hidden" : " shown");
                    std::string& was = last[m.name + "/" + bone.name];
                    if (was != now) {
                        was = now;
                        ++told;
                        std::fprintf(stderr, "[bonevis] %s model %s seq %u %s t %.0f place %.3f %.3f %.3f layers %zu\n", bone.name.c_str(), m.name.c_str(), unsigned(seq), now.c_str(), double(t), double(T[0]), double(T[1]), double(T[2]), global ? global->size() : std::size_t(0));
                    }
                }
            }
            if (V[0] < 0.5f) S[0] = S[1] = S[2] = 0.0f;
        }
        local[b] = translation(T[0], T[1], T[2]) * from_quat(R[0], R[1], R[2], R[3]) *
                   scaling(S[0], S[1], S[2]);
        if (int(b) == yaw_bone && yaw_rad != 0.0f) local[b] = local[b] * rotation_z(yaw_rad);
    }
    const auto compose = [&]() {
        std::vector<char> done(n, 0);
        for (bool progress = true; progress;) {
            progress = false;
            for (size_t b = 0; b < n; ++b) {
                if (done[b]) continue;
                const int par = m.bones[b].parent;
                if (par < 0 || size_t(par) >= n) {
                    world[b] = local[b];
                    done[b] = 1;
                    progress = true;
                } else if (done[size_t(par)]) {
                    world[b] = world[size_t(par)] * local[b];
                    done[b] = 1;
                    progress = true;
                }
            }
        }
        for (size_t b = 0; b < n; ++b)
            if (!done[b]) world[b] = local[b];
    };
    compose();
    if (look && !look->empty()) apply_look_aims(m, *look, yaw_bone, yaw_rad, local, world, compose);
    return world;
}

bool posed_bounds(const formats::Model& m, int seq, float time_ms, float mn[3], float mx[3]) {
    if (m.vertex_count == 0 || m.positions.size() < std::size_t(m.vertex_count) * 3) return false;
    const std::vector<Mat4> pm = seq >= 0 ? pose(m, std::uint32_t(seq), time_ms) : std::vector<Mat4>{};
    const bool skin = !pm.empty() && m.vertex_bone_weights.size() >= std::size_t(m.vertex_count) * 4 &&
                      m.vertex_bone_indices.size() >= std::size_t(m.vertex_count) * 4;
    std::vector<std::uint32_t> vregion(m.vertex_count, 0);
    for (std::size_t ri = 0; ri < m.regions.size(); ++ri)
        for (std::uint32_t x = m.regions[ri].first_vertex;
             x < m.regions[ri].first_vertex + m.regions[ri].num_vertices && x < m.vertex_count; ++x)
            vregion[x] = std::uint32_t(ri);
    for (int c = 0; c < 3; ++c) { mn[c] = 1e30f; mx[c] = -1e30f; }
    for (std::uint32_t v = 0; v < m.vertex_count; ++v) {
        const float p[3] = {m.positions[v * 3], m.positions[v * 3 + 1], m.positions[v * 3 + 2]};
        float o[3] = {p[0], p[1], p[2]};
        if (skin) {
            o[0] = o[1] = o[2] = 0.0f;
            float wsum = 0.0f;
            const std::uint32_t base = m.regions.empty() ? 0 : m.regions[vregion[v]].first_bone_lookup;
            for (int k = 0; k < 4; ++k) {
                const float w = m.vertex_bone_weights[v * 4 + k] / 255.0f;
                if (w <= 0.0f) continue;
                const std::uint32_t look = base + m.vertex_bone_indices[v * 4 + k];
                std::uint32_t bone = look < m.bone_lookup.size() ? m.bone_lookup[look] : 0;
                if (bone >= pm.size()) bone = 0;
                const float* a = pm[bone].m.data();
                for (int c = 0; c < 3; ++c)
                    o[c] += w * (a[c] * p[0] + a[4 + c] * p[1] + a[8 + c] * p[2] + a[12 + c]);
                wsum += w;
            }
            if (wsum > 0.0f)
                for (int c = 0; c < 3; ++c) o[c] /= wsum;
            else
                for (int c = 0; c < 3; ++c) o[c] = p[c];
        }
        for (int c = 0; c < 3; ++c) {
            mn[c] = std::min(mn[c], o[c]);
            mx[c] = std::max(mx[c], o[c]);
        }
    }
    return true;
}

std::vector<Mat4> pose(const formats::Model& m, uint32_t seq, float time_ms) {
    return pose(m, seq, time_ms, -1, 0.0f);
}

std::vector<Mat4> pose(const formats::Model& m, uint32_t seq, float time_ms, int yaw_bone, float yaw_rad,
                       const ClipLayers* global, const LookAims* look) {
    std::vector<Mat4> world = pose_world(m, seq, time_ms, yaw_bone, yaw_rad, global, look);
    if (!clip_tracks_old().load(std::memory_order_relaxed)) {
        std::vector<Mat4> out;
        skin_into(m, world, out);
        return out;
    }
    size_t n = world.size();
    std::vector<Mat4> skin(n, Mat4::identity());
    for (size_t b = 0; b < n; ++b) skin[b] = world[b] * bind_matrix(m, b);
    return skin;
}

int select_sequence(const formats::Model& m, const std::vector<std::string>& tokens,
                    uint64_t seed) {
    int best_extra = -1;
    std::vector<int> cands;
    for (size_t i = 0; i < m.sequences.size(); ++i) {
        std::vector<std::string> t = tokenize(m.sequences[i].name);
        if (!has_all(t, tokens)) continue;
        int extra = int(t.size()) - int(tokens.size());
        static const bool kNumberPickOld = std::getenv("OMC_ANIM_NUMBER_PICK_OLD") != nullptr;
        if (!kNumberPickOld) {
            int named = 0, numbered = 0;
            for (const std::string& tok : t) {
                if (std::find(tokens.begin(), tokens.end(), tok) != tokens.end()) continue;
                if (tok.find_first_not_of("0123456789") == std::string::npos) numbered = 1;
                else ++named;
            }
            extra = 2 * named + numbered;
        }
        if (best_extra < 0 || extra < best_extra) { best_extra = extra; cands.clear(); }
        if (extra == best_extra) cands.push_back(int(i));
    }
    if (cands.empty()) return -1;
    if (cands.size() == 1) return cands[0];
    uint64_t total = 0;
    for (int i : cands) total += (m.sequences[i].frequency ? m.sequences[i].frequency : 1);
    seed ^= seed >> 33; seed *= 0xff51afd7ed558ccdULL; seed ^= seed >> 33;
    uint64_t pick = total ? seed % total : 0;
    for (int i : cands) {
        uint64_t w = m.sequences[i].frequency ? m.sequences[i].frequency : 1;
        if (pick < w) return i;
        pick -= w;
    }
    return cands[0];
}

bool warp_build_phase(const formats::Model& m, double progress, double total_ms, int& seq, float& time_ms) {
    static const bool kOld = std::getenv("OMC_WARPIN_PHASES_OLD") != nullptr;
    if (kOld) return false;
    const int s0 = select_sequence(m, {"Build", "Start"});
    const int s1 = select_sequence(m, {"Stand", "Build"});
    const int s2 = select_sequence(m, {"Build", "End"});
    if (s0 < 0 || s1 < 0 || s2 < 0 || s0 == s1 || s1 == s2 || s0 == s2 || !(total_ms > 0.0)) return false;
    double p = progress;
    if (!(p >= 0.0)) p = 0.0;
    if (p > 1.0) p = 1.0;
    const double el = p * total_ms;
    const double l0 = m.sequences[std::size_t(s0)].length_ms();
    const double l1 = m.sequences[std::size_t(s1)].length_ms();
    const double l2 = m.sequences[std::size_t(s2)].length_ms();
    const double end_at = std::max(total_ms - l2, std::min(l0, total_ms * 0.5));
    if (el < std::min(l0, end_at)) {
        seq = s0;
        time_ms = float(el);
    } else if (el >= end_at) {
        seq = s2;
        time_ms = float(std::min(el - end_at, l2));
    } else {
        seq = s1;
        time_ms = l1 > 0.0 ? float(std::fmod(el - l0, l1)) : 0.0f;
    }
    return true;
}

VariationTakes variation_takes(const formats::Model& m, const std::string& token) {
    VariationTakes v;
    for (size_t i = 0; i < m.sequences.size(); ++i) {
        std::vector<std::string> t = tokenize(m.sequences[i].name);
        bool named = false, other = false;
        for (const std::string& s : t) {
            if (s == token) named = true;
            else if (s.find_first_not_of("0123456789") != std::string::npos) other = true;
        }
        if (!named || other) continue;
        v.cands.push_back(int(i));
        v.total += m.sequences[i].frequency ? m.sequences[i].frequency : 1;
    }
    return v;
}

int select_variation(const formats::Model& m, const std::string& token, uint64_t seed, double clock_ms, float* time_ms) {
    VariationWalk walk;
    return select_variation(m, variation_takes(m, token), seed, clock_ms, time_ms, walk);
}

int select_variation(const formats::Model& m, const VariationTakes& takes, uint64_t seed, double clock_ms, float* time_ms,
                     VariationWalk& walk) {
    constexpr uint64_t kMaxLoops = 100000;
    if (time_ms) *time_ms = 0.0f;
    if (takes.cands.empty()) return -1;
    const std::vector<int>& cands = takes.cands;
    const uint64_t total = takes.total;
    const double clock = clock_ms > 0.0 ? clock_ms : 0.0;
    uint64_t loop = 0;
    double consumed = 0.0;
    if (walk.valid && walk.seed == seed && clock >= walk.clock_ms) {
        loop = walk.loop;
        consumed = walk.consumed_ms;
    }
    double t = clock - consumed;
    int seq = cands[0];
    bool stopped = false;
    for (; loop < kMaxLoops; ++loop) {
        uint64_t h = seed + loop * 0x9E3779B97F4A7C15ULL;
        h ^= h >> 33; h *= 0xff51afd7ed558ccdULL; h ^= h >> 33; h *= 0xc4ceb9fe1a85ec53ULL; h ^= h >> 33;
        uint64_t pick = h % total;
        seq = cands[0];
        for (int i : cands) {
            const uint64_t w = m.sequences[i].frequency ? m.sequences[i].frequency : 1;
            if (pick < w) { seq = i; break; }
            pick -= w;
        }
        const double len = double(m.sequences[size_t(seq)].length_ms());
        if (len <= 0.0 || t < len) { stopped = true; break; }
        t -= len;
        consumed += len;
    }
    walk.valid = stopped;
    walk.seed = seed;
    walk.clock_ms = clock;
    walk.loop = loop;
    walk.consumed_ms = consumed;
    if (time_ms) *time_ms = float(t);
    return seq;
}

int select_take(const formats::Model& m, int seq, uint64_t seed, uint32_t loop) {
    if (seq < 0 || size_t(seq) >= m.sequences.size()) return seq;
    auto words = [](const std::string& name) {
        std::vector<std::string> out;
        for (const std::string& s : tokenize(name))
            if (s.find_first_not_of("0123456789") != std::string::npos) out.push_back(s);
        std::sort(out.begin(), out.end());
        return out;
    };
    const std::vector<std::string> own = words(m.sequences[size_t(seq)].name);
    std::vector<int> cands;
    uint64_t total = 0;
    for (size_t i = 0; i < m.sequences.size(); ++i) {
        if (words(m.sequences[i].name) != own) continue;
        cands.push_back(int(i));
        total += m.sequences[i].frequency ? m.sequences[i].frequency : 1;
    }
    if (cands.size() < 2 || total == 0) return seq;
    uint64_t h = seed + uint64_t(loop) * 0x9E3779B97F4A7C15ULL;
    h ^= h >> 33; h *= 0xff51afd7ed558ccdULL; h ^= h >> 33; h *= 0xc4ceb9fe1a85ec53ULL; h ^= h >> 33;
    uint64_t pick = h % total;
    for (int i : cands) {
        const uint64_t w = m.sequences[i].frequency ? m.sequences[i].frequency : 1;
        if (pick < w) return i;
        pick -= w;
    }
    return seq;
}

void collect_events(const formats::Model& m, uint32_t seq, float t0, float t1,
                    std::vector<formats::M3Event>& out) {
    if (seq >= m.sequences.size()) return;
    const float start = float(m.sequences[seq].start_ms);
    for (const formats::M3Event& e : m.events_for_sequence(seq)) {
        float local = float(e.time_ms);
        if (local >= start) local -= start;
        if (local > t0 && local <= t1) out.push_back(e);
    }
}

int attachment_index(const formats::Model& m, const std::string& name) {
    static const bool kQueryOld = std::getenv("OMC_ATTACH_QUERY_OLD") != nullptr;
    if (!kQueryOld) return data::find_attach(m.attachments, name);
    auto lower = [](std::string s) {
        for (char& c : s)
            if (c >= 'A' && c <= 'Z') c = char(c + 32);
        return s;
    };
    const std::string q = lower(name);
    for (size_t i = 0; i < m.attachments.size(); ++i)
        if (lower(m.attachments[i].name) == q) return int(i);
    for (size_t i = 0; i < m.attachments.size(); ++i)
        if (lower(m.attachments[i].name).find(q) != std::string::npos) return int(i);
    return -1;
}

bool attachment_transform(const formats::Model& m, const std::string& name, uint32_t seq,
                          float time_ms, Mat4& out) {
    int ai = attachment_index(m, name);
    if (ai < 0) return false;
    static const bool kWholePose = std::getenv("OMC_ATTACH_QUERY_OLD") != nullptr;
    if (!kWholePose) {
        HostPose host;
        host.model = &m;
        host.seq = int(seq);
        host.time_ms = time_ms;
        return point_transform(host, ai, out);
    }
    uint32_t bone = m.attachments[size_t(ai)].bone;
    std::vector<Mat4> world = pose_world(m, seq, time_ms);
    if (bone >= world.size()) return false;
    out = world[bone];
    return true;
}

static const formats::M3Track* find_layered(const formats::Model& m, uint32_t seq, uint32_t anim_id, float& t,
                                            const ClipLayers* global) {
    if (const formats::M3Track* tr = find_track(m, seq, anim_id)) return tr;
    if (global)
        for (const ClipLayer& L : *global)
            if (const formats::M3Track* tr = L.weight <= 0.0f ? find_track(m, L.seq, anim_id) : nullptr) {
                t = L.time_ms;
                return tr;
            }
    return nullptr;
}

void animated_layer_field(const formats::Model& model, uint32_t seq, uint16_t interp, uint16_t flags, uint32_t anim_id,
                          float time_ms, int comps, const float* fallback, float* out, const ClipLayers* global) {
    for (int c = 0; c < comps; ++c) out[c] = fallback[c];
    if (flags == 0) return;
    const formats::M3Track* tr = find_layered(model, seq, anim_id, time_ms, global);
    if (!tr) return;
    float v[4] = {0, 0, 0, 0};
    if (!sample(*tr, time_ms, interp, comps, v)) return;
    for (int c = 0; c < comps; ++c) out[c] = v[c];
}

float emissive_uv_spin(const formats::Model& model, int material, int seq, float time_ms, const ClipLayers* global) {
    static const bool kOld = std::getenv("OMC_EMIS_UV_SPIN_OLD") != nullptr;
    static const bool kStillOld = std::getenv("OMC_EMIS_UV_STILL_OLD") != nullptr;
    if (kOld || (kStillOld && seq < 0) || material < 0 || std::size_t(material) >= model.materials.size()) return 0.0f;
    for (const formats::M3Layer& L : model.materials[std::size_t(material)].layers) {
        if (L.usage != "Emissive") continue;
        if (kStillOld && L.anim.uv_angle_flags == 0) return 0.0f;
        float ang[3] = {L.anim.uv_angle[0], L.anim.uv_angle[1], L.anim.uv_angle[2]};
        animated_layer_field(model, std::uint32_t(seq), L.anim.uv_angle_interp, L.anim.uv_angle_flags, L.anim.uv_angle_id, time_ms, 3, L.anim.uv_angle, ang,
                             global);
        return std::isfinite(ang[2]) ? ang[2] : 0.0f;
    }
    return 0.0f;
}

LayerBurst layer_burst(const formats::Model& model, const formats::M3Particle& p, const ClipLayers& layers, float life_ms) {
    LayerBurst out;
    if (!p.burst_flags) return out;
    formats::M3AnimRef ref;
    ref.interp = p.burst_interp;
    ref.anim_flags = p.burst_flags;
    ref.anim_id = p.burst_id;
    for (const ClipLayer& L : layers) {
        if (L.seq >= model.sequences.size() || L.weight > 0.0f) continue;
        const float len = float(model.sequences[L.seq].length_ms());
        if (len <= 0.0f) continue;
        float peak = 0.0f, first = -1.0f;
        constexpr int kSteps = 64;
        for (int k = 0; k <= kSteps; ++k) {
            const float tb = len * float(k) / float(kSteps);
            const float v = animated_scalar(model, L.seq, ref, tb, 0.0f);
            if (v >= 0.5f && first < 0.0f) first = tb;
            peak = std::max(peak, v);
        }
        if (first < 0.0f || peak < 0.5f || L.time_ms < first || L.time_ms - first >= life_ms) continue;
        out.fire = true;
        out.age_ms = L.time_ms - first;
        out.count = std::min(int(peak + 0.5f), formats::particle_cap(p));
        out.seq = L.seq;
        return out;
    }
    return out;
}

float animated_scalar(const formats::Model& model, uint32_t seq, const formats::M3AnimRef& ref,
                      float time_ms, float fallback, const ClipLayers* global) {
    if (ref.anim_flags == 0) return fallback;
    const formats::M3Track* tr = find_layered(model, seq, ref.anim_id, time_ms, global);
    if (!tr) return fallback;
    float v = 0.0f;
    if (!sample(*tr, time_ms, ref.interp, 1, &v)) return fallback;
    return v;
}

float particle_emission_speed(const formats::Model& model, uint32_t seq, const formats::M3Particle& p, float birth_ms, float u,
                              const ClipLayers* global) {
    static const bool kOld = std::getenv("OMC_PAR_SPEED_ANIM_OLD") != nullptr;
    float s1 = p.emission_speed, s2 = p.emission_speed2;
    if (!kOld) {
        formats::M3AnimRef r1;
        r1.interp = p.speed_interp;
        r1.anim_flags = p.speed_flags;
        r1.anim_id = p.speed_id;
        r1.init[0] = s1;
        formats::M3AnimRef r2;
        r2.interp = p.speed2_interp;
        r2.anim_flags = p.speed2_flags;
        r2.anim_id = p.speed2_id;
        r2.init[0] = s2;
        s1 = animated_scalar(model, seq, r1, birth_ms, s1, global);
        s2 = animated_scalar(model, seq, r2, birth_ms, s2, global);
    }
    return formats::particle_speed_at(p, s1, s2, u);
}

}
