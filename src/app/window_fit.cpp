#include "omc/app/window_fit.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/campaign/mission_natives_state.hpp"

namespace omc::app {

namespace {

constexpr float kMadeFor = 16.0f / 9.0f, kNarrowest = 4.0f / 3.0f, kSlack = 2.0f;

}

bool fill_sides(RetailGlue::Scene& scene) {
    static const bool traced = std::getenv("OMC_WINDOW_SIDES_TRACE") != nullptr;
    const float w = scene.canvas_w, h = scene.canvas_h;
    if (h <= 0.0f || w <= h * kMadeFor + kSlack || campaign::native_switch("OMC_WINDOW_SIDES_OLD")) return false;
    bool any = false;
    for (ui::SolvedFrame& f : scene.frames) {
        const bool picture = f.type == "Portrait" || f.type == "Model";
        if (!picture && f.type != "Image") continue;
        ui::Rect& r = f.rect;
        const bool whole = r.y <= kSlack && r.y + r.h >= h - kSlack && r.w >= h * kNarrowest - kSlack;
        if (traced && whole) std::fprintf(stderr, "[window sides] %s %s x %.1f w %.1f of %.1f\n", f.type.c_str(), f.name.c_str(), double(r.x), double(r.w), double(w));
        if (!whole || r.w >= w - kSlack || std::fabs(r.x + r.w * 0.5f - w * 0.5f) > kSlack) continue;
        if (!picture) {
            const float grown = r.h * w / r.w;
            r.y -= (grown - r.h) * 0.5f;
            r.h = grown;
        }
        r.x = 0.0f;
        r.w = w;
        any = true;
    }
    return any;
}

float backdrop_fovy(float across, int w, int h) {
    const float shape = float(w) / float(std::max(1, h));
    return 2.0f * std::atan(std::tan(across * 0.5f) / (campaign::native_switch("OMC_WINDOW_SIDES_OLD") ? shape : std::min(shape, kMadeFor)));
}

}
