#pragma once

#include <cmath>
#include <string>
#include <vector>

#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_screens.hpp"

namespace omc::app::shell {

struct Px {
    float k;
    int operator()(float v) const { return int(std::lround(v * k)); }
    Rect r(float x0, float y0, float x1, float y1) const { return Rect{(*this)(x0), (*this)(y0), (*this)(x1), (*this)(y1)}; }
};

inline Px page_px(const Ui& ui) { return Px{float(ui.view_h()) / 864.0f}; }

inline ui::Rect to_ui(const Rect& r) { return ui::Rect{float(r.x0), float(r.y0), float(r.w()), float(r.h())}; }

inline std::string keyed(RetailGlue* rg, const char* key, const char* fallback) {
    if (!rg) return fallback;
    const std::string t = rg->text(key);
    return t.empty() || t[0] == '@' ? std::string(fallback) : t;
}

inline void page_label(Ui& ui, RetailGlue* rg, const Rect& r, const std::string& text, const char* style) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || !rg || text.empty()) return;
    const float k = float(ui.view_h()) / RetailGlue::kRefH;
    rg->draw_label(*out, ui.view_w(), ui.view_h(), r.x0, r.y0, r.x1, r.y1, text, style, k, ui::FrameLook{}, 1.0f);
}

inline void page_title(Ui& ui, RetailGlue* rg, const std::string& title, const std::string& sub) {
    const Px p = page_px(ui);
    page_label(ui, rg, p.r(82.0f, 112.0f, 900.0f, 146.0f), title, "BattlenetTitle");
    page_label(ui, rg, p.r(82.0f, 146.0f, 900.0f, 164.0f), sub, "BattlenetSubtitle");
}

}
