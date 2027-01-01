#include "omc/app/panel_tip.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

#include "omc/app/overlay_draw.hpp"
#include "omc/platform/touch_input.hpp"

namespace omc::app {

namespace {

constexpr const char* kStyle = "StandardTooltip";
constexpr float kWidest = 420.0f, kPad = 12.0f, kGap = 20.0f;

}

bool panel_tips_old() {
    static const bool old = std::getenv("OMC_PANEL_TIPS_OLD") != nullptr;
    return old;
}

std::string panel_tip_text(const campaign::StoryPanels& model, std::int32_t entry, bool pressed) {
    if (panel_tips_old() || (omc::platform::touch_mode_on() && !pressed)) return {};
    const campaign::StoryEntry* e = model.find(entry);
    return e && model.visible(entry, 0) ? e->text(campaign::StoryText::Tip) : std::string();
}

void panel_tip_need(RetailGlue& glue, const std::string& marked) { panel_need(glue, panel_runs(marked, kStyle)); }

void panel_tip_need(RetailGlue& glue, const campaign::StoryPanels& model, std::int32_t entry) {
    if (const campaign::StoryEntry* e = panel_tips_old() ? nullptr : model.find(entry)) panel_need(glue, panel_runs(e->text(campaign::StoryText::Tip), kStyle));
}

ui::Rect panel_tip_place(float x, float y, float w, float h, float view_w, float view_h, float gap) {
    ui::Rect r{x + gap, y + gap, w, h};
    if (r.x + w > view_w) r.x = x - gap - w;
    if (r.y + h > view_h) r.y = y - gap - h;
    r.x = std::max(0.0f, std::min(r.x, view_w - w));
    r.y = std::max(0.0f, std::min(r.y, view_h - h));
    return r;
}

void panel_tip(RetailGlue& glue, const PanelCanvas& canvas, const std::string& marked, float x, float y) {
    const std::vector<PanelRun> runs = panel_runs(marked, kStyle);
    if (runs.empty()) return;
    const float k = canvas.k, pad = kPad * k, widest = kWidest * k;
    const float tall = panel_flow(glue, nullptr, runs, {0.0f, 0.0f, widest, 0.0f}, k);
    float wide = 0.0f;
    for (const PanelRun& run : runs) wide += glue.text_width(run.text, run.style, k) * k;
    const float inner = std::min(widest, std::ceil(wide) + 1.0f);
    const ui::Rect r = panel_tip_place(x, y, inner + 2.0f * pad, tall + 2.0f * pad, float(canvas.w), float(canvas.h), kGap * k);
    const int x0 = int(r.x), y0 = int(r.y), x1 = int(std::ceil(r.x + r.w)), y1 = int(std::ceil(r.y + r.h));
    draw::fill_a(canvas.out, canvas.w, canvas.h, x0, y0, x1, y1, 4, 10, 14, 235);
    draw::box_a(canvas.out, canvas.w, canvas.h, x0, y0, x1, y1, 75, 124, 141, 255);
    panel_flow(glue, &canvas, runs, {r.x + pad, r.y + pad, widest, tall}, k);
}

}
