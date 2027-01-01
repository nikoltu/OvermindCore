#include "clip_blend.hpp"
#include "particle_build.hpp"
#include "particle_curve.hpp"

#include <functional>
#include <shared_mutex>
#include <unordered_map>

namespace omc::render {

namespace {

bool birth_shelf_old() {
    static const bool old = std::getenv("OMC_BIRTH_SHELF_OLD") != nullptr;
    return old;
}

struct BirthPoseKey {
    std::uint64_t model;
    const void* bones;
    std::size_t nbones;
    std::uint32_t seq;
    int q;
    bool operator==(const BirthPoseKey& o) const {
        return model == o.model && bones == o.bones && nbones == o.nbones && seq == o.seq && q == o.q;
    }
};
struct BirthPoseKeyHash {
    std::size_t operator()(const BirthPoseKey& k) const {
        std::size_t h = std::hash<std::uint64_t>()(k.model) ^ (std::hash<const void*>()(k.bones) << 1);
        h = h * 1000003u ^ k.nbones;
        h = h * 1000003u ^ std::size_t(k.seq);
        h = h * 1000003u ^ std::size_t(std::uint32_t(k.q));
        return h;
    }
};
using BirthPose = std::shared_ptr<const std::vector<Mat4>>;

struct BirthShelf {
    using Poses = std::unordered_map<BirthPoseKey, BirthPose, BirthPoseKeyHash>;
    std::shared_mutex lock;
    Poses fresh, aged;
};

BirthPose birth_pose_shelved(const formats::Model& m, const BirthPoseKey& key, float tq, double& misses) {
    constexpr std::size_t kShelves = 16, kFresh = 256;
    static std::array<BirthShelf, kShelves> shelves;
    BirthShelf& s = shelves[(BirthPoseKeyHash()(key) * 0x9E3779B97F4A7C15ull) >> 60];
    BirthPose pose;
    {
        const std::shared_lock<std::shared_mutex> hold(s.lock);
        if (const auto it = s.fresh.find(key); it != s.fresh.end()) return it->second;
        if (const auto it = s.aged.find(key); it != s.aged.end()) pose = it->second;
    }
    if (!pose) {
        misses += 1;
        pose = std::make_shared<const std::vector<Mat4>>(pose_world(m, key.seq, tq));
    }
    BirthShelf::Poses gone;
    const std::unique_lock<std::shared_mutex> hold(s.lock);
    if (s.fresh.size() >= kFresh) {
        gone.swap(s.aged);
        s.aged.swap(s.fresh);
    }
    return s.fresh.emplace(key, std::move(pose)).first->second;
}

BirthPose birth_pose_cached(const formats::Model& m, std::uint32_t seq, int q, float tq, double& misses) {
    static std::shared_mutex lock;
    static std::unordered_map<BirthPoseKey, BirthPose, BirthPoseKeyHash> cache;
    const BirthPoseKey key{SceneRenderer::model_key(m), m.bones.data(), m.bones.size(), seq, q};
    if (!birth_shelf_old()) return birth_pose_shelved(m, key, tq, misses);
    {
        const std::shared_lock<std::shared_mutex> hold(lock);
        if (const auto it = cache.find(key); it != cache.end()) return it->second;
    }
    misses += 1;
    auto made = std::make_shared<const std::vector<Mat4>>(pose_world(m, seq, tq));
    const std::unique_lock<std::shared_mutex> hold(lock);
    if (cache.size() >= 8192) cache.clear();
    return cache.emplace(key, std::move(made)).first->second;
}

const std::vector<Mat4>& birth_pose_near(const formats::Model& m, std::uint32_t seq, int q, float tq, double& misses) {
    struct Near {
        BirthPoseKey key{};
        BirthPose pose;
    };
    static thread_local std::array<Near, 256> near;
    const BirthPoseKey key{SceneRenderer::model_key(m), m.bones.data(), m.bones.size(), seq, q};
    Near& n = near[(BirthPoseKeyHash()(key) * 0x9E3779B97F4A7C15ull) >> 56];
    if (!n.pose || !(n.key == key)) n = {key, birth_pose_cached(m, seq, q, tq, misses)};
    return *n.pose;
}

struct PointState {
    PointState(int k, const EmitterBasis& basis) : i(k), at(basis) {}

    int i;
    float u1, u2, u3;
    bool is_burst;
    float birth_at = -1.0f, burst_ms = -1.0f, life, speed, age, life01;
    EmitterBasis at;
    Vec3 dir, c, spawn;
    float size, ur, ur2;
    float rgb[3];
    float fade, spin_c, spin_s, gain;
};

struct QuadAxes {
    Vec3 a{0, 0, 0}, b{0, 0, 0}, mid;
};

constexpr float corner[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};

}

static bool point_birth(const ParticleSource& src, const Emitter& em, PointState& p) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Particle& pe = em.pe;
    float lb = pe.lifetime;
    if (particle_switches().range && pe.rand_life2 && pe.lifetime2 > 0.0f) {
        float ua, ub, uc;
        particle_rng(em.uid ^ 0x9e3779b9u, p.i, ua, ub, uc);
        lb += (pe.lifetime2 - pe.lifetime) * ua;
    }
    const float age_b = em.age_at(p.u1 * lb, lb);
    float birth_ms = inst.time_ms - age_b * 1000.0f * em.pace;
    float birth_h = em.rate.htime - age_b * 1000.0f * em.pace;
    if (em.rate.hlayer && birth_h < 0.0f) {
        if (em.rate.h_one_shot) return false;
        if (em.rate.h_len > 0.0f) birth_h = std::fmod(birth_h, em.rate.h_len) + em.rate.h_len;
    }
    if (birth_ms < 0.0f) {
        if (em.rate.one_shot && !em.rate.hlayer) return false;
        if (em.rate.clip_len_ms > 0.0f) birth_ms = std::fmod(birth_ms, em.rate.clip_len_ms) + em.rate.clip_len_ms;
        if (em.rate.hlayer && birth_ms < 0.0f) birth_ms = 0.0f;
    }
    if (!em.rate.hlayer) birth_h = birth_ms;
    if (pe.rate_anim_flags && em.rate.rate_max > 0.0f) {
        float k1, k2, k3;
        particle_rng(em.uid ^ 0x27d4eb2fu, p.i, k1, k2, k3);
        const float rb = animated_scalar(m, em.rate.hseq, em.rate.rate_ref, birth_h, pe.emission_rate);
        if (k1 >= rb / em.rate.rate_max) return false;
    }
    p.birth_at = birth_ms;
    return true;
}

