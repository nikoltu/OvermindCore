#include "omc/ui/layout_paint.hpp"
#include "omc/ui/blur_sheet.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

#if defined(__SSE2__)
#include <emmintrin.h>
#define OMC_PAINT_VEC 1
#elif defined(__aarch64__)
#include <arm_neon.h>
#define OMC_PAINT_VEC 1
#endif

#include "omc/core/par_rows.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/ui/paint_probe.hpp"

namespace omc::ui {

namespace {

struct Region {
    float u0, v0, u1, v1;
    bool flip_x = false, flip_y = false;
};

bool paint_threads_old() {
    static const bool old = std::getenv("OMC_UI_PAINT_THREADS_OLD") != nullptr;
    return old;
}

inline void put_over(std::uint8_t* o, float r, float g, float b, float a, bool additive) {
    if (a <= 0.0f) return;
    if (additive) {
        o[0] = std::uint8_t(std::min(255.0f, o[0] + r * a));
        o[1] = std::uint8_t(std::min(255.0f, o[1] + g * a));
        o[2] = std::uint8_t(std::min(255.0f, o[2] + b * a));
        return;
    }
    const float k = 1.0f - a;
    o[0] = std::uint8_t(r * a + o[0] * k + 0.5f);
    o[1] = std::uint8_t(g * a + o[1] * k + 0.5f);
    o[2] = std::uint8_t(b * a + o[2] * k + 0.5f);
    o[3] = std::uint8_t(a * 255.0f + o[3] * k + 0.5f);
}

inline void put(const PaintTarget& t, int x, int y, float r, float g, float b, float a, bool additive) {
    if (a <= 0.0f) return;
    std::vector<std::uint8_t>& o = *t.rgba;
    const std::size_t i = (std::size_t(y) * t.w + std::size_t(x)) * 4;
    if (paint_premultiplied()) {
        put_over(&o[i], r, g, b, a, additive);
        return;
    }
    if (additive) {
        o[i] = std::uint8_t(std::min(255.0f, o[i] + r * a));
        o[i + 1] = std::uint8_t(std::min(255.0f, o[i + 1] + g * a));
        o[i + 2] = std::uint8_t(std::min(255.0f, o[i + 2] + b * a));
        o[i + 3] = std::uint8_t(std::max(float(o[i + 3]), a * 255.0f));
        return;
    }
    const float da = o[i + 3] / 255.0f;
    const float oa = a + da * (1.0f - a);
    if (oa <= 0.0f) return;
    const float k = da * (1.0f - a);
    o[i] = std::uint8_t((r * a + o[i] * k) / oa + 0.5f);
    o[i + 1] = std::uint8_t((g * a + o[i + 1] * k) / oa + 0.5f);
    o[i + 2] = std::uint8_t((b * a + o[i + 2] * k) / oa + 0.5f);
    o[i + 3] = std::uint8_t(oa * 255.0f + 0.5f);
}

inline void sample(const PaintImage& img, float u, float v, float out[4]) {
    const float fx = std::clamp(u - 0.5f, 0.0f, float(img.w - 1));
    const float fy = std::clamp(v - 0.5f, 0.0f, float(img.h - 1));
    const int x0 = int(fx), y0 = int(fy);
    const int x1 = std::min(x0 + 1, int(img.w) - 1), y1 = std::min(y0 + 1, int(img.h) - 1);
    const float ax = fx - float(x0), ay = fy - float(y0);
    const std::vector<std::uint8_t>& s = *img.rgba;
    const std::size_t i00 = (std::size_t(y0) * img.w + std::size_t(x0)) * 4;
    const std::size_t i10 = (std::size_t(y0) * img.w + std::size_t(x1)) * 4;
    const std::size_t i01 = (std::size_t(y1) * img.w + std::size_t(x0)) * 4;
    const std::size_t i11 = (std::size_t(y1) * img.w + std::size_t(x1)) * 4;
    const float w00 = (1 - ax) * (1 - ay), w10 = ax * (1 - ay), w01 = (1 - ax) * ay, w11 = ax * ay;
    float a = 0.0f;
    float c[3] = {0.0f, 0.0f, 0.0f};
    const std::size_t idx[4] = {i00, i10, i01, i11};
    const float wt[4] = {w00, w10, w01, w11};
    for (int k = 0; k < 4; ++k) {
        const float sa = s[idx[k] + 3] / 255.0f * wt[k];
        a += sa;
        for (int ch = 0; ch < 3; ++ch) c[ch] += s[idx[k] + ch] * sa;
    }
    out[3] = a;
    for (int ch = 0; ch < 3; ++ch) out[ch] = a > 0.0f ? c[ch] / a : 0.0f;
}

bool paint_fast_old() {
    static const bool old = std::getenv("OMC_UI_PAINT_FAST_OLD") != nullptr;
    return old || paint_fast_force_old();
}

struct Unit255 {
    float v[256];
    Unit255() {
        for (int i = 0; i < 256; ++i) v[i] = float(i) / 255.0f;
    }
};

inline const float* unit255() {
    static const Unit255 t;
    return t.v;
}

inline void put_fast(std::uint8_t* o, float r, float g, float b, float a, bool additive, const float* u255) {
    if (a <= 0.0f) return;
    if (additive) {
        o[0] = std::uint8_t(std::min(255.0f, o[0] + r * a));
        o[1] = std::uint8_t(std::min(255.0f, o[1] + g * a));
        o[2] = std::uint8_t(std::min(255.0f, o[2] + b * a));
        o[3] = std::uint8_t(std::max(float(o[3]), a * 255.0f));
        return;
    }
    const float da = u255[o[3]];
    const float oa = a + da * (1.0f - a);
    if (oa <= 0.0f) return;
    const float k = da * (1.0f - a);
    if (oa == 1.0f) {
        o[0] = std::uint8_t(r * a + o[0] * k + 0.5f);
        o[1] = std::uint8_t(g * a + o[1] * k + 0.5f);
        o[2] = std::uint8_t(b * a + o[2] * k + 0.5f);
        o[3] = std::uint8_t(oa * 255.0f + 0.5f);
        return;
    }
    o[0] = std::uint8_t((r * a + o[0] * k) / oa + 0.5f);
    o[1] = std::uint8_t((g * a + o[1] * k) / oa + 0.5f);
    o[2] = std::uint8_t((b * a + o[2] * k) / oa + 0.5f);
    o[3] = std::uint8_t(oa * 255.0f + 0.5f);
}

bool paint_vec_old() {
#if defined(OMC_PAINT_VEC)
    static const bool old = std::getenv("OMC_UI_PAINT_VEC_OLD") != nullptr;
    return old;
#else
    return true;
#endif
}

struct RowJob {
    const int* col0;
    const int* col1;
    const float* colw;
    const float* u255;
    const float* tint;
    float alpha;
    bool additive;
    bool over;
    int n;
};

#if defined(OMC_PAINT_VEC)
#if defined(__SSE2__)
using Vec4 = __m128;
inline Vec4 all4(float v) { return _mm_set1_ps(v); }
inline Vec4 add4(Vec4 a, Vec4 b) { return _mm_add_ps(a, b); }
inline Vec4 mul4(Vec4 a, Vec4 b) { return _mm_mul_ps(a, b); }
inline Vec4 div4(Vec4 a, Vec4 b) { return _mm_div_ps(a, b); }
inline Vec4 min4(Vec4 a, Vec4 b) { return _mm_min_ps(a, b); }
inline float last4(Vec4 v) { return _mm_cvtss_f32(_mm_shuffle_ps(v, v, 0xFF)); }
inline Vec4 load4(const float* p) { return _mm_loadu_ps(p); }
inline Vec4 texel4(const std::uint8_t* p) {
    std::int32_t raw;
    std::memcpy(&raw, p, 4);
    const __m128i zero = _mm_setzero_si128();
    const __m128i wide = _mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128((raw & 0x00FFFFFF) | 0x01000000), zero), zero);
    return _mm_cvtepi32_ps(wide);
}
inline void store4(std::uint8_t* o, Vec4 v) {
    const __m128i q = _mm_packs_epi32(_mm_cvttps_epi32(v), _mm_setzero_si128());
    const std::int32_t raw = _mm_cvtsi128_si32(_mm_packus_epi16(q, q));
    std::memcpy(o, &raw, 4);
}
#else
using Vec4 = float32x4_t;
inline Vec4 all4(float v) { return vdupq_n_f32(v); }
inline Vec4 add4(Vec4 a, Vec4 b) { return vaddq_f32(a, b); }
inline Vec4 mul4(Vec4 a, Vec4 b) { return vmulq_f32(a, b); }
inline Vec4 div4(Vec4 a, Vec4 b) { return vdivq_f32(a, b); }
inline Vec4 min4(Vec4 a, Vec4 b) { return vminq_f32(a, b); }
inline float last4(Vec4 v) { return vgetq_lane_f32(v, 3); }
inline Vec4 load4(const float* p) { return vld1q_f32(p); }
inline Vec4 texel4(const std::uint8_t* p) {
    std::uint32_t raw;
    std::memcpy(&raw, p, 4);
    const uint8x8_t b = vcreate_u8((raw & 0x00FFFFFFu) | 0x01000000u);
    return vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(b))));
}
inline void store4(std::uint8_t* o, Vec4 v) {
    const uint16x4_t q = vqmovn_u32(vcvtq_u32_f32(v));
    const std::uint32_t raw = vget_lane_u32(vreinterpret_u32_u8(vqmovn_u16(vcombine_u16(q, q))), 0);
    std::memcpy(o, &raw, 4);
}
#endif

