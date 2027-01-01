#include "particle_build.hpp"

#include "omc/core/env_once.hpp"

namespace omc::render {

bool particle_bursts_old() {
    static const bool old = std::getenv("OMC_PARTICLE_BURSTS_OLD") != nullptr;
    return old;
}

bool particle_rate_old() {
    static const bool old = std::getenv("OMC_PARTICLE_RATE_OLD") != nullptr;
    return old;
}

static float track_value(const formats::M3Track& track, std::uint16_t interp, float at, float fallback) {
    float v = fallback;
    return sample_track(track, at, interp, 1, &v) ? v : fallback;
}

static float track_peak(const formats::M3Track& track, std::uint16_t interp, float from, float to) {
    float peak = std::max(track_value(track, interp, from, 0.0f), track_value(track, interp, to, 0.0f));
    for (std::size_t k = 0; k < track.keys.size() && k < track.values.size(); ++k)
        if (float(track.keys[k]) > from && float(track.keys[k]) < to) peak = std::max(peak, track.values[k]);
    return peak;
}

static void clip_bursts(const formats::M3Track& track, std::uint16_t interp, float length_ms, int cap, std::vector<ClipBurst>& out) {
    constexpr float kFires = 0.5f;
    out.clear();
    float peak = 0.0f, before = 0.0f, before_at = 0.0f;
    bool high = false;
    const auto close = [&] {
        if (high) out.back().count = std::min(int(peak + 0.5f), cap);
        high = false;
        peak = 0.0f;
    };
    const auto see = [&](float at, float v) {
        if (v < kFires) close();
        else {
            if (!high) {
                const bool climbs = interp != 0 && at > before_at && v > before;
                out.push_back({climbs ? before_at + (at - before_at) * (kFires - before) / (v - before) : at, 0, 0});
                high = true;
            }
            peak = std::max(peak, v);
        }
        before = v;
        before_at = at;
    };
    see(0.0f, track_value(track, interp, 0.0f, 0.0f));
    for (std::size_t k = 0; k < track.keys.size() && k < track.values.size(); ++k)
        if (float(track.keys[k]) > 0.0f && float(track.keys[k]) <= length_ms) see(float(track.keys[k]), track.values[k]);
    close();
    if (out.size() > 1 && out.front().at_ms <= 0.0f && out.back().at_ms >= length_ms) out.pop_back();
    int first = 0;
    for (ClipBurst& b : out) {
        b.first = first;
        first += b.count;
    }
}

static void live_rate_now(const ParticleSource& src, Emitter& em) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Particle& pe = em.pe;
    EmitterRate& rate = em.rate;
    rate.rate_ref.interp = pe.rate_interp;
    rate.rate_ref.anim_flags = pe.rate_anim_flags;
    rate.rate_ref.anim_id = pe.rate_anim_id;
    rate.rate_ref.init[0] = pe.emission_rate;
    rate.live_rate = 
        animated_scalar(m, src.seq, rate.rate_ref, inst.time_ms, pe.emission_rate, glayers(inst));
    em.live_radius = pe.area_radius;
    if (!particle_switches().area_old && pe.area_radius_flags != 0) {
        formats::M3AnimRef area_ref;
        area_ref.interp = pe.area_radius_interp;
        area_ref.anim_flags = pe.area_radius_flags;
        area_ref.anim_id = pe.area_radius_id;
        area_ref.init[0] = pe.area_radius;
        em.live_radius = std::max(0.0f, animated_scalar(m, src.seq, area_ref, inst.time_ms, pe.area_radius, glayers(inst)));
    }
    rate.n = formats::particle_count_at_rate(pe, rate.live_rate);
    static const bool kBurstCount = std::getenv("OMC_PAR_BURST_COUNT") != nullptr;
    if (kBurstCount && pe.rate_anim_flags && inst.seq >= 0 && std::size_t(inst.seq) < m.sequences.size() &&
        (m.sequences[std::size_t(inst.seq)].flags & 0x1u) != 0 && pe.lifetime > 0.0f) {
        const float t1 = inst.time_ms, t0 = std::max(0.0f, inst.time_ms - pe.lifetime * 1000.0f);
        float emitted = 0.0f;
        constexpr int kSteps = 24;
        const float dt = (t1 - t0) / float(kSteps);
        for (int k = 0; k < kSteps; ++k)
            emitted += std::max(0.0f, animated_scalar(m, src.seq, rate.rate_ref, t0 + dt * (float(k) + 0.5f), pe.emission_rate)) * dt / 1000.0f;
        rate.n = std::min(rate.n, int(std::lround(emitted)));
    }
}