static std::map<int, std::vector<Mat4>>::iterator pose_at_birth(ParticleSource& src, const Emitter& em, int q) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    static const bool kBirthUncached = std::getenv("OMC_PAR_BIRTH_POSE_UNCACHED") != nullptr;
    const float tq = (float(q) + 0.5f) * 33.333f;
    static const bool kBirthGlobalOld = std::getenv("OMC_PAR_BIRTH_GLOBAL_OLD") != nullptr;
    const ClipLayers* now_layers = kBirthGlobalOld ? nullptr : glayers(inst);
    if (now_layers) {
        float age = src.time - tq;
        if (age < 0.0f && em.rate.clip_len_ms > 0.0f) age += em.rate.clip_len_ms;
        if (age < 0.0f) age = 0.0f;
        ClipLayers then = *now_layers;
        for (ClipLayer& L : then) {
            const float len = L.seq < m.sequences.size() ? float(m.sequences[L.seq].length_ms()) : 0.0f;
            float t = L.time_ms - age;
            if (len > 0.0f) {
                t = std::fmod(t, len);
                if (t < 0.0f) t += len;
            } else if (t < 0.0f) {
                t = 0.0f;
            }
            L.time_ms = t;
        }
        src.out.poses_birth += 1;
        return src.birth_pose.emplace(q, instance_bones_world(inst, pose_world(m, src.seq, tq, -1, 0.0f, &then))).first;
    } else if (kBirthUncached) {
        src.out.poses_birth += 1;
        return src.birth_pose.emplace(q, instance_bones_world(inst, pose_world(m, src.seq, tq))).first;
    } else {
        const std::shared_ptr<const std::vector<Mat4>> local = birth_pose_cached(m, src.seq, q, tq, src.out.poses_birth);
        return src.birth_pose.emplace(q, instance_bones_world(inst, *local)).first;
    }
}

static bool one_bone_at_birth(const SceneInstance& inst) {
    static const bool kOld = std::getenv("OMC_PARTICLE_BIRTH_BONE_OLD") != nullptr || std::getenv("OMC_PAR_BIRTH_POSE_UNCACHED") != nullptr;
    static const bool kBirthGlobalOld = std::getenv("OMC_PAR_BIRTH_GLOBAL_OLD") != nullptr;
    return !kOld && (kBirthGlobalOld || !glayers(inst)) && inst.beam_bone < 0 && inst.reach_tip_bone < 0;
}

static bool undo(const Mat4& a, Mat4& out) {
    const Vec3 x{a.m[0], a.m[1], a.m[2]}, y{a.m[4], a.m[5], a.m[6]}, z{a.m[8], a.m[9], a.m[10]}, at{a.m[12], a.m[13], a.m[14]};
    const Vec3 rows[3] = {cross(y, z), cross(z, x), cross(x, y)};
    const float size = dot(x, rows[0]);
    if (!(std::fabs(size) > 1e-12f)) return false;
    out = Mat4::identity();
    for (int r = 0; r < 3; ++r) {
        out.m[std::size_t(r)] = rows[r].x / size;
        out.m[std::size_t(4 + r)] = rows[r].y / size;
        out.m[std::size_t(8 + r)] = rows[r].z / size;
        out.m[std::size_t(12 + r)] = -dot(rows[r], at) / size;
    }
    return true;
}

static bool hangs_on(const formats::Model& m, std::size_t bone, int part) {
    int b = int(bone);
    for (std::size_t hops = 0; b >= 0 && std::size_t(b) < m.bones.size() && hops <= m.bones.size(); ++hops) {
        if (b == part) return true;
        b = m.bones[std::size_t(b)].parent;
    }
    return false;
}

static const Mat4* turret_turn(ParticleSource& src, std::size_t bone) {
    const SceneInstance& inst = src.inst;
    if (std::size_t(inst.turret_bone) >= src.bw.size() || !hangs_on(src.m, bone, inst.turret_bone)) return nullptr;
    if (src.turns.empty()) {
        const Mat4& at = src.bw[std::size_t(inst.turret_bone)];
        Mat4 back;
        src.turns.push_back(undo(at, back) ? at * rotation_z(inst.turret_yaw) * back : Mat4::identity());
    }
    return &src.turns[0];
}

static const Mat4* turn_of(ParticleSource& src, std::size_t bone) {
    const SceneInstance& inst = src.inst;
    const bool turns = inst.turret_bone >= 0 && inst.turret_yaw != 0.0f;
    if ((!turns && inst.look.empty()) || turret_lamp_old()) return nullptr;
    if (inst.look.empty()) return turret_turn(src, bone);
    if (src.turns.empty()) {
        const std::vector<Mat4> still = instance_bones_world(inst, pose_world(src.m, src.seq, src.time, -1, 0.0f, glayers(inst)));
        src.turns = instance_bones_world(inst, pose_world(src.m, src.seq, src.time, inst.turret_bone, inst.turret_yaw, glayers(inst), &inst.look));
        for (std::size_t b = 0; b < src.turns.size() && b < still.size(); ++b) {
            Mat4 back;
            src.turns[b] = undo(still[b], back) ? src.turns[b] * back : Mat4::identity();
        }
    }
    return bone < src.turns.size() ? &src.turns[bone] : nullptr;
}

static void set_basis(const ParticleFrame& pf, ParticleSource& src, std::size_t bone, const Mat4& born, PointState& p) {
    const Mat4* const turn = turn_of(src, bone);
    p.at.set(pf, turn ? *turn * born : born);
}