void vec_row(const RowJob& j, const std::uint8_t* row0, const std::uint8_t* row1, float ay, std::uint8_t* o) {
    const float tints[4] = {j.tint[0], j.tint[1], j.tint[2], 1.0f};
    const Vec4 tint = load4(tints), half = all4(0.5f), top = all4(255.0f);
    const bool tinted = tints[0] != 1.0f || tints[1] != 1.0f || tints[2] != 1.0f;
    const float by = 1 - ay;
    for (int i = 0; i < j.n; ++i, o += 4) {
        const std::uint8_t* p0 = row0 + j.col0[i];
        const std::uint8_t* p1 = row0 + j.col1[i];
        const std::uint8_t* p2 = row1 + j.col0[i];
        const std::uint8_t* p3 = row1 + j.col1[i];
        if ((p0[3] | p1[3] | p2[3] | p3[3]) == 0) continue;
        const float ax = j.colw[i], bx = 1 - ax;
        Vec4 c = mul4(texel4(p0), all4(j.u255[p0[3]] * (bx * by)));
        c = add4(c, mul4(texel4(p1), all4(j.u255[p1[3]] * (ax * by))));
        c = add4(c, mul4(texel4(p2), all4(j.u255[p2[3]] * (bx * ay))));
        c = add4(c, mul4(texel4(p3), all4(j.u255[p3[3]] * (ax * ay))));
        const float sum = last4(c), a = sum * j.alpha;
        if (!(a > 0.0f)) continue;
        if (sum != 1.0f) c = div4(c, all4(sum));
        if (tinted) c = mul4(c, tint);
        if (a == 1.0f && !j.additive) {
            store4(o, add4(c, half));
            o[3] = 255;
            continue;
        }
        c = mul4(c, all4(a));
        const Vec4 d = texel4(o);
        const std::uint8_t under = o[3];
        if (j.over) {
            const float rest = 1.0f - a;
            store4(o, j.additive ? min4(add4(d, c), top) : add4(add4(c, mul4(d, all4(rest))), half));
            o[3] = j.additive ? under : std::uint8_t(a * 255.0f + float(under) * rest + 0.5f);
            continue;
        }
        if (j.additive) {
            store4(o, min4(add4(d, c), top));
            o[3] = std::uint8_t(std::max(float(under), a * 255.0f));
            continue;
        }
        const float da = j.u255[under];
        const float k = da * (1.0f - a), oa = a + k;
        Vec4 v = add4(c, mul4(d, all4(k)));
        if (oa != 1.0f) v = div4(v, all4(oa));
        store4(o, add4(v, half));
        o[3] = std::uint8_t(oa * 255.0f + 0.5f);
    }
}
#else
void vec_row(const RowJob&, const std::uint8_t*, const std::uint8_t*, float, std::uint8_t*) {}
#endif

bool paint_batch_old() {
    static const bool old = std::getenv("OMC_UI_PAINT_BATCH_OLD") != nullptr;
    return old;
}

struct RegionJob {
    int x0, y0, x1, y1;
    std::size_t cols;
    const std::uint8_t* src;
    std::uint8_t* out;
    std::uint32_t img_w, img_h, out_w;
    float dy0, span_y, v0, v1;
    bool tile_v, flip_y, additive, over;
    float tint[3];
    float alpha;
};

struct RegionBatch {
    std::vector<RegionJob> jobs;
    std::vector<int> cols;
    std::vector<float> fracs;
    int depth = 0;
};

RegionBatch& region_batch() {
    static thread_local RegionBatch b;
    return b;
}

void paint_rows(const RegionBatch& batch, const RegionJob& j, int ya, int yb) {
    const bool vec = !paint_vec_old();
    const float* u255 = unit255();
    const int n = j.x1 - j.x0;
    const int* col0 = batch.cols.data() + j.cols * 2;
    const int* col1 = col0 + n;
    const float* colw = batch.fracs.data() + j.cols;
    const float alpha = j.alpha;
    const float sh = j.v1 - j.v0;
    const RowJob job{col0, col1, colw, u255, j.tint, alpha, j.additive, j.over, n};
    for (int y = ya; y < yb; ++y) {
        float fy = (float(y) + 0.5f - j.dy0) / j.span_y;
        if (j.tile_v) fy -= std::floor(fy);
        if (j.flip_y) fy = 1.0f - fy;
        const float v = std::clamp(j.v0 + std::clamp(fy, 0.0f, 1.0f) * sh, j.v0 + 0.5f, j.v1 - 0.5f);
        const float g = std::clamp(v - 0.5f, 0.0f, float(j.img_h - 1));
        const int r0 = int(g), r1 = std::min(r0 + 1, int(j.img_h) - 1);
        const float ay = g - float(r0);
        const std::uint8_t* row0 = j.src + std::size_t(r0) * j.img_w * 4;
        const std::uint8_t* row1 = j.src + std::size_t(r1) * j.img_w * 4;
        std::uint8_t* o = j.out + (std::size_t(y) * j.out_w + std::size_t(j.x0)) * 4;
        if (vec) {
            vec_row(job, row0, row1, ay, o);
            continue;
        }
        for (int i = 0; i < n; ++i, o += 4) {
            const std::uint8_t* p[4] = {row0 + col0[i], row0 + col1[i], row1 + col0[i], row1 + col1[i]};
            if ((p[0][3] | p[1][3] | p[2][3] | p[3][3]) == 0) continue;
            const float ax = colw[i];
            const float wt[4] = {(1 - ax) * (1 - ay), ax * (1 - ay), (1 - ax) * ay, ax * ay};
            float a = 0.0f;
            float c[3] = {0.0f, 0.0f, 0.0f};
            for (int k = 0; k < 4; ++k) {
                const float sa = u255[p[k][3]] * wt[k];
                a += sa;
                for (int ch = 0; ch < 3; ++ch) c[ch] += p[k][ch] * sa;
            }
            float px[3];
            if (a == 1.0f)
                for (int ch = 0; ch < 3; ++ch) px[ch] = c[ch];
            else
                for (int ch = 0; ch < 3; ++ch) px[ch] = a > 0.0f ? c[ch] / a : 0.0f;
            if (j.over) put_over(o, px[0] * j.tint[0], px[1] * j.tint[1], px[2] * j.tint[2], a * alpha, j.additive);
            else put_fast(o, px[0] * j.tint[0], px[1] * j.tint[1], px[2] * j.tint[2], a * alpha, j.additive, u255);
        }
    }
}

