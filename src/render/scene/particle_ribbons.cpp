#include "particle_build.hpp"
#include "clip_blend.hpp"


namespace omc::render {

namespace {

using RibbonRing = std::vector<SceneRenderer::ParticleVertex>;

struct Ribbon {
    explicit Ribbon(const formats::M3Ribbon& of) : rb(of) {}

    const formats::M3Ribbon& rb;
    float hang_len = 0.0f;
    bool hang = false, planar_hang = false, lit = false, spline = false;
    std::uint32_t type = 0;
    int tex = -1, emis = 0, nseg = 1;
    std::uint32_t blend = formats::kBlendAlphaAdd;
    float anim[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    float uvx[3] = {1.0f, 1.0f, 0.0f};
    float bright = 1.0f, uv_c = 1.0f, uv_s = 0.0f;
    float w3[3] = {0.0f, 0.0f, 0.0f};
    Vec3 A, B, ab, T0, T1;
    Vec3 hang_side{0.0f, 0.0f, 0.0f};

    PKey key() const { return PKey{blend, tex, -1, 0, 1.0f, 0.0f, 0, -1, 0, 1.0f, 0.0f, 0.0f, emis}; }
};

struct RibbonPoint {
    int k = 0;
    float t = 0.0f, hw = 0.0f;
    Vec3 P, along, side;
};

}

static float three_point(float a, float b, float c, float t) {
    return t < 0.5f ? a + (b - a) * (t * 2.0f) : b + (c - b) * ((t - 0.5f) * 2.0f);
}

void add_trail(const ParticleFrame& pf, const PKey& key, std::vector<TrailPt>& trail_pts, QuadRuns& out) {
    std::sort(trail_pts.begin(), trail_pts.end(), [](const TrailPt& a, const TrailPt& b) { return a.age < b.age; });
    const float span = std::max(trail_pts.back().age - trail_pts.front().age, 1e-4f);
    for (std::size_t k = 0; k + 1 < trail_pts.size(); ++k) {
        const TrailPt& p0 = trail_pts[k];
        const TrailPt& p1 = trail_pts[k + 1];
        const Vec3 seg = sub(p1.c, p0.c);
        if (dot(seg, seg) < 1e-10f) continue;
        const Vec3 view = normalize(sub(p0.c, pf.cam.eye));
        const Vec3 sd = cross(seg, view);
        if (dot(sd, sd) < 1e-12f) continue;
        const Vec3 sn = normalize(sd);
        const TrailPt* pp[2] = {&p0, &p1};
        SceneRenderer::ParticleVertex q[4];
        for (int e = 0; e < 2; ++e) {
            const TrailPt& t = *pp[e];
            const float hw = t.size * 0.5f;
            const float u = (t.age - trail_pts.front().age) / span;
            for (int sgn = 0; sgn < 2; ++sgn) {
                SceneRenderer::ParticleVertex& v = q[e == 0 ? (sgn == 0 ? 0 : 3) : (sgn == 0 ? 1 : 2)];
                const float s = sgn == 0 ? -hw : hw;
                v.pos[0] = t.c.x + sn.x * s;
                v.pos[1] = t.c.y + sn.y * s;
                v.pos[2] = t.c.z + sn.z * s;
                v.uv[0] = u;
                v.uv[1] = sgn == 0 ? 0.0f : 1.0f;
                v.color[0] = t.rgb[0];
                v.color[1] = t.rgb[1];
                v.color[2] = t.rgb[2];
                v.color[3] = t.fade;
            }
        }
        PQuad pq;
        pq.depth = dot(sub(p0.c, pf.cam.eye), pf.fwd);
        for (int kk = 0; kk < 4; ++kk) pq.v[kk] = q[kk];
        out.put(pf, key, pq);
    }
}

static bool ribbon_shown(const ParticleSource& src, Ribbon& r) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Ribbon& rb = r.rb;
    static const bool kFreeHang = std::getenv("OMC_NO_FREE_RIBBON_HANG") == nullptr;
    if (kFreeHang && rb.end_bone < 0 && rb.version == 6 && rb.raw.size() >= 424) {
        float g = 0.0f, life = 0.0f;
        std::memcpy(&g, &rb.raw[188], 4);
        std::memcpy(&life, &rb.raw[420], 4);
        if (g < 0.0f && g > -100.0f && life > 0.0f && life < 30.0f) r.hang_len = 0.5f * -g * life * life;
    }
    r.hang = r.hang_len > 0.0f;
    if (rb.version == 6 && rb.raw.size() >= 396) std::memcpy(&r.type, &rb.raw[392], 4);
    r.planar_hang = r.hang && r.type == 1;
    if (!rb.has_fields || (rb.end_bone < 0 && !r.hang)) return false;
    if (!formats::fx_material_drawable(m, rb.material_ref_index)) return false;
    if (rb.bone >= src.bw.size() || (!r.hang && size_t(rb.end_bone) >= src.bw.size())) return false;
    static const bool kRibHidden = std::getenv("OMC_RIBBON_ON_HIDDEN_BONE") != nullptr;
    if (!kRibHidden) {
        auto collapsed = [](const Mat4& q) { return q.m[0] * q.m[0] + q.m[1] * q.m[1] + q.m[2] * q.m[2] < 1e-10f; };
        static const bool kEndScaleOld = std::getenv("OMC_RIBBON_END_SCALE_OLD") != nullptr;
        const bool end_hides = kEndScaleOld || inst.beam_bone < 0;
        if (collapsed(src.bw[rb.bone]) || (!r.hang && end_hides && collapsed(src.bw[size_t(rb.end_bone)]))) return false;
    }
    return true;
}

static void ribbon_look(const ParticleFrame& pf, const ParticleSource& src, int rm, Ribbon& r) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const char* used = "Diffuse";
    if (formats::fx_material_old()) {
        r.tex = pf.sr.resolve_texture(m, rm, "Diffuse", pf.sr.default_white());
    } else {
        r.tex = pf.sr.resolve_texture(m, rm, "Diffuse", -1);
        if (r.tex < 0) { r.tex = pf.sr.resolve_texture(m, rm, "Emissive", -1); used = "Emissive"; }
        if (r.tex < 0) { r.tex = pf.sr.resolve_texture(m, rm, "Emissive2", pf.sr.default_white()); used = "Emissive2"; }
        if (std::string(used) != "Diffuse")
            for (const formats::M3Layer& L : m.materials[size_t(rm)].layers)
                if (L.usage == used) { r.bright = L.anim.bright_mult * m.materials[size_t(rm)].emis_mult; break; }
    }
    r.blend = m.materials[size_t(rm)].blend_mode;
    if (r.blend > formats::kBlendAlphaAdd) r.blend = formats::kBlendAlphaBlend;
    static const bool kRibUnlitOld = std::getenv("OMC_RIBBON_UNLIT_OLD") != nullptr;
    r.lit = !kRibUnlitOld && std::string(used) == "Diffuse" && (m.materials[size_t(rm)].flags & 0x10u) == 0 &&
           r.blend != formats::kBlendAdd && r.blend != formats::kBlendAlphaAdd && pf.sr.tunables().rig.present;
    material_anim_now(inst, rm, r.anim);
    material_uv_now(inst, rm, r.uvx);
}

