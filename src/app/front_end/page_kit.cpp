#include "omc/app/front_end.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/app/shell_emblem.hpp"
#include "omc/core/client_identity.hpp"
#include "omc/core/version.hpp"

#include "page_kit.hpp"

namespace omc::app::front_page {

int type_px(const Board& b, theme::Type t) { return std::max(1, b.s(t.px)); }

theme::Rgb role_rgb(const Board& b, theme::Type t, theme::Rgb c) {
    if (t.style && b.style_rgb) {
        auto it = b.style_rgb->find(t.style);
        if (it != b.style_rgb->end()) return it->second;
    }
    return c;
}

int text_at(const Board& b, int x, int y, const std::string& s, theme::Type t, theme::Rgb c,
            int cx1) {
    FaceScope fs(b, t.face);
    c = role_rgb(b, t, c);
    return draw::text_em(b.out, b.w, b.h, x, y, s, type_px(b, t), t.track, c.r, c.g, c.b, INT_MIN,
                         INT_MIN, cx1, INT_MAX);
}

int run_w(const Board& b, const std::string& s, theme::Type t) {
    FaceScope fs(b, t.face);
    return draw::text_w_em(s, type_px(b, t), t.track);
}

void text_box(const Board& b, int x0, int y0, int x1, int y1, const std::string& s, theme::Type t,
              theme::Rgb c) {
    FaceScope fs(b, t.face);
    c = role_rgb(b, t, c);
    const int px = type_px(b, t);
    const int tx = std::max(x0, x0 + (x1 - x0 - run_w(b, s, t)) / 2);
    const int ty = y0 + (y1 - y0 - draw::text_h_em(px)) / 2;
    draw::text_em(b.out, b.w, b.h, tx, ty, s, px, t.track, c.r, c.g, c.b, x0, INT_MIN, x1, INT_MAX);
}

void text_left(const Board& b, int x0, int y0, int y1, const std::string& s, theme::Type t,
               theme::Rgb c, int cx1) {
    FaceScope fs(b, t.face);
    c = role_rgb(b, t, c);
    const int px = type_px(b, t);
    draw::text_em(b.out, b.w, b.h, x0, y0 + (y1 - y0 - draw::text_h_em(px)) / 2, s, px, t.track,
                  c.r, c.g, c.b, INT_MIN, INT_MIN, cx1, INT_MAX);
}

void panel(const Board& b, int x0, int y0, int x1, int y1, theme::Rgb fill, std::uint8_t a,
           theme::Rgb border) {
    if (x1 <= x0 || y1 <= y0) return;
    draw::fill_a(b.out, b.w, b.h, x0, y0, x1, y1, fill.r, fill.g, fill.b, a);
    draw::box_a(b.out, b.w, b.h, x0, y0, x1, y1, border.r, border.g, border.b, 255);
}

void panel_grad(const Board& b, int x0, int y0, int x1, int y1, theme::Rgb top, theme::Rgb bottom,
                std::uint8_t a, theme::Rgb border) {
    if (x1 <= x0 || y1 <= y0) return;
    draw::vgrad(b.out, b.w, b.h, x0, y0, x1, y1, top.r, top.g, top.b, bottom.r, bottom.g, bottom.b,
                a);
    draw::box_a(b.out, b.w, b.h, x0, y0, x1, y1, border.r, border.g, border.b, 255);
}

void image_well(const Board& b, int x0, int y0, int x1, int y1) {
    panel(b, x0, y0, x1, y1, theme::kGroundInk, 255, theme::kBorderInset);
}

void image_well(const Board& b, int x0, int y0, int x1, int y1, const IconAtlas::Icon& img) {
    image_well(b, x0, y0, x1, y1);
    if (!img.ok() || x1 - x0 <= 2 || y1 - y0 <= 2) return;
    const int ix0 = x0 + 1, iy0 = y0 + 1, iw = x1 - x0 - 2, ih = y1 - y0 - 2;
    for (int y = 0; y < ih; ++y) {
        const int sy = int(std::int64_t(y) * img.h / ih);
        for (int x = 0; x < iw; ++x) {
            const int sx = int(std::int64_t(x) * img.w / iw);
            const std::uint8_t* p = &img.rgba[(std::size_t(sy) * img.w + std::size_t(sx)) * 4];
            if (p[3]) draw::fill_a(b.out, b.w, b.h, ix0 + x, iy0 + y, ix0 + x + 1, iy0 + y + 1, p[0], p[1], p[2], p[3]);
        }
    }
}

theme::Rgb mix_rgb(theme::Rgb a, theme::Rgb c, float t) {
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    auto ch = [t](std::uint8_t x, std::uint8_t y) { return std::uint8_t(int(x) + int((int(y) - int(x)) * t)); };
    return theme::Rgb{ch(a.r, c.r), ch(a.g, c.g), ch(a.b, c.b)};
}

void apply_look(const Board& b, int x0, int y0, int x1, int y1, const Look& k) {
    if (k.pressed) draw::fill_a(b.out, b.w, b.h, x0 + 1, y0 + 1, x1 - 1, y1 - 1, 0, 0, 0, 70);
    if (k.hover > 0.0f) {
        const std::uint8_t a = std::uint8_t(k.hover * 255.0f);
        draw::box_a(b.out, b.w, b.h, x0, y0, x1, y1, theme::kAccentHot.r, theme::kAccentHot.g,
                    theme::kAccentHot.b, a);
        draw::inset_hi(b.out, b.w, b.h, x0, y0, x1, y1, theme::kInsetHi.r, theme::kInsetHi.g,
                       theme::kInsetHi.b, std::uint8_t(k.hover * 90.0f));
    }
    if (k.focused) {
        const std::uint8_t a = std::uint8_t(150.0f + 105.0f * k.pulse);
        draw::box_a(b.out, b.w, b.h, x0 - 2, y0 - 2, x1 + 2, y1 + 2, theme::kAccent.r, theme::kAccent.g,
                    theme::kAccent.b, a);
    }
}

void button_menu(const Board& b, int x0, int y0, int x1, int y1, const std::string& label,
                 bool active, bool live, const Look& k) {
    if (x1 <= x0 || y1 <= y0) return;
    draw::vgrad(b.out, b.w, b.h, x0, y0, x1, y1, theme::kMenuBtnTop.r, theme::kMenuBtnTop.g,
                theme::kMenuBtnTop.b, theme::kMenuBtnBottom.r, theme::kMenuBtnBottom.g,
                theme::kMenuBtnBottom.b, 255);
    const theme::Rgb border = active ? theme::kAccent : theme::kBorderCtl;
    draw::box_a(b.out, b.w, b.h, x0, y0, x1, y1, border.r, border.g, border.b, 255);
    draw::inset_hi(b.out, b.w, b.h, x0, y0, x1, y1, theme::kInsetHi.r, theme::kInsetHi.g,
                   theme::kInsetHi.b, theme::kAlphaInsetBtn);
    if (live) apply_look(b, x0, y0, x1, y1, k);
    const theme::Rgb label_c = active || k.hover > 0.5f ? theme::kTextHi : theme::kTextBody;
    if (live) {
        text_box(b, x0, y0, x1, y1, label, theme::kTypeMenuBtn, label_c);
    } else {
        text_box(b, x0, y0, x1, y1, label, theme::kTypeMenuBtn, theme::kTextMuted2);
    }
}

void button_primary(const Board& b, int x0, int y0, int x1, int y1, const std::string& label,
                    theme::Type t, const Look& k, bool live) {
    if (x1 <= x0 || y1 <= y0) return;
    draw::vgrad(b.out, b.w, b.h, x0, y0, x1, y1, theme::kPrimaryTop.r, theme::kPrimaryTop.g,
                theme::kPrimaryTop.b, theme::kPrimaryBottom.r, theme::kPrimaryBottom.g,
                theme::kPrimaryBottom.b, 255);
    draw::box_a(b.out, b.w, b.h, x0, y0, x1, y1, theme::kBorderAccent.r, theme::kBorderAccent.g,
                theme::kBorderAccent.b, 255);
    draw::inset_hi(b.out, b.w, b.h, x0, y0, x1, y1, theme::kInsetPrimary.r, theme::kInsetPrimary.g,
                   theme::kInsetPrimary.b, theme::kAlphaInsetPrimary);
    if (live) apply_look(b, x0, y0, x1, y1, k);
    else draw::fill_a(b.out, b.w, b.h, x0, y0, x1, y1, theme::kGround.r, theme::kGround.g, theme::kGround.b,
                      std::uint8_t(255.0f * (1.0f - theme::kDisabledOpacity)));
    text_box(b, x0, y0, x1, y1, label, t, live ? theme::kTextOnPrimary : theme::kTextMuted2);
}

void button_secondary(const Board& b, int x0, int y0, int x1, int y1, const std::string& label,
                      theme::Type t, const Look& k) {
    if (x1 <= x0 || y1 <= y0) return;
    panel(b, x0, y0, x1, y1, theme::kSurfaceRaised, 255, theme::kAccentDeep);
    apply_look(b, x0, y0, x1, y1, k);
    text_box(b, x0, y0, x1, y1, label, t, k.hover > 0.5f ? theme::kTextHi : theme::kTextBody);
}

void pulldown(const Board& b, int x0, int y0, int x1, int y1, const std::string& label,
              theme::Rgb label_c, const Look& k, const std::string& caption) {
    if (x1 <= x0 || y1 <= y0) return;
    panel(b, x0, y0, x1, y1, theme::kSurfaceCtl, 255, theme::kBorder);
    apply_look(b, x0, y0, x1, y1, k);
    const int pad = b.s(theme::kPulldownPadX);
    const int caret_w = run_w(b, "v", theme::kTypeFine);
    text_left(b, x0 + pad, y0, y1, label, theme::kTypeSmall, k.hover > 0.5f ? theme::kTextHi : label_c,
              x1 - pad - caret_w);
    text_left(b, x1 - pad - caret_w, y0, y1, "v", theme::kTypeFine, theme::kAccentDeep, x1);
    if (!caption.empty()) {
        const int ch = draw::text_h_em(type_px(b, theme::kTypeCaption));
        text_at(b, x0, y0 - ch - b.s(3), caption, theme::kTypeCaption, theme::kTextFaint, x1);
    }
}

void slider(const Board& b, int x0, int y0, int x1, int y1, const std::string& label, float frac,
            const std::string& value_text, const Look& k) {
    if (x1 <= x0 || y1 <= y0) return;
    if (k.focused || k.hover > 0.0f)
        draw::fill_a(b.out, b.w, b.h, x0, y0, x1, y1, theme::kSurfaceSel.r, theme::kSurfaceSel.g,
                     theme::kSurfaceSel.b, std::uint8_t(60 + int(60.0f * k.hover)));
    if (k.focused) apply_look(b, x0, y0, x1, y1, Look{0.0f, false, true, k.pulse});
    text_left(b, x0 + b.s(theme::kPulldownPadX), y0, y1, label, theme::kTypeBody, theme::kTextBody,
              x0 + (x1 - x0) / 2);
    const int vw = run_w(b, "100 %", theme::kTypeSmall) + b.s(theme::kPulldownPadX);
    const int tx0 = x0 + (x1 - x0) / 2, tx1 = x1 - vw - b.s(theme::kPulldownPadX);
    const int th = std::max(2, b.s(6)), knob = std::max(4, b.s(14));
    const int ty = (y0 + y1) / 2 - th / 2;
    draw::fill_a(b.out, b.w, b.h, tx0, ty, tx1, ty + th, theme::kSurfaceHi.r, theme::kSurfaceHi.g,
                 theme::kSurfaceHi.b, 255);
    frac = frac < 0.0f ? 0.0f : (frac > 1.0f ? 1.0f : frac);
    const int kx = tx0 + int(float(tx1 - tx0 - knob) * frac) + knob / 2;
    draw::fill_a(b.out, b.w, b.h, tx0, ty, kx, ty + th, theme::kAccent.r, theme::kAccent.g, theme::kAccent.b, 255);
    const theme::Rgb kc = mix_rgb(theme::kBorderCtl, theme::kAccentHot, k.hover);
    draw::fill_a(b.out, b.w, b.h, kx - knob / 2, (y0 + y1) / 2 - knob / 2, kx + knob / 2,
                 (y0 + y1) / 2 + knob / 2, kc.r, kc.g, kc.b, 255);
    draw::box_a(b.out, b.w, b.h, kx - knob / 2, (y0 + y1) / 2 - knob / 2, kx + knob / 2,
                (y0 + y1) / 2 + knob / 2, theme::kTextHi.r, theme::kTextHi.g, theme::kTextHi.b, 160);
    text_left(b, tx1 + b.s(theme::kPulldownPadX), y0, y1, value_text, theme::kTypeSmall, theme::kTextCell, x1);
}

void card(const Board& b, int x0, int y0, int x1, int y1, const std::string& title,
          const std::string& sub, const std::string& go, const Look& k) {
    if (x1 <= x0 || y1 <= y0) return;
    const theme::Rgb fill = mix_rgb(theme::kSurface, theme::kSurfaceSel, k.hover);
    panel(b, x0, y0, x1, y1, fill, theme::kAlphaPanel, mix_rgb(theme::kBorder, theme::kAccentHot, k.hover));
    if (k.pressed) draw::fill_a(b.out, b.w, b.h, x0 + 1, y0 + 1, x1 - 1, y1 - 1, 0, 0, 0, 70);
    if (k.focused) apply_look(b, x0, y0, x1, y1, Look{0.0f, false, true, k.pulse});
    const int px = b.s(theme::kTilePadX), py = b.s(theme::kTilePadY);
    int ty = y0 + py;
    text_at(b, x0 + px, ty, title, theme::kTypeTileTitle, theme::kTextHi, x1 - px);
    ty += draw::text_h_em(type_px(b, theme::kTypeTileTitle)) + b.s(6);
    const int rule_w = int(float(x1 - x0 - 2 * px) * (0.35f + 0.65f * k.hover));
    draw::fill_a(b.out, b.w, b.h, x0 + px, ty, x0 + px + rule_w, ty + b.s(theme::kTabRuleH), theme::kAccentPure.r,
                 theme::kAccentPure.g, theme::kAccentPure.b, 255);
    ty += b.s(theme::kTabRuleH) + b.s(10);
    text_at(b, x0 + px, ty, sub, theme::kTypeMicro, theme::kTextMuted, x1 - px);
    const int gh = draw::text_h_em(type_px(b, theme::kTypeGo));
    text_at(b, x0 + px, y1 - py - gh, go, theme::kTypeGo, theme::kAccentDeep, x1 - px);
}

void band_flow_strip(const Board& b, const std::string& title) {
    const int hgt = b.s(theme::kFlowStripH);
    draw::fill_a(b.out, b.w, b.h, 0, 0, int(b.w), hgt, theme::kBandGround.r, theme::kBandGround.g,
                 theme::kBandGround.b, theme::kAlphaStrip);
    draw::fill_a(b.out, b.w, b.h, 0, hgt - 1, int(b.w), hgt, theme::kBorderFaint.r,
                 theme::kBorderFaint.g, theme::kBorderFaint.b, 255);
    text_box(b, 0, 0, int(b.w), hgt, title, theme::kTypeScreenTitle, theme::kTextHi);
}

void band_nav(const Board& b) {
    const int hgt = b.s(theme::kNavBarH);
    draw::vgrad(b.out, b.w, b.h, 0, 0, int(b.w), hgt, theme::kNavTop.r, theme::kNavTop.g,
                theme::kNavTop.b, theme::kNavBottom.r, theme::kNavBottom.g, theme::kNavBottom.b,
                theme::kAlphaNavTop, theme::kAlphaNavBottom);
    draw::fill_a(b.out, b.w, b.h, 0, hgt - 1, int(b.w), hgt, theme::kBorder.r, theme::kBorder.g,
                 theme::kBorder.b, 255);
    draw::fill_a(b.out, b.w, b.h, 0, 0, int(b.w), 1, theme::kAccent.r, theme::kAccent.g,
                 theme::kAccent.b, 128);
}

void band_footer(const Board& b) {
    const int y0 = b.by(theme::kFooterH);
    draw::fill_a(b.out, b.w, b.h, 0, y0, int(b.w), int(b.h), theme::kBandGround.r,
                 theme::kBandGround.g, theme::kBandGround.b, theme::kAlphaBand);
    draw::fill_a(b.out, b.w, b.h, 0, y0, int(b.w), y0 + 1, theme::kBorderFaint.r,
                 theme::kBorderFaint.g, theme::kBorderFaint.b, 255);
    const int pad = b.s(theme::kPagePad);
    const int mark = b.s(theme::kFooterMark);
    const int my = y0 + (b.s(theme::kFooterH) - mark) / 2;
    image_well(b, pad, my, pad + mark, my + mark, shell_emblem(true));
    const std::string v = std::string(omc::identity::kSlug) + " " + omc::kVersion;
    text_left(b, pad + mark + b.s(8), y0, int(b.h), v, theme::kTypeSmall, theme::kAccentDeep,
              int(b.w) - pad);
}

void mark_version(const Board& b) {
    const int mark = b.s(theme::kFooterMark);
    const std::string v = std::string(omc::identity::kSlug) + " " + omc::kVersion;
    const int tw = run_w(b, v, theme::kTypeMicro);
    const int x1 = b.rx(theme::kScreenPad);
    const int y1 = b.by(16);
    image_well(b, x1 - tw - b.s(8) - mark, y1 - mark, x1 - tw - b.s(8), y1, shell_emblem(true));
    text_left(b, x1 - tw, y1 - mark, y1, v, theme::kTypeMicro, theme::kAccentDeep, x1);
}

void background(const Board& b, theme::Rgb inner, theme::Rgb ground) {
    draw::fill(b.out, b.w, b.h, 0, 0, int(b.w), int(b.h), ground.r, ground.g, ground.b, 255);
    draw::vgrad(b.out, b.w, b.h, 0, 0, int(b.w), int(b.h), inner.r, inner.g, inner.b, ground.r,
                ground.g, ground.b, 255);
}

void wordmark(const Board& b, int x, int y, theme::Type top, theme::Type bottom) {
    const int tpx = type_px(b, top);
    text_at(b, x, y, "OVERMIND", top, theme::kTextHi);
    text_at(b, x, y + draw::text_h_em(tpx) + b.s(2), "CORE", bottom, theme::kAccentPure);
}

void compose_controls(const Board& b, const std::vector<Ctl>& ctls) {
    for (const Ctl& c : ctls) button_menu(b, c.x0, c.y0, c.x1, c.y1, c.label, false, c.live, c.look);
}

theme::Rgb toast_edge(bool error) {
    static const bool red_old = std::getenv("OMC_TOAST_EDGE_OLD") != nullptr;
    return error ? theme::kErr : red_old ? theme::kBorderStrong : theme::v2::kLine3;
}

void draw_toasts(const Board& b, const std::vector<ShellFx::Toast>& toasts) {
    if (toasts.empty()) return;
    const int th = draw::text_h_em(type_px(b, theme::kTypeBody)) + b.s(theme::kPagePad);
    int y1 = b.by(theme::kFooterH) - b.s(theme::kPagePad);
    for (std::size_t i = toasts.size(); i-- > 0;) {
        const ShellFx::Toast& t = toasts[i];
        const float fade = t.ttl_ms < 400.0f ? t.ttl_ms / 400.0f : 1.0f;
        const int tw = run_w(b, t.text, theme::kTypeBody) + b.s(theme::kPagePad) * 2;
        const int x0 = (int(b.w) - tw) / 2, y0 = y1 - th;
        draw::fill_a(b.out, b.w, b.h, x0, y0, x0 + tw, y1, theme::kSurfaceRaised.r, theme::kSurfaceRaised.g,
                     theme::kSurfaceRaised.b, std::uint8_t(float(theme::kAlphaBand) * fade));
        const theme::Rgb edge = t.warning ? theme::kWarn : toast_edge(t.error);
        draw::box_a(b.out, b.w, b.h, x0, y0, x0 + tw, y1, edge.r, edge.g, edge.b, std::uint8_t(255.0f * fade));
        draw::fill_a(b.out, b.w, b.h, x0, y0, x0 + b.s(theme::kVersionRimW), y1, edge.r, edge.g, edge.b,
                     std::uint8_t(255.0f * fade));
        text_box(b, x0, y0, x0 + tw, y1, t.text, theme::kTypeBody, t.error ? theme::kErr : t.warning ? theme::kWarn : theme::kTextBody);
        y1 = y0 - b.s(theme::kMapRowGap);
    }
}

void draw_tooltip(const Board& b, int mx, int my, const std::string& text) {
    if (text.empty()) return;
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t nl = text.find('\n', start);
        if (nl == std::string::npos) nl = text.size();
        lines.push_back(text.substr(start, nl - start));
        start = nl + 1;
    }
    const int lh = draw::text_h_em(type_px(b, theme::kTypeSmall)) + b.s(4);
    int tw = 0;
    for (const std::string& l : lines) tw = std::max(tw, run_w(b, l, theme::kTypeSmall));
    const int pad = b.s(theme::kPulldownPadX);
    const int w = tw + pad * 2, h = int(lines.size()) * lh + pad * 2 - b.s(4);
    int x0 = mx + b.s(16), y0 = my + b.s(20);
    if (x0 + w > int(b.w) - b.s(4)) x0 = int(b.w) - b.s(4) - w;
    if (y0 + h > int(b.h) - b.s(4)) y0 = my - b.s(12) - h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    panel(b, x0, y0, x0 + w, y0 + h, theme::kSurface, 245, theme::kBorderStrong);
    int y = y0 + pad;
    for (const std::string& l : lines) {
        text_at(b, x0 + pad, y, l, theme::kTypeSmall, theme::kTextBody, x0 + w - pad);
        y += lh;
    }
}

