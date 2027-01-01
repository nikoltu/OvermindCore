#include "particle_build.hpp"
#include "clip_blend.hpp"

#include <set>
#include "omc/core/env_once.hpp"
#include "omc/core/par_rows.hpp"

namespace omc::render {

const ParticleSwitches& particle_switches() {
    static const ParticleSwitches s{std::getenv("OMC_NO_PARTICLE_SCALE") == nullptr,
                                    std::getenv("OMC_PAR_AREA_CUTOUT_OLD") != nullptr,
                                    std::getenv("OMC_PARTICLE_NO_RANGE") == nullptr,
                                    std::getenv("OMC_PARTICLE_SORT_OLD") != nullptr,
                                    std::getenv("OMC_PARTICLE_CULL_OLD") != nullptr};
    return s;
}

static bool particle_workers_old() {
    static const bool old = std::getenv("OMC_PARTICLE_WORKERS_OLD") != nullptr;
    return old;
}

ParticleEnv::ParticleEnv()
    : par_trace_verts(OMC_ENV_ONCE("OMC_PAR_TRACE_VERTS")),
      par_trace_near(OMC_ENV_ONCE("OMC_PAR_TRACE_NEAR")),
      par_trace_active(OMC_ENV_ONCE("OMC_PAR_TRACE_ACTIVE")),
      no_particle_emissive(OMC_ENV_ONCE("OMC_NO_PARTICLE_EMISSIVE") != nullptr),
      glow_alphablend(OMC_ENV_ONCE("OMC_GLOW_ALPHABLEND") != nullptr),
      par_cover_trace(OMC_ENV_ONCE("OMC_PAR_COVER_TRACE") != nullptr),
      particle_unlit(OMC_ENV_ONCE("OMC_PARTICLE_UNLIT") != nullptr),
      no_particle_fog(OMC_ENV_ONCE("OMC_NO_PARTICLE_FOG") != nullptr),
      no_particle_mask(OMC_ENV_ONCE("OMC_NO_PARTICLE_MASK") != nullptr),
      particle_no_mask2(OMC_ENV_ONCE("OMC_PARTICLE_NO_MASK2") != nullptr),
      shot_trace(OMC_ENV_ONCE("OMC_SHOT_TRACE") != nullptr) {}

void particle_rng(uint32_t emitter, int particle, float& u1, float& u2, float& u3) {
    uint64_t h = uint64_t(emitter) * 0x9E3779B97F4A7C15ull ^
                 (uint64_t(uint32_t(particle)) + 0x632BE59BD9B4E019ull);
    h ^= h >> 33; h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33; h *= 0xc4ceb9fe1a85ec53ull;
    h ^= h >> 33;
    u1 = float(h & 0xFFFFF) / 1048576.0f;
    u2 = float((h >> 20) & 0xFFFFF) / 1048576.0f;
    u3 = float((h >> 40) & 0xFFFFF) / 1048576.0f;
}

ParticleFrame::ParticleFrame(SceneRenderer& r, const Camera& view, QuadGroups<QuadRef, PKey>& kept)
    : sr(r), cam(view), switches(particle_switches()), fwd(normalize(sub(view.center, view.eye))), right(normalize(cross(fwd, view.up))), upc(cross(right, fwd)),
      clip(view.view_proj(float(r.width()) / float(r.height()))), groups(kept) {
    groups.begin();
    if (sr.tunables().live_quality) {
        most_drawn = render_quality().particle_limit();
        most_ribbons = render_quality().ribbon_limit();
        effect_quarters = render_quality().effect_quarters();
    }
    const SceneRenderer::Tunables& lt = sr.tunables();
    if (lt.rig.present) {
        const RigLight* ls[3] = {&lt.rig.key, &lt.rig.fill, &lt.rig.back};
        for (int c = 0; c < 3; ++c) lit_shade[c] = lt.rig.ambient[c];
        for (const RigLight* l : ls) {
            if (!l->present) continue;
            const float nl = std::max(0.0f, fwd.x * l->dir.x + fwd.y * l->dir.y + fwd.z * l->dir.z);
            for (int c = 0; c < 3; ++c) lit_shade[c] += l->color[c] * nl;
        }
    }
}

bool ParticleFrame::outside_picture(const PQuad& quad) const {
    int out[6] = {0, 0, 0, 0, 0, 0};
    const float* m = clip.m.data();
    for (const SceneRenderer::ParticleVertex& pv : quad.v) {
        const float x = m[0] * pv.pos[0] + m[4] * pv.pos[1] + m[8] * pv.pos[2] + m[12];
        const float y = m[1] * pv.pos[0] + m[5] * pv.pos[1] + m[9] * pv.pos[2] + m[13];
        const float z = m[2] * pv.pos[0] + m[6] * pv.pos[1] + m[10] * pv.pos[2] + m[14];
        const float w = m[3] * pv.pos[0] + m[7] * pv.pos[1] + m[11] * pv.pos[2] + m[15];
        const float slack = std::fabs(w) * 0.001f + 1e-3f;
        out[0] += x < -w - slack;
        out[1] += x > w + slack;
        out[2] += y < -w - slack;
        out[3] += y > w + slack;
        out[4] += z < -slack;
        out[5] += z > w + slack;
    }
    for (const int n : out)
        if (n == 4) return true;
    return false;
}

void QuadRuns::begin() {
    most = std::max(most, quads.size());
    if (++frames >= 240) {
        if (quads.capacity() > 1024 && quads.capacity() / 4 > most) std::vector<PQuad>().swap(quads);
        frames = most = 0;
    }
    quads.clear();
    runs.clear();
    poses_birth = 0;
}

void QuadRuns::put(const ParticleFrame& pf, const PKey& key, const PQuad& quad) {
    if (!pf.switches.cull_old && pf.outside_picture(quad)) return;
    if (parted || runs.empty() || !(runs.back().key == key)) runs.push_back({key, quads.size(), 0});
    parted = false;
    ++runs.back().count;
    quads.push_back(quad);
}

void ParticleFrame::merge(const QuadRuns& from, std::size_t first_run, std::size_t runs) {
    for (std::size_t r = first_run; r < first_run + runs; ++r) {
        const QuadRuns::Run& run = from.runs[r];
        const PQuad* const quads = from.quads.data() + run.first;
        drawn += run.count;
        if (switches.sort_old) {
            std::vector<PQuad>& to = by_key[run.key];
            to.insert(to.end(), quads, quads + run.count);
        } else {
            for (std::size_t k = 0; k < run.count; ++k) groups.add(run.key, {quads[k].depth, quads + k});
        }
    }
}

int ParticleFrame::add_emissive(const std::array<float, 4>& row) {
    emis_table.push_back(row);
    emis_tex.push_back(-1);
    return int(emis_table.size()) - 1;
}

static void trace_particles(const ParticleFrame& pf, const SceneInstance& inst, const formats::Model& m) {
    if (const char* tv = pf.env.par_trace_verts; tv && std::atoi(tv) == 0) {
        static std::set<const formats::Model*> seen;
        if (seen.insert(&m).second)
            std::fprintf(stderr, "[par] model verts %u particles %zu ribbons %zu seq %d at %.1f %.1f\n", m.vertex_count, m.particles.size(), m.ribbons.size(), inst.seq, double(inst.world.m[12]), double(inst.world.m[13]));
    }
    if (const char* tn = pf.env.par_trace_near) {
        float nx = 0.0f, ny = 0.0f, nr = 0.0f;
        static std::set<const SceneInstance*> seen_near;
        if (std::sscanf(tn, "%f,%f,%f", &nx, &ny, &nr) == 3 && std::fabs(inst.world.m[12] - nx) <= nr && std::fabs(inst.world.m[13] - ny) <= nr &&
            seen_near.size() < 400 && seen_near.insert(&inst).second) {
            std::fprintf(stderr, "[parnear] verts %u particles %zu seq %d at %.2f %.2f %.2f mat0 '%s'", m.vertex_count, m.particles.size(), inst.seq,
                         double(inst.world.m[12]), double(inst.world.m[13]), double(inst.world.m[14]), m.materials.empty() ? "-" : m.materials.front().name.c_str());
            for (const formats::M3Particle& q : m.particles)
                std::fprintf(stderr, " | rate %.1f%s life %.2f speed %.2f size %.2f/%.2f alpha %.2f/%.2f/%.2f shape %u area %.2f %.2f %.2f r %.2f spread %.2f %.2f max %u trail %d",
                             double(q.emission_rate), q.rate_anim_flags ? "A" : "", double(q.lifetime), double(q.emission_speed), double(q.size_start), double(q.size_end),
                             double(q.color[0][3]), double(q.color[1][3]), double(q.color[2][3]), unsigned(q.shape), double(q.area_size[0]), double(q.area_size[1]),
                             double(q.area_size[2]), double(q.area_radius), double(q.spread[0]), double(q.spread[1]), unsigned(q.max_particles), int(q.trailing));
            std::fprintf(stderr, "\n");
        }
    }
}

void EmitterBasis::set(const ParticleFrame& pf, const Mat4& bone) {
    mb = bone;
    origin = {mb.m[12], mb.m[13], mb.m[14]};
    axis = normalize({mb.m[8], mb.m[9], mb.m[10]});
    if (dot(axis, axis) < 0.5f) axis = pf.upc;
    t1 = normalize(cross(axis, pf.right));
    if (dot(t1, t1) < 0.5f) t1 = normalize(cross(axis, pf.upc));
    t2 = cross(axis, t1);
}

static float emitter_scale(const ParticleSource& src, const formats::M3Particle& pe, const Mat4& mb) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    float iscale = particle_switches().scale ? std::sqrt(inst.world.m[0] * inst.world.m[0] + inst.world.m[1] * inst.world.m[1] + inst.world.m[2] * inst.world.m[2]) : 1.0f;
    static const bool kParBoneScale = std::getenv("OMC_PARTICLE_INSTANCE_SCALE") == nullptr;
    static const bool kParStaticBoneScale = std::getenv("OMC_PARTICLE_STATIC_BONE_SCALE_OLD") == nullptr;
    static const bool kStaticGrowOld = std::getenv("OMC_PARTICLE_STATIC_BONE_GROW_OLD") != nullptr;
    if (particle_switches().scale && kParBoneScale && pe.bone < src.bw.size() && pe.bone < m.bones.size() && (kParStaticBoneScale || m.bones[pe.bone].scale.anim_flags != 0)) {
        const float sx = std::sqrt(mb.m[0] * mb.m[0] + mb.m[1] * mb.m[1] + mb.m[2] * mb.m[2]);
        const float sy = std::sqrt(mb.m[4] * mb.m[4] + mb.m[5] * mb.m[5] + mb.m[6] * mb.m[6]);
        const float sz = std::sqrt(mb.m[8] * mb.m[8] + mb.m[9] * mb.m[9] + mb.m[10] * mb.m[10]);
        const float bone_scale = (sx + sy + sz) / 3.0f;
        const bool is_static = m.bones[pe.bone].scale.anim_flags == 0;
        iscale = !kStaticGrowOld && is_static ? std::min(iscale, bone_scale) : bone_scale;
    }
    return iscale;
}

