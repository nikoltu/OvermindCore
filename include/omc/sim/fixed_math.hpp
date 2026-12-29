#pragma once

#include <cstdint>
#include <cstdlib>

#include "omc/core/fixed.hpp"

namespace omc::sim {

inline bool fixed_math_old() {
    static const bool kOld = std::getenv("OMC_FIXED_MATH_OLD") != nullptr;
    return kOld;
}

namespace fixed_math_detail {
inline constexpr int64_t kOneQ30 = int64_t(1) << 30;
inline constexpr int64_t kRawMax = 2147483647;
inline constexpr uint64_t kTwoPiQ30 = 6746518852u;
inline constexpr int32_t kSinQ30[65] = {
    0, 26350943, 52686014, 78989349, 105245103, 131437462, 157550647, 183568930,
    209476638, 235258165, 260897982, 286380643, 311690799, 336813204, 361732726, 386434353,
    410903207, 435124548, 459083786, 482766489, 506158392, 529245404, 552013618, 574449320,
    596538995, 618269338, 639627258, 660599890, 681174602, 701339000, 721080937, 740388522,
    759250125, 777654384, 795590213, 813046808, 830013654, 846480531, 862437520, 877875009,
    892783698, 907154608, 920979082, 934248793, 946955747, 959092290, 970651112, 981625251,
    992008094, 1001793390, 1010975242, 1019548121, 1027506862, 1034846671, 1041563127, 1047652185,
    1053110176, 1057933813, 1062120190, 1065666786, 1068571464, 1070832474, 1072448455, 1073418433,
    1073741824,
};

inline int even_leading_zeros(uint64_t n) { return __builtin_clzll(n) & ~1; }

inline Fixed saturate(uint64_t magnitude) {
    return Fixed::from_raw(int32_t(magnitude > uint64_t(kRawMax) ? uint64_t(kRawMax) : magnitude));
}

inline Fixed ratio_round(uint64_t num, uint64_t den) {
    const uint64_t q = num / den, r = num % den;
    return saturate(q + (r >= den - r ? 1 : 0));
}
}

inline uint32_t isqrt_u64(uint64_t n) {
    if (n == 0) return 0;
    const int shift = fixed_math_detail::even_leading_zeros(n);
    const uint64_t m = n << shift;
    uint32_t a = 1 + uint32_t(m >> 62);
    a = (a << 1) + uint32_t(m >> 59) / a;
    a = (a << 3) + uint32_t(m >> 53) / a;
    a = (a << 7) + uint32_t((m >> 41) / a);
    uint64_t root = (uint64_t(a) << 15) + (m >> 17) / a;
    if (root > 0xFFFFFFFFu) root = 0xFFFFFFFFu;
    root >>= shift / 2;
    if (root * root > n) --root;
    return uint32_t(root);
}

inline uint64_t isqrt_round_u64(uint64_t n) {
    const uint64_t root = isqrt_u64(n);
    return root + (n - root * root > root ? 1 : 0);
}

inline Fixed fixed_sqrt(Fixed v) {
    if (v.raw() <= 0) return Fixed();
    return Fixed::from_raw(int32_t(isqrt_round_u64(uint64_t(v.raw()) << Fixed::kShift)));
}

inline Fixed fixed_length(Fixed x, Fixed y) {
    const int64_t a = x.raw(), b = y.raw();
    return fixed_math_detail::saturate(isqrt_round_u64(uint64_t(a * a) + uint64_t(b * b)));
}

struct SinCosQ30 {
    int32_t sin = 0, cos = 0;
};

inline SinCosQ30 sincos_turn(uint32_t turn) {
    using namespace fixed_math_detail;
    const uint32_t quarter = turn >> 30, part = turn & 0x3FFFFFFFu;
    const uint32_t step = (part + (1u << 23)) >> 24;
    const int64_t rest = int64_t(part) - (int64_t(step) << 24);
    const int64_t s0 = kSinQ30[step], c0 = kSinQ30[64 - step];
    const int64_t d = int64_t((uint64_t(rest < 0 ? -rest : rest) * kTwoPiQ30 + (1u << 25)) >> 26);
    const int64_t d2 = (d * d) >> 36;
    const int64_t versed = (d2 >> 1) - ((d2 * d2 / 24) >> 36);
    const int64_t part_sin = d - ((d * d2 / 6) >> 36);
    const int64_t sd = rest < 0 ? -part_sin : part_sin;
    const int64_t half = int64_t(1) << 35;
    const int32_t s = int32_t(s0 + ((c0 * sd - s0 * versed + half) >> 36));
    const int32_t c = int32_t(c0 - ((s0 * sd + c0 * versed + half) >> 36));
    switch (quarter) {
        case 0: return {s, c};
        case 1: return {c, -s};
        case 2: return {-s, -c};
        default: return {-c, s};
    }
}

inline uint32_t turn_from_degrees(Fixed degrees) {
    const int64_t scaled = int64_t(degrees.raw()) * 131072;
    return uint32_t((scaled + (scaled >= 0 ? 22 : -22)) / 45);
}

inline Fixed scale_q30(Fixed v, int32_t q30) {
    const int64_t p = int64_t(v.raw()) * q30, half = fixed_math_detail::kOneQ30 / 2;
    return Fixed::from_raw(int32_t((p + (p >= 0 ? half : -half)) / fixed_math_detail::kOneQ30));
}

inline Fixed sin_degrees(Fixed degrees) {
    return scale_q30(Fixed::from_int(1), sincos_turn(turn_from_degrees(degrees)).sin);
}
inline Fixed cos_degrees(Fixed degrees) {
    return scale_q30(Fixed::from_int(1), sincos_turn(turn_from_degrees(degrees)).cos);
}

inline void circle_offset(Fixed radius, uint32_t angle_4096, uint32_t area_4096, Fixed& x, Fixed& y) {
    const SinCosQ30 at = sincos_turn(angle_4096 << 20);
    const int64_t reach = int64_t(isqrt_round_u64(uint64_t(area_4096) << 48));
    const int64_t half = fixed_math_detail::kOneQ30 / 2;
    x = scale_q30(radius, int32_t((reach * at.cos + half) >> 30));
    y = scale_q30(radius, int32_t((reach * at.sin + half) >> 30));
}

inline Fixed accelerated_flight(Fixed dist, Fixed start_speed, Fixed max_speed, Fixed accel) {
    using namespace fixed_math_detail;
    const int64_t a = accel.raw(), v = max_speed.raw(), d = dist.raw();
    if (a <= 0 || v <= 0 || d < 0) return Fixed();
    const int64_t v0 = start_speed.raw() < v ? start_speed.raw() : v;
    const uint64_t gain = 2 * uint64_t(a) * uint64_t(d);
    if (int64_t(gain) <= v * v - v0 * v0) {
        const uint64_t square = uint64_t(v0 * v0) + gain;
        if (square == 0) return Fixed();
        const int shift = even_leading_zeros(square), k = shift / 2;
        const int64_t end = isqrt_u64(square << shift), begin = v0 * (int64_t(1) << k);
        if (v0 < 0) return ratio_round(uint64_t(end - begin) << Fixed::kShift, uint64_t(a) << k);
        return ratio_round(uint64_t(d) << (Fixed::kShift + 1 + k), uint64_t(end + begin));
    }
    const uint64_t den = 2 * uint64_t(a) * uint64_t(v), rise = uint64_t(v - v0);
    uint64_t whole = gain / den + rise * rise / den;
    uint64_t rest = gain % den + rise * rise % den;
    if (rest >= den) {
        rest -= den;
        ++whole;
    }
    if (whole >= (uint64_t(1) << 20)) return saturate(uint64_t(kRawMax));
    if (rest < (uint64_t(1) << 52)) {
        rest <<= Fixed::kShift;
        whole = (whole << Fixed::kShift) + rest / den;
        rest %= den;
    } else {
        for (int i = 0; i < Fixed::kShift; ++i) {
            rest <<= 1;
            whole <<= 1;
            if (rest >= den) {
                rest -= den;
                ++whole;
            }
        }
    }
    return saturate(whole + (rest >= den - rest ? 1 : 0));
}

}