static void point_basis(const ParticleFrame& pf, ParticleSource& src, const Emitter& em, PointState& p) {
    const formats::M3Particle& pe = em.pe;
    const int q = int(p.birth_at / 33.333f);
    if (one_bone_at_birth(src.inst) && !birth_shelf_old()) {
        const std::vector<Mat4>& bones = birth_pose_near(src.m, src.seq, q, (float(q) + 0.5f) * 33.333f, src.out.poses_birth);
        if (pe.bone < bones.size()) set_basis(pf, src, pe.bone, src.inst.world * bones[pe.bone], p);
        return;
    }
    if (one_bone_at_birth(src.inst)) {
        auto kept = src.birth_local.find(q);
        if (kept == src.birth_local.end()) kept = src.birth_local.emplace(q, birth_pose_cached(src.m, src.seq, q, (float(q) + 0.5f) * 33.333f, src.out.poses_birth)).first;
        if (pe.bone < kept->second->size()) set_basis(pf, src, pe.bone, src.inst.world * (*kept->second)[pe.bone], p);
        return;
    }
    auto bp = src.birth_pose.find(q);
    if (bp == src.birth_pose.end()) bp = pose_at_birth(src, em, q);
    if (pe.bone < bp->second.size()) set_basis(pf, src, pe.bone, bp->second[pe.bone], p);
}

static bool point_age(const ParticleSource& src, const Emitter& em, PointState& p) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Particle& pe = em.pe;
    p.life = pe.lifetime;
    p.speed = pe.emission_speed;
    if (particle_switches().range) {
        float ua, ub, uc;
        particle_rng(em.uid ^ 0x9e3779b9u, p.i, ua, ub, uc);
        if (pe.rand_life2 && pe.lifetime2 > 0.0f) p.life += (pe.lifetime2 - pe.lifetime) * ua;
        if (pe.rand_speed2) p.speed += (pe.emission_speed2 - pe.emission_speed) * ub;
    }
    float phase = p.u1 * p.life;
    p.age = em.age_at(phase, p.life);
    if (p.age < 0.0f) p.age += p.life;
    if (p.is_burst) {
        float since = p.burst_ms >= 0.0f ? p.burst_ms : inst.time_ms - em.rate.burst_t;
        if (since < 0.0f && em.run_s >= 0.0 && inst.looped > 0 && em.rate.clip_len_ms > 0.0f) since += em.rate.clip_len_ms;
        p.age = since * 0.001f / em.pace;
        if (p.age < 0.0f || p.age >= p.life) return false;
        if ((pe.flags & formats::kParSimulateOnInit) != 0 && inst.alive_ms >= 0.0f) {
            const float born_alive_ms = inst.alive_ms - since / std::max(inst.clip_rate, 1e-3f);
            const float prewarm_ms = std::max(pe.lifetime, pe.lifetime2) * 1000.0f;
            if (born_alive_ms < prewarm_ms) return false;
        }
    }
    const float born_ago_ms = p.burst_ms >= 0.0f ? p.burst_ms : p.age * 1000.0f * em.pace;
    if (em.since_ms >= 0.0f && born_ago_ms > em.since_ms) return false;
    if (inst.clip_tail) {
        if (inst.time_ms - born_ago_ms > inst.emit_end_ms) return false;
    } else if (inst.emit_end_ms >= 0.0f) {
        const float born = p.burst_ms >= 0.0f ? inst.time_ms - p.burst_ms : em.rate.burst_mode ? em.rate.burst_t : p.birth_at >= 0.0f ? p.birth_at : inst.time_ms - p.age * 1000.0f;
        if (born > inst.emit_end_ms) return false;
    }
    static const bool kBornAfterOld = std::getenv("OMC_PAR_BORN_AFTER_OLD") != nullptr;
    if (!kBornAfterOld && !p.is_burst && inst.alive_ms >= 0.0f && (pe.flags & formats::kParSimulateOnInit) == 0 && p.age * 1000.0f > inst.alive_ms) return false;
    p.life01 = p.age / p.life;
    if ((pe.speed_flags || pe.speed2_flags) && inst.seq >= 0) {
        float tb = p.birth_at >= 0.0f ? p.birth_at : inst.time_ms - p.age * 1000.0f;
        if (tb < 0.0f && !em.rate.one_shot && em.rate.clip_len_ms > 0.0f) tb = std::fmod(tb, em.rate.clip_len_ms) + em.rate.clip_len_ms;
        if (tb < 0.0f) tb = 0.0f;
        float ua, ub, uc;
        particle_rng(em.uid ^ 0x9e3779b9u, p.i, ua, ub, uc);
        p.speed = particle_emission_speed(m, src.seq, pe, tb, particle_switches().range ? ub : 0.0f, glayers(inst));
    }
    return true;
}

static bool point_path(const ParticleFrame& pf, const ParticleSource& src, const Emitter& em, PointState& p) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Particle& pe = em.pe;
    if (inst.trail_id && pe.trailing) p.at.origin = pf.sr.trail_origin(em.trail_key, inst.trail_time_s, p.age, em.now.origin);
    if (inst.path_ended_s > 0.0f && (!pe.trailing_flag || p.age < inst.path_ended_s)) return false;
    if (inst.path_speed > 0.0f && pe.trailing_flag) {
        const Vec3 back{inst.path_from.x - em.now.origin.x, inst.path_from.y - em.now.origin.y, inst.path_from.z - em.now.origin.z};
        const float flown = std::sqrt(dot(back, back)), d = inst.path_speed * (p.age - inst.path_ended_s);
        if (pf.env.shot_trace && inst.path_speed > 0.0f) {
            static int told = 0;
            if (told++ < 60)
                std::fprintf(stderr, "[shotpath] addflags 0x%x emitter %zu type %u particle %d speed %.2f flown %.2f age %.3f life %.3f n %d kept %d now %.2f %.2f %.2f from %.2f %.2f %.2f\n", unsigned(pe.additional_flags), std::size_t(&pe - m.particles.data()), unsigned(pe.ptype), p.i,
                             double(inst.path_speed), double(flown), double(p.age), double(p.life), em.rate.n, int(d <= flown + 1e-3f), double(em.now.origin.x), double(em.now.origin.y), double(em.now.origin.z),
                             double(inst.path_from.x), double(inst.path_from.y), double(inst.path_from.z));
        }
        if (d > flown + 1e-3f) return false;
        if (flown > 1e-4f) p.at.origin = {em.now.origin.x + back.x * d / flown, em.now.origin.y + back.y * d / flown, em.now.origin.z + back.z * d / flown};
    }
    return true;
}