static std::uint32_t mixed_id(std::uint64_t h) {
    h ^= h >> 33;
    h *= 0xff51afd7ed558ccdull;
    h ^= h >> 33;
    h *= 0xc4ceb9fe1a85ec53ull;
    return std::uint32_t(h >> 32);
}

namespace {

struct EmitterJob {
    const formats::M3Particle* pe;
    std::uint32_t uid;
    EmitterLook look;
    std::size_t first_run = 0, runs = 0;
};

struct SourceJob {
    const SceneInstance* inst;
    ShownPose pose;
    std::size_t first = 0, count = 0;
    const QuadRuns* to = nullptr;
};

struct ParticleKept {
    QuadGroups<QuadRef, PKey> groups;
    std::unordered_map<std::uint64_t, std::uint32_t> same_model;
    std::vector<std::uint64_t> ids;
    std::vector<SourceJob> sources;
    std::vector<EmitterJob> emitters;
    std::vector<QuadRuns> runs;
    QuadRuns trailed, ribbons;
};

}

static std::uint64_t source_id_of(ParticleKept& kept, const SceneInstance& inst) {
    const std::uint64_t model = SceneRenderer::model_key(*inst.model);
    const std::uint64_t which = inst.source_id ? inst.source_id : inst.trail_id ? 0x100000000ull + inst.trail_id : ++kept.same_model[model];
    return model * 0x9E3779B97F4A7C15ull + which * 0xD6E8FEB86659FD93ull;
}