void flush_regions() {
    RegionBatch& batch = region_batch();
    if (batch.jobs.empty()) return;
    long long work = 0;
    int top = batch.jobs[0].y0, bottom = batch.jobs[0].y1;
    for (const RegionJob& j : batch.jobs) {
        work += (long long)(j.x1 - j.x0) * (j.y1 - j.y0);
        top = std::min(top, j.y0);
        bottom = std::max(bottom, j.y1);
    }
    const auto rows = [&batch](int ya, int yb) {
        for (const RegionJob& j : batch.jobs) paint_rows(batch, j, std::max(ya, j.y0), std::min(yb, j.y1));
    };
    PaintStats& st = paint_stats();
    constexpr long long par_min = 8000;
    const bool par = !paint_threads_old() && !core::par_rows_serial().load() && bottom - top >= 16 && work >= par_min && core::RowPool::instance().workers() > 0;
    struct Reset {
        RegionBatch& b;
        ~Reset() {
            b.jobs.clear();
            b.cols.clear();
            b.fracs.clear();
        }
    } reset{batch};
    if (par) {
        OMC_PROF_SCOPE("ui.img_par");
        ++st.calls_par;
        st.px_par += work;
        core::RowPool& p = core::RowPool::instance();
        const int parts = (p.workers() + 1) * 4;
        p.run(top, bottom, std::max(4, (bottom - top + parts - 1) / parts), rows);
    } else {
        OMC_PROF_SCOPE("ui.img_ser");
        ++st.calls_serial;
        st.px_serial += work;
        rows(top, bottom);
    }
}

struct BatchScope {
    int outer;
    explicit BatchScope(int depth) : outer(region_batch().depth) {
        flush_regions();
        region_batch().depth = depth;
    }
    ~BatchScope() {
        region_batch().depth = outer;
        region_batch().jobs.clear();
        region_batch().cols.clear();
        region_batch().fracs.clear();
    }
    BatchScope(const BatchScope&) = delete;
    BatchScope& operator=(const BatchScope&) = delete;
};

void draw_region_fast(const PaintTarget& t, float dx0, float dy0, float dx1, float dy1, const PaintImage& img, const Region& src,
                      float tile_w, float tile_h, const float tint[3], float alpha, bool additive) {
    const int x0 = std::max({int(std::floor(dx0 + 0.5f)), 0, t.clip_x0});
    const int y0 = std::max({int(std::floor(dy0 + 0.5f)), 0, t.clip_y0});
    const int x1 = std::min({int(std::floor(dx1 + 0.5f)), int(t.w), t.clip_x1});
    const int y1 = std::min({int(std::floor(dy1 + 0.5f)), int(t.h), t.clip_y1});
    if (x1 <= x0 || y1 <= y0) return;
    if (PaintProbe& pb = paint_probe(); pb.on) {
        PaintHash k;
        k.add(8, x0, y0, x1, y1, additive, src.flip_x, src.flip_y);
        k.reals(dx0, dy0, dx1, dy1, src.u0, src.v0, src.u1, src.v1, tile_w, tile_h, tint[0], tint[1], tint[2], alpha);
        k.image(img.rgba->data(), img.w, img.h);
        pb.note(x0, y0, x1, y1, k.h);
        return;
    }
    RegionBatch& batch = region_batch();
    const float sw = src.u1 - src.u0;
    const float span_x = tile_w > 0.0f ? tile_w : dx1 - dx0;
    const int n = x1 - x0;
    const std::size_t at = batch.fracs.size();
    batch.cols.resize((at + std::size_t(n)) * 2);
    batch.fracs.resize(at + std::size_t(n));
    int* const col0 = batch.cols.data() + at * 2;
    int* const col1 = col0 + n;
    float* const colw = batch.fracs.data() + at;
    for (int x = x0; x < x1; ++x) {
        float fx = (float(x) + 0.5f - dx0) / span_x;
        if (tile_w > 0.0f) fx -= std::floor(fx);
        if (src.flip_x) fx = 1.0f - fx;
        const float u = std::clamp(src.u0 + std::clamp(fx, 0.0f, 1.0f) * sw, src.u0 + 0.5f, src.u1 - 0.5f);
        const float f = std::clamp(u - 0.5f, 0.0f, float(img.w - 1));
        const int c0 = int(f);
        col0[x - x0] = c0 * 4;
        col1[x - x0] = std::min(c0 + 1, int(img.w) - 1) * 4;
        colw[x - x0] = f - float(c0);
    }
    batch.jobs.push_back(RegionJob{x0, y0, x1, y1, at, img.rgba->data(), t.rgba->data(), img.w, img.h, t.w, dy0, tile_h > 0.0f ? tile_h : dy1 - dy0, src.v0,
                                   src.v1, tile_h > 0.0f, src.flip_y, additive, paint_premultiplied(), {tint[0], tint[1], tint[2]}, alpha});
    if (batch.depth == 0 || batch.jobs.size() >= 512) flush_regions();
}

void draw_region(const PaintTarget& t, float dx0, float dy0, float dx1, float dy1, const PaintImage& img, const Region& src,
                 float tile_w, float tile_h, const float tint[3], float alpha, bool additive) {
    if (dx1 <= dx0 || dy1 <= dy0 || src.u1 <= src.u0 || src.v1 <= src.v0) return;
    if (!paint_fast_old()) {
        draw_region_fast(t, dx0, dy0, dx1, dy1, img, src, tile_w, tile_h, tint, alpha, additive);
        return;
    }
    const int x0 = std::max({int(std::floor(dx0 + 0.5f)), 0, t.clip_x0});
    const int y0 = std::max({int(std::floor(dy0 + 0.5f)), 0, t.clip_y0});
    const int x1 = std::min({int(std::floor(dx1 + 0.5f)), int(t.w), t.clip_x1});
    const int y1 = std::min({int(std::floor(dy1 + 0.5f)), int(t.h), t.clip_y1});
    if (x1 <= x0 || y1 <= y0) return;
    if (PaintProbe& pb = paint_probe(); pb.on) {
        PaintHash k;
        k.add(8, x0, y0, x1, y1, additive, src.flip_x, src.flip_y);
        k.reals(dx0, dy0, dx1, dy1, src.u0, src.v0, src.u1, src.v1, tile_w, tile_h, tint[0], tint[1], tint[2], alpha);
        k.image(img.rgba->data(), img.w, img.h);
        pb.note(x0, y0, x1, y1, k.h);
        return;
    }
    const float sw = src.u1 - src.u0, sh = src.v1 - src.v0;
    const float span_x = tile_w > 0.0f ? tile_w : dx1 - dx0;
    const float span_y = tile_h > 0.0f ? tile_h : dy1 - dy0;
    const auto rows = [&](int ya, int yb) {
        float px[4];
        for (int y = ya; y < yb; ++y) {
            float fy = (float(y) + 0.5f - dy0) / span_y;
            if (tile_h > 0.0f) fy -= std::floor(fy);
            if (src.flip_y) fy = 1.0f - fy;
            const float v = src.v0 + std::clamp(fy, 0.0f, 1.0f) * sh;
            for (int x = x0; x < x1; ++x) {
                float fx = (float(x) + 0.5f - dx0) / span_x;
                if (tile_w > 0.0f) fx -= std::floor(fx);
                if (src.flip_x) fx = 1.0f - fx;
                const float u = src.u0 + std::clamp(fx, 0.0f, 1.0f) * sw;
                sample(img, std::clamp(u, src.u0 + 0.5f, src.u1 - 0.5f), std::clamp(v, src.v0 + 0.5f, src.v1 - 0.5f), px);
                put(t, x, y, px[0] * tint[0], px[1] * tint[1], px[2] * tint[2], px[3] * alpha, additive);
            }
        }
    };
    if (paint_threads_old()) rows(y0, y1);
    else core::par_rows(y0, y1, (long long)(x1 - x0) * (y1 - y0), rows);
}

}

