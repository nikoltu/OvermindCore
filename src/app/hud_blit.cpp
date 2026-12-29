#include "omc/app/hud_blit.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#define OMC_HUD_SSE2 1
#elif defined(__aarch64__)
#include <arm_neon.h>
#define OMC_HUD_NEON 1
#endif

namespace omc::app::hud_blit {
namespace {

#if defined(OMC_HUD_SSE2)
using F4 = __m128;
inline F4 splat(float v) { return _mm_set1_ps(v); }
inline F4 four(float a, float b, float c, float d) { return _mm_setr_ps(a, b, c, d); }
inline F4 load4(const float* p) { return _mm_loadu_ps(p); }
inline F4 add4(F4 a, F4 b) { return _mm_add_ps(a, b); }
inline F4 mul4(F4 a, F4 b) { return _mm_mul_ps(a, b); }
inline F4 min4(F4 a, F4 b) { return _mm_min_ps(b, a); }
inline F4 bytes4(const std::uint8_t* p) {
    std::int32_t v;
    std::memcpy(&v, p, 4);
    const __m128i z = _mm_setzero_si128();
    return _mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(v), z), z));
}
inline void store4(std::uint8_t* p, F4 v) {
    __m128i i = _mm_and_si128(_mm_cvttps_epi32(v), _mm_set1_epi32(255));
    i = _mm_packs_epi32(i, i);
    const std::int32_t out = _mm_cvtsi128_si32(_mm_packus_epi16(i, i));
    std::memcpy(p, &out, 4);
}
#elif defined(OMC_HUD_NEON)
using F4 = float32x4_t;
inline F4 splat(float v) { return vdupq_n_f32(v); }
inline F4 four(float a, float b, float c, float d) {
    const float v[4] = {a, b, c, d};
    return vld1q_f32(v);
}
inline F4 load4(const float* p) { return vld1q_f32(p); }
inline F4 add4(F4 a, F4 b) { return vaddq_f32(a, b); }
inline F4 mul4(F4 a, F4 b) { return vmulq_f32(a, b); }
inline F4 min4(F4 a, F4 b) { return vminq_f32(a, b); }
inline F4 bytes4(const std::uint8_t* p) {
    std::uint32_t v;
    std::memcpy(&v, p, 4);
    return vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(vcreate_u8(v)))));
}
inline void store4(std::uint8_t* p, F4 v) {
    const uint16x4_t n = vmovn_u32(vcvtq_u32_f32(v));
    const std::uint32_t out = vget_lane_u32(vreinterpret_u32_u8(vmovn_u16(vcombine_u16(n, n))), 0);
    std::memcpy(p, &out, 4);
}
#else
struct F4 {
    float v[4];
};
inline F4 four(float a, float b, float c, float d) { return F4{{a, b, c, d}}; }
inline F4 splat(float v) { return four(v, v, v, v); }
inline F4 load4(const float* p) { return four(p[0], p[1], p[2], p[3]); }
inline F4 add4(F4 a, F4 b) { return four(a.v[0] + b.v[0], a.v[1] + b.v[1], a.v[2] + b.v[2], a.v[3] + b.v[3]); }
inline F4 mul4(F4 a, F4 b) { return four(a.v[0] * b.v[0], a.v[1] * b.v[1], a.v[2] * b.v[2], a.v[3] * b.v[3]); }
inline F4 min4(F4 a, F4 b) { return four(std::min(a.v[0], b.v[0]), std::min(a.v[1], b.v[1]), std::min(a.v[2], b.v[2]), std::min(a.v[3], b.v[3])); }
inline F4 bytes4(const std::uint8_t* p) { return four(float(p[0]), float(p[1]), float(p[2]), float(p[3])); }
inline void store4(std::uint8_t* p, F4 v) {
    for (int i = 0; i < 4; ++i) p[i] = std::uint8_t(int(v.v[i]));
}
#endif

struct Unit255 {
    float v[256];
    Unit255() {
        for (int i = 0; i < 256; ++i) v[i] = float(i) / 255.0f;
    }
};