static void ribbon_team(ParticleFrame& pf, const ParticleSource& src, Ribbon& r) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Ribbon& rb = r.rb;
    static const bool kRibTeam = std::getenv("OMC_NO_RIBBON_TEAM_COLOR") == nullptr;
    if (kRibTeam && inst.team[3] > 0.0f && inst.team[3] < 1.5f)
        if (const int rm = formats::ribbon_material(m, rb); rm >= 0)
            for (const formats::M3Layer& L : m.materials[size_t(rm)].layers)
                if (L.usage == "Diffuse" && !L.raw_record.empty() && L.word44 == 1) {
                    r.emis = pf.add_emissive({0.0f, 0.0f, 0.0f, 4.0f});
                    break;
                }
}

static void ribbon_width(const ParticleSource& src, Ribbon& r) {
    const SceneInstance& inst = src.inst;
    const formats::M3Ribbon& rb = r.rb;
    const float cs = std::cos(r.uvx[2]), sn = std::sin(r.uvx[2]);
    r.uv_c = cs;
    r.uv_s = sn;
    for (int k = 0; k < 3; ++k) r.w3[k] = rb.width[k];
    if (rb.width_flags && inst.seq >= 0)
        layer_field_now(inst, rb.width_interp, rb.width_flags, rb.width_id, 3, rb.width, r.w3);
    static const bool kTubeHalf = std::getenv("OMC_RIBBON_TUBE_HALF_WIDTH") != nullptr;
    static const bool kV6WidthOld = std::getenv("OMC_RIBBON_V6_WIDTH_OLD") != nullptr;
    static const bool kV9WidthOld = std::getenv("OMC_ACTOR_VISUALS_OLD") != nullptr;
    if (!kTubeHalf && rb.sides > 1 && (rb.version == 8 || (rb.version == 9 && !kV9WidthOld) || (rb.version == 6 && !kV6WidthOld)))
        for (float& w : r.w3) w *= 0.25f;
    static const bool kV6QuarterOld = std::getenv("OMC_RIBBON_V6_QUARTER_OLD") != nullptr;
    if (!kTubeHalf && !kV6QuarterOld && !kV6WidthOld && rb.sides > 1 && rb.version == 6 && !r.hang)
        for (float& w : r.w3) w *= 0.5f;
}

