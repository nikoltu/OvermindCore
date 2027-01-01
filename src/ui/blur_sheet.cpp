#include "omc/ui/blur_sheet.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/ui/layout_anim.hpp"

namespace omc::ui {

bool layout_blur_on() {
    static const bool on = [] {
        const char* e = std::getenv("OMC_LAYOUT_BLUR");
        return e && *e && *e != '0';
    }();
    return on;
}

bool& layout_blur_low() {
    static bool low = false;
    return low;
}

BlurSheet& blur_sheet() {
    static thread_local BlurSheet sheet;
    return sheet;
}

float blur_radius_px(float amount, float view_h) {
    static const float full = std::getenv("OMC_LAYOUT_BLUR_PX") ? float(std::atof(std::getenv("OMC_LAYOUT_BLUR_PX"))) : kBlurFullPx;
    return std::clamp(amount, 0.0f, 1.0f) * full * view_h / kBlurViewHeight;
}

void BlurSheet::open(int target_w, int target_h, const Rect& window) {
    before_ = std::move(shown_);
    shown_.clear();
    w_ = target_w;
    h_ = target_h;
    window_ = window;
}

void BlurSheet::note(int target_w, int target_h, float x0, float y0, float x1, float y1, const PaintProps& props, float alpha) {
    if (target_w != w_ || target_h != h_ || window_.w <= 0.0f || window_.h <= 0.0f || alpha <= 0.0f || !props.blur) return;
    Entry e;
    e.area.x0 = std::clamp((x0 - window_.x) / window_.w, 0.0f, 1.0f);
    e.area.y0 = std::clamp((y0 - window_.y) / window_.h, 0.0f, 1.0f);
    e.area.x1 = std::clamp((x1 - window_.x) / window_.w, 0.0f, 1.0f);
    e.area.y1 = std::clamp((y1 - window_.y) / window_.h, 0.0f, 1.0f);
    e.area.amount = std::max(0.0f, props.blur_amount);
    if (e.area.x1 <= e.area.x0 || e.area.y1 <= e.area.y0) return;
    if (!props.blur_driven && props.clips) {
        for (const AnimClip& clip : *props.clips)
            for (const AnimTrack& track : clip.tracks)
                if (!e.curve && track.channel == AnimChannel::Blur) e.curve = &track;
        if (e.curve) e.clips = props.clips;
    }
    if (!e.curve && e.area.amount <= 0.0f) return;
    const auto same = [&e](const Entry& o) { return e.same_place(o); };
    if (std::any_of(shown_.begin(), shown_.end(), same)) return;
    const auto old = std::find_if(before_.begin(), before_.end(), same);
    e.since = old == before_.end() || old->since > now_ ? now_ : old->since;
    shown_.push_back(std::move(e));
}

void note_blur_frames(int target_w, int target_h, const std::vector<SolvedFrame>& frames, const std::vector<PaintProps>& props, const PaintEnv& env,
                      std::size_t from) {
    if (!layout_blur_on() || layout_blur_low() || props.size() != frames.size() || from >= frames.size()) return;
    int hidden_from = -1;
    for (std::size_t i = from; i < frames.size(); ++i) {
        const SolvedFrame& f = frames[i];
        const PaintProps& p = props[i];
        if (i > from && f.depth <= frames[from].depth) break;
        if (hidden_from >= 0 && f.depth > hidden_from) continue;
        const bool blur = f.type == "BlurFrame";
        hidden_from = p.hidden || blur || (env.skip && env.skip(f)) ? f.depth : -1;
        if (!blur || p.hidden) continue;
        blur_sheet().note(target_w, target_h, env.ox + f.rect.x * env.sx, env.oy + f.rect.y * env.sy, env.ox + (f.rect.x + f.rect.w) * env.sx,
                          env.oy + (f.rect.y + f.rect.h) * env.sy, p, p.alpha * p.group_alpha);
    }
}

std::vector<BlurArea> BlurSheet::areas() const {
    std::vector<BlurArea> out;
    for (const Entry& e : shown_) {
        BlurArea a = e.area;
        if (e.curve) a.amount = reduced_motion() ? e.curve->keys.back().v : track_value(*e.curve, (now_ - e.since) / 1000.0);
        if (a.amount > 0.0f) out.push_back(a);
    }
    return out;
}

}