static const ClipLayer* driving_layer(const ParticleSource& src, const formats::M3Particle& pe) {
    const ClipLayers* layers = src.inst.clip_since_ms >= 0.0f || src.inst.clip_tail ? glayers(src.inst) : nullptr;
    if (!layers) return nullptr;
    for (const auto& [flags, id] : {std::pair<std::uint32_t, std::uint32_t>{pe.rate_anim_flags, pe.rate_anim_id}, {pe.burst_flags, pe.burst_id}}) {
        if (!flags || find_track(src.m, src.seq, id)) continue;
        for (const ClipLayer& layer : *layers)
            if (layer.weight <= 0.0f && find_track(src.m, layer.seq, id)) return &layer;
    }
    return nullptr;
}

static bool clip_runs_on(const formats::Model& m, int seq) {
    return seq < 0 || std::size_t(seq) >= m.sequences.size() || (m.sequences[std::size_t(seq)].flags & 0x1u) == 0;
}

static void find_emitters(ParticleFrame& pf, ParticleKept& kept, SourceJob& job, std::uint64_t source_id) {
    const SceneInstance& inst = *job.inst;
    const formats::Model& m = *inst.model;
    static const std::vector<Mat4> none;
    const ParticleSource src(inst, none, kept.ribbons);
    job.first = kept.emitters.size();
    for (const formats::M3Particle& pe : m.particles) {
        ++pf.emitter_uid;
        if (pe.lifetime <= 0.0f) continue;
        if (inst.clip_tail && ((!pe.rate_anim_flags && !pe.burst_flags && !inst.tail_split) || driving_layer(src, pe))) continue;
        static const bool kOrderIdsOld = std::getenv("OMC_PARTICLE_ORDER_IDS_OLD") != nullptr;
        kept.emitters.push_back({&pe, kOrderIdsOld ? pf.emitter_uid : mixed_id(source_id + std::uint64_t(&pe - m.particles.data())), {}});
        if (!emitter_look(pf, src, pe, kept.emitters.back().look)) kept.emitters.pop_back();
    }
    job.count = kept.emitters.size() - job.first;
}