static void trace_active(const ParticleFrame& pf, const ParticleSource& src, const Emitter& em) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Particle& pe = em.pe;
    const EmitterRate& rate = em.rate;
    if (const char* ta = pf.env.par_trace_active; ta && unsigned(std::atoi(ta)) == m.vertex_count && pe.emission_rate == 0.0f && rate.live_rate > 0.0f) {
        static int act = 0;
        if (act < 30) {
            ++act;
            std::fprintf(stderr, "[paract] emitter %zu seq %d '%s' t %.0f live rate %.2f n %d rate_anim %u\n", std::size_t(&pe - m.particles.data()), inst.seq,
                         inst.seq >= 0 && std::size_t(inst.seq) < m.sequences.size() ? m.sequences[std::size_t(inst.seq)].name.c_str() : "?", double(inst.time_ms),
                         double(rate.live_rate), rate.n, unsigned(pe.rate_anim_id));
        }
    }
}

static void trace_emitter(const ParticleFrame& pf, const ParticleSource& src, const Emitter& em) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Particle& pe = em.pe;
    const EmitterRate& rate = em.rate;
    if (const char* tv = pf.env.par_trace_verts; tv && unsigned(std::atoi(tv)) == m.vertex_count) {
        static int traced = 0;
        if (traced < 40) {
            ++traced;
            std::fprintf(stderr, "[par] emitter %zu bone %u seq %d t %.0f origin %.2f %.2f %.2f inst %.2f %.2f %.2f rate init %.2f live %.2f n %d life %.2f speed %.2f size %.2f/%.2f/%.2f blend %u tex %d (white %d) bright %.2f mat %d emis %d\n",
                         std::size_t(&pe - m.particles.data()), unsigned(pe.bone), inst.seq, double(inst.time_ms), double(em.now.origin.x), double(em.now.origin.y), double(em.now.origin.z),
                         double(inst.world.m[12]), double(inst.world.m[13]), double(inst.world.m[14]), double(pe.emission_rate), double(rate.live_rate), rate.n, double(pe.lifetime),
                         double(pe.emission_speed), double(pe.size_start), double(pe.size_mid), double(pe.size_end), unsigned(em.look.blend), em.look.tex, pf.sr.default_white(), double(em.look.bright),
                         formats::particle_material(m, pe), em.look.emis);
            std::fprintf(stderr, "[par]   lod reduce %u cut %u (ext %d)\n", unsigned(pe.lod_reduce), unsigned(pe.lod_cut), int(pe.has_ext));
            std::fprintf(stderr, "[par]   v%u speed2 %.2f rand %d life2 %.2f rand %d addflags 0x%x rate anim flags %u id %08x flipbook %ux%u phase %u %u %u len %.2f random %d\n", unsigned(pe.version), double(pe.emission_speed2), int(pe.rand_speed2), double(pe.lifetime2), int(pe.rand_life2), unsigned(pe.additional_flags),
                         unsigned(pe.rate_anim_flags), unsigned(pe.rate_anim_id), unsigned(pe.flip_cols), unsigned(pe.flip_rows), unsigned(pe.flip_phase[0]), unsigned(pe.flip_phase[1]),
                         unsigned(pe.flip_phase[2]), double(pe.flip_phase1_len), int(pe.flip_random_start));
            std::fprintf(stderr, "[par]   has_color %d rgba0 %.2f %.2f %.2f %.2f rgba1 %.2f %.2f %.2f %.2f rgba2 %.2f %.2f %.2f %.2f mid %.2f/%.2f mask %d code %d x%.2f +%.2f mask2 %d code %d x%.2f +%.2f fog %d ptype %u shape %d zacc %.2f slow %.2f\n",
                         int(pe.has_color), double(pe.color[0][0]), double(pe.color[0][1]), double(pe.color[0][2]), double(pe.color[0][3]), double(pe.color[1][0]), double(pe.color[1][1]), double(pe.color[1][2]), double(pe.color[1][3]),
                         double(pe.color[2][0]), double(pe.color[2][1]), double(pe.color[2][2]), double(pe.color[2][3]), double(pe.color_mid_at), double(pe.alpha_mid_at), em.look.mask, em.look.mask_code, double(em.look.mask_mul), double(em.look.mask_add),
                         em.look.mask2, em.look.mask2_code, double(em.look.mask2_mul), double(em.look.mask2_add), em.look.fog, unsigned(pe.ptype), int(pe.shape), double(pe.z_accel), double(pe.slowdown));
            std::fprintf(stderr, "[par]   area %.2f %.2f %.2f radius %.2f angle %.2f %.2f spread %.2f %.2f tail2 %d randsize %d size2 %.3f %.3f %.3f etype %u scale %.3f bone scale %.3f %.3f %.3f\n", double(pe.area_size[0]),
                         double(pe.area_size[1]), double(pe.area_size[2]), double(pe.area_radius), double(pe.angle[0]), double(pe.angle[1]), double(pe.spread[0]), double(pe.spread[1]), int(pe.has_tail2),
                         int(pe.rand_size2), double(pe.size2[0]), double(pe.size2[1]), double(pe.size2[2]), unsigned(pe.emission_type),
                         double(std::sqrt(inst.world.m[0] * inst.world.m[0] + inst.world.m[1] * inst.world.m[1] + inst.world.m[2] * inst.world.m[2])),
                         double(std::sqrt(em.now.mb.m[0] * em.now.mb.m[0] + em.now.mb.m[1] * em.now.mb.m[1] + em.now.mb.m[2] * em.now.mb.m[2])), double(std::sqrt(em.now.mb.m[4] * em.now.mb.m[4] + em.now.mb.m[5] * em.now.mb.m[5] + em.now.mb.m[6] * em.now.mb.m[6])),
                         double(std::sqrt(em.now.mb.m[8] * em.now.mb.m[8] + em.now.mb.m[9] * em.now.mb.m[9] + em.now.mb.m[10] * em.now.mb.m[10])));
        }
    }
}