static Vec3 turn(Vec3 v, Vec3 about, float a) {
    const float ca = std::cos(a), sa = std::sin(a);
    Vec3 cr = cross(about, v);
    const float d = dot(about, v) * (1.0f - ca);
    return Vec3{v.x * ca + cr.x * sa + about.x * d, v.y * ca + cr.y * sa + about.y * d,
                v.z * ca + cr.z * sa + about.z * d};
}

static Vec3 shape_offset(const Emitter& em, const PointState& p, float u4, float u5, float u6, Vec3& e1, Vec3& e2) {
    const formats::M3Particle& pe = em.pe;
    Vec3 off{0, 0, 0};
    const float az = u4 * 6.2831853f;
    static const char* kPlaneFrame = std::getenv("OMC_PARTICLE_PLANE_FRAME");
    static float plane_sx = 0.0f, plane_sy = 0.0f;
    static const bool plane_frame = kPlaneFrame && std::sscanf(kPlaneFrame, "%f,%f", &plane_sx, &plane_sy) == 2;
    float area_off[3];
    if (!particle_switches().area_old && pe.shape >= 2 && pe.shape <= 5 && formats::particle_area_offset(pe, em.live_radius, u4, u5, u6, area_off)) {
        off = {area_off[0], area_off[1], area_off[2]};
    } else switch (pe.shape) {
        case 1: {
            static const float kPlane = std::getenv("OMC_PARTICLE_PLANE_SCALE") ? float(std::atof(std::getenv("OMC_PARTICLE_PLANE_SCALE"))) : 0.5f;
            off = {pe.area_size[0] * kPlane * (2.0f * u5 - 1.0f), pe.area_size[1] * kPlane * (2.0f * u6 - 1.0f), 0.0f};
            if (plane_frame) {
                off.x += pe.area_size[0] * 2.0f * kPlane * plane_sx;
                off.y += pe.area_size[1] * 2.0f * kPlane * plane_sy;
            }
            static const bool kCameraFrame = std::getenv("OMC_PARTICLE_PLANE_CAMERA_FRAME") != nullptr;
            if (!kCameraFrame) {
                const Vec3 bx{p.at.mb.m[0], p.at.mb.m[1], p.at.mb.m[2]}, by{p.at.mb.m[4], p.at.mb.m[5], p.at.mb.m[6]};
                if (dot(bx, bx) > 1e-8f && dot(by, by) > 1e-8f) {
                    e1 = normalize(bx);
                    e2 = normalize(by);
                }
            }
            break;
        }
        case 2: {
            const float r = pe.area_radius * std::cbrt(u5);
            const float cz = 2.0f * u6 - 1.0f, sz = std::sqrt(std::max(0.0f, 1.0f - cz * cz));
            off = {r * sz * std::cos(az), r * sz * std::sin(az), r * cz};
            break;
        }
        case 3:
            off = {pe.area_size[0] * (2.0f * u5 - 1.0f), pe.area_size[1] * (2.0f * u6 - 1.0f),
                   pe.area_size[2] * (2.0f * u4 - 1.0f)};
            break;
        case 4:
        case 5: {
            const float r = pe.area_radius * std::sqrt(u5);
            const float z = pe.shape == 4 ? pe.area_size[2] * (2.0f * u6 - 1.0f) : 0.0f;
            off = {r * std::cos(az), r * std::sin(az), z};
            break;
        }
        default: break;
    }
    return off;
}

static Vec3 shape_scaled(const Emitter& em, const PointState& p, Vec3 off) {
    static const bool kShapeScaleOld = std::getenv("OMC_PAR_SHAPE_SCALE_OLD") != nullptr;
    if (kShapeScaleOld || !particle_switches().scale) {
        off = {off.x * em.iscale, off.y * em.iscale, off.z * em.iscale};
    } else {
        const float sx = std::sqrt(p.at.mb.m[0] * p.at.mb.m[0] + p.at.mb.m[1] * p.at.mb.m[1] + p.at.mb.m[2] * p.at.mb.m[2]);
        const float sy = std::sqrt(p.at.mb.m[4] * p.at.mb.m[4] + p.at.mb.m[5] * p.at.mb.m[5] + p.at.mb.m[6] * p.at.mb.m[6]);
        const float sz = std::sqrt(p.at.mb.m[8] * p.at.mb.m[8] + p.at.mb.m[9] * p.at.mb.m[9] + p.at.mb.m[10] * p.at.mb.m[10]);
        const float sxy = 0.5f * (sx + sy);
        off = {off.x * sxy, off.y * sxy, off.z * sz};
    }
    return off;
}