static bool border_sheet_old() {
    static const bool old = std::getenv("OMC_LAYOUT_BORDER_SHEET_OLD") != nullptr;
    return old;
}

static bool blit_border_sheet(const PaintTarget& t, int x0, int y0, int x1, int y1, const PaintImage& img, float tex_scale, const float tint[3],
                              float alpha, bool additive, int state, int state_count) {
    static const bool wide_old = std::getenv("OMC_LAYOUT_BORDER_WIDE_OLD") != nullptr;
    const int bands = std::max(1, state_count);
    const int cw = int(img.w) / 4;
    const int s = wide_old ? cw : int(img.h) / (8 * bands);
    if (border_sheet_old() || s < 1 || cw < s || int(img.w) != cw * 4 || int(img.h) != s * 8 * bands) return false;
    const int top = s * 8 * std::clamp(state, 0, bands - 1);
    const float ts = tex_scale > 0.0f ? tex_scale : 1.0f;
    const int d = std::max(1, std::min(int(std::lround(float(s) * ts)), std::min(x1 - x0, y1 - y0) / 2));
    const int c = std::max(d, std::min(int(std::lround(float(cw) * ts)), (x1 - x0) / 2));
    const float run = float(4 * cw) * ts;
    const auto cell = [&](int col, int row, int cols) {
        return Region{float(col * cw), float(top + row * s), float((col + cols) * cw), float(top + (row + 1) * s)};
    };
    const auto draw = [&](const PaintImage& from, int dx0, int dy0, int dx1, int dy1, const Region& r, float tile_w, float tile_h) {
        draw_region(t, float(dx0), float(dy0), float(dx1), float(dy1), from, r, tile_w, tile_h, tint, alpha, additive);
    };
    draw(img, x0 + d, y0 + d, x1 - d, y1 - d, cell(0, 5, 1), 0.0f, 0.0f);
    draw(img, x0 + c, y0, x1 - c, y0 + d, cell(0, 1, 4), run, 0.0f);
    draw(img, x0 + c, y1 - d, x1 - c, y1, cell(0, 2, 4), run, 0.0f);
    std::vector<std::uint8_t> turned(std::size_t(s) * std::size_t(cw) * 16);
    for (int right = 0; right < 2; ++right) {
        for (int y = 0; y < 4 * cw; ++y)
            for (int x = 0; x < s; ++x)
                std::copy_n(&(*img.rgba)[(std::size_t(top + (3 + right) * s + x) * img.w + std::size_t(y)) * 4], 4,
                            &turned[(std::size_t(y) * std::size_t(s) + std::size_t(x)) * 4]);
        PaintImage side;
        side.w = std::uint32_t(s);
        side.h = std::uint32_t(4 * cw);
        side.rgba = &turned;
        draw(side, right ? x1 - d : x0, y0 + d, right ? x1 : x0 + d, y1 - d, Region{0.0f, 0.0f, float(s), float(4 * cw)}, 0.0f, run);
        flush_regions();
    }
    draw(img, x0, y0, x0 + c, y0 + d, cell(0, 0, 1), 0.0f, 0.0f);
    draw(img, x1 - c, y0, x1, y0 + d, cell(1, 0, 1), 0.0f, 0.0f);
    draw(img, x0, y1 - d, x0 + c, y1, cell(2, 0, 1), 0.0f, 0.0f);
    draw(img, x1 - c, y1 - d, x1, y1, cell(3, 0, 1), 0.0f, 0.0f);
    return true;
}

