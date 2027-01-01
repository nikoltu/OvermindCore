#include "omc/app/panel_tip.hpp"
#include "omc/app/planet_window.hpp"
#include "omc/platform/touch_input.hpp"

namespace omc::app {

void PlanetWindow::gather_tips(RetailGlue& glue, const Panel& panel) {
    tips_.clear();
    if (campaign::native_switch("OMC_PLANET_TIPS_OLD")) return;
    const auto add = [&](const ui::Rect& at, const Planet& p, const char* key) {
        const auto text = p.text.find(key);
        if (at.w <= 0.0f || at.h <= 0.0f || text == p.text.end() || text->second.empty()) return;
        panel_tip_need(glue, text->second);
        tips_.push_back({at, text->second});
    };
    for (const Planet& p : panel.planets) {
        for (const Hot& h : hots_)
            if (h.spot == Spot::Planet && h.value == p.id) add(h.rect, p, "TooltipText");
        if (p.id != panel.selected) continue;
        add(place("SelectedPortrait"), p, "TooltipText");
        add(place("ContactPortrait"), p, "ContactTooltipText");
        add(place("TechnologyUnitModelFrame"), p, "TechnologyTooltipText");
        add(place("TechnologyImage"), p, "TechnologyTooltipText");
    }
}

void PlanetWindow::draw_tip(RetailGlue& glue, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) const {
    const bool pressed = !omc::platform::touch_mode_on() || down_;
    const Tip* t = pressed ? tip_at(x_, y_) : nullptr;
    if (t || (!pressed && !tapped_.empty())) panel_tip(glue, {out, w, h, scene_.scale()}, t ? t->text : tapped_, x_, y_);
}

const PlanetWindow::Tip* PlanetWindow::tip_at(float x, float y) const {
    for (const Tip& t : tips_)
        if (x >= t.rect.x && y >= t.rect.y && x < t.rect.x + t.rect.w && y < t.rect.y + t.rect.h) return &t;
    return nullptr;
}

}