const float* unit255() {
    static const Unit255 t;
    return t.v;
}

inline std::uint8_t joined_alpha(std::uint8_t under, float a, const float* unit) {
    const float da = unit[under];
    return std::uint8_t((a + da * (1.0f - a)) * 255.0f + 0.5f);
}

Box clipped(const Canvas& c, const Box& at) {
    return Box{std::max(0, at.x0), std::max(0, at.y0), std::min(c.w, at.x1), std::min(c.h, at.y1)};
}

inline std::uint8_t* row(const Canvas& c, int x, int y) { return c.px + (std::size_t(y) * std::size_t(c.w) + std::size_t(x)) * 4; }

std::vector<int>& columns(const Box& at, const Box& in, int tex_w) {
    static thread_local std::vector<int> xs;
    xs.clear();
    for (int x = in.x0; x < in.x1; ++x) xs.push_back((x - at.x0) * tex_w / (at.x1 - at.x0) * 4);
    return xs;
}

}

bool old_path() {
    static const bool old = std::getenv("OMC_HUD_BLIT_OLD") != nullptr;
    return old;
}

void shrunk(const Canvas& c, const std::vector<double>& layer, const Box& at) {
    const Box in = clipped(c, at);
    const std::size_t stride = std::size_t(at.x1 - at.x0);
    const float* unit = unit255();
    for (int y = in.y0; y < in.y1; ++y) {
        const double* p = layer.data() + (std::size_t(y - at.y0) * stride + std::size_t(in.x0 - at.x0)) * 4;
        std::uint8_t* o = row(c, in.x0, y);
        for (int x = in.x0; x < in.x1; ++x, p += 4, o += 4) {
            if (p[3] < 0.0) continue;
            const float a = float(p[3]);
            const double k = double(a), ik = 1.0 - k;
#if defined(OMC_HUD_SSE2)
            const __m128d half = _mm_set1_pd(0.5), top = _mm_set1_pd(255.0), kk = _mm_set1_pd(k), ii = _mm_set1_pd(ik);
            const __m128d d0 = _mm_cvtepi32_pd(_mm_setr_epi32(o[0], o[1], 0, 0)), d1 = _mm_cvtepi32_pd(_mm_setr_epi32(o[2], 0, 0, 0));
            const __m128d r0 = _mm_add_pd(_mm_add_pd(_mm_mul_pd(_mm_loadu_pd(p), kk), _mm_mul_pd(d0, ii)), half);
            const __m128d r1 = _mm_add_pd(_mm_add_pd(_mm_mul_pd(_mm_load_sd(p + 2), kk), _mm_mul_pd(d1, ii)), half);
            const __m128i i0 = _mm_cvttpd_epi32(_mm_min_pd(r0, top)), i1 = _mm_cvttpd_epi32(_mm_min_pd(r1, top));
            const int two = _mm_cvtsi128_si32(_mm_packs_epi32(i0, i0));
            o[0] = std::uint8_t(two);
            o[1] = std::uint8_t(two >> 16);
            o[2] = std::uint8_t(_mm_cvtsi128_si32(i1));
#else
            for (int q = 0; q < 3; ++q) o[q] = std::uint8_t(std::min(255.0, p[q] * k + double(o[q]) * ik + 0.5));
#endif
            o[3] = joined_alpha(o[3], a, unit);
        }
    }
}

void tinted(const Canvas& c, const std::vector<float>& layer, const Box& at, const float tint[3]) {
    const Box in = clipped(c, at);
    const std::size_t stride = std::size_t(at.x1 - at.x0);
    const float* unit = unit255();
    const F4 t = four(tint[0], tint[1], tint[2], 0.0f);
    for (int y = in.y0; y < in.y1; ++y) {
        const float* p = layer.data() + (std::size_t(y - at.y0) * stride + std::size_t(in.x0 - at.x0)) * 4;
        std::uint8_t* o = row(c, in.x0, y);
        for (int x = in.x0; x < in.x1; ++x, p += 4, o += 4) {
            const float a = p[3];
            if (a <= 0.0f) continue;
            const std::uint8_t alpha = joined_alpha(o[3], a, unit);
            store4(o, add4(mul4(mul4(load4(p), t), splat(a)), mul4(bytes4(o), splat(1.0f - a))));
            o[3] = alpha;
        }
    }
}