void blit_border(const PaintTarget& t, int x0, int y0, int x1, int y1, const PaintImage& img, bool rotated_edges, float tex_scale,
                 std::uint8_t tr, std::uint8_t tg, std::uint8_t tb, float alpha, bool additive, int state, int state_count) {
    if (!img.ok() || !t.rgba || x1 <= x0 || y1 <= y0 || alpha <= 0.0f) return;
    if (x1 <= t.clip_x0 || y1 <= t.clip_y0 || x0 >= t.clip_x1 || y0 >= t.clip_y1) return;
    if (PaintProbe& pb = paint_probe(); pb.on) {
        PaintHash k;
        k.add(9, x0, y0, x1, y1, t.clip_x0, t.clip_y0, t.clip_x1, t.clip_y1, rotated_edges, tr, tg, tb, additive, state, state_count);
        k.reals(tex_scale, alpha);
        k.image(img.rgba->data(), img.w, img.h);
        pb.note(std::max(x0, t.clip_x0), std::max(y0, t.clip_y0), std::min(x1, t.clip_x1), std::min(y1, t.clip_y1), k.h);
        return;
    }
    const int s = int(img.h), tiles = int(img.w) / std::max(1, s);
    const float tint[3] = {tr / 255.0f, tg / 255.0f, tb / 255.0f};
    if (tiles < 8 && blit_border_sheet(t, x0, y0, x1, y1, img, tex_scale, tint, alpha, additive, state, state_count)) return;
    if (s < 1 || tiles < 8) {
        draw_region(t, float(x0), float(y0), float(x1), float(y1), img, Region{0.0f, 0.0f, float(img.w), float(img.h)}, 0.0f, 0.0f,
                    tint, alpha, additive);
        return;
    }
    const float ts = tex_scale > 0.0f ? tex_scale : 1.0f;
    const int d = std::max(1, std::min(int(std::lround(float(s) * ts)), std::min(x1 - x0, y1 - y0) / 2));
    auto part = [&](int i, int dx0, int dy0, int dx1, int dy1) {
        draw_region(t, float(dx0), float(dy0), float(dx1), float(dy1), img, Region{float(i * s), 0.0f, float((i + 1) * s), float(s)}, 0.0f,
                    0.0f, tint, alpha, additive);
    };
    std::vector<std::uint8_t> turned;
    auto part_turned = [&](int i, int dx0, int dy0, int dx1, int dy1, float tile_w = 0.0f) {
        turned.assign(std::size_t(s) * std::size_t(s) * 4, 0);
        for (int y = 0; y < s; ++y)
            for (int x = 0; x < s; ++x)
                std::copy_n(&(*img.rgba)[(std::size_t(x) * img.w + std::size_t(i * s + y)) * 4], 4, &turned[(std::size_t(y) * std::size_t(s) + std::size_t(x)) * 4]);
        PaintImage ti;
        ti.w = ti.h = std::uint32_t(s);
        ti.rgba = &turned;
        draw_region(t, float(dx0), float(dy0), float(dx1), float(dy1), ti, Region{0.0f, 0.0f, float(s), float(s)}, tile_w, 0.0f, tint, alpha,
                    additive);
        flush_regions();
    };
    static const bool sides_old = [] {
        const char* e = std::getenv("OMC_OPTIONS_FRAME_OLD");
        return e && *e && *e != '0';
    }();
    auto side = [&](int i, int dx0, int dy0, int dx1, int dy1) {
        const bool plain = rotated_edges && !sides_old;
        const int from = plain ? i - 4 : i;
        const float top = plain ? float(s) - float(s) / 8.0f : 0.0f;
        draw_region(t, float(dx0), float(dy0), float(dx1), float(dy1), img, Region{float(from * s), top, float((from + 1) * s), float(s)}, 0.0f, 0.0f, tint,
                    alpha, additive);
    };
    static const bool turned_rows_old = std::getenv("OMC_LAYOUT_HBORDER_OLD") != nullptr;
    if (rotated_edges && !turned_rows_old && int(img.w) % 10 == 0 && int(img.w) > s * 10) {
        const int sw = int(img.w) / 10;
        const int ex = std::max(1, std::min(int(std::lround(float(sw) * ts)), (x1 - x0) / 2)), ey = std::max(1, std::min(d, (y1 - y0) / 2));
        const auto wide = [&](int k, int dx0, int dy0, int dx1, int dy1) {
            draw_region(t, float(dx0), float(dy0), float(dx1), float(dy1), img, Region{float(k * sw), 0.0f, float((k + 1) * sw), float(s)}, 0.0f, 0.0f,
                        tint, alpha, additive);
        };
        const auto wide_turned = [&](int k, int dx0, int dy0, int dx1, int dy1) {
            turned.assign(std::size_t(sw) * std::size_t(s) * 4, 0);
            for (int y = 0; y < sw; ++y)
                for (int x = 0; x < s; ++x)
                    std::copy_n(&(*img.rgba)[(std::size_t(x) * img.w + std::size_t(k * sw + y)) * 4], 4,
                                &turned[(std::size_t(y) * std::size_t(s) + std::size_t(x)) * 4]);
            PaintImage ti;
            ti.w = std::uint32_t(s);
            ti.h = std::uint32_t(sw);
            ti.rgba = &turned;
            draw_region(t, float(dx0), float(dy0), float(dx1), float(dy1), ti, Region{0.0f, 0.0f, float(s), float(sw)}, 0.0f, 0.0f, tint, alpha, additive);
            flush_regions();
        };
        wide(8, x0 + ex, y0 + ey, x1 - ex, y1 - ey);
        wide_turned(4, x0 + ex, y0, x1 - ex, y0 + ey);
        wide_turned(5, x0 + ex, y1 - ey, x1 - ex, y1);
        wide(6, x0, y0 + ey, x0 + ex, y1 - ey);
        wide(7, x1 - ex, y0 + ey, x1, y1 - ey);
        wide(0, x0, y0, x0 + ex, y0 + ey);
        wide(1, x1 - ex, y0, x1, y0 + ey);
        wide(2, x0, y1 - ey, x0 + ex, y1);
        wide(3, x1 - ex, y1 - ey, x1, y1);
        return;
    }
    if (rotated_edges && !turned_rows_old && int(img.w) == s * 10) {
        const float run = float(s) * ts;
        const auto tiled_part = [&](int k, int dx0, int dy0, int dx1, int dy1, float tile_w, float tile_h) {
            draw_region(t, float(dx0), float(dy0), float(dx1), float(dy1), img, Region{float(k * s), 0.0f, float((k + 1) * s), float(s)}, tile_w,
                        tile_h, tint, alpha, additive);
        };
        tiled_part(8, x0 + d, y0 + d, x1 - d, y1 - d, run, run);
        part_turned(4, x0 + d, y0, x1 - d, y0 + d, run);
        part_turned(5, x0 + d, y1 - d, x1 - d, y1, run);
        tiled_part(6, x0, y0 + d, x0 + d, y1 - d, 0.0f, run);
        tiled_part(7, x1 - d, y0 + d, x1, y1 - d, 0.0f, run);
        part(0, x0, y0, x0 + d, y0 + d);
        part(1, x1 - d, y0, x1, y0 + d);
        part(2, x0, y1 - d, x0 + d, y1);
        part(3, x1 - d, y1 - d, x1, y1);
        return;
    }
    if (tiles > 8) part(8, x0 + d, y0 + d, x1 - d, y1 - d);
    side(4, x0, y0 + d, x0 + d, y1 - d);
    side(5, x1 - d, y0 + d, x1, y1 - d);
    if (rotated_edges) {
        part_turned(6, x0 + d, y0, x1 - d, y0 + d);
        part_turned(7, x0 + d, y1 - d, x1 - d, y1);
    } else {
        part(6, x0 + d, y0, x1 - d, y0 + d);
        part(7, x0 + d, y1 - d, x1 - d, y1);
    }
    part(0, x0, y0, x0 + d, y0 + d);
    part(1, x1 - d, y0, x1, y0 + d);
    part(2, x0, y1 - d, x0 + d, y1);
    part(3, x1 - d, y1 - d, x1, y1);
}

SliceKind slice_kind(const std::string& type) {
    if (type == "NineSlice" || type == "Nineslice") return SliceKind::NineSlice;
    if (type == "EndCap" || type == "Endcap") return SliceKind::EndCap;
    if (type == "Border" || type == "HorizontalBorder" || type == "VerticalBorder") return SliceKind::Border;
    return SliceKind::Stretch;
}

void fill_frame(const PaintTarget& t, int x0, int y0, int x1, int y1, std::uint8_t r, std::uint8_t g, std::uint8_t b,
                float alpha, bool additive) {
    if (!t.rgba || t.rgba->size() < std::size_t(t.w) * t.h * 4) return;
    x0 = std::max({x0, 0, t.clip_x0});
    y0 = std::max({y0, 0, t.clip_y0});
    x1 = std::min({x1, int(t.w), t.clip_x1});
    y1 = std::min({y1, int(t.h), t.clip_y1});
    if (x1 <= x0 || y1 <= y0) return;
    if (PaintProbe& pb = paint_probe(); pb.on) {
        PaintHash k;
        k.add(10, x0, y0, x1, y1, r, g, b, additive);
        k.real(alpha);
        pb.note(x0, y0, x1, y1, k.h);
        return;
    }
    if (paint_premultiplied()) {
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* o = t.rgba->data() + (std::size_t(y) * t.w + std::size_t(x0)) * 4;
            for (int x = x0; x < x1; ++x, o += 4) put_over(o, float(r), float(g), float(b), alpha, additive);
        }
        return;
    }
    if (!paint_fast_old()) {
        const float* u255 = unit255();
        for (int y = y0; y < y1; ++y) {
            std::uint8_t* o = t.rgba->data() + (std::size_t(y) * t.w + std::size_t(std::max(x0, 0))) * 4;
            for (int x = x0; x < x1; ++x, o += 4) put_fast(o, float(r), float(g), float(b), alpha, additive, u255);
        }
        return;
    }
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) put(t, x, y, float(r), float(g), float(b), alpha, additive);
}

