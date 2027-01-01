#include "omc/app/label_room.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace omc::app {

bool label_fit_old() {
    static const bool old = std::getenv("OMC_LABEL_FIT_OLD") != nullptr;
    return old;
}

namespace {

constexpr float kPanelLines = 3.0f;

void keep_within(ui::Rect& r, const ui::Rect& holder) {
    const float mid_x = r.x + r.w * 0.5f, mid_y = r.y + r.h * 0.5f;
    if (r.w <= holder.w + 1.0f || holder.w < r.w * kLeastLabelFit || mid_x < holder.x || mid_x > holder.x + holder.w || mid_y < holder.y || mid_y > holder.y + holder.h) return;
    const float left = std::max(r.x, holder.x), right = std::min(r.x + r.w, holder.x + holder.w);
    r.x = left;
    r.w = right - left;
}

}

void label_rooms(std::vector<ui::SolvedFrame>& frames, const std::vector<ui::PaintProps>& props, float canvas_w, float canvas_h) {
    if (label_fit_old() || frames.size() != props.size()) return;
    struct Seen {
        std::size_t at, end;
        bool button;
    };
    std::vector<Seen> stops, holders;
    std::vector<std::size_t> labels;
    std::vector<int> holder(frames.size(), -1);
    std::vector<std::size_t> above;
    std::vector<std::pair<float, float>> across(frames.size(), {0.0f, canvas_w});
    int hidden = -1;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const ui::SolvedFrame& f = frames[i];
        if (hidden >= 0 && f.depth > hidden) continue;
        while (!above.empty() && frames[above.back()].depth >= f.depth) above.pop_back();
        hidden = props[i].hidden ? f.depth : -1;
        if (hidden >= 0) continue;
        if (f.type == "Label")
            for (const std::size_t a : above) {
                const ui::Rect& o = frames[a].rect;
                if (o.h < kPanelLines * f.rect.h || o.x > f.rect.x || o.x + o.w < f.rect.x + f.rect.w) continue;
                across[i] = {std::max(across[i].first, o.x), std::min(across[i].second, o.x + o.w)};
            }
        above.push_back(i);
        const bool button = f.type == "Button" || f.type == "CheckBox" || f.type == "EditBox" || f.type == "Pulldown" || f.type == "ListBox";
        const bool words = f.type == "Label" && props[i].has_text && !f.text.empty();
        if (!button && f.type != "Label") continue;
        std::size_t end = i + 1;
        while (end < frames.size() && frames[end].depth > f.depth) ++end;
        while (!holders.empty() && holders.back().end <= i) holders.pop_back();
        if (f.type == "Label") {
            labels.push_back(i);
            holder[i] = holders.empty() ? -1 : int(holders.back().at);
        }
        if (button) holders.push_back({i, end, true});
        if ((button || words) && f.rect.w > 0.0f && f.rect.h > 0.0f) stops.push_back({i, end, button});
    }
    for (const std::size_t i : labels) {
        ui::SolvedFrame& f = frames[i];
        if (holder[i] >= 0) keep_within(f.rect, frames[std::size_t(holder[i])].rect);
        const ui::Rect& r = f.rect;
        float lo_x = across[i].first, lo_y = 0.0f, hi_x = across[i].second, hi_y = canvas_h;
        if (holder[i] >= 0) {
            const ui::Rect& b = frames[std::size_t(holder[i])].rect;
            lo_x = std::max(lo_x, b.x);
            lo_y = std::max(lo_y, b.y);
            hi_x = std::min(hi_x, b.x + b.w);
            hi_y = std::min(hi_y, b.y + b.h);
        }
        for (const Seen& s : stops) {
            if (s.at == i || (i > s.at && i < s.end)) continue;
            const ui::Rect& o = frames[s.at].rect;
            if (o.y < r.y + r.h && o.y + o.h > r.y) {
                if (o.x >= r.x + r.w - 1.0f) hi_x = std::min(hi_x, o.x);
                else if (o.x + o.w <= r.x + 1.0f) lo_x = std::max(lo_x, o.x + o.w);
            }
            if (o.x < r.x + r.w && o.x + o.w > r.x) {
                if (o.y >= r.y + r.h - 1.0f) hi_y = std::min(hi_y, o.y);
                else if (o.y + o.h <= r.y + 1.0f) lo_y = std::max(lo_y, o.y + o.h);
            }
        }
        f.room[0] = std::max(0.0f, r.x - lo_x);
        f.room[1] = std::max(0.0f, r.y - lo_y);
        f.room[2] = std::max(0.0f, hi_x - r.x - r.w);
        f.room[3] = hi_y >= canvas_h ? hi_y - r.y - r.h : std::max(0.0f, hi_y - r.y - r.h);
    }
}

void label_span(const ui::SolvedFrame& f, const ui::FontStyle& style, float k, int& x0, int& x1) {
    const float mid = std::min(f.room[0], f.room[2]);
    const float left = style.hjustify == "Center" ? mid : style.hjustify == "Right" ? f.room[0] : 0.0f;
    const float right = style.hjustify == "Center" ? mid : style.hjustify == "Right" ? 0.0f : f.room[2];
    x0 -= int(left * k);
    x1 += int(right * k);
}

float label_height(const ui::SolvedFrame& f, const ui::FontStyle& style, float k, float box_h) {
    const float more = style.vjustify == "Middle" ? 2.0f * std::min(f.room[1], f.room[3]) : style.vjustify == "Bottom" ? f.room[1] : f.room[3];
    return box_h + more * k;
}

}
