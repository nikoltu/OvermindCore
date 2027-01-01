#include "omc/app/text_tag_view.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "omc/sim/effect_context.hpp"

namespace omc::app {

namespace {

constexpr float kCanvasHeight = 1200.0f;
constexpr float kPadX = 12.0f, kPadY = 6.0f;
constexpr const char* kAcross[] = {"Left", "Right", "Center"};
constexpr const char* kDown[] = {"Top", "Bottom", "Middle"};
constexpr float kWidthUnit = 0.5f;
constexpr float kPart[] = {0.0f, 1.0f, 0.5f};

int aligned(std::int32_t v) { return v >= 0 && v <= 1 ? int(v) : 2; }

}

void draw_text_tags(const campaign::TextTags& tags, const TextTagHost& host, int player, double tick, std::vector<std::uint8_t>& rgba,
                    std::uint32_t view_w, std::uint32_t view_h,
                    const std::map<std::int32_t, campaign::TextTagLook>* looks, std::vector<LabelBox>* boxes) {
    if (!host.to_screen || !view_h || rgba.size() < std::size_t(view_w) * view_h * 4) return;
    const float scale = float(view_h) / kCanvasHeight, canvas_w = float(view_w) / scale;
    UiPage page;
    bool any = false;
    static const bool trace = std::getenv("OMC_TEXT_TAG_TRACE") != nullptr;
    for (const auto& [id, t] : tags.tags()) {
        const float alpha = t.alpha(tick);
        if (!(t.visible & campaign::player_bit(player)) || alpha <= 0.0f || (t.text.empty() && !t.background_shown)) continue;
        double x = t.point.x.to_double(), y = t.point.y.to_double(), z = t.point.z.to_double();
        if (t.on_unit && (!host.unit || !host.unit(t.unit, t.attach, x, y, z))) continue;
        double dx = 0.0, dy = 0.0, dz = 0.0, sx = 0.0, sy = 0.0;
        t.drift(tick, dx, dy, dz);
        t.screen_drift(tick, sx, sy);
        float px = 0.0f, py = 0.0f;
        if (!host.to_screen(x + dx, y + dy, z + dz + t.height.to_double(), px, py)) continue;
        UiWords w;
        w.text = t.text;
        w.style = t.style;
        w.color = t.color;
        campaign::TextTagLook look;
        if (looks) {
            const auto found = looks->find(id);
            if (found != looks->end()) look = found->second;
        }
        w.across = kAcross[aligned(look.text_h)];
        w.down = kDown[aligned(look.text_v)];
        w.height = t.size;
        w.wrap = look.max_size.x > 0;
        w.shadow = look.shadow;
        static const bool width_old = std::getenv("OMC_TAG_WIDTH_OLD") != nullptr;
        const float widest = float(look.max_size.x) * (width_old ? 1.0f : float(t.size) * kWidthUnit);
        UiSize size = measure_words(host.page, w, scale, w.wrap ? widest : canvas_w);
        if (w.wrap && !width_old) size.w = widest;
        if (look.max_size.y > 0) size.h = std::min(size.h, float(look.max_size.y));
        const float cx = px / scale + float(sx), cy = py / scale + float(sy);
        const ui::Rect text{cx - size.w * kPart[aligned(look.align_h)], cy - size.h * kPart[aligned(look.align_v)], size.w, size.h};
        const float pad_x = t.border_set ? float(t.border.x) : kPadX, pad_y = t.border_set ? float(t.border.y) : kPadY;
        const ui::Rect back{text.x - pad_x + float(look.background_offset.x), text.y - pad_y + float(look.background_offset.y),
                            text.w + 2.0f * pad_x, text.h + 2.0f * pad_y};
        if (back.x > canvas_w || back.y > kCanvasHeight || back.x + back.w < 0.0f || back.y + back.h < 0.0f) continue;
        if (boxes) {
            const ui::Rect& seen = t.background_shown ? back : text;
            boxes->push_back({t.on_unit ? t.unit : sim::kNoTarget, seen.x / canvas_w, seen.y / kCanvasHeight, seen.w / canvas_w, seen.h / kCanvasHeight, id});
        }
        if (t.background_shown && !t.background.ref.empty()) page.image(back, t.background, alpha, t.background_color, false);
        else if (t.background_shown && t.background_color.set) page.fill(back, t.background_color.r, t.background_color.g, t.background_color.b, alpha);
        if (!look.edge_image.empty()) {
            campaign::DialogImage line;
            line.ref = look.edge_image;
            const ui::PaintImage in = host.page.image ? host.page.image(line.ref) : ui::PaintImage{};
            const float lw = float(in.w), lh = float(in.h);
            const float ex = look.edge == 1 ? text.x - lw : look.edge == 3 ? text.x + text.w : text.x + (text.w - lw) * 0.5f;
            const float ey = look.edge == 0 ? text.y - lh : look.edge == 2 ? text.y + text.h : text.y + (text.h - lh) * 0.5f;
            if (lw > 0.0f && lh > 0.0f) page.image({ex + float(look.edge_offset.x), ey + float(look.edge_offset.y), lw, lh}, line, alpha, {}, false);
        }
        if (trace) std::fprintf(stderr, "[texttag] '%s' at %.0f %.0f of 1200 size %.0f %.0f edge %d '%s' point '%s' drift %.0f %.0f\n", t.text.c_str(), double(px / scale), double(py / scale), double(size.w), double(size.h),
                                int(look.edge), look.edge_image.c_str(), t.attach.c_str(), sx, sy);
        page.words(text, std::move(w), alpha);
        any = true;
    }
    if (any) page.paint(host.page, scale, rgba, view_w, view_h);
}

}
