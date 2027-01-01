#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>

#include "omc/formats/m3.hpp"

namespace omc::render {

struct ParticleCurve {
    enum class Kind { Linear, Smooth, Bezier };
    enum class Hold { Triple, Single };

    Kind kind = Kind::Linear;
    Hold bezier_hold = Hold::Triple;
    float mid = 0.5f, hold = 0.0f;
};

inline ParticleCurve particle_curve(std::uint32_t flags, std::uint32_t smooth_bit, std::uint32_t bezier_bit, ParticleCurve::Hold bezier_hold, float mid, float hold) {
    const ParticleCurve::Kind kind = (flags & bezier_bit) != 0   ? ParticleCurve::Kind::Bezier
                                     : (flags & smooth_bit) != 0 ? ParticleCurve::Kind::Smooth
                                                                 : ParticleCurve::Kind::Linear;
    return {kind, bezier_hold, mid, hold};
}

inline ParticleCurve size_curve(const formats::M3Particle& p) {
    return particle_curve(p.flags, formats::kParSmoothSize, formats::kParBezSmoothSize, ParticleCurve::Hold::Triple, p.size_mid_at, p.hold_time[0]);
}
inline ParticleCurve colour_curve(const formats::M3Particle& p) {
    return particle_curve(p.flags, formats::kParSmoothColor, formats::kParBezSmoothColor, ParticleCurve::Hold::Triple, p.color_mid_at, p.hold_time[1]);
}
inline ParticleCurve alpha_curve(const formats::M3Particle& p) {
    return particle_curve(p.flags, formats::kParSmoothColor, formats::kParBezSmoothColor, ParticleCurve::Hold::Single, p.alpha_mid_at, p.hold_time[2]);
}
inline ParticleCurve rotation_curve(const formats::M3Particle& p) {
    return particle_curve(p.flags, formats::kParSmoothRotation, formats::kParBezSmoothRotation, ParticleCurve::Hold::Single, p.rot_mid_at, p.hold_time[3]);
}

inline float particle_curve_at(const ParticleCurve& c, float a, float v0, float v1, float v2) {
    const auto lerp = [](float x, float y, float t) { return x + (y - x) * t; };
    const auto quadratic = [](float x, float y, float z, float t) { return (1.0f - t) * (1.0f - t) * x + 2.0f * t * (1.0f - t) * y + t * t * z; };
    const bool bezier = c.kind == ParticleCurve::Kind::Bezier, held = c.hold > 0.0f;
    if (bezier && !held) return quadratic(v0, v1, v2, a);
    const float t0 = held ? c.mid - c.hold : c.mid, t1 = held ? c.mid + c.hold : c.mid;
    const bool rising = a < t0;
    if (!rising && (a < t1 || t1 >= 1.0f)) return v1;
    float t = std::clamp(rising ? a / t0 : (a - t1) / (1.0f - t1), 0.0f, 1.0f);
    const float from = rising ? v0 : v1, to = rising ? v1 : v2;
    if (bezier) {
        const float between = c.bezier_hold == ParticleCurve::Hold::Single ? v1 : lerp(from, to, c.hold);
        return quadratic(from, between, to, t);
    }
    if (c.kind == ParticleCurve::Kind::Smooth && !held) t = t * t * (3.0f - 2.0f * t);
    return lerp(from, to, t);
}

inline float particle_value(const ParticleCurve& c, float a, float v0, float v1, float v2) {
    static const bool old = std::getenv("OMC_PARTICLE_CURVE_OLD") != nullptr;
    return particle_curve_at(old ? ParticleCurve{ParticleCurve::Kind::Linear, c.bezier_hold, c.mid, 0.0f} : c, a, v0, v1, v2);
}

}