void blit_frame(const PaintTarget& t, int x0, int y0, int x1, int y1, const PaintImage& img, SliceKind kind, bool tiled,
                float tex_scale, std::uint8_t tr, std::uint8_t tg, std::uint8_t tb, float alpha, bool additive, int state,
                int state_count) {
    if (!img.ok() || !t.rgba || t.rgba->size() < std::size_t(t.w) * t.h * 4 || x1 <= x0 || y1 <= y0 || alpha <= 0.0f)
        return;
    const float tint[3] = {tr / 255.0f, tg / 255.0f, tb / 255.0f};
    const float tw = float(img.w), th = float(img.h);
    const float dw = float(x1 - x0), dh = float(y1 - y0);
    const float ts = tex_scale > 0.0f ? tex_scale : 1.0f;
    if (kind == SliceKind::Border) return;
    if (kind == SliceKind::NineSlice) {
        const float cw = tw / 3.0f, ch = th / 3.0f;
        const float ew = std::min(cw * ts, dw * 0.5f), eh = std::min(ch * ts, dh * 0.5f);
        const float xs[4] = {float(x0), x0 + ew, x1 - ew, float(x1)};
        const float ys[4] = {float(y0), y0 + eh, y1 - eh, float(y1)};
        const float us[4] = {0.0f, cw, tw - cw, tw};
        const float vs[4] = {0.0f, ch, th - ch, th};
        for (int j = 0; j < 3; ++j)
            for (int i = 0; i < 3; ++i) {
                const float tile_w = tiled && i == 1 ? (us[2] - us[1]) * ts : 0.0f;
                const float tile_h = tiled && j == 1 ? (vs[2] - vs[1]) * ts : 0.0f;
                draw_region(t, xs[i], ys[j], xs[i + 1], ys[j + 1], img, Region{us[i], vs[j], us[i + 1], vs[j + 1]}, tile_w,
                            tile_h, tint, alpha, additive);
            }
        return;
    }
    if (kind == SliceKind::EndCap) {
        static const bool endcap_old = [] {
            const char* e = std::getenv("OMC_LAYOUT_ENDCAP_OLD");
            return e && *e && *e != '0';
        }();
        const int bands = endcap_old ? 1 : std::max(1, state_count);
        const int band = std::clamp(state, 0, bands - 1);
        const float bh = th / float(bands), v0 = bh * float(band);
        const float half = bh * 0.5f;
        const float k = dh / half;
        const float cap = std::min(tw * 0.5f * k, dw * 0.5f);
        draw_region(t, float(x0), float(y0), x0 + cap, float(y1), img, Region{0.0f, v0, tw * 0.5f, v0 + half}, 0.0f, 0.0f, tint,
                    alpha, additive);
        draw_region(t, x1 - cap, float(y0), float(x1), float(y1), img, Region{tw * 0.5f, v0, tw, v0 + half}, 0.0f, 0.0f, tint,
                    alpha, additive);
        draw_region(t, x0 + cap, float(y0), x1 - cap, float(y1), img, Region{0.0f, v0 + half, tw, v0 + bh}, tiled ? tw * k : 0.0f,
                    0.0f, tint, alpha, additive);
        return;
    }
    const int bands = layers_old() ? 1 : std::max(1, state_count);
    const float bh = th / float(bands), v0 = bh * float(std::clamp(state, 0, bands - 1));
    draw_region(t, float(x0), float(y0), float(x1), float(y1), img, Region{0.0f, v0, tw, v0 + bh}, tiled ? tw * ts : 0.0f,
                tiled ? bh * ts : 0.0f, tint, alpha, additive);
}

static void blit_part(const PaintTarget& t, int x0, int y0, int x1, int y1, const PaintImage& img, const PaintLayer& l, std::uint8_t tr,
                      std::uint8_t tg, std::uint8_t tb, float alpha, bool additive) {
    if (!img.ok() || x1 <= x0 || y1 <= y0 || alpha <= 0.0f) return;
    const float tint[3] = {tr / 255.0f, tg / 255.0f, tb / 255.0f};
    const float w = float(img.w), h = float(img.h);
    Region r{std::clamp(std::min(l.left, l.right), 0.0f, 1.0f) * w, std::clamp(std::min(l.top, l.bottom), 0.0f, 1.0f) * h,
             std::clamp(std::max(l.left, l.right), 0.0f, 1.0f) * w, std::clamp(std::max(l.top, l.bottom), 0.0f, 1.0f) * h};
    r.flip_x = l.right < l.left;
    r.flip_y = l.bottom < l.top;
    draw_region(t, float(x0), float(y0), float(x1), float(y1), img, r, 0.0f, 0.0f, tint, alpha, additive);
}

static void blit_slid(const PaintTarget& t, int x0, int y0, int x1, int y1, const PaintImage& img, const PaintLayer& l, std::uint8_t tr,
                      std::uint8_t tg, std::uint8_t tb, float alpha, bool additive) {
    struct Piece {
        float from, to, a, b;
    };
    const auto cut = [](float lo, float hi, float off, Piece out[2]) {
        const float span = std::min(1.0f, hi - lo), at = lo + off - std::floor(lo + off), over = std::max(0.0f, at + span - 1.0f);
        const float share = span > 0.0f ? 1.0f - over / span : 1.0f;
        out[0] = {at, at + span - over, 0.0f, share};
        out[1] = {0.0f, over, share, 1.0f};
        return over > 0.0f ? 2 : 1;
    };
    Piece across[2], down[2];
    const int wide = cut(std::min(l.left, l.right), std::max(l.left, l.right), l.u_off, across);
    const int tall = cut(std::min(l.top, l.bottom), std::max(l.top, l.bottom), l.v_off, down);
    const auto at = [](int lo, int hi, float k) { return lo + int(std::lround(float(hi - lo) * k)); };
    for (int j = 0; j < tall; ++j)
        for (int i = 0; i < wide; ++i) {
            PaintLayer part;
            part.left = across[i].from;
            part.right = across[i].to;
            part.top = down[j].from;
            part.bottom = down[j].to;
            blit_part(t, at(x0, x1, across[i].a), at(y0, y1, down[j].a), at(x0, x1, across[i].b), at(y0, y1, down[j].b), img, part, tr, tg, tb, alpha, additive);
        }
}

namespace {
struct Turned {
    float s = 0.0f, c = 1.0f, mx = 0.0f, my = 0.0f;

    Turned(float degrees, float wide, float high) : mx(0.5f * wide), my(0.5f * high) {
        constexpr float kRadians = 3.14159265358979f / 180.0f;
        if (degrees == 0.0f) return;
        s = std::sin(degrees * kRadians);
        c = std::cos(degrees * kRadians);
    }
    void back(float& x, float& y) const {
        const float dx = x - mx, dy = y - my;
        x = mx + dx * c + dy * s;
        y = my + dy * c - dx * s;
    }
    void box(int& x0, int& y0, int& x1, int& y1) const {
        const float cx = 0.5f * float(x0 + x1), cy = 0.5f * float(y0 + y1);
        const float w = mx * std::fabs(c) + my * std::fabs(s), h = mx * std::fabs(s) + my * std::fabs(c);
        x0 = int(std::floor(cx - w));
        x1 = int(std::ceil(cx + w));
        y0 = int(std::floor(cy - h));
        y1 = int(std::ceil(cy + h));
    }
};
}

static void blit_turned(const PaintTarget& t, int x0, int y0, int x1, int y1, const PaintImage& img, const PaintLayer& l, float degrees, std::uint8_t tr,
                        std::uint8_t tg, std::uint8_t tb, float alpha, bool additive) {
    if (!img.ok() || x1 <= x0 || y1 <= y0 || alpha <= 0.0f) return;
    const float dw = float(x1 - x0), dh = float(y1 - y0), w = float(img.w), h = float(img.h);
    const Turned turned(degrees, dw, dh);
    int bx0 = x0, by0 = y0, bx1 = x1, by1 = y1;
    turned.box(bx0, by0, bx1, by1);
    bx0 = std::max({bx0, 0, t.clip_x0});
    by0 = std::max({by0, 0, t.clip_y0});
    bx1 = std::min({bx1, int(t.w), t.clip_x1});
    by1 = std::min({by1, int(t.h), t.clip_y1});
    if (bx1 <= bx0 || by1 <= by0) return;
    if (PaintProbe& pb = paint_probe(); pb.on) {
        PaintHash k;
        k.add(12, x0, y0, x1, y1, tr, tg, tb, additive);
        k.reals(degrees, alpha, l.left, l.right, l.top, l.bottom, l.u_off, l.v_off);
        k.image(img.rgba->data(), img.w, img.h);
        pb.note(bx0, by0, bx1, by1, k.h);
        return;
    }
    const auto rows = [&](int ya, int yb) {
        float px[4];
        for (int y = ya; y < yb; ++y)
            for (int x = bx0; x < bx1; ++x) {
                float rx = float(x) + 0.5f - float(x0), ry = float(y) + 0.5f - float(y0);
                turned.back(rx, ry);
                const float edge = std::min({rx, dw - rx, ry, dh - ry}) + 0.5f;
                if (edge <= 0.0f) continue;
                float u = l.left + std::clamp(rx / dw, 0.0f, 1.0f) * (l.right - l.left) + l.u_off, v = l.top + std::clamp(ry / dh, 0.0f, 1.0f) * (l.bottom - l.top) + l.v_off;
                if (l.u_off != 0.0f) u -= std::floor(u);
                if (l.v_off != 0.0f) v -= std::floor(v);
                sample(img, u * w, v * h, px);
                put(t, x, y, px[0] * tr / 255.0f, px[1] * tg / 255.0f, px[2] * tb / 255.0f, px[3] * alpha * std::min(edge, 1.0f), additive);
            }
    };
    if (paint_threads_old()) rows(by0, by1);
    else core::par_rows(by0, by1, (long long)(bx1 - bx0) * (by1 - by0), rows);
}