void dialog_frame(const Board& b, int x0, int y0, int x1, int y1, const std::string& title,
                  const std::string& body) {
    draw::fill_a(b.out, b.w, b.h, 0, 0, int(b.w), int(b.h), 0, 0, 0, theme::kAlphaScrim);
    panel_grad(b, x0, y0, x1, y1, theme::kSurfaceRaised, theme::kSurface, 255, theme::kBorderStrong);
    draw::fill_a(b.out, b.w, b.h, x0, y0, x1, y0 + 1, theme::kAccent.r, theme::kAccent.g, theme::kAccent.b, 128);
    const int th = draw::text_h_em(type_px(b, theme::kTypeDialogTitle));
    text_box(b, x0, y0 + b.s(theme::kDialogPadTop), x1, y0 + b.s(theme::kDialogPadTop) + th, title,
             theme::kTypeDialogTitle, theme::kTextHi);
    if (!body.empty())
        text_box(b, x0, y0 + b.s(theme::kDialogPadTop) + th + b.s(theme::kDialogTitleGap), x1,
                 y0 + b.s(theme::kDialogPadTop) + th + b.s(theme::kDialogTitleGap) + draw::text_h_em(type_px(b, theme::kTypeBody)),
                 body, theme::kTypeBody, theme::kTextMuted);
}