static void add_source(ParticleFrame& pf, ParticleKept& kept, const SceneInstance& inst, std::uint64_t source_id) {
    const formats::Model& m = *inst.model;
    if (m.particles.empty()) return;
    trace_particles(pf, inst, m);
    pf.count.instances += 1;
    std::unordered_set<std::uint64_t>& looked = pf.sr.particle_models();
    if (looked.size() > 8192) looked.clear();
    if (!looked.insert(m.identity.value()).second && particles_unseen(pf, inst)) {
        pf.emitter_uid += std::uint32_t(m.particles.size());
        pf.count.unseen += 1;
        return;
    }
    SourceJob job;
    job.inst = &inst;
    find_emitters(pf, kept, job, source_id);
    if (job.count == 0) return;
    pf.count.poses_now += 1;
    if (!frame_pose_old()) job.pose = want_shown(pf.sr.frame_poses(), inst, inst.seq >= 0 ? std::uint32_t(inst.seq) : UINT32_MAX, inst.seq >= 0 ? ParticleSource::pose_time(inst) : 0.0f);
    kept.sources.push_back(job);
}

static void fill_emitter(const ParticleFrame& pf, ParticleSource& src, const EmitterJob& job, ParticleScratch& scratch, SceneRenderer* trails) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Particle& pe = *job.pe;
    Emitter em(pe, job.uid, job.look, scratch);
    const bool moved = pe.rate_anim_flags || pe.burst_flags;
    const ClipLayer* const layer = driving_layer(src, pe);
    em.pace = (inst.clip_rate > 0.0f && (pe.flags & formats::kParScaleTimeByParent) == 0) ? inst.clip_rate : 1.0f;
    em.tsec = src.tsec / em.pace;
    static const bool kLoopCutOld = std::getenv("OMC_PARTICLE_LOOP_CUT_OLD") != nullptr;
    const bool runs_on = clip_runs_on(m, layer ? int(layer->seq) : inst.seq);
    if (!layer && (moved || inst.clip_split)) em.since_ms = inst.clip_since_ms;
    if (!kLoopCutOld && runs_on && inst.fx_clock_ms >= 0.0)
        em.run_s = (pe.flags & formats::kParScaleTimeByParent) != 0 && inst.fx_scaled_ms >= 0.0 ? inst.fx_scaled_ms * 0.001 : inst.fx_clock_ms * 0.001 * double(inst.clip_rate > 0.0f ? inst.clip_rate : 1.0f) / double(em.pace);
    em.now.set(pf, pe.bone < src.bw.size() ? src.bw[pe.bone] : inst.world);
    em.trail_key = (std::uint64_t(inst.trail_id) << 16) | std::uint64_t(std::size_t(&pe - m.particles.data()) & 0xFFFFu);
    if (trails) trails->trail_note(em.trail_key, inst.trail_time_s, em.now.origin);
    em.iscale = emitter_scale(src, pe, em.now.mb);
    emitter_rate(pf, src, em, scratch);
    if (em.rate.n > 0 || !em.rate.bursts.empty()) emit_points(pf, src, em);
}