static int blit_masked(const PaintTarget& t, int x0, int y0, int x1, int y1, const PaintProps& p, const PaintEnv& env, float alpha) {
    if (!env.image || !t.rgba || x1 <= x0 || y1 <= y0 || alpha <= 0.0f) return 0;
    const PaintImage mask = env.image(p.layer[0].texture);
    if (!mask.ok()) return 0;
    const float ts = env.tex_scale > 0.0f ? env.tex_scale : 1.0f;
    const float tint[3] = {p.has_color ? p.r / 255.0f : 1.0f, p.has_color ? p.g / 255.0f : 1.0f, p.has_color ? p.b / 255.0f : 1.0f};
    const float dw = float(x1 - x0), dh = float(y1 - y0);
    const Turned whole(p.turn, dw, dh);
    int bx0 = x0, by0 = y0, bx1 = x1, by1 = y1;
    if (p.turn != 0.0f) whole.box(bx0, by0, bx1, by1);
    const int cx0 = std::max({bx0, 0, t.clip_x0}), cy0 = std::max({by0, 0, t.clip_y0});
    const int cx1 = std::min({bx1, int(t.w), t.clip_x1}), cy1 = std::min({by1, int(t.h), t.clip_y1});
    const float mw = float(mask.w), mh = float(mask.h);
    const auto tile = [](float v, float span) {
        const float r = std::fmod(v, span);
        return r < 0.0f ? r + span : r;
    };
    int drawn = 0;
    for (int l = 1; l < p.layer_count && l < PaintProps::kLayers; ++l) {
        const PaintLayer& L = p.layer[l];
        if (L.texture.empty() || L.alpha <= 0.0f) continue;
        const PaintImage img = env.image(L.texture);
        if (!img.ok()) continue;
        if (cx1 <= cx0 || cy1 <= cy0) {
            ++drawn;
            continue;
        }
        if (PaintProbe& pb = paint_probe(); pb.on) {
            PaintHash k;
            k.add(11, l, x0, y0, x1, y1, cx0, cy0, cx1, cy1, p.additive, L.tiled, p.layer[0].tiled);
            k.reals(ts, tint[0], tint[1], tint[2], L.left, L.right, L.top, L.bottom, L.u_off, L.v_off, L.alpha, alpha, p.layer[0].left, p.layer[0].right,
                    p.layer[0].top, p.layer[0].bottom);
            if (p.turn != 0.0f || L.turn != 0.0f) k.reals(p.turn, L.turn);
            k.image(mask.rgba->data(), mask.w, mask.h);
            k.image(img.rgba->data(), img.w, img.h);
            pb.note(cx0, cy0, cx1, cy1, k.h);
            ++drawn;
            continue;
        }
        const float iw = float(img.w), ih = float(img.h);
        const Turned own(L.turn, dw, dh);
        const auto turned_rows = [&](int ya, int yb) {
            float m[4], c[4];
            for (int y = ya; y < yb; ++y)
                for (int x = cx0; x < cx1; ++x) {
                    float rx = float(x) + 0.5f - float(x0), ry = float(y) + 0.5f - float(y0);
                    whole.back(rx, ry);
                    if (rx < 0.0f || ry < 0.0f || rx >= dw || ry >= dh) continue;
                    const PaintLayer& M = p.layer[0];
                    sample(mask, M.tiled ? tile(rx / ts, mw) : (M.left + rx / dw * (M.right - M.left)) * mw, M.tiled ? tile(ry / ts, mh) : (M.top + ry / dh * (M.bottom - M.top)) * mh, m);
                    if (m[3] <= 0.0f) continue;
                    own.back(rx, ry);
                    if (!L.tiled && (rx < 0.0f || ry < 0.0f || rx >= dw || ry >= dh)) continue;
                    const float u = (L.tiled ? rx / ts / iw : L.left + rx / dw * (L.right - L.left)) + L.u_off, v = (L.tiled ? ry / ts / ih : L.top + ry / dh * (L.bottom - L.top)) + L.v_off;
                    sample(img, (u - std::floor(u)) * iw, (v - std::floor(v)) * ih, c);
                    put(t, x, y, c[0] * tint[0], c[1] * tint[1], c[2] * tint[2], c[3] * m[3] * L.alpha * alpha, p.additive);
                }
        };
        const auto rows = [&](int ya, int yb) {
            if (p.turn != 0.0f || L.turn != 0.0f) return turned_rows(ya, yb);
            float m[4], c[4];
            for (int y = ya; y < yb; ++y) {
                const float ry = float(y) + 0.5f - float(y0);
                const float mv = p.layer[0].tiled ? tile(ry / ts, mh) : (p.layer[0].top + ry / dh * (p.layer[0].bottom - p.layer[0].top)) * mh;
                float iv = L.tiled ? tile(ry / ts, ih) : (L.top + ry / dh * (L.bottom - L.top)) * ih;
                if (L.v_off != 0.0f) iv = tile(iv + L.v_off * ih, ih);
                for (int x = cx0; x < cx1; ++x) {
                    const float rx = float(x) + 0.5f - float(x0);
                    sample(mask, p.layer[0].tiled ? tile(rx / ts, mw) : (p.layer[0].left + rx / dw * (p.layer[0].right - p.layer[0].left)) * mw, mv, m);
                    if (m[3] <= 0.0f) continue;
                    float fx = L.tiled ? rx / ts / iw : L.left + rx / dw * (L.right - L.left);
                    fx += L.u_off;
                    fx -= std::floor(fx);
                    sample(img, fx * iw, iv, c);
                    put(t, x, y, c[0] * tint[0], c[1] * tint[1], c[2] * tint[2], c[3] * m[3] * L.alpha * alpha, p.additive);
                }
            }
        };
        if (cx1 > cx0 && cy1 > cy0) {
            if (paint_threads_old()) rows(cy0, cy1);
            else core::par_rows(cy0, cy1, (long long)(cx1 - cx0) * (cy1 - cy0), rows);
        }
        ++drawn;
    }
    return drawn;
}

namespace {
bool label_order_old() {
    static const bool old = std::getenv("OMC_LAYOUT_LABEL_ORDER_OLD") != nullptr;
    return old;
}
}