void list_row(const Board& b, int x0, int y0, int x1, int y1, const std::string& label, bool selected,
              const Look& k, const std::string& right) {
    const theme::Rgb fill = selected ? theme::kSurfaceSel : mix_rgb(theme::kSurfaceRow, theme::kSurfaceSel, k.hover * 0.6f);
    const theme::Rgb edge = selected ? theme::kAccent : mix_rgb(theme::kBorderFaint, theme::kAccentHot, k.hover);
    panel(b, x0, y0, x1, y1, fill, theme::kAlphaPanelDim, edge);
    if (k.pressed) draw::fill_a(b.out, b.w, b.h, x0 + 1, y0 + 1, x1 - 1, y1 - 1, 0, 0, 0, 70);
    if (k.focused) apply_look(b, x0, y0, x1, y1, Look{0.0f, false, true, k.pulse});
    const int pad = b.s(theme::kMapRowPadX);
    int rw = 0;
    if (!right.empty()) {
        rw = run_w(b, right, theme::kTypeMicro) + pad;
        text_left(b, x1 - rw, y0, y1, right, theme::kTypeMicro, theme::kTextFaint, x1 - pad);
    }
    text_left(b, x0 + pad, y0, y1, label, theme::kTypeSmall, selected || k.hover > 0.5f ? theme::kTextHi : theme::kTextCell,
              x1 - pad - rw);
}

}