static void rate_history(const ParticleSource& src, Emitter& em) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Particle& pe = em.pe;
    EmitterRate& rate = em.rate;
    if (particle_switches().range && pe.rand_life2 && pe.lifetime2 > 0.0f && pe.lifetime > 0.0f)
        rate.n = int(float(rate.n) * 0.5f * (pe.lifetime + pe.lifetime2) / pe.lifetime + 0.5f);
    static const bool kParSteady = std::getenv("OMC_PAR_STEADY") != nullptr;
    rate.one_shot = inst.seq >= 0 && std::size_t(inst.seq) < m.sequences.size() && (m.sequences[std::size_t(inst.seq)].flags & 0x1u) != 0;
    rate.clip_len_ms = (inst.seq >= 0 && std::size_t(inst.seq) < m.sequences.size()) ? float(m.sequences[std::size_t(inst.seq)].length_ms()) : 0.0f;
    rate.life_max = std::max(pe.lifetime, (pe.rand_life2 && pe.lifetime2 > 0.0f) ? pe.lifetime2 : 0.0f);
    rate.history = !kParSteady && inst.seq >= 0 && (rate.one_shot || pe.rate_anim_flags);
    static const bool kLayerRateOld = std::getenv("OMC_PAR_LAYER_RATE_OLD") != nullptr;
    rate.hseq = src.seq;
    rate.htime = inst.time_ms;
    rate.hlayer = false;
    if (!kLayerRateOld && pe.rate_anim_flags && glayers(inst) && !find_track(m, src.seq, pe.rate_anim_id))
        for (const ClipLayer& L : *glayers(inst))
            if (L.seq < m.sequences.size() && find_track(m, L.seq, pe.rate_anim_id)) {
                rate.hseq = L.seq;
                rate.htime = L.time_ms;
                rate.hlayer = true;
                break;
            }
    rate.h_one_shot = rate.hlayer ? (m.sequences[rate.hseq].flags & 0x1u) != 0 : rate.one_shot;
    rate.h_len = rate.hlayer ? float(m.sequences[rate.hseq].length_ms()) : rate.clip_len_ms;
    rate.rate_max = rate.live_rate;
    const formats::M3Track* const track = particle_rate_old() || !rate.history || !pe.rate_anim_flags ? nullptr : find_track(m, rate.hseq, pe.rate_anim_id);
    if (track && rate.h_len > 0.0f) {
        const float from = rate.htime - rate.life_max * 1000.0f * em.pace;
        rate.rate_max = std::max(rate.live_rate, track_peak(*track, pe.rate_interp, std::max(from, 0.0f), rate.htime));
        if (from < 0.0f && !rate.h_one_shot) rate.rate_max = std::max(rate.rate_max, track_peak(*track, pe.rate_interp, std::max(from + rate.h_len, 0.0f), rate.h_len));
        float peak = std::max(rate.rate_max, track_peak(*track, pe.rate_interp, 0.0f, rate.h_len));
        if (pe.lifetime > 0.0f && peak * pe.lifetime > float(formats::particle_cap(pe))) peak = float(formats::particle_cap(pe)) / pe.lifetime;
        rate.n = formats::particle_count_at_rate(pe, peak);
        if (particle_switches().range && pe.rand_life2 && pe.lifetime2 > 0.0f && pe.lifetime > 0.0f)
            rate.n = int(float(rate.n) * 0.5f * (pe.lifetime + pe.lifetime2) / pe.lifetime + 0.5f);
        rate.n_steady = rate.n;
        if (rate.rate_max <= 0.0f) rate.n = 0;
        else rate.rate_max = peak;
        return;
    }
    if (rate.history && pe.rate_anim_flags) {
        constexpr int kSteps = 32;
        for (int k = 0; k <= kSteps; ++k) {
            float tb = rate.htime - rate.life_max * 1000.0f * float(k) / float(kSteps);
            if (tb < 0.0f) {
                if (rate.h_one_shot || rate.h_len <= 0.0f) break;
                tb = std::fmod(tb, rate.h_len) + rate.h_len;
            }
            rate.rate_max = std::max(rate.rate_max, animated_scalar(m, rate.hseq, rate.rate_ref, tb, pe.emission_rate));
        }
        if (rate.rate_max > rate.live_rate) {
            rate.n = formats::particle_count_at_rate(pe, rate.rate_max);
            if (particle_switches().range && pe.rand_life2 && pe.lifetime2 > 0.0f && pe.lifetime > 0.0f)
                rate.n = int(float(rate.n) * 0.5f * (pe.lifetime + pe.lifetime2) / pe.lifetime + 0.5f);
        }
    }
}