void nearest(const Canvas& c, const IconAtlas::Icon& ic, const Box& at) {
    const Box in = clipped(c, at);
    if (in.x1 <= in.x0) return;
    const float* unit = unit255();
    const std::vector<int>& xs = columns(at, in, int(ic.w));
    for (int y = in.y0; y < in.y1; ++y) {
        const std::uint8_t* s = ic.rgba.data() + std::size_t((y - at.y0) * int(ic.h) / (at.y1 - at.y0)) * ic.w * 4;
        std::uint8_t* o = row(c, in.x0, y);
        for (const int sx : xs) {
            const std::uint8_t* p = s + sx;
            const float a = unit[p[3]];
            if (a > 0.0f) {
                const std::uint8_t alpha = joined_alpha(o[3], a, unit);
                store4(o, add4(mul4(bytes4(p), splat(a)), mul4(bytes4(o), splat(1.0f - a))));
                o[3] = alpha;
            }
            o += 4;
        }
    }
}

void glow(const Canvas& c, const IconAtlas::Icon& ic, const Box& at, float strength, const float tint[3]) {
    const Box in = clipped(c, at);
    if (in.x1 <= in.x0) return;
    const float* unit = unit255();
    const F4 t = four(tint[0], tint[1], tint[2], 0.0f), top = splat(255.0f);
    const std::vector<int>& xs = columns(at, in, int(ic.w));
    for (int y = in.y0; y < in.y1; ++y) {
        const std::uint8_t* s = ic.rgba.data() + std::size_t((y - at.y0) * int(ic.h) / (at.y1 - at.y0)) * ic.w * 4;
        std::uint8_t* o = row(c, in.x0, y);
        for (const int sx : xs) {
            const std::uint8_t* p = s + sx;
            const float a = unit[p[3]] * strength;
            if (a > 0.0f) store4(o, min4(add4(bytes4(o), mul4(mul4(bytes4(p), t), splat(a))), top));
            o += 4;
        }
    }
}

void nine(const Canvas& c, const std::vector<float>& layer, const Box& at, const float mul[3], float add) {
    const Box in = clipped(c, at);
    const std::size_t stride = std::size_t(at.x1 - at.x0);
    const float* unit = unit255();
    const F4 m = four(mul[0], mul[1], mul[2], 0.0f), plus = splat(add), top = splat(255.0f);
    for (int y = in.y0; y < in.y1; ++y) {
        const float* p = layer.data() + (std::size_t(y - at.y0) * stride + std::size_t(in.x0 - at.x0)) * 4;
        std::uint8_t* o = row(c, in.x0, y);
        for (int x = in.x0; x < in.x1; ++x, p += 4, o += 4) {
            const float a = p[3];
            if (a <= 0.0f) continue;
            const std::uint8_t alpha = joined_alpha(o[3], a, unit);
            store4(o, min4(add4(mul4(add4(mul4(load4(p), m), plus), splat(a)), mul4(bytes4(o), splat(1.0f - a))), top));
            o[3] = alpha;
        }
    }
}

void ghost(const Canvas& c, const IconAtlas::Icon& ic, const Box& at) {
    const Box in = clipped(c, at);
    if (in.x1 <= in.x0) return;
    const F4 half = splat(0.5f);
    const std::vector<int>& xs = columns(at, in, int(ic.w));
    for (int y = in.y0; y < in.y1; ++y) {
        const std::uint8_t* s = ic.rgba.data() + std::size_t((y - at.y0) * int(ic.h) / (at.y1 - at.y0)) * ic.w * 4;
        std::uint8_t* o = row(c, in.x0, y);
        for (const int sx : xs) {
            const std::uint8_t* p = s + sx;
            const float a = 0.04f * float(p[3]) / 255.0f;
            const float l = 0.299f * float(p[0]) + 0.587f * float(p[1]) + 0.114f * float(p[2]);
            const std::uint8_t alpha = o[3];
            store4(o, add4(add4(splat(l * a), mul4(bytes4(o), splat(1.0f - a))), half));
            o[3] = alpha;
            o += 4;
        }
    }
}

