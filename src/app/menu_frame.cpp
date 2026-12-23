#include "omc/app/menu_frame.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/overlay_draw.hpp"
#include "omc/app/ui_theme.hpp"

namespace omc::app {

namespace {

constexpr float kTitleBand = 86.0f;

bool frame_shown_old() {
    static const bool old = std::getenv("OMC_MENU_FRAME_SHOWN_OLD") != nullptr;
    return old;
}

bool panel_part(const RetailGlue::Scene& s, int root, bool with_buttons, RetailGlue::Scene& out) {
    if (root < 0) return false;
    const int d = s.frames[std::size_t(root)].depth;
    int button = -1;
    out.root = s.root;
    out.canvas_w = s.canvas_w;
    out.canvas_h = s.canvas_h;
    out.view_w = s.view_w;
    out.view_h = s.view_h;
    for (std::size_t j = std::size_t(root); j < s.frames.size(); ++j) {
        const ui::SolvedFrame& f = s.frames[j];
        if (j > std::size_t(root) && f.depth <= d) break;
        if (button >= 0 && f.depth <= button) button = -1;
        if (!with_buttons && button < 0 && f.name.find("Button") != std::string::npos) button = f.depth;
        if (button >= 0) continue;
        out.frames.push_back(f);
        out.props.push_back(s.props[j]);
    }
    if (!out.props.empty() && !frame_shown_old()) out.props[0].hidden = false;
    return !out.frames.empty();
}

void place_part(RetailGlue::Scene& s, const ui::Rect& px) {
    const float k = s.scale();
    const ui::Rect from = s.frames[0].rect, to{px.x / k, px.y / k, px.w / k, px.h / k};
    const auto move = [](float v, float a0, float aw, float b0, float bw) { return v - a0 <= a0 + aw - v ? b0 + v - a0 : b0 + bw - (a0 + aw - v); };
    for (ui::SolvedFrame& f : s.frames) {
        const float x0 = move(f.rect.x, from.x, from.w, to.x, to.w), x1 = move(f.rect.x + f.rect.w, from.x, from.w, to.x, to.w);
        const float y0 = move(f.rect.y, from.y, from.h, to.y, to.h), y1 = move(f.rect.y + f.rect.h, from.y, from.h, to.y, to.h);
        f.rect = {x0, y0, x1 - x0, y1 - y0};
    }
}

const RetailGlue::Scene* menu_scene(RetailGlue* glue, const MenuFrameTarget& t) {
    return glue && glue->ready() ? glue->scene("GameMenuDialog/GameMenuDialogTemplate", t.w, t.h) : nullptr;
}

void flat_box(const MenuFrameTarget& t, const ui::Rect& px, theme::Rgb top, theme::Rgb bottom, theme::Rgb edge) {
    const int x0 = int(std::lround(px.x)), y0 = int(std::lround(px.y)), x1 = int(std::lround(px.x + px.w)), y1 = int(std::lround(px.y + px.h));
    draw::vgrad(t.rgba, t.w, t.h, x0, y0, x1, y1, top.r, top.g, top.b, bottom.r, bottom.g, bottom.b, 255, 255);
    draw::box_a(t.rgba, t.w, t.h, x0, y0, x1, y1, edge.r, edge.g, edge.b, 255);
}

void flat_text(const MenuFrameTarget& t, const ui::Rect& px, const std::string& s, int em, theme::Rgb c) {
    draw::text_em(t.rgba, t.w, t.h, int(px.x + (px.w - float(draw::text_w_em(s, em, 0.0f))) * 0.5f),
                  int(px.y + (px.h - float(draw::text_h_em(em))) * 0.5f), s, em, 0.0f, c.r, c.g, c.b);
}

}

void paint_menu_frame(RetailGlue* glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& title) {
    if (!t.w || !t.h || t.rgba.size() < std::size_t(t.w) * t.h * 4) return;
    const float k = float(t.h) / RetailGlue::kRefH;
    bool titled = title.empty();
    RetailGlue::Scene part;
    const RetailGlue::Scene* s = menu_scene(glue, t);
    if (s && panel_part(*s, glue->find(*s, "MainPanel"), false, part)) {
        place_part(part, px);
        for (std::size_t j = 0; j < part.frames.size(); ++j) {
            if (part.frames[j].type != "Label") continue;
            const bool use = !titled;
            part.frames[j].text = use ? title : std::string();
            part.props[j].has_text = use;
            titled = true;
        }
        if (glue->paint(part, t.rgba, t.w, t.h, nullptr, nullptr) == 0) flat_box(t, px, theme::kSurfaceRaised, theme::kSurface, theme::kBorderStrong);
    } else {
        flat_box(t, px, theme::kSurfaceRaised, theme::kSurface, theme::kBorderStrong);
    }
    if (!titled) flat_text(t, {px.x, px.y, px.w, kTitleBand * k}, title, std::max(10, int(std::lround(26.0f * k))), theme::kTextHi);
}

void paint_menu_button(RetailGlue* glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& label, const ui::FrameLook& look) {
    if (!t.w || !t.h || t.rgba.size() < std::size_t(t.w) * t.h * 4) return;
    RetailGlue::Scene part;
    if (const RetailGlue::Scene* s = menu_scene(glue, t)) {
        const int button = glue->find(*s, "Button", "QuitButton");
        if (panel_part(*s, button >= 0 ? button : glue->find(*s, "QuitButton"), true, part)) {
            place_part(part, px);
            for (std::size_t j = 0; j < part.frames.size(); ++j)
                if (part.frames[j].type == "Label") {
                    part.frames[j].text = label;
                    part.props[j].has_text = true;
                }
            if (glue->paint(part, t.rgba, t.w, t.h, [&look](const std::string&) { return look; }, nullptr) > 0) return;
        }
    }
    const bool hot = look.hover > 0.5f || look.pressed;
    flat_box(t, px, theme::kMenuBtnTop, theme::kMenuBtnBottom, hot ? theme::kAccent : theme::kBorderCtl);
    flat_text(t, px, label, std::max(8, int(std::lround(20.0f * float(t.h) / RetailGlue::kRefH))), hot ? theme::kTextHi : theme::kTextBody);
}

std::string result_emblem_ref(RetailGlue& glue, std::uint32_t w, std::uint32_t h) {
    const RetailGlue::Scene* s = glue.scene("GameResultDialog/GameResultDialogTemplate", w, h);
    if (!s) return {};
    for (const char* word : {"Emblem", "Logo", "Race"})
        for (std::size_t j = 0; j < s->frames.size(); ++j)
            if (s->frames[j].name.find(word) != std::string::npos && !s->props[j].layer[0].texture.empty()) return s->props[j].layer[0].texture;
    return glue.image("@@UI/InGameFrameRaceImage").ok() ? std::string("@@UI/InGameFrameRaceImage") : std::string();
}

bool paint_emblem(RetailGlue& glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& ref, const float tint[3], std::uint8_t alpha) {
    const ui::PaintImage img = glue.image(ref);
    if (!img.ok()) return false;
    std::vector<std::uint8_t> pic(img.rgba->begin(), img.rgba->begin() + std::ptrdiff_t(std::size_t(img.w) * img.h * 4));
    const bool painted = tint[0] != 1.0f || tint[1] != 1.0f || tint[2] != 1.0f;
    for (std::size_t i = 0; painted && i < pic.size(); i += 4) {
        const float light = 1.25f * float(std::max({pic[i], pic[i + 1], pic[i + 2]}));
        for (std::size_t c = 0; c < 3; ++c) pic[i + c] = std::uint8_t(std::min(light, 255.0f));
    }
    for (std::size_t i = 0; i < pic.size(); i += 4)
        for (std::size_t c = 0; c < 3; ++c) pic[i + c] = std::uint8_t(std::clamp(float(pic[i + c]) * tint[c], 0.0f, 255.0f));
    draw::blit_fit(t.rgba, t.w, t.h, int(px.x), int(px.y), int(px.x + px.w), int(px.y + px.h), pic.data(), img.w, img.h, draw::Fit::Contain, 0.0f,
                   alpha);
    return true;
}

}
