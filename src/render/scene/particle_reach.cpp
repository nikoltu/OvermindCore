#include "particle_build.hpp"

namespace omc::render {

namespace {

struct ModelReach {
    std::weak_ptr<const std::uint64_t> alive;
    const void* bones = nullptr;
    std::size_t bone_count = 0;
    bool known = false;
    std::vector<float> reach, scale;
    std::unordered_map<std::uint32_t, float> tracks;
};

ModelReach measured(const formats::Model& m) {
    ModelReach r;
    r.alive = m.identity.watch();
    r.bones = m.bones.data();
    r.bone_count = m.bones.size();
    r.known = bone_reaches(m, r.reach, r.scale);
    for (const formats::M3Particle& pe : m.particles) {
        if (pe.speed_flags) r.tracks[pe.speed_id] = 0.0f;
        if (pe.speed2_flags) r.tracks[pe.speed2_id] = 0.0f;
        if (pe.area_radius_flags) r.tracks[pe.area_radius_id] = 0.0f;
    }
    for (const formats::M3STC& c : m.stc)
        for (std::size_t k = 0; k < c.anim_ids.size() && k < c.anim_refs.size(); ++k) {
            const auto it = r.tracks.find(c.anim_ids[k]);
            const std::uint32_t slot = c.anim_refs[k] >> 16, at = c.anim_refs[k] & 0xFFFF;
            if (it == r.tracks.end() || slot >= std::size(c.sd) || at >= c.sd[slot].size()) continue;
            for (const float v : c.sd[slot][at].values) it->second = std::max(it->second, std::fabs(v));
        }
    return r;
}

const ModelReach& reach_of(const formats::Model& m) {
    thread_local std::unordered_map<std::uint64_t, ModelReach> kept;
    const std::uint64_t id = m.identity.value();
    const auto it = kept.find(id);
    if (it != kept.end() && it->second.bones == m.bones.data() && it->second.bone_count == m.bones.size()) return it->second;
    if (kept.size() >= 2048)
        for (auto at = kept.begin(); at != kept.end();) at = at->second.alive.expired() ? kept.erase(at) : std::next(at);
    return kept[id] = measured(m);
}

float most_grown(const Mat4& world) {
    const float* w = world.m.data();
    const auto along = [w](int a, int b) { return w[a] * w[b] + w[a + 1] * w[b + 1] + w[a + 2] * w[b + 2]; };
    const float widest = std::max({along(0, 0), along(4, 4), along(8, 8)});
    const float lean = std::max({std::fabs(along(0, 4)), std::fabs(along(0, 8)), std::fabs(along(4, 8))});
    return std::sqrt(widest) * (lean <= 1e-4f * widest ? 1.001f : 1.7321f);
}

float whole(const float (&v)[3]) { return std::fabs(v[0]) + std::fabs(v[1]) + std::fabs(v[2]); }

bool with_track(const ModelReach& r, std::uint16_t flags, std::uint32_t id, float& most) {
    if (!flags) return true;
    const auto it = r.tracks.find(id);
    if (it == r.tracks.end()) return false;
    most = std::max(most, it->second);
    return true;
}

}

bool ParticleFrame::outside_picture(const Vec3& middle, float radius) const {
    const float* m = clip.m.data();
    const auto at = [&](float a, float b, float c, float d) { return a * middle.x + b * middle.y + c * middle.z + d; };
    const auto length = [](float a, float b, float c) { return std::sqrt(a * a + b * b + c * c); };
    const float wide = std::fabs(at(m[3], m[7], m[11], m[15])) + radius * length(m[3], m[7], m[11]);
    const float slack = 0.002f * wide + 2e-3f;
    const auto beyond = [&](float a, float b, float c, float d) { return at(a, b, c, d) + radius * length(a, b, c) < -slack; };
    for (std::size_t k = 0; k < 3; ++k) {
        const float a = m[k], b = m[4 + k], c = m[8 + k], d = m[12 + k];
        if (k < 2 ? beyond(m[3] + a, m[7] + b, m[11] + c, m[15] + d) : beyond(a, b, c, d)) return true;
        if (beyond(m[3] - a, m[7] - b, m[11] - c, m[15] - d)) return true;
    }
    return false;
}

bool particles_unseen(const ParticleFrame& pf, const SceneInstance& inst) {
    static const bool kOld = std::getenv("OMC_PARTICLE_UNSEEN_OLD") != nullptr || std::getenv("OMC_PARTICLE_PLANE_SCALE") != nullptr ||
                             std::getenv("OMC_PARTICLE_PLANE_FRAME") != nullptr || std::getenv("OMC_PARTICLE_SIZE_SCALE") != nullptr || std::getenv("OMC_PAR_FLAT_MAT") != nullptr;
    if (kOld || pf.switches.cull_old || !pf.switches.scale || inst.trail_id != 0 || inst.beam_bone >= 0 || inst.reach_tip_bone >= 0 || inst.path_speed > 0.0f) return false;
    const formats::Model& m = *inst.model;
    const ModelReach& r = reach_of(m);
    if (!r.known) return false;
    float turned = 0.0f, fallen = 0.0f;
    for (const formats::M3Particle& pe : m.particles) {
        float speed = std::max(std::fabs(pe.emission_speed), std::fabs(pe.emission_speed2)), radius = std::fabs(pe.area_radius);
        if (!with_track(r, pe.speed_flags, pe.speed_id, speed) || !with_track(r, pe.speed2_flags, pe.speed2_id, speed) ||
            !with_track(r, pe.area_radius_flags, pe.area_radius_id, radius))
            return false;
        const float life = std::max(std::max(pe.lifetime, pe.lifetime2), 0.0f);
        const float size = std::max({std::fabs(pe.size_start), std::fabs(pe.size_mid), std::fabs(pe.size_end), std::fabs(pe.size2[0]), std::fabs(pe.size2[1]), std::fabs(pe.size2[2])});
        const float around = whole(pe.area_size) + whole(pe.cutout_size) + 2.0f * radius + speed * life + size * (2.0f + std::fabs(pe.length_width));
        if (!std::isfinite(around)) return false;
        const bool boned = pe.bone < r.reach.size();
        turned = std::max(turned, (boned ? r.reach[pe.bone] : 0.0f) + (boned ? r.scale[pe.bone] : 1.0f) * around);
        fallen = std::max(fallen, 0.5f * std::fabs(pe.z_accel) * life * life);
    }
    const float away = most_grown(inst.world) * turned * 1.01f + fallen + 0.01f;
    return away < 1e6f && pf.outside_picture(Vec3{inst.world.m[12], inst.world.m[13], inst.world.m[14]}, away);
}

}