static bool ribbon_ends(const ParticleSource& src, Ribbon& r) {
    const SceneInstance& inst = src.inst;
    const formats::M3Ribbon& rb = r.rb;
    r.A = {src.bw[rb.bone].m[12], src.bw[rb.bone].m[13], src.bw[rb.bone].m[14]};
    const Mat4& eb = r.hang ? src.bw[rb.bone] : src.bw[size_t(rb.end_bone)];
    r.B = {eb.m[12], eb.m[13], eb.m[14]};
    if (r.hang) {
        const Mat4& hb = src.bw[rb.bone];
        const float iscale = std::sqrt(inst.world.m[0] * inst.world.m[0] + inst.world.m[1] * inst.world.m[1] + inst.world.m[2] * inst.world.m[2]);
        r.B = Vec3{r.A.x, r.A.y, r.A.z - r.hang_len * iscale};
        r.hang_side = Vec3{hb.m[0], hb.m[1], hb.m[2]};
    }
    r.ab = sub(r.B, r.A);
    if (dot(r.ab, r.ab) < 1e-8f) return false;
    r.nseg = std::min(64, std::max(1, int(rb.divisions + 0.5f)));
    return true;
}

static void ribbon_tangents(const ParticleFrame& pf, const ParticleSource& src, Ribbon& r) {
    const SceneInstance& inst = src.inst;
    const formats::Model& m = src.m;
    const formats::M3Ribbon& rb = r.rb;
    static const bool kStraight = std::getenv("OMC_RIBBON_STRAIGHT") != nullptr;
    r.spline = !kStraight && rb.version == 8 && rb.sides > 1;
    r.T0 = r.T1 = r.ab;
    if (!r.spline) return;
    const Mat4& eb = r.hang ? src.bw[rb.bone] : src.bw[size_t(rb.end_bone)];
    static const float kTanScale = std::getenv("OMC_RIBBON_TANGENT_SCALE") ? float(std::atof(std::getenv("OMC_RIBBON_TANGENT_SCALE"))) : 1.5f;
    float chord = std::sqrt(dot(r.ab, r.ab));
    static const bool kReachChord = std::getenv("OMC_RIBBON_REACH_TANGENT_CHORD") != nullptr;
    if (!kReachChord && inst.reach_tip_bone >= 0) {
        const std::vector<Mat4>& raw = pf.sr.frame_poses().get(m, src.seq, src.time, -1, 0.0f, glayers(inst), nullptr);
        if (rb.bone < raw.size() && size_t(rb.end_bone) < raw.size()) {
            const Mat4 r0 = inst.world * raw[rb.bone], r1 = inst.world * raw[size_t(rb.end_bone)];
            const Vec3 d0{r1.m[12] - r0.m[12], r1.m[13] - r0.m[13], r1.m[14] - r0.m[14]};
            chord = std::min(chord, std::sqrt(dot(d0, d0)));
        }
    }
    const float len = chord * kTanScale;
    const Mat4& rbm = src.bw[rb.bone];
    const Vec3 z0 = normalize(Vec3{rbm.m[8], rbm.m[9], rbm.m[10]});
    const Vec3 z1 = normalize(Vec3{eb.m[8], eb.m[9], eb.m[10]});
    r.T0 = Vec3{z0.x * len, z0.y * len, z0.z * len};
    r.T1 = Vec3{-z1.x * len, -z1.y * len, -z1.z * len};
}