static void place_shaped(const ParticleFrame& pf, const ParticleSource& src, const Emitter& em, PointState& p) {
    const formats::Model& m = src.m;
    const formats::M3Particle& pe = em.pe;
    float u4, u5, u6;
    particle_rng(em.uid ^ 0x5bd1e995u, p.i, u4, u5, u6);
    p.dir = turn(turn(p.at.axis, p.at.t1, pe.angle[0]), p.at.t2, pe.angle[1]);
    p.dir = turn(turn(p.dir, p.at.t1, pe.spread[0] * (2.0f * p.u2 - 1.0f)), p.at.t2,
               pe.spread[1] * (2.0f * p.u3 - 1.0f));
    if (const char* tv = pf.env.par_trace_verts; tv && unsigned(std::atoi(tv)) == m.vertex_count) {
        static int traced_dir = 0;
        if (traced_dir++ < 6)
            std::fprintf(stderr, "[par]   particle %d axis %.2f %.2f %.2f dir %.2f %.2f %.2f speed %.2f life %.2f age %.2f\n", p.i, double(p.at.axis.x), double(p.at.axis.y),
                         double(p.at.axis.z), double(p.dir.x), double(p.dir.y), double(p.dir.z), double(p.speed), double(p.life), double(p.age));
    }
    Vec3 e1 = p.at.t1, e2 = p.at.t2;
    const Vec3 off = shape_scaled(em, p, shape_offset(em, p, u4, u5, u6, e1, e2));
    Vec3 o2{p.at.origin.x + e1.x * off.x + e2.x * off.y + p.at.axis.x * off.z,
            p.at.origin.y + e1.y * off.x + e2.y * off.y + p.at.axis.y * off.z,
            p.at.origin.z + e1.z * off.x + e2.z * off.y + p.at.axis.z * off.z};
    p.spawn = o2;
    if (pe.emission_type == 1) {
        const Vec3 rd = sub(o2, p.at.origin);
        if (dot(rd, rd) > 1e-10f) p.dir = normalize(rd);
    }
    const float travel = formats::particle_travel(p.speed, pe.slowdown, p.age);
    static const bool kFallWorld = std::getenv("OMC_PARTICLE_FALL_SCALED") == nullptr;
    const float fall = 0.5f * pe.z_accel * p.age * p.age * (kFallWorld ? 1.0f : em.iscale);
    p.c = {o2.x + p.dir.x * travel * em.iscale, o2.y + p.dir.y * travel * em.iscale, o2.z + p.dir.z * travel * em.iscale + fall};
}

static void place_plain(const Emitter& em, PointState& p) {
    float ct = 1.0f - p.u2 * (1.0f - 0.9f);
    float st = std::sqrt(std::max(0.0f, 1.0f - ct * ct));
    float az = p.u3 * 6.2831853f;
    p.dir = {p.at.axis.x * ct + (p.at.t1.x * std::cos(az) + p.at.t2.x * std::sin(az)) * st,
           p.at.axis.y * ct + (p.at.t1.y * std::cos(az) + p.at.t2.y * std::sin(az)) * st,
           p.at.axis.z * ct + (p.at.t1.z * std::cos(az) + p.at.t2.z * std::sin(az)) * st};
    float travel = p.speed * p.age * em.iscale;
    p.c = {p.at.origin.x + p.dir.x * travel, p.at.origin.y + p.dir.y * travel, p.at.origin.z + p.dir.z * travel};
}

static bool point_size(const ParticleFrame& pf, const Emitter& em, PointState& p) {
    const formats::M3Particle& pe = em.pe;
    const ParticleCurve size = size_curve(pe);
    p.size = pe.has_color ? particle_value(size, p.life01, pe.size_start, pe.size_mid, pe.size_end)
                              : pe.size_start + (pe.size_end - pe.size_start) * p.life01;
    float ur3;
    particle_rng(em.uid ^ 0x2545F491u, p.i, p.ur, p.ur2, ur3);
    if (pe.has_tail2 && pe.rand_size2)
        p.size += (particle_value(size, p.life01, pe.size2[0], pe.size2[1], pe.size2[2]) - p.size) * p.ur;
    p.size *= em.iscale;
    if (p.size <= 0.0f) return false;
    static const bool kBeyondField = std::getenv("OMC_PARTICLE_BEYOND_FIELD") != nullptr;
    if (!kBeyondField && !pf.sr.fog_field_contains(p.c.x, p.c.y)) return false;
    {
        static const char* kFloor = std::getenv("OMC_PARTICLE_FLOOR_Z");
        static const float kFloorZ = kFloor ? float(std::atof(kFloor)) : 0.0f;
        if (kFloor && p.c.z < kFloorZ) return false;
    }
    return true;
}

static bool point_colour(const ParticleFrame& pf, const SceneInstance& inst, const Emitter& em, PointState& p) {
    const formats::M3Particle& pe = em.pe;
    for (float& ch : p.rgb) ch = 1.0f;
    p.fade = std::sin(3.14159265f * p.life01);
    if (pe.has_color) {
        const ParticleCurve colour = colour_curve(pe), fading = alpha_curve(pe);
        for (int ch = 0; ch < 3; ++ch)
            p.rgb[ch] = particle_value(colour, p.life01, pe.color[0][ch], pe.color[1][ch], pe.color[2][ch]);
        p.fade = particle_value(fading, p.life01, pe.color[0][3], pe.color[1][3], pe.color[2][3]);
        if (pe.has_tail2 && pe.rand_color2) {
            for (int ch = 0; ch < 3; ++ch)
                p.rgb[ch] += (particle_value(colour, p.life01, pe.color2[0][ch], pe.color2[1][ch], pe.color2[2][ch]) - p.rgb[ch]) * p.ur;
            p.fade += (particle_value(fading, p.life01, pe.color2[0][3], pe.color2[1][3], pe.color2[2][3]) - p.fade) * p.ur;
        }
    }
    float spin = 0.0f;
    if (pe.has_tail2) {
        const ParticleCurve turning = rotation_curve(pe);
        spin = particle_value(turning, p.life01, pe.rot[0], pe.rot[1], pe.rot[2]);
        if (pe.rand_rot2) spin += (particle_value(turning, p.life01, pe.rot2[0], pe.rot2[1], pe.rot2[2]) - spin) * p.ur2;
    }
    const float cs = std::cos(spin), sn = std::sin(spin);
    p.spin_c = cs;
    p.spin_s = sn;
    static const bool kParTintOld = std::getenv("OMC_PAR_ACTOR_TINT_OLD") != nullptr;
    if (!kParTintOld) {
        for (int ch = 0; ch < 3; ++ch) p.rgb[ch] *= inst.tint[std::size_t(ch)];
        p.fade *= std::clamp(inst.opacity, 0.0f, 1.0f);
    }
    if (p.fade <= 0.0f) return false;
    p.gain = em.look.bright * (em.look.blend == formats::kBlendAdd ? p.fade : 1.0f);
    for (float& ch : p.rgb) ch *= p.gain;
    if (em.look.lit) for (int ch = 0; ch < 3; ++ch) p.rgb[ch] *= pf.lit_shade[ch];
    return true;
}