static void fill_source(const ParticleFrame& pf, ParticleKept& kept, const FramePoses& poses, SourceJob& job, QuadRuns& to, SceneRenderer* trails) {
    thread_local ParticleScratch scratch;
    thread_local std::vector<Mat4> bones;
    ParticleSource src(*job.inst, bones, to);
    if (job.pose.now < 0) bones = instance_bones_world(src.inst, pose_world(src.m, src.seq, src.time, -1, 0.0f, glayers(src.inst)));
    else shown_bones_at(poses, job.pose, src.inst, bones);
    job.to = &to;
    for (std::size_t e = job.first; e < job.first + job.count; ++e) {
        EmitterJob& emitter = kept.emitters[e];
        to.parted = true;
        emitter.first_run = to.runs.size();
        fill_emitter(pf, src, emitter, scratch, trails);
        emitter.runs = to.runs.size() - emitter.first_run;
    }
}

static void fill_sources(ParticleFrame& pf, ParticleKept& kept) {
    const bool one_thread = particle_workers_old() || pf.env.par_trace_verts || pf.env.par_trace_active || pf.env.shot_trace || OMC_ENV_ONCE("OMC_PAR_EMIT_TRACE");
    const FramePoses& poses = pf.sr.frame_poses();
    constexpr std::size_t kChunk = 4;
    const std::size_t count = kept.sources.size();
    if (kept.runs.size() < count / kChunk + 1) kept.runs.resize(count / kChunk + 1);
    for (QuadRuns& r : kept.runs) r.begin();
    const auto merge = [&](std::size_t from, std::size_t end) {
        for (std::size_t i = from; i < end; ++i) {
            const SourceJob& job = kept.sources[i];
            for (std::size_t e = job.first; e < job.first + job.count; ++e)
                if (!job.inst->scenery || pf.drawn < pf.most_drawn) pf.merge(*job.to, kept.emitters[e].first_run, kept.emitters[e].runs);
        }
    };
    for (SourceJob& job : kept.sources)
        if (job.inst->trail_id) fill_source(pf, kept, poses, job, kept.trailed, &pf.sr);
    const auto fill = [&](int a, int b) {
        for (std::size_t i = std::size_t(a); i < std::size_t(b); ++i)
            if (SourceJob& job = kept.sources[i]; !job.inst->trail_id) fill_source(pf, kept, poses, job, kept.runs[std::size_t(a) / kChunk], nullptr);
    };
    const auto fill_range = [&](std::size_t from, std::size_t end) {
        if (one_thread || end - from <= kChunk) fill(int(from), int(end));
        else core::RowPool::instance().run(int(from), int(end), int(kChunk), fill);
        merge(from, end);
    };
    if (pf.most_drawn == std::size_t(-1)) {
        fill_range(0, count);
    } else {
        constexpr std::size_t kTurn = kChunk * 16;
        for (std::size_t from = 0; from < count && !(kept.sources[from].inst->scenery && pf.drawn >= pf.most_drawn); from += kTurn) fill_range(from, std::min(count, from + kTurn));
    }
    for (const QuadRuns& r : kept.runs) pf.count.poses_birth += r.poses_birth;
    pf.count.poses_birth += kept.trailed.poses_birth;
}

bool ribbon_kept(const SceneInstance& inst, std::size_t ribbon, int quarters) {
    if (quarters > 3) return true;
    const std::uint64_t which = inst.source_id ? inst.source_id : inst.trail_id ? 0x100000000ull + inst.trail_id : 0;
    return kept_of_quarters(mixed_id(SceneRenderer::model_key(*inst.model) * 0x9E3779B97F4A7C15ull + which * 0xD6E8FEB86659FD93ull) + ribbon, quarters);
}