static void ribbon_point(const ParticleFrame& pf, const Ribbon& r, RibbonPoint& at) {
    at.t = float(at.k) / float(r.nseg);
    at.P = {r.A.x + r.ab.x * at.t, r.A.y + r.ab.y * at.t, r.A.z + r.ab.z * at.t};
    at.along = r.ab;
    if (r.spline) {
        const float t2 = at.t * at.t, t3 = t2 * at.t;
        const float h00 = 2.0f * t3 - 3.0f * t2 + 1.0f, h10 = t3 - 2.0f * t2 + at.t, h01 = -2.0f * t3 + 3.0f * t2, h11 = t3 - t2;
        const float d00 = 6.0f * t2 - 6.0f * at.t, d10 = 3.0f * t2 - 4.0f * at.t + 1.0f, d01 = -6.0f * t2 + 6.0f * at.t, d11 = 3.0f * t2 - 2.0f * at.t;
        at.P = Vec3{r.A.x * h00 + r.T0.x * h10 + r.B.x * h01 + r.T1.x * h11, r.A.y * h00 + r.T0.y * h10 + r.B.y * h01 + r.T1.y * h11,
                 r.A.z * h00 + r.T0.z * h10 + r.B.z * h01 + r.T1.z * h11};
        at.along = Vec3{r.A.x * d00 + r.T0.x * d10 + r.B.x * d01 + r.T1.x * d11, r.A.y * d00 + r.T0.y * d10 + r.B.y * d01 + r.T1.y * d11,
                     r.A.z * d00 + r.T0.z * d10 + r.B.z * d01 + r.T1.z * d11};
    }
    at.side = r.planar_hang ? r.hang_side : cross(at.along, sub(pf.cam.eye, at.P));
    if (dot(at.side, at.side) < 1e-10f) at.side = pf.right;
    at.side = normalize(at.side);
    at.hw = three_point(r.w3[0], r.w3[1], r.w3[2], at.t);
    if (r.hang) {
        const float sl = std::sqrt(dot(r.hang_side, r.hang_side));
        at.hw *= 0.25f * sl;
    }
}

static void add_ring(ParticleFrame& pf, QuadRuns& out, const Ribbon& r, const RibbonPoint& at, int n, const RibbonRing& tube_prev, const RibbonRing& ring) {
    for (int j = 0; j < n; ++j) {
        PQuad pq;
        pq.depth = dot(sub(at.P, pf.cam.eye), pf.fwd);
        pq.v[0] = tube_prev[size_t(j)]; pq.v[1] = tube_prev[size_t(j) + 1]; pq.v[2] = ring[size_t(j) + 1]; pq.v[3] = ring[size_t(j)];
        out.put(pf, r.key(), pq);
    }
}

static int half_tube(const ParticleFrame& pf, const Ribbon& r, const RibbonPoint& at, RibbonRing& ring) {
    const formats::M3Ribbon& rb = r.rb;
    const int cols = std::max(2, int(rb.sides) / 2);
    const Vec3 tocam = normalize(cross(at.side, at.along));
    const Vec3 outw = dot(tocam, sub(pf.cam.eye, at.P)) >= 0.0f ? tocam : Vec3{-tocam.x, -tocam.y, -tocam.z};
    ring.assign(size_t(cols) + 1, SceneRenderer::ParticleVertex{});
    for (int j = 0; j <= cols; ++j) {
        const float a = 3.1415927f * float(j) / float(cols);
        const float ca = -std::cos(a), sa = std::sin(a);
        const Vec3 n{at.side.x * ca + outw.x * sa, at.side.y * ca + outw.y * sa, at.side.z * ca + outw.z * sa};
        float shade[3] = {1.0f, 1.0f, 1.0f};
        const SceneRenderer::Tunables& lt = pf.sr.tunables();
        if (lt.rig.present) {
            const RigLight* ls[3] = {&lt.rig.key, &lt.rig.fill, &lt.rig.back};
            for (int c = 0; c < 3; ++c) shade[c] = lt.rig.ambient[c];
            for (const RigLight* l : ls) {
                if (!l->present) continue;
                const float nl = std::max(0.0f, -(n.x * l->dir.x + n.y * l->dir.y + n.z * l->dir.z));
                for (int c = 0; c < 3; ++c) shade[c] += l->color[c] * nl;
            }
        }
        SceneRenderer::ParticleVertex& rv = ring[size_t(j)];
        rv.pos[0] = at.P.x + at.side.x * at.hw * ca;
        rv.pos[1] = at.P.y + at.side.y * at.hw * ca;
        rv.pos[2] = at.P.z + at.side.z * at.hw * ca;
        const float bu = 0.5f * float(j) / float(cols) * r.uvx[0], bv = at.t * r.uvx[1];
        rv.uv[0] = bu * r.uv_c - bv * r.uv_s + r.anim[0];
        rv.uv[1] = bu * r.uv_s + bv * r.uv_c + r.anim[1];
        for (int ch = 0; ch < 3; ++ch)
            rv.color[ch] = three_point(rb.color[0][ch], rb.color[1][ch], rb.color[2][ch], at.t) * r.anim[3] * shade[ch] * r.bright;
        rv.color[3] = three_point(rb.color[0][3], rb.color[1][3], rb.color[2][3], at.t);
    }
    return cols;
}