int paint_layout(const PaintTarget& t, const std::vector<SolvedFrame>& frames, const std::vector<PaintProps>& props,
                 const PaintEnv& env) {
    if (!t.rgba || t.rgba->size() < std::size_t(t.w) * t.h * 4 || props.size() != frames.size()) return 0;
    static const std::string no_owner;
    struct Level {
        int depth;
        bool hidden;
        const std::string* owner;
        int priority;
        std::size_t index;
        bool button;
        bool blur;
    };
    struct Item {
        std::size_t index;
        int priority;
        const std::string* owner;
        std::size_t parent;
        bool button_label;
        double key;
        bool under;
    };
    struct Scratch {
        std::vector<Level> stack;
        std::vector<Item> items;
        std::vector<std::size_t> last_state;
    };
    static thread_local Scratch kept;
    struct Lease {
        Scratch s;
        Lease() : s(std::move(kept)) {}
        ~Lease() { kept = std::move(s); }
        Lease(const Lease&) = delete;
        Lease& operator=(const Lease&) = delete;
    } lease;
    std::vector<Level>& stack = lease.s.stack;
    std::vector<Item>& items = lease.s.items;
    std::vector<std::size_t>& last_state = lease.s.last_state;
    stack.clear();
    items.clear();
    last_state.assign(frames.size(), 0);
    items.reserve(frames.size());
    const bool low_image = layout_blur_on() && layout_blur_low();
    note_blur_frames(int(t.w), int(t.h), frames, props, env);
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const SolvedFrame& f = frames[i];
        const PaintProps& p = props[i];
        while (!stack.empty() && stack.back().depth >= f.depth) stack.pop_back();
        const bool parent_hidden = !stack.empty() && stack.back().hidden;
        const bool blur = low_image && f.type == "BlurFrame";
        const bool stand_in = !stack.empty() && stack.back().blur;
        const bool hidden = parent_hidden || (stand_in ? f.name != "LowImage" : p.hidden || (!blur && env.skip && env.skip(f)));
        const std::string* owner = stack.empty() ? &no_owner : stack.back().owner;
        if (f.type == "Button" || f.type == "CheckBox") owner = &f.name;
        const int prio = p.priority >= 0 ? p.priority : (stack.empty() ? 512 : stack.back().priority);
        const std::size_t parent = stack.empty() ? std::size_t(-1) : stack.back().index;
        const bool under_button = !stack.empty() && stack.back().button;
        stack.push_back({f.depth, hidden, owner, prio, i, f.type == "Button", blur});
        if (!hidden) {
            const bool state_image = under_button && f.type == "Image" &&
                                     (f.name.rfind("Normal", 0) == 0 || f.name.rfind("Hover", 0) == 0 || f.name.rfind("Pressed", 0) == 0 ||
                                      f.name.rfind("Disabled", 0) == 0 || f.name.rfind("Toggled", 0) == 0);
            if (state_image) last_state[parent] = i;
            items.push_back({i, prio, owner, parent, under_button && f.type == "Label", double(i), p.underlay});
        }
    }
    if (!label_order_old())
        for (Item& label : items) {
            if (!label.button_label) continue;
            if (last_state[label.parent] > label.index) label.key = double(last_state[label.parent]) + 0.5;
        }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
        if (a.under != b.under) return a.under;
        if (a.priority != b.priority) return a.priority < b.priority;
        if (a.key != b.key) return a.key < b.key;
        return a.index < b.index;
    });
    int drawn = 0;
    const BatchScope batched(paint_batch_old() ? 0 : 1);
    for (const Item& it : items) {
        const SolvedFrame& f = frames[it.index];
        const PaintProps& p = props[it.index];
        FrameLook look = env.look && !it.owner->empty() ? env.look(*it.owner) : FrameLook{};
        look.disabled = look.disabled || p.disabled;
        const bool layered = f.type == "Image" && p.layer_count > 1 && p.layer[0].alpha_mask && !p.layer[0].texture.empty() && !layers_old();
        if (look.hide || (p.masked && !layered)) continue;
        float alpha = p.alpha;
        if (p.hover_alpha >= 0.0f && !p.hover_driven) alpha += (p.hover_alpha - alpha) * look.hover;
        if (p.toggle_alpha >= 0.0f) alpha += (p.toggle_alpha - alpha) * look.toggled;
        if (p.hover_alpha < 0.0f && !p.hover_driven && (f.name == "HoverImage" || p.hover_image)) alpha *= look.hover;
        if (look.disabled && p.disabled_alpha >= 0.0f) alpha = p.disabled_alpha;
        alpha *= p.group_alpha;
        if (alpha <= 0.0f) continue;
        const int x0 = int(std::lround(env.ox + f.rect.x * env.sx));
        const int y0 = int(std::lround(env.oy + f.rect.y * env.sy));
        const int x1 = int(std::lround(env.ox + (f.rect.x + f.rect.w) * env.sx));
        const int y1 = int(std::lround(env.oy + (f.rect.y + f.rect.h) * env.sy));
        if (f.type == "Label") {
            if (env.label && p.has_text) {
                const BatchScope alone(0);
                env.label(f, p, x0, y0, x1, y1, look, alpha);
                ++drawn;
            }
            continue;
        }
        if (p.has_color || !p.layer[0].texture.empty()) paint_span().note(x0, x1);
        if (layered) {
            flush_regions();
            drawn += blit_masked(t, x0, y0, x1, y1, p, env, alpha);
            continue;
        }
        int layer = look.disabled ? 3 : look.toggled > 0.5f && !p.layer[2].texture.empty() ? 2 : look.pressed ? 1 : 0;
        if (p.layer[layer].texture.empty()) layer = 0;
        const PaintLayer& L = p.layer[layer];
        if (!L.texture.empty() && env.image) {
            const PaintImage img = env.image(L.texture);
            if (img.ok()) {
                const std::uint8_t r = p.has_color ? p.r : 255, g = p.has_color ? p.g : 255, b = p.has_color ? p.b : 255;
                static const bool border_old = [] {
                    const char* e = std::getenv("OMC_LAYOUT_BORDER_OLD");
                    return e && *e && *e != '0';
                }();
                if (slice_kind(L.type) == SliceKind::Border && !border_old)
                    blit_border(t, x0, y0, x1, y1, img, L.type == "HorizontalBorder", env.tex_scale, r, g, b, alpha, p.additive,
                                look.pressed && p.state_count > 1 ? 1 : 0, p.state_count);
                else if (p.turn + L.turn != 0.0f && slice_kind(L.type) == SliceKind::Stretch && !p.tiled && p.state_count <= 1) {
                    flush_regions();
                    blit_turned(t, x0, y0, x1, y1, img, L, p.turn + L.turn, r, g, b, alpha, p.additive);
                } else if ((L.u_off != 0.0f || L.v_off != 0.0f) && L.left <= L.right && L.top <= L.bottom && !controllers_old() && slice_kind(L.type) == SliceKind::Stretch && !p.tiled && p.state_count <= 1)
                    blit_slid(t, x0, y0, x1, y1, img, L, r, g, b, alpha, p.additive);
                else if (!L.whole() && slice_kind(L.type) == SliceKind::Stretch && !p.tiled && p.state_count <= 1)
                    blit_part(t, x0, y0, x1, y1, img, L, r, g, b, alpha, p.additive);
                else
                    blit_frame(t, x0, y0, x1, y1, img, slice_kind(L.type), p.tiled, env.tex_scale, r, g, b, alpha, p.additive,
                               look.pressed && p.state_count > 1 ? 1 : 0, p.state_count);
                ++drawn;
            }
            continue;
        }
        if (L.texture.empty() && p.has_color && f.type == "Image") {
            flush_regions();
            fill_frame(t, x0, y0, x1, y1, p.r, p.g, p.b, alpha, p.additive);
            ++drawn;
        }
    }
    flush_regions();
    return drawn;
}

bool& paint_fast_force_old() {
    static bool force = false;
    return force;
}

bool paint_fast_on() { return !paint_fast_old(); }

PaintStats& paint_stats() {
    static PaintStats s;
    return s;
}

}
