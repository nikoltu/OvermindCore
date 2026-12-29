#include <cmath>
#include <cstdlib>

#include "omc/formats/m3.hpp"

namespace omc::formats {

namespace {

const M3Track* colour_track(const M3STC& c, std::uint32_t id) {
    for (std::size_t i = 0; i < c.anim_ids.size() && i < c.anim_refs.size(); ++i) {
        const std::uint32_t slot = c.anim_refs[i] >> 16, at = c.anim_refs[i] & 0xffffu;
        if (c.anim_ids[i] == id && slot == 4 && at < c.sd[slot].size()) return &c.sd[slot][at];
    }
    return nullptr;
}

float strength(const float* c) { return c[0] + c[1] + c[2]; }

bool same_hue(const float* c, const float* peak) {
    const float k = strength(c) / strength(peak);
    for (int i = 0; i < 3; ++i)
        if (std::fabs(c[i] - k * peak[i]) > 0.02f) return false;
    return true;
}

void settle(const Model& m, M3Layer& L) {
    M3Layer::AnimRefs& a = L.anim;
    if (!L.const_colour || a.color_flags == 0 || L.inline_rgba.size() < 4) return;
    float first[4], peak[4];
    for (int i = 0; i < 4; ++i) first[i] = peak[i] = float(L.inline_rgba[std::size_t(i)]) / 255.0f;
    bool found = false;
    for (int pass = 0; pass < 2; ++pass)
        for (const M3STC& c : m.stc) {
            const M3Track* tr = colour_track(c, a.color_id);
            if (!tr) continue;
            for (std::size_t k = 0; k + 4 <= tr->values.size(); k += 4) {
                const float* v = &tr->values[k];
                if (pass == 1 && !same_hue(v, peak)) return;
                if (pass == 0 && strength(v) > strength(peak))
                    for (int i = 0; i < 4; ++i) peak[i] = v[i];
                found = true;
            }
            if (pass == 0 && strength(peak) <= 0.0f) continue;
        }
    if (!found || strength(peak) <= 0.0f || !same_hue(first, peak)) return;
    for (int i = 0; i < 4; ++i) {
        a.color_first[i] = first[i];
        L.inline_rgba[std::size_t(i)] = std::uint8_t(std::lround(peak[i] * 255.0f));
    }
    a.color_moves = 1;
}

}

void settle_layer_colours(Model& m) {
    static const bool old = std::getenv("OMC_LAYER_COLOUR_OLD") != nullptr;
    if (old) return;
    for (M3Material& mat : m.materials)
        for (M3Layer& L : mat.layers) settle(m, L);
}

}