static int full_tube(const ParticleFrame& pf, const ParticleSource& src, const Ribbon& r, const RibbonPoint& at, RibbonRing& ring) {
    const SceneInstance& inst = src.inst;
    const formats::M3Ribbon& rb = r.rb;
    const int n = std::min(32, int(rb.sides));
    const Vec3 tn = normalize(at.along);
    Vec3 bn = cross(tn, Vec3{1.0f, 0.0f, 0.0f});
    bn = dot(bn, bn) < 1e-10f ? Vec3{0.0f, 1.0f, 0.0f} : normalize(bn);
    const Vec3 nn = normalize(cross(tn, bn));
    ring.assign(size_t(n) + 1, SceneRenderer::ParticleVertex{});
    for (int j = 0; j <= n; ++j) {
        const float a = 6.2831853f * float(j) / float(n);
        const float ca = std::cos(a), sa = std::sin(a);
        const Vec3 o{nn.x * ca + bn.x * sa, nn.y * ca + bn.y * sa, nn.z * ca + bn.z * sa};
        float shade[3] = {1.0f, 1.0f, 1.0f};
        if (r.lit) {
            const SceneRenderer::Tunables& lt = pf.sr.tunables();
            const RigLight* ls[3] = {&lt.rig.key, &lt.rig.fill, &lt.rig.back};
            const float amul = lt.gamma_space ? lt.hdr_ambient_mult : 1.0f, dmul = lt.gamma_space ? lt.hdr_diffuse_mult : 1.0f;
            for (int c = 0; c < 3; ++c) shade[c] = lt.rig.ambient[c] * amul;
            for (const RigLight* l : ls) {
                if (!l->present) continue;
                const float nl = std::clamp(-(o.x * l->dir.x + o.y * l->dir.y + o.z * l->dir.z), 0.0f, 1.0f);
                for (int c = 0; c < 3; ++c) shade[c] += l->color[c] * dmul * nl;
            }
        }
        SceneRenderer::ParticleVertex& rv = ring[size_t(j)];
        rv.pos[0] = at.P.x + o.x * at.hw;
        rv.pos[1] = at.P.y + o.y * at.hw;
        rv.pos[2] = at.P.z + o.z * at.hw;
        const float bu = float(j) / float(n) * r.uvx[0], bv = at.t * r.uvx[1];
        rv.uv[0] = bu * r.uv_c - bv * r.uv_s + r.anim[0];
        rv.uv[1] = bu * r.uv_s + bv * r.uv_c + r.anim[1];
        for (int ch = 0; ch < 3; ++ch)
            rv.color[ch] = r.emis > 0 ? inst.team[size_t(ch)] : three_point(rb.color[0][ch], rb.color[1][ch], rb.color[2][ch], at.t) * r.anim[3] * r.bright * shade[ch];
        rv.color[3] = three_point(rb.color[0][3], rb.color[1][3], rb.color[2][3], at.t);
    }
    return n;
}

static void strip_shade(ParticleFrame& pf, const Ribbon& r, const RibbonPoint& at, float (&fshade)[3]) {
    Vec3 fn = cross(at.side, at.along);
    if (dot(fn, fn) > 1e-12f) {
        fn = normalize(fn);
        if (dot(fn, sub(pf.cam.eye, at.P)) < 0.0f) fn = Vec3{-fn.x, -fn.y, -fn.z};
        const SceneRenderer::Tunables& lt = pf.sr.tunables();
        const RigLight* ls[3] = {&lt.rig.key, &lt.rig.fill, &lt.rig.back};
        const float amul = lt.gamma_space ? lt.hdr_ambient_mult : 1.0f, dmul = lt.gamma_space ? lt.hdr_diffuse_mult : 1.0f;
        for (int c = 0; c < 3; ++c) fshade[c] = lt.rig.ambient[c] * amul;
        for (const RigLight* l : ls) {
            if (!l->present) continue;
            const float nl = std::clamp(-(fn.x * l->dir.x + fn.y * l->dir.y + fn.z * l->dir.z), 0.0f, 1.0f);
            for (int c = 0; c < 3; ++c) fshade[c] += l->color[c] * dmul * nl;
        }
        if (r.emis > 0 && at.k == 0)
            pf.emis_table[size_t(r.emis)] = {std::max(fshade[0], 1e-3f), std::max(fshade[1], 1e-3f), std::max(fshade[2], 1e-3f), 4.0f};
    }
}

