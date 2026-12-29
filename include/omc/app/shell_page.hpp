#pragma once

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

#include "omc/app/shell_retail.hpp"
#include "omc/app/shell_screens.hpp"

namespace omc::app::shell {

struct Px {
    float k;
    int ox = 0, oy = 0;
    int operator()(float v) const { return int(std::lround(v * k)); }
    Rect r(float x0, float y0, float x1, float y1) const { return Rect{ox + (*this)(x0), oy + (*this)(y0), ox + (*this)(x1), oy + (*this)(y1)}; }
};

struct PageBox {
    int x = 0, y = 0;
    std::uint32_t w = 0, h = 0;
};

inline PageBox page_box(std::uint32_t view_w, std::uint32_t view_h) {
    const PageBox whole{0, 0, view_w, view_h};
    if (std::getenv("OMC_SHELL_WINDOW_OFFSET_OLD")) return whole;
    const float ratio = float(view_w) * 9.0f / (float(view_h) * 16.0f);
    if (ratio > 1.01f) {
        const std::uint32_t w = std::uint32_t(std::lround(float(view_h) * 16.0f / 9.0f));
        return PageBox{int(view_w - w) / 2, 0, w, view_h};
    }
    if (ratio < 0.99f) {
        const std::uint32_t h = std::uint32_t(std::lround(float(view_w) * 9.0f / 16.0f));
        return PageBox{0, int(view_h - h) / 2, view_w, h};
    }
    return whole;
}

inline Rect centred_box(const layout::R& src, const Rect& dst) {
    static const bool old = std::getenv("OMC_LOBBY_CENTRE_OLD") != nullptr;
    if (old || src.w <= 0.0f || src.h <= 0.0f) return dst;
    const float k = std::min(float(dst.w()) / src.w, float(dst.h()) / src.h);
    const int side = int(std::lround((float(dst.w()) - src.w * k) * 0.5f));
    return Rect{dst.x0 + side, dst.y0, dst.x1 - side, dst.y1};
}

inline Px window_px(const Ui& ui) {
    const PageBox b = page_box(ui.view_w(), ui.view_h());
    return Px{float(b.h) / 864.0f, b.x, b.y};
}

inline Px page_px(const Ui& ui) {
    const PageBox b = page_box(ui.view_w(), ui.view_h());
    return Px{float(b.h) / 864.0f, 0, b.y};
}

inline ui::Rect to_ui(const Rect& r) { return ui::Rect{float(r.x0), float(r.y0), float(r.w()), float(r.h())}; }

inline std::string keyed(RetailGlue* rg, const char* key, const char* fallback) {
    if (!rg) return fallback;
    const std::string t = rg->text(key);
    return t.empty() || t[0] == '@' ? std::string(fallback) : t;
}

inline void page_label(Ui& ui, RetailGlue* rg, const Rect& r, const std::string& text, const char* style) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || !rg || text.empty()) return;
    const float k = float(page_box(ui.view_w(), ui.view_h()).h) / RetailGlue::kRefH;
    rg->draw_label(*out, ui.view_w(), ui.view_h(), r.x0, r.y0, r.x1, r.y1, text, style, k, ui::FrameLook{}, 1.0f);
}

inline void page_title(Ui& ui, RetailGlue* rg, const std::string& title, const std::string& sub) {
    const Px p = page_px(ui);
    page_label(ui, rg, p.r(82.0f, 112.0f, 900.0f, 146.0f), title, "BattlenetTitle");
    page_label(ui, rg, p.r(82.0f, 146.0f, 900.0f, 164.0f), sub, "BattlenetSubtitle");
}

}