static void add_ribbons(ParticleFrame& pf, QuadRuns& to, const SceneInstance& inst) {
    const formats::Model& m = *inst.model;
    if (m.ribbons.empty() || inst.clip_tail) return;
    static const bool kNoRibbons = std::getenv("OMC_NO_RIBBONS") != nullptr;
    if (kNoRibbons) return;
    thread_local std::vector<Mat4> bones;
    const ParticleSource src(inst, bones, to);
    if (frame_pose_old()) bones = instance_bones_world(inst, pose_world(m, src.seq, src.time, -1, 0.0f, glayers(inst)));
    else shown_bones(pf.sr.frame_poses(), inst, src.seq, src.time, bones);
    for (const formats::M3Ribbon& rb : m.ribbons)
        if (ribbon_kept(inst, std::size_t(&rb - m.ribbons.data()), pf.effect_quarters)) add_ribbon(pf, src, rb);
}

static SceneRenderer::ParticleGroup group_of(const ParticleFrame& pf, const PKey& key, std::size_t first, std::size_t quads) {
    SceneRenderer::ParticleGroup g;
    g.tex = std::get<1>(key);
    g.mask_tex = std::get<2>(key);
    g.mask_code = float(std::get<3>(key));
    g.mask_mul = std::get<4>(key);
    g.mask_add = std::get<5>(key);
    g.mask2_tex = std::get<7>(key);
    g.mask2_code = float(std::get<8>(key));
    g.mask2_mul = std::get<9>(key);
    g.mask2_add = std::get<10>(key);
    g.depth_blend = std::get<11>(key);
    {
        const int ei = std::get<12>(key);
        if (ei > 0 && std::size_t(ei) < pf.emis_table.size())
            for (int k = 0; k < 4; ++k) g.emis[k] = pf.emis_table[std::size_t(ei)][std::size_t(k)];
        if (ei > 0 && std::size_t(ei) < pf.emis_tex.size()) g.emis_tex = pf.emis_tex[std::size_t(ei)];
    }
    g.first = uint32_t(first);
    g.count = uint32_t(quads * 6);
    g.blend = std::get<0>(key);
    g.glow = (std::get<6>(key) & 4) != 0;
    g.mask_alone = (std::get<6>(key) & 8) != 0;
    g.displace = (std::get<6>(key) & 16) != 0;
    return g;
}

static inline void fog_vertex(const ParticleFrame& pf, const SceneRenderer::Tunables& tn, SceneRenderer::ParticleVertex& pv, std::uint32_t blend, int fogged) {
    if (const float fa = pf.sr.fog_alpha_at(pv.pos[0], pv.pos[1]); fa > 0.0f) {
        const float keep = 1.0f - fa;
        pv.color[0] *= keep; pv.color[1] *= keep; pv.color[2] *= keep;
        if (blend != formats::kBlendAlphaBlend && blend != formats::kBlendOpaque) pv.color[3] *= keep;
    }
    if (fogged && tn.height_fog) {
        float f = 0.0f;
        if (tn.gamma_space) {
            const Vec3 vv{pv.pos[0] - pf.cam.eye.x, pv.pos[1] - pf.cam.eye.y, pv.pos[2] - pf.cam.eye.z};
            const float dist = std::sqrt(dot(vv, vv));
            f = tn.fog_density * dist * std::exp((tn.fog_start - pf.cam.eye.z) * tn.fog_falloff);
            if (std::fabs(vv.z) > 0.01f) {
                const float ft = std::min(std::max(tn.fog_falloff * vv.z, -80.0f), 80.0f);
                f = ft == 0.0f ? 0.0f : f * (1.0f - std::exp(-ft)) / ft;
            }
        } else {
            const float depth = std::max(tn.fog_start + tn.fog_falloff - pv.pos[2], 0.0f);
            f = 1.0f - std::exp(-tn.fog_density * depth);
        }
        pv.fog[3] = std::min(std::max(f, 0.0f), 1.0f);
        if (fogged == 1)
            for (int k = 0; k < 3; ++k) pv.fog[k] = tn.fog_color[k];
    }
}