static void trace_point(const ParticleFrame& pf, const ParticleSource& src, const Emitter& em, const PointState& p) {
    const formats::Model& m = src.m;
    if (const char* tv = pf.env.par_trace_verts; tv && unsigned(std::atoi(tv)) == m.vertex_count) {
        static int traced_col = 0;
        if (p.i < 3 && traced_col++ < 27)
            std::fprintf(stderr, "[par]   colour %d lit %d shade %.3f %.3f %.3f gain %.3f rgb %.3f %.3f %.3f alpha %.3f life %.2f glow %d fog %d exposure %.3f\n", p.i, int(em.look.lit), double(pf.lit_shade[0]),
                         double(pf.lit_shade[1]), double(pf.lit_shade[2]), double(p.gain), double(p.rgb[0]), double(p.rgb[1]), double(p.rgb[2]), double(p.fade), double(p.life01), int(em.look.glow), em.look.fog,
                         double(pf.sr.tunables().exposure));
        static int traced_pos = 0;
        static const bool kPlaceAll = std::getenv("OMC_PAR_PLACE_ALL") != nullptr;
        if (kPlaceAll || (p.i < 8 && traced_pos++ < 96))
            std::fprintf(stderr, "[par]   place %d spawn %.2f %.2f %.2f now %.2f %.2f %.2f age %.2f size %.3f\n", p.i, double(p.spawn.x), double(p.spawn.y), double(p.spawn.z), double(p.c.x), double(p.c.y),
                         double(p.c.z), double(p.age), double(p.size));
    }
}

static int flip_cell_of(const Emitter& em, const PointState& p, int flip_cells) {
    const formats::M3Particle& pe = em.pe;
    int flip_cell = 0;
    if (pe.flip_random_start) {
        flip_cell = int(p.u1 * float(flip_cells));
    } else {
        const float len = pe.flip_phase1_len;
        const float a0 = float(pe.flip_phase[0]), a1 = float(pe.flip_phase[1]), a2 = float(pe.flip_phase[2]);
        const float fcell = p.life01 < len ? a0 + (a1 - a0) * (p.life01 / std::max(len, 1e-4f))
                                         : a1 + (a2 - a1) * ((p.life01 - len) / std::max(1.0f - len, 1e-4f));
        flip_cell = int(fcell + 0.5f);
    }
    flip_cell = std::min(flip_cells - 1, std::max(0, flip_cell));
    return flip_cell;
}

static void billboard_quad(const ParticleFrame& pf, const Emitter& em, const PointState& p, SceneRenderer::ParticleVertex (&q)[4]) {
    const formats::M3Particle& pe = em.pe;
    const int flip_cells = em.look.flip_uv ? int(pe.flip_cols) * int(pe.flip_rows) : 1;
    const int flip_cell = flip_cells > 1 ? flip_cell_of(em, p, flip_cells) : 0;
    for (int k = 0; k < 4; ++k) {
        const float cxr = corner[k][0] * p.spin_c - corner[k][1] * p.spin_s;
        const float cyr = corner[k][0] * p.spin_s + corner[k][1] * p.spin_c;
        static const float kSizeScale = std::getenv("OMC_PARTICLE_SIZE_SCALE") ? float(std::atof(std::getenv("OMC_PARTICLE_SIZE_SCALE"))) : 0.5f;
        float ox = cxr * p.size * kSizeScale, oy = cyr * p.size * kSizeScale;
        q[k].pos[0] = p.c.x + pf.right.x * ox + pf.upc.x * oy;
        q[k].pos[1] = p.c.y + pf.right.y * ox + pf.upc.y * oy;
        q[k].pos[2] = p.c.z + pf.right.z * ox + pf.upc.z * oy;
        q[k].uv[0] = (corner[k][0] + 1.0f) * 0.5f;
        q[k].uv[1] = (corner[k][1] + 1.0f) * 0.5f;
        if (flip_cells > 1) {
            q[k].uv[0] = (float(flip_cell % int(pe.flip_cols)) + q[k].uv[0]) / float(pe.flip_cols);
            q[k].uv[1] = (float(flip_cell / int(pe.flip_cols)) + q[k].uv[1]) / float(pe.flip_rows);
        }
        q[k].color[0] = p.rgb[0];
        q[k].color[1] = p.rgb[1];
        q[k].color[2] = p.rgb[2];
        q[k].color[3] = p.fade;
        q[k].dtile[0] = flip_cells > 1 ? 1.0f : em.look.tile[0];
        q[k].dtile[1] = flip_cells > 1 ? 1.0f : em.look.tile[1];
        for (int j = 0; j < 4; ++j) q[k].tile[j] = em.look.tile[2 + j];
    }
}