static void every_burst(const ParticleSource& src, Emitter& em, std::vector<ClipBurst>& layer_bursts) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Particle& pe = em.pe;
    EmitterRate& rate = em.rate;
    rate.n_main = rate.n;
    if (!pe.burst_flags) return;
    const int cap = formats::particle_cap(pe);
    static const bool kBurstWithRateOld = std::getenv("OMC_PAR_BURST_WITH_RATE_OLD") != nullptr;
    if (kBurstWithRateOld && (rate.live_rate > 0.0f || rate.rate_max > 0.0f)) return;
    if (inst.seq >= 0 && rate.clip_len_ms > 0.0f)
        if (const formats::M3Track* track = find_track(m, src.seq, pe.burst_id)) clip_bursts(*track, pe.burst_interp, rate.clip_len_ms, cap, rate.bursts);
    if (!rate.bursts.empty() || rate.live_rate > 0.0f || rate.rate_max > 0.0f) return;
    for (const ClipLayer& L : inst.global_layers) {
        if (L.seq >= m.sequences.size() || L.weight > 0.0f) continue;
        const formats::M3Track* track = find_track(m, L.seq, pe.burst_id);
        const float len = float(m.sequences[L.seq].length_ms());
        if (!track || len <= 0.0f) continue;
        clip_bursts(*track, pe.burst_interp, len, cap, layer_bursts);
        for (const ClipBurst& b : layer_bursts) {
            for (int back = 0; back <= L.turns; ++back) {
                const float since = L.time_ms - b.at_ms + float(back) * len;
                if (since >= rate.life_max * 1000.0f * em.pace) break;
                if (since >= 0.0f) rate.bursts.push_back({inst.time_ms - since, b.count, b.first});
            }
        }
        rate.bursts_once = true;
        if (!rate.bursts.empty()) return;
    }
}