static void flatten_sorted(ParticleFrame& pf, std::vector<SceneRenderer::ParticleVertex>& pverts, std::vector<SceneRenderer::ParticleGroup>& pgroups) {
    const SceneRenderer::Tunables& tn = pf.sr.tunables();
    for (auto& kv : pf.by_key) {
        const std::uint32_t blend = std::get<0>(kv.first);
        if (blend == formats::kBlendAlphaBlend || blend == formats::kBlendOpaque)
            std::stable_sort(kv.second.begin(), kv.second.end(), [](const PQuad& a, const PQuad& b) { return a.depth > b.depth; });
        pgroups.push_back(group_of(pf, kv.first, pverts.size(), kv.second.size()));
        for (const PQuad& pq : kv.second)
            for (int vi : {0, 1, 2, 0, 2, 3}) {
                SceneRenderer::ParticleVertex pv = pq.v[vi];
                fog_vertex(pf, tn, pv, blend, std::get<6>(kv.first) & 3);
                pverts.push_back(pv);
            }
    }
}

static void flatten_groups(ParticleFrame& pf, std::vector<SceneRenderer::ParticleVertex>& pverts, std::vector<SceneRenderer::ParticleGroup>& pgroups) {
    const SceneRenderer::Tunables& tn = pf.sr.tunables();
    pverts.reserve(pverts.size() + pf.groups.quads() * 6);
    const auto far_first = [](const PKey& key) { return std::get<0>(key) == formats::kBlendAlphaBlend || std::get<0>(key) == formats::kBlendOpaque; };
    pf.groups.in_order(far_first, [&](const PKey& key, const QuadRef* quads, const std::uint32_t* order, std::size_t count) {
        const std::uint32_t blend = std::get<0>(key);
        pgroups.push_back(group_of(pf, key, pverts.size(), count));
        const std::size_t first = pverts.size();
        pverts.resize(first + count * 6);
        SceneRenderer::ParticleVertex* const start = pverts.data() + first;
        const auto fill = [&](int from, int end) {
            SceneRenderer::ParticleVertex* to = start + std::size_t(from) * 6;
            for (std::size_t k = std::size_t(from); k < std::size_t(end); ++k) {
                SceneRenderer::ParticleVertex v[4];
                std::memcpy(v, quads[order[k]].quad->v, sizeof(v));
                for (SceneRenderer::ParticleVertex& pv : v) fog_vertex(pf, tn, pv, blend, std::get<6>(key) & 3);
                std::memcpy(to, v, sizeof(v[0]) * 3);
                to[3] = v[0];
                std::memcpy(to + 4, v + 2, sizeof(v[0]) * 2);
                to += 6;
            }
        };
        if (count < 512 || particle_workers_old()) fill(0, int(count));
        else core::RowPool::instance().run(0, int(count), 256, fill);
    });
}

void build_particles(SceneRenderer& sr, const std::vector<const SceneInstance*>& live,
                     const Camera& cam,
                     std::vector<SceneRenderer::ParticleVertex>& pverts,
                     std::vector<SceneRenderer::ParticleGroup>& pgroups) {
    if (OMC_ENV_ONCE("OMC_NO_PARTICLES")) return;
    thread_local ParticleKept kept;
    ParticleFrame pf(sr, cam, kept.groups);
    kept.same_model.clear();
    kept.sources.clear();
    kept.emitters.clear();
    kept.trailed.begin();
    kept.ribbons.begin();
    kept.ids.clear();
    for (const SceneInstance* inst : live) kept.ids.push_back(inst->model->particles.empty() ? 0 : source_id_of(kept, *inst));
    const bool limited = pf.most_drawn != std::size_t(-1) || pf.most_ribbons != std::size_t(-1);
    const auto scenery_last = [&](const auto& add) {
        for (const bool scenery : {false, true})
            for (std::size_t i = 0; i < live.size(); ++i)
                if ((limited && live[i]->scenery) == scenery) add(*live[i], kept.ids[i]);
    };
    scenery_last([&](const SceneInstance& inst, std::uint64_t id) { add_source(pf, kept, inst, id); });
    pf.lap.lap("par.material");
    if (!frame_pose_old()) sr.frame_poses().solve();
    pf.lap.lap("par.pose_now");
    fill_sources(pf, kept);
    pf.lap.lap("par.particles");
    scenery_last([&](const SceneInstance& inst, std::uint64_t) { add_ribbons(pf, kept.ribbons, inst); });
    pf.merge(kept.ribbons, 0, kept.ribbons.runs.size());
    pf.lap.lap("par.ribbons");
    if (particle_switches().sort_old) flatten_sorted(pf, pverts, pgroups);
    else flatten_groups(pf, pverts, pgroups);
    pf.lap.lap("par.flatten");
}

}
