#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

#include "omc/render/anim.hpp"
#include "omc/render/frame_poses.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/quad_groups.hpp"
#include "scene_internal.hpp"

namespace omc::render {

struct PQuad {
    float depth;
    SceneRenderer::ParticleVertex v[4];
};
using PKey = std::tuple<uint32_t, int, int, int, float, float, int, int, int, float, float, float, int>;

struct ParticleSwitches {
    bool scale, area_old, range, sort_old, cull_old;
};

const ParticleSwitches& particle_switches();

struct ParticleEnv {
    ParticleEnv();
    const char* par_trace_verts;
    const char* par_trace_near;
    const char* par_trace_active;
    bool no_particle_emissive;
    bool glow_alphablend;
    bool par_cover_trace;
    bool particle_unlit;
    bool no_particle_fog;
    bool no_particle_mask;
    bool particle_no_mask2;
    bool shot_trace;
};

struct ParCount {
    double instances = 0, unseen = 0, poses_now = 0, poses_birth = 0;
    ~ParCount() {
        frame_prof_count("par.instances", instances);
        frame_prof_count("par.unseen", unseen);
        frame_prof_count("par.poses_now", poses_now);
        frame_prof_count("par.poses_birth", poses_birth);
    }
};

struct ClipBurst {
    float at_ms = 0.0f;
    int count = 0, first = 0;
};

struct ParticleScratch {
    std::vector<ClipBurst> bursts, layer_bursts;
};

struct ParticleFrame;

struct QuadRuns {
    struct Run {
        PKey key;
        std::size_t first, count;
    };
    std::vector<PQuad> quads;
    std::vector<Run> runs;
    double poses_birth = 0;
    std::size_t most = 0, frames = 0;
    bool parted = false;

    void begin();
    void put(const ParticleFrame& pf, const PKey& key, const PQuad& quad);
};

struct QuadRef {
    float depth;
    const PQuad* quad;
};

struct ParticleFrame {
    ParticleFrame(SceneRenderer& r, const Camera& view, QuadGroups<QuadRef, PKey>& kept);

    void merge(const QuadRuns& from, std::size_t first_run, std::size_t runs);
    bool outside_picture(const PQuad& quad) const;
    bool outside_picture(const Vec3& middle, float radius) const;
    int add_emissive(const std::array<float, 4>& row);

    SceneRenderer& sr;
    const Camera& cam;
    const ParticleSwitches& switches;
    const ParticleEnv env;
    ParCount count;
    Vec3 fwd, right, upc;
    float lit_shade[3] = {1.0f, 1.0f, 1.0f};
    Mat4 clip;
    std::map<PKey, std::vector<PQuad>> by_key;
    QuadGroups<QuadRef, PKey>& groups;
    std::vector<std::array<float, 4>> emis_table{{0.0f, 0.0f, 0.0f, 0.0f}};
    std::vector<int> emis_tex{-1};
    std::uint32_t emitter_uid = 0;
    std::size_t drawn = 0, ribbons = 0;
    std::size_t most_drawn = std::size_t(-1), most_ribbons = std::size_t(-1);
    int effect_quarters = 4;
    FrameProfLap lap;
};

struct ParticleSource {
    ParticleSource(const SceneInstance& i, const std::vector<Mat4>& bones, QuadRuns& to)
        : inst(i), m(*i.model), bw(bones), out(to), seq(i.seq >= 0 ? std::uint32_t(i.seq) : UINT32_MAX), time(i.seq >= 0 ? pose_time(i) : 0.0f), tsec(i.time_ms / 1000.0f) {}

    static float pose_time(const SceneInstance& i) {
        const std::size_t s = std::size_t(i.seq);
        if (!i.clip_tail || s >= i.model->sequences.size() || (i.model->sequences[s].flags & 0x1u) != 0) return i.time_ms;
        const float len = float(i.model->sequences[s].length_ms());
        return len > 0.0f ? std::fmod(i.time_ms, len) : i.time_ms;
    }