void frame(const Canvas& c, const IconAtlas::Icon& ic, const Box& at, const int rgb[3]) {
    const Box in = clipped(c, at);
    if (in.x1 <= in.x0) return;
    const float* unit = unit255();
    const F4 t = four(float(rgb[0]), float(rgb[1]), float(rgb[2]), 0.0f), half = splat(0.5f);
    const std::vector<int>& xs = columns(at, in, int(ic.w));
    const int rows = int(ic.h) / 2;
    for (int y = in.y0; y < in.y1; ++y) {
        const std::uint8_t* s = ic.rgba.data() + std::size_t((y - at.y0) * rows / (at.y1 - at.y0)) * ic.w * 4;
        std::uint8_t* o = row(c, in.x0, y);
        for (const int sx : xs) {
            const std::uint8_t* p = s + sx;
            const float a = unit[p[3]];
            if (a > 0.0f) {
                const F4 q = four(unit[p[0]], unit[p[1]], unit[p[2]], 0.0f);
                store4(o, add4(add4(mul4(mul4(q, t), splat(a)), mul4(bytes4(o), splat(1.0f - a))), half));
                o[3] = 255;
            }
            o += 4;
        }
    }
}

void over(std::uint8_t* base, const std::uint8_t* top, std::size_t pixels) {
    const float* unit = unit255();
    const F4 half = splat(0.5f), most = splat(255.0f);
    std::size_t i = 0;
    const auto one = [&](std::size_t at) {
        const std::uint8_t* t = top + at * 4;
        std::uint8_t* b = base + at * 4;
        if (t[3] == 0) return;
        if (t[3] == 255) {
            std::memcpy(b, t, 4);
            return;
        }
        const float a = unit[t[3]];
        store4(b, min4(add4(add4(mul4(bytes4(t), four(a, a, a, 1.0f)), mul4(bytes4(b), splat(1.0f - a))), half), most));
    };
    while (i + 4 <= pixels) {
#if defined(OMC_HUD_SSE2)
        if (i + 16 <= pixels) {
            const __m128i* q = reinterpret_cast<const __m128i*>(top + i * 4);
            const __m128i t0 = _mm_loadu_si128(q), t1 = _mm_loadu_si128(q + 1), t2 = _mm_loadu_si128(q + 2), t3 = _mm_loadu_si128(q + 3);
            const __m128i any = _mm_or_si128(_mm_or_si128(t0, t1), _mm_or_si128(t2, t3)), all = _mm_and_si128(_mm_and_si128(t0, t1), _mm_and_si128(t2, t3));
            const bool full = (_mm_movemask_epi8(_mm_cmpeq_epi8(all, _mm_set1_epi8(-1))) & 0x8888) == 0x8888;
            if (full) std::memcpy(base + i * 4, q, 64);
            if (full || _mm_movemask_epi8(_mm_cmpeq_epi8(any, _mm_setzero_si128())) == 0xFFFF) {
                i += 16;
                continue;
            }
        }
#endif
        const std::uint8_t* t = top + i * 4;
        const std::uint8_t any = std::uint8_t(t[3] | t[7] | t[11] | t[15]), all = std::uint8_t(t[3] & t[7] & t[11] & t[15]);
        if (all == 255) std::memcpy(base + i * 4, t, 16);
        else if (any)
            for (std::size_t k = 0; k < 4; ++k) one(i + k);
        i += 4;
    }
    for (; i < pixels; ++i) one(i);
}

}