static void flat_quad(const ParticleSource& src, const Emitter& em, const PointState& p, const char* kFlatMat, SceneRenderer::ParticleVertex (&q)[4]) {
    const formats::Model& m = src.m;
    const formats::M3Particle& pe = em.pe;
    const int mi = formats::particle_material(m, pe);
    if (mi >= 0 && m.materials[std::size_t(mi)].name == kFlatMat) {
        Vec3 h{p.at.axis.x, p.at.axis.y, 0.0f};
        if (dot(h, h) < 1e-6f) h = Vec3{1, 0, 0};
        h = normalize(h);
        static const bool kFlatTurn = std::getenv("OMC_PAR_FLAT_TURN") != nullptr;
        if (kFlatTurn) h = Vec3{-h.y, h.x, 0.0f};
        static const bool kFlatFlip = std::getenv("OMC_PAR_FLAT_FLIP") != nullptr;
        static const bool kFlatAnchor = std::getenv("OMC_PAR_FLAT_ANCHOR") != nullptr;
        const Vec3 s2 = kFlatFlip ? Vec3{h.y, -h.x, 0.0f} : Vec3{-h.y, h.x, 0.0f};
        static const float kFlatScale = std::getenv("OMC_PAR_FLAT_SCALE") ? float(std::atof(std::getenv("OMC_PAR_FLAT_SCALE"))) : 1.0f;
        const float fs = p.size * kFlatScale;
        const float sh = kFlatAnchor ? fs : 0.0f;
        for (int k = 0; k < 4; ++k) {
            q[k].pos[0] = p.c.x + h.x * fs * corner[k][0] + s2.x * (fs * corner[k][1] + sh);
            q[k].pos[1] = p.c.y + h.y * fs * corner[k][0] + s2.y * (fs * corner[k][1] + sh);
            q[k].pos[2] = p.c.z;
        }
    }
}

static bool tail_axes(const Emitter& em, const PointState& p, const Vec3& view, QuadAxes& ax) {
    const formats::M3Particle& pe = em.pe;
    const float kd = pe.slowdown;
    const float vmag = kd > 1e-4f ? p.speed * std::exp(-kd * p.age) : p.speed;
    const Vec3 dn0 = normalize(p.dir);
    const Vec3 vel{dn0.x * vmag, dn0.y * vmag, dn0.z * vmag + pe.z_accel * p.age};
    const float speed_now = std::sqrt(dot(vel, vel));
    const Vec3 dn = speed_now > 1e-6f ? Vec3{vel.x / speed_now, vel.y / speed_now, vel.z / speed_now} : dn0;
    const Vec3 sd0 = cross(view, dn);
    if (dot(sd0, sd0) > 1e-10f) {
        const Vec3 sd = normalize(sd0);
        const float k = pe.length_width;
        const float hw = p.size * 0.5f;
        float len = p.size * k;
        if ((pe.flags & formats::kParClampTailParts) != 0) {
            const Vec3 flown = sub(p.c, p.spawn);
            len = std::min(len, std::sqrt(dot(flown, flown)));
        }
        const float hl = 0.5f * len;
        ax.a = {dn.x * hl, dn.y * hl, dn.z * hl};
        ax.b = {sd.x * hw, sd.y * hw, sd.z * hw};
        return true;
    }
    return false;
}

static bool old_tail_axes(const Emitter& em, const PointState& p, const Vec3& view, QuadAxes& ax) {
    const formats::M3Particle& pe = em.pe;
    const Vec3 dn = normalize(p.dir);
    const Vec3 along = sub(dn, Vec3{view.x * dot(dn, view), view.y * dot(dn, view), view.z * dot(dn, view)});
    if (dot(along, along) > 1e-8f) {
        const Vec3 al = normalize(along), sd = normalize(cross(al, view));
        const float hw = p.size * 0.5f, hl = hw * std::max(pe.length_width, 1.0f);
        ax.a = {al.x * hl, al.y * hl, al.z * hl};
        ax.b = {sd.x * hw, sd.y * hw, sd.z * hw};
        return true;
    }
    return false;
}

static bool ray_axes(const PointState& p, const Vec3& view, QuadAxes& ax) {
    const Vec3 ray = sub(p.c, p.spawn);
    const float len = std::sqrt(dot(ray, ray));
    if (len > 1e-5f) {
        const Vec3 side = cross(ray, view);
        if (dot(side, side) > 1e-10f) {
            const Vec3 sn = normalize(side);
            ax.a = {ray.x * 0.5f, ray.y * 0.5f, ray.z * 0.5f};
            ax.b = {sn.x * p.size, sn.y * p.size, sn.z * p.size};
            ax.mid = {p.spawn.x + ax.a.x, p.spawn.y + ax.a.y, p.spawn.z + ax.a.z};
            return true;
        }
    }
    return false;
}

static bool sheet_axes(const Emitter& em, const PointState& p, QuadAxes& ax) {
    const Vec3 ref = std::fabs(p.dir.z) < 0.9f ? Vec3{0, 0, 1} : Vec3{1, 0, 0};
    Vec3 e1 = normalize(cross(p.dir, ref)), e2 = cross(p.dir, e1);
    static const bool kOrientedSizeOld = std::getenv("OMC_PAR_ORIENTED_SIZE_OLD") != nullptr;
    float es = p.size;
    if (!kOrientedSizeOld) {
        const float bsx = std::sqrt(p.at.mb.m[0] * p.at.mb.m[0] + p.at.mb.m[1] * p.at.mb.m[1] + p.at.mb.m[2] * p.at.mb.m[2]);
        const float bsy = std::sqrt(p.at.mb.m[4] * p.at.mb.m[4] + p.at.mb.m[5] * p.at.mb.m[5] + p.at.mb.m[6] * p.at.mb.m[6]);
        const float bs = 0.5f * (bsx + bsy);
        es = 0.5f * p.size * ((em.iscale > 1e-6f && bs > 1e-6f) ? bs / em.iscale : 1.0f);
        const Vec3 r1{e1.x * p.spin_c + e2.x * p.spin_s, e1.y * p.spin_c + e2.y * p.spin_s, e1.z * p.spin_c + e2.z * p.spin_s};
        const Vec3 r2{e2.x * p.spin_c - e1.x * p.spin_s, e2.y * p.spin_c - e1.y * p.spin_s, e2.z * p.spin_c - e1.z * p.spin_s};
        e1 = r1;
        e2 = r2;
    }
    ax.a = {e1.x * es, e1.y * es, e1.z * es};
    ax.b = {e2.x * es, e2.y * es, e2.z * es};
    return true;
}