static void add_strip(ParticleFrame& pf, const ParticleSource& src, const Ribbon& r, const RibbonPoint& at, SceneRenderer::ParticleVertex (&prev)[2]) {
    const SceneInstance& inst = src.inst;
    const formats::M3Ribbon& rb = r.rb;
    float fshade[3] = {1.0f, 1.0f, 1.0f};
    if (r.lit) strip_shade(pf, r, at, fshade);
    SceneRenderer::ParticleVertex v[2];
    for (int e = 0; e < 2; ++e) {
        const float sgn = e == 0 ? -1.0f : 1.0f;
        v[e].pos[0] = at.P.x + at.side.x * at.hw * sgn;
        v[e].pos[1] = at.P.y + at.side.y * at.hw * sgn;
        v[e].pos[2] = at.P.z + at.side.z * at.hw * sgn;
        const float bu = at.t * r.uvx[0], bv = float(e) * r.uvx[1];
        v[e].uv[0] = bu * r.uv_c - bv * r.uv_s + r.anim[0];
        v[e].uv[1] = bu * r.uv_s + bv * r.uv_c + r.anim[1];
        for (int ch = 0; ch < 3; ++ch)
            v[e].color[ch] = r.emis > 0 ? inst.team[size_t(ch)] : three_point(rb.color[0][ch], rb.color[1][ch], rb.color[2][ch], at.t) * r.anim[3] * r.bright * fshade[ch];
        v[e].color[3] = three_point(rb.color[0][3], rb.color[1][3], rb.color[2][3], at.t);
    }
    if (at.k > 0) {
        PQuad pq;
        const Vec3 mid{(prev[0].pos[0] + v[1].pos[0]) * 0.5f, (prev[0].pos[1] + v[1].pos[1]) * 0.5f,
                       (prev[0].pos[2] + v[1].pos[2]) * 0.5f};
        pq.depth = dot(sub(mid, pf.cam.eye), pf.fwd);
        pq.v[0] = prev[0]; pq.v[1] = prev[1]; pq.v[2] = v[1]; pq.v[3] = v[0];
        src.out.put(pf, r.key(), pq);
    }
    prev[0] = v[0];
    prev[1] = v[1];
}

void add_ribbon(ParticleFrame& pf, const ParticleSource& src, const formats::M3Ribbon& rb) {
    const formats::Model& m = src.m;
    Ribbon r(rb);
    if (!ribbon_shown(src, r)) return;
    r.tex = pf.sr.default_white();
    if (const int rm = formats::ribbon_material(m, rb); rm >= 0) ribbon_look(pf, src, rm, r);
    ribbon_team(pf, src, r);
    ribbon_width(src, r);
    if (!ribbon_ends(src, r) || (src.inst.scenery && pf.ribbons >= pf.most_ribbons)) return;
    const std::size_t before = src.out.quads.size();
    ribbon_tangents(pf, src, r);
    SceneRenderer::ParticleVertex prev[2];
    thread_local RibbonRing tube_prev, ring;
    tube_prev.clear();
    static const bool kFlatStrip = std::getenv("OMC_RIBBON_FLAT_STRIP") != nullptr;
    const bool half = r.spline && !kFlatStrip;
    const bool full = rb.version == 6 && r.type == 2 && rb.sides > 1 && !r.hang;
    RibbonPoint at;
    for (at.k = 0; at.k <= r.nseg; ++at.k) {
        ribbon_point(pf, r, at);
        if (!half && !full) {
            add_strip(pf, src, r, at, prev);
            continue;
        }
        const int n = half ? half_tube(pf, r, at, ring) : full_tube(pf, src, r, at, ring);
        if (at.k > 0) add_ring(pf, src.out, r, at, n, tube_prev, ring);
        std::swap(tube_prev, ring);
    }
    if (src.out.quads.size() > before) ++pf.ribbons;
}

}