    const SceneInstance& inst;
    const formats::Model& m;
    const std::vector<Mat4>& bw;
    QuadRuns& out;
    std::uint32_t seq;
    float time, tsec;
    std::map<int, std::vector<Mat4>> birth_pose;
    std::map<int, std::shared_ptr<const std::vector<Mat4>>> birth_local;
    std::vector<Mat4> turns;
};

struct EmitterLook {
    int tex = -1;
    float bright = 1.0f;
    uint32_t blend = formats::kBlendAlphaAdd;
    int mask = -1, mask_code = 0, fog = 0, mask2 = -1, mask2_code = 0;
    float depth = 0.0f;
    float mask2_mul = 1.0f, mask2_add = 0.0f;
    float mask_mul = 1.0f, mask_add = 0.0f;
    float tile[6] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    int emis = 0;
    bool flip_uv = true;
    bool glow = false;
    bool mask_alone = false;
    bool lit = false;
    bool disp = false;

    PKey key() const {
        return PKey{blend, tex, mask, mask_code, mask_mul, mask_add, fog + (glow ? 4 : 0) + (mask_alone ? 8 : 0) + (disp ? 16 : 0), mask2, mask2_code, mask2_mul, mask2_add, depth, emis};
    }
};

struct EmitterBasis {
    Mat4 mb;
    Vec3 origin, axis, t1, t2;

    void set(const ParticleFrame& pf, const Mat4& bone);
};

struct EmitterRate {
    explicit EmitterRate(ParticleScratch& scratch) : bursts(scratch.bursts) { bursts.clear(); }

    formats::M3AnimRef rate_ref;
    float live_rate = 0.0f, rate_max = 0.0f;
    int n = 0, n_main = 0, n_steady = -1;
    bool one_shot = false, history = false, hlayer = false, h_one_shot = false, burst_mode = false, bursts_once = false;
    float clip_len_ms = 0.0f, life_max = 0.0f, h_len = 0.0f, htime = 0.0f, burst_t = 0.0f;
    std::uint32_t hseq = 0;
    std::vector<ClipBurst>& bursts;
};

struct Emitter {
    Emitter(const formats::M3Particle& e, std::uint32_t id, const EmitterLook& seen, ParticleScratch& scratch) : pe(e), uid(id), look(seen), key(seen.key()), rate(scratch) {}

    const formats::M3Particle& pe;
    std::uint32_t uid;
    float pace = 1.0f, tsec = 0.0f;
    double run_s = -1.0;
    float since_ms = -1.0f;

    float age_at(float phase, float life) const {
        return run_s >= 0.0 ? float(std::fmod(run_s + double(phase), double(life))) : std::fmod(tsec + phase, life);
    }
    const EmitterLook& look;
    PKey key;
    EmitterBasis now;
    std::uint64_t trail_key = 0;
    float iscale = 1.0f, live_radius = 0.0f;
    EmitterRate rate;
};

struct TrailPt { float age; Vec3 c; float size; float rgb[3]; float fade; };

bool particle_bursts_old();
bool particle_rate_old();
void particle_rng(std::uint32_t emitter, int particle, float& u1, float& u2, float& u3);
bool particles_unseen(const ParticleFrame& pf, const SceneInstance& inst);
bool emitter_look(ParticleFrame& pf, const ParticleSource& src, const formats::M3Particle& pe, EmitterLook& look);
void emitter_rate(const ParticleFrame& pf, const ParticleSource& src, Emitter& em, ParticleScratch& scratch);
void emit_points(const ParticleFrame& pf, ParticleSource& src, const Emitter& em);
void add_trail(const ParticleFrame& pf, const PKey& key, std::vector<TrailPt>& trail_pts, QuadRuns& out);
void add_ribbon(ParticleFrame& pf, const ParticleSource& src, const formats::M3Ribbon& rb);
bool ribbon_kept(const SceneInstance& inst, std::size_t ribbon, int quarters);

}