static void rate_bursts(const ParticleSource& src, Emitter& em) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Particle& pe = em.pe;
    EmitterRate& rate = em.rate;
    rate.n_main = rate.n;
    static const bool kBurstWithRateOld = std::getenv("OMC_PAR_BURST_WITH_RATE_OLD") != nullptr;
    const bool rate_on = rate.live_rate > 0.0f || rate.rate_max > 0.0f;
    if (pe.burst_flags && inst.seq >= 0 && (!rate_on || !kBurstWithRateOld) && rate.clip_len_ms > 0.0f) {
        formats::M3AnimRef bref;
        bref.interp = pe.burst_interp;
        bref.anim_flags = pe.burst_flags;
        bref.anim_id = pe.burst_id;
        float peak = 0.0f, first = -1.0f;
        constexpr int kSteps = 64;
        for (int k = 0; k <= kSteps; ++k) {
            const float tb = rate.clip_len_ms * float(k) / float(kSteps);
            const float v = animated_scalar(m, src.seq, bref, tb, 0.0f);
            if (v >= 0.5f && first < 0.0f) first = tb;
            peak = std::max(peak, v);
        }
        if (first >= 0.0f && peak >= 0.5f) {
            rate.burst_t = first;
            const int nb = std::min(int(peak + 0.5f), formats::particle_cap(pe));
            if (rate_on) {
                rate.n_main = rate.n;
                rate.n = rate.n_main + nb;
            } else {
                rate.burst_mode = true;
                rate.n = nb;
                rate.n_main = 0;
            }
        }
    }
    if (!rate.burst_mode && rate.live_rate <= 0.0f && rate.rate_max <= 0.0f && !inst.global_layers.empty()) {
        const LayerBurst lb = layer_burst(m, pe, inst.global_layers, rate.life_max * 1000.0f);
        if (lb.fire) {
            rate.burst_mode = true;
            rate.burst_t = inst.time_ms - lb.age_ms;
            rate.n = lb.count;
        }
    }
}

static void trace_emission(const char* et, const ParticleSource& src, const Emitter& em) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Particle& pe = em.pe;
    const EmitterRate& rate = em.rate;
    static std::map<const formats::Model*, bool> match;
    auto mi = match.find(&m);
    if (mi == match.end()) {
        bool hit = false;
        std::string pat(et);
        for (std::size_t s0 = 0; s0 <= pat.size() && !hit;) {
            const std::size_t e = pat.find('|', s0);
            const std::string tok = pat.substr(s0, e == std::string::npos ? std::string::npos : e - s0);
            if (!tok.empty() && m.name.find(tok) != std::string::npos) hit = true;
            if (e == std::string::npos) break;
            s0 = e + 1;
        }
        mi = match.emplace(&m, hit).first;
    }
    static std::map<std::tuple<const formats::Model*, std::size_t, int, bool>, float> last;
    static int lines = 0;
    const std::size_t ei = std::size_t(&pe - m.particles.data());
    float& lt = last.emplace(std::make_tuple(&m, ei, inst.seq, inst.clip_tail), -1e9f).first->second;
    if (mi->second && lines < 4000 && std::fabs(inst.time_ms - lt) >= 200.0f) {
        lt = inst.time_ms;
        ++lines;
        std::fprintf(stderr, "[emit] '%s' e%zu seq %d '%s' t %.0f tail %d end %.0f rate0 %.2f ranim %u live %.2f max %.2f burst %u bmode %d bt %.0f n %d layers %zu\n",
                     m.name.c_str(), ei, inst.seq, inst.seq >= 0 && std::size_t(inst.seq) < m.sequences.size() ? m.sequences[std::size_t(inst.seq)].name.c_str() : "?",
                     double(inst.time_ms), int(inst.clip_tail), double(inst.emit_end_ms), double(pe.emission_rate), unsigned(pe.rate_anim_flags), double(rate.live_rate),
                     double(rate.rate_max), unsigned(pe.burst_flags), int(rate.burst_mode), double(rate.burst_t), rate.n, inst.global_layers.size());
    }
}

void emitter_rate(const ParticleFrame& pf, const ParticleSource& src, Emitter& em, ParticleScratch& scratch) {
    const formats::M3Particle& pe = em.pe;
    live_rate_now(src, em);
    trace_active(pf, src, em);
    trace_emitter(pf, src, em);
    rate_history(src, em);
    if (particle_bursts_old()) rate_bursts(src, em);
    else every_burst(src, em, scratch.layer_bursts);
    if (const char* et = OMC_ENV_ONCE("OMC_PAR_EMIT_TRACE"); et && (pe.rate_anim_flags || pe.burst_flags)) trace_emission(et, src, em);
}

}