static void oriented_quad(const ParticleFrame& pf, const Emitter& em, const PointState& p, SceneRenderer::ParticleVertex (&q)[4]) {
    const formats::M3Particle& pe = em.pe;
    const Vec3 view = normalize(sub(p.c, pf.cam.eye));
    QuadAxes ax;
    ax.mid = p.c;
    static const bool kTailSpeedOld = std::getenv("OMC_PAR_TAIL_SPEED_OLD") != nullptr;
    const bool ok = pe.ptype == 1   ? (kTailSpeedOld ? old_tail_axes(em, p, view, ax) : tail_axes(em, p, view, ax))
                    : pe.ptype == 9 ? ray_axes(p, view, ax)
                                    : sheet_axes(em, p, ax);
    if (!ok) return;
    for (int k = 0; k < 4; ++k) {
        q[k].pos[0] = ax.mid.x + ax.a.x * corner[k][0] + ax.b.x * corner[k][1];
        q[k].pos[1] = ax.mid.y + ax.a.y * corner[k][0] + ax.b.y * corner[k][1];
        q[k].pos[2] = ax.mid.z + ax.a.z * corner[k][0] + ax.b.z * corner[k][1];
    }
}

static void ground_quad(const PointState& p, SceneRenderer::ParticleVertex (&q)[4]) {
    const float hs = 0.5f * p.size;
    for (int k = 0; k < 4; ++k) {
        const float cxr = corner[k][0] * p.spin_c - corner[k][1] * p.spin_s;
        const float cyr = corner[k][0] * p.spin_s + corner[k][1] * p.spin_c;
        q[k].pos[0] = p.c.x + cxr * hs;
        q[k].pos[1] = p.c.y + cyr * hs;
        q[k].pos[2] = p.c.z;
    }
}

static bool make_point(const ParticleFrame& pf, ParticleSource& src, const Emitter& em, PointState& p) {
    const SceneInstance& inst = src.inst;
    const formats::M3Particle& pe = em.pe;
    particle_rng(em.uid, p.i, p.u1, p.u2, p.u3);
    p.is_burst = p.burst_ms >= 0.0f || em.rate.burst_mode || p.i >= em.rate.n_main;
    if (em.rate.history && !p.is_burst && !point_birth(src, em, p)) return false;
    static const bool kBirthPose = std::getenv("OMC_PAR_POSE_NOW") == nullptr;
    if (kBirthPose && p.birth_at >= 0.0f && pe.bone < src.bw.size()) point_basis(pf, src, em, p);
    if (!point_age(src, em, p) || !point_path(pf, src, em, p)) return false;
    p.spawn = p.at.origin;
    if (pe.has_shape) place_shaped(pf, src, em, p);
    else place_plain(em, p);
    if (!point_size(pf, em, p) || !point_colour(pf, inst, em, p)) return false;
    trace_point(pf, src, em, p);
    return true;
}

static void add_quad(const ParticleFrame& pf, const ParticleSource& src, const Emitter& em, const PointState& p) {
    const formats::M3Particle& pe = em.pe;
    SceneRenderer::ParticleVertex q[4];
    billboard_quad(pf, em, p, q);
    static const bool kType1Square = std::getenv("OMC_PAR_TYPE1_SQUARE") != nullptr;
    static const char* kFlatMat = std::getenv("OMC_PAR_FLAT_MAT");
    if (kFlatMat && pe.ptype == 0) flat_quad(src, em, p, kFlatMat, q);
    if ((pe.ptype == 9 || pe.ptype == 7 || (pe.ptype == 1 && !kType1Square)) && (pe.ptype != 1 || dot(p.dir, p.dir) > 1e-8f)) oriented_quad(pf, em, p, q);
    static const bool kTerrainFlatOld = std::getenv("OMC_PAR_TERRAIN_FLAT_OLD") != nullptr;
    if (pe.ptype == 5 && !kTerrainFlatOld) ground_quad(p, q);
    PQuad pq;
    pq.depth = dot(sub(p.c, pf.cam.eye), pf.fwd);
    for (int k = 0; k < 4; ++k) pq.v[k] = q[k];
    src.out.put(pf, em.key, pq);
}

void emit_points(const ParticleFrame& pf, ParticleSource& src, const Emitter& em) {
    const formats::M3Particle& pe = em.pe;
    static const bool kTrailQuads = std::getenv("OMC_PAR_TRAIL_AS_QUADS") != nullptr;
    std::vector<TrailPt> trail_pts;
    const bool as_trail = !kTrailQuads && pe.ptype == 6;
    const int quarters = as_trail ? 4 : pf.effect_quarters;
    const auto add_point = [&](int k, float burst_ms) {
        PointState p(k, em.now);
        p.burst_ms = burst_ms;
        if (!make_point(pf, src, em, p)) return;
        if (as_trail) trail_pts.push_back({p.age, p.c, p.size, {p.rgb[0], p.rgb[1], p.rgb[2]}, p.fade});
        else add_quad(pf, src, em, p);
    };
    for (int k = 0; k < em.rate.n; ++k)
        if (kept_of_quarters(std::uint64_t(k), quarters)) add_point(k, -1.0f);
    const int turns = em.rate.bursts_once || em.run_s < 0.0 ? 0 : std::max(0, int(src.inst.looped));
    const int after = em.rate.n_steady >= 0 ? em.rate.n_steady : em.rate.n_main;
    int budget = 4096;
    for (int back = 0; back <= turns && budget > 0; ++back) {
        const float shift = float(back) * em.rate.clip_len_ms;
        if (shift - em.rate.clip_len_ms > em.rate.life_max * 1000.0f * em.pace) break;
        for (const ClipBurst& b : em.rate.bursts) {
            const float since = src.inst.time_ms - b.at_ms + shift;
            if (since < 0.0f || since > em.rate.life_max * 1000.0f * em.pace) continue;
            for (int k = 0; k < b.count && budget > 0; ++k, --budget)
                if (kept_of_quarters(std::uint64_t(k), quarters)) add_point(after + b.first + k, since);
        }
    }
    if (as_trail && trail_pts.size() >= 2) add_trail(pf, em.key, trail_pts, src.out);
}

}
