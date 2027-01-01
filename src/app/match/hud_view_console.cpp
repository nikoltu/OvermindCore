#include "match_internal.hpp"

namespace omc::app {

namespace {

constexpr float kCountTint[3][3] = {{60.0f, 255.0f, 150.0f}, {40.0f, 100.0f, 255.0f}, {150.0f, 100.0f, 50.0f}};

const char* race_skin(int race) {
    return race == 1 ? "defaultprotoss" : race == 2 ? "defaultzerg" : "defaultterran";
}

int race_row(int race) {
    return race == 1 ? 1 : race == 2 ? 2 : 0;
}

std::string skin_tex(int race, const std::string& part) {
    return std::string("Assets/Textures/ui_console_") + part + "_" + race_skin(race) + ".dds";
}

const char* const kCounter = "Assets/Textures/ui_console_menubutton_counter.dds";

void draw_wide_counter(const HudPen& pen, const IconAtlas::Icon& counter, const HudRect& at, int cd, bool on, int ri) {
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    std::vector<std::uint8_t>& out = pen.out;
    const int cx0 = at.x0, cy0 = at.y0, cx1 = at.x1, cy1 = at.y1, cs = 8;
    for (int y = cy0; y < cy1; ++y)
        for (int x = cx0; x < cx1; ++x) {
            if (x < 0 || y < 0 || x >= int(view_w) || y >= int(view_h)) continue;
            const int lx = x - cx0, ly = y - cy0, w = cx1 - cx0, h = cy1 - cy0;
            const int sx = lx < cd ? lx * cs / cd : lx >= w - cd ? int(counter.w) - 1 - (w - 1 - lx) * cs / cd : int(counter.w) / 2;
            const int sy = ly < cd ? ly * cs / cd : ly >= h - cd ? int(counter.h) - 1 - (h - 1 - ly) * cs / cd : int(counter.h) / 2;
            const std::size_t si = (std::size_t(sy) * counter.w + std::size_t(sx)) * 4;
            const float a = counter.rgba[si + 3] / 255.0f;
            if (a <= 0.0f) continue;
            const std::size_t di = (std::size_t(y) * view_w + std::size_t(x)) * 4;
            for (int c = 0; c < 3; ++c) {
                const float src = on ? float(counter.rgba[si + c]) * kCountTint[ri][c] / 255.0f : float(counter.rgba[si + c]) * 0.24f + 5.0f;
                out[di + c] = std::uint8_t(src * a + out[di + c] * (1.0f - a));
            }
            const float da = out[di + 3] / 255.0f;
            out[di + 3] = std::uint8_t((a + da * (1.0f - a)) * 255.0f + 0.5f);
        }
}

void draw_clock_plate(const HudPen& pen, const IconAtlas::Icon& plate, int x0, int y0, int w, int h, int cap, double sc) {
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    std::vector<std::uint8_t>& out = pen.out;
    const int half_src = int(plate.w) / 2, half_h = int(plate.h) / 2;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const int dx = x0 + x, dy = y0 + y;
            if (dx < 0 || dy < 0 || dx >= int(view_w) || dy >= int(view_h)) continue;
            int sx = 0, sy = y * half_h / h;
            if (x < cap) sx = int(double(x) / sc);
            else if (x >= w - cap) sx = int(plate.w) - 1 - int(double(w - 1 - x) / sc);
            else { sx = half_src; sy += half_h; }
            sx = std::max(0, std::min(int(plate.w) - 1, sx));
            const std::size_t si = (std::size_t(sy) * plate.w + std::size_t(sx)) * 4;
            const float a = plate.rgba[si + 3] / 255.0f;
            if (a <= 0.0f) continue;
            const std::size_t di = (std::size_t(dy) * view_w + std::size_t(dx)) * 4;
            for (int c = 0; c < 3; ++c) out[di + c] = std::uint8_t(plate.rgba[si + c] * a + out[di + c] * (1.0f - a));
            const float da = out[di + 3] / 255.0f;
            out[di + 3] = std::uint8_t((a + da * (1.0f - a)) * 255.0f + 0.5f);
        }
}

void label_rgb(const LabelLook& look, int race, int& r, int& g, int& b) {
    r = look.set ? look.r : race == 1 ? 110 : race == 2 ? 245 : 155;
    g = look.set ? look.g : race == 1 ? 170 : race == 2 ? 140 : 255;
    b = look.set ? look.b : race == 1 ? 255 : race == 2 ? 70 : 190;
}

}

const render::OverlayFont* HudView::style_font(const MatchContext& ctx, const char* style, const char* fallback, int race) {
    const LabelLook l = look(ctx, style, race);
    return style_face(ctx, l.set && !l.font.empty() ? l.font : std::string(fallback));
}

void HudView::draw_minimap_buttons(const MatchContext& ctx, HudPass& pass) {
    const HudPen& pen = pass.pen;
    const std::string p = skin_tex(pass.race, "minimapbutton_normal");
    const char* kIcons[3] = {"Assets/Textures/btn-minimap-ping.dds", "Assets/Textures/btn-minimap-toggleterrain.dds",
                             "Assets/Textures/btn-minimap-toggleallies.dds"};
    const HudButtonId kIds[3] = {HudButtonId::MinimapPing, HudButtonId::MinimapTerrain, HudButtonId::MinimapColor};
    const double kTop[3] = {1200.0 - 229.0 - 42.0, 1200.0 - 178.0 - 42.0, 1200.0 - 127.0 - 42.0};
    const double bx = 395.0 - 9.0 - 42.0 + edge_left();
    for (int i = 0; i < 3; ++i) {
        const HudButton* hb = pass.buttons.find(kIds[i]);
        if (!hb) continue;
        const IconAtlas::Icon& st = icons.get(*ctx.store, skin_tex(pass.race, (std::string("minimapbutton_") + hud_look_suffix(pass.buttons.look(*hb))).c_str()).c_str());
        pen.icon(st.ok() ? st : icons.get(*ctx.store, p.c_str()), hb->rect.x0, hb->rect.y0, hb->rect.x1, hb->rect.y1);
        int mt[3] = {40, 125, 75};
        static const bool kMinimapTintOld = std::getenv("OMC_MINIMAP_BUTTON_TINT_OLD") != nullptr;
        if (!kMinimapTintOld) hud_console_color(*ctx.store, pass.race, "StandardButtonBorder", mt);
        pen.tinted(icons.get(*ctx.store, kIcons[i]), pass.px(bx - 3.0), pass.px(kTop[i] - 3.0), pass.px(bx + 45.0), pass.px(kTop[i] + 45.0),
                         float(mt[0]) / 255.0f, float(mt[1]) / 255.0f, float(mt[2]) / 255.0f);
    }
}

void HudView::draw_helper_count(const MatchContext& ctx, HudPass& pass, double left, double top, int count) {
    const IconAtlas::Icon& counter = icons.get(*ctx.store, kCounter);
    if (!counter.ok()) return;
    const HudPen& pen = pass.pen;
    const double sc = pass.scale();
    const int hr = pass.race, ri = race_row(hr);
    const bool on = count > 0;
    const int cx0 = pass.px(left + 48.0), cy0 = pass.px(top), cx1 = pass.px(left + 92.0), cy1 = pass.px(top + 28.0);
    static const bool wide_corner = std::getenv("OMC_HELPER_COUNT_WIDE_CORNER") != nullptr;
    if (!wide_corner) {
        const float dk = 0.5f;
        pen.nine(counter, (left + 48.0) * sc, top * sc, (left + 92.0) * sc, (top + 28.0) * sc, double(counter.w) * 0.5 * double(pen.view_h) / 2160.0, on ? kCountTint[ri][0] / 255.0f : dk, on ? kCountTint[ri][1] / 255.0f : dk,
                      on ? kCountTint[ri][2] / 255.0f : dk, on ? 0.0f : 5.0f);
    } else {
        draw_wide_counter(pen, counter, {cx0, cy0, cx1, cy1}, std::max(1, pass.px(8.0)), on, ri);
    }
    const std::string n = std::to_string(count);
    const LabelLook charge_look = look(ctx, "IdleButtonCharge", hr);
    const int fpx = std::max(6, pass.px(charge_look.set && charge_look.height > 0 ? double(charge_look.height) : 16.0));
    const int saved_px = draw::forced_font_px();
    draw::set_forced_font_px(fpx);
    const FaceScope count_face(OMC_ENV_ONCE("OMC_HELPER_COUNT_DEFAULT_FACE") ? nullptr : style_font(ctx, "IdleButtonCharge", "UI/Fonts/Eurostile-Reg.otf", hr));
    const ShadowScope count_shadow(look(ctx, "IdleButtonCharge", hr), sc);
    const int nw = draw::text_w(n, 1);
    static const bool kCountColorOld = std::getenv("OMC_HELPER_COUNT_COLOR_OLD") != nullptr;
    int cr = on ? 235 : 112, cg = cr, cb = cr;
    if (!kCountColorOld) {
        if (on) {
            cr = charge_look.r;
            cg = charge_look.g;
            cb = charge_look.b;
        } else {
            cr = cg = cb = 118;
        }
    }
    const int dxy = wide_corner ? 1 : -1;
    pen.text((cx0 + cx1) / 2 + dxy - nw / 2, (cy0 + cy1) / 2 + dxy - fpx / 2, n.c_str(), 1, cr, cg, cb);
    draw::set_forced_font_px(saved_px);
}

void HudView::draw_helper_buttons(const MatchContext& ctx, HudPass& pass) {
    const HudPen& pen = pass.pen;
    const int hr = pass.race;
    const char* race3 = hr == 1 ? "prot" : hr == 2 ? "zerg" : "terr";
    const std::string bg = skin_tex(hr, "helperbutton_background");
    const std::string icon_w = std::string("Assets/Textures/ui_console_helperbutton_icon_worker_") + race3 + ".dds";
    const std::string icon_a = std::string("Assets/Textures/ui_console_helperbutton_icon_army_") + race3 + ".dds";
    const std::string wsfx = ui::layout_race_suffix(hr);
    std::string icon_g = ctx.cat ? ctx.cat->resolve_asset("@@@UI/WarpButtonIcon", wsfx, wsfx) : std::string();
    if ((icon_g.empty() || icon_g[0] == '@') && ctx.cat) icon_g = ctx.cat->resolve_asset("@@UI/WarpButtonIcon", wsfx);
    if (icon_g.empty() || icon_g[0] == '@') icon_g = "Assets/Textures/ui_console_helperbutton_icon_warpgate_prot.dds";
    for (char& ch : icon_g)
        if (ch == '\\') ch = '/';
    const double kLeft[3] = {edge_left(), 87.0 + edge_left(), 174.0 + edge_left()};
    const std::string* kIcon[3] = {&icon_w, &icon_a, &icon_g};
    const char* kKey[3] = {"F1", "F2", ""};
    const double bottom = 1200.0 - 327.0 + 25.0;
    const float kIconTint[3][3] = {{0.0f, 200.0f, 120.0f}, {100.0f, 180.0f, 255.0f}, {255.0f, 120.0f, 20.0f}};
    const int ri = race_row(hr);
    const int kCount[3] = {pass.content.idle_workers, pass.content.army_units, pass.content.warp_gates_ready};
    static const bool kWarpButtonArtOld = std::getenv("OMC_WARP_BUTTON_ART_OLD") != nullptr;
    const int helpers = kWarpButtonArtOld || pass.content.warp_gates_ready <= 0 ? 2 : 3;
    const bool off[3] = {pass.presentation.hides(UiFrame::IdleWorkers), pass.presentation.hides(UiFrame::ArmySelect), pass.presentation.hides(UiFrame::WarpIn)};
    for (int i = 0; i < helpers; ++i) {
        if (off[i]) continue;
        const bool on = kCount[i] > 0;
        const double top = bottom - 72.0;
        pen.icon(icons.get(*ctx.store, bg.c_str()), pass.px(kLeft[i]), pass.px(bottom - 62.0), pass.px(kLeft[i] + 92.0), pass.px(bottom));
        const float ig = 98.0f / 255.0f;
        pen.tinted(icons.get(*ctx.store, kIcon[i]->c_str()), pass.px(kLeft[i] + 9.0), pass.px(bottom - 53.0), pass.px(kLeft[i] + 81.0),
                         pass.px(bottom - 11.0), on ? kIconTint[ri][0] / 255.0f : ig, on ? kIconTint[ri][1] / 255.0f : ig,
                         on ? kIconTint[ri][2] / 255.0f : ig);
        if (i == 0 && on && !OMC_ENV_ONCE("OMC_NO_HELPER_GLOW")) {
            const float gl = hud_helper_glow(pass.ui.selection.glow_t);
            pen.glow(icons.get(*ctx.store, bg.c_str()), pass.px(kLeft[i]), pass.px(bottom - 62.0), pass.px(kLeft[i] + 92.0), pass.px(bottom), gl, 1.0f, 1.0f, 1.0f);
            pen.glow(icons.get(*ctx.store, kIcon[i]->c_str()), pass.px(kLeft[i] + 9.0), pass.px(bottom - 53.0), pass.px(kLeft[i] + 81.0), pass.px(bottom - 11.0),
                          gl * 200.0f / 255.0f, kIconTint[ri][0] / 255.0f, kIconTint[ri][1] / 255.0f, kIconTint[ri][2] / 255.0f);
        }
        if (kKey[i][0]) pen.text(pass.px(kLeft[i] + 50.0), pass.px(bottom - 31.0), kKey[i], 1, 235, 240, 236);
        draw_helper_count(ctx, pass, kLeft[i], top, kCount[i]);
    }
}

void HudView::draw_clock(const MatchContext& ctx, HudPass& pass) {
    const HudPen& pen = pass.pen;
    const int hr = pass.race;
    const double sc = pass.scale();
    const std::string clock = hud_clock_text(pass.content.game_seconds);
    const IconAtlas::Icon& plate = icons.get(*ctx.store, skin_tex(hr, "timer_background").c_str());
    const LabelLook clock_look = look(ctx, "MissionTimePanel", hr);
    if (clock.empty()) return;
    const int fpx = std::max(6, pass.px(clock_look.set && clock_look.height > 0 ? double(clock_look.height) : 20.0));
    const int saved_px = draw::forced_font_px();
    draw::set_forced_font_px(fpx);
    const FaceScope clock_face(OMC_ENV_ONCE("OMC_CLOCK_DEFAULT_FACE") ? nullptr : style_font(ctx, "MissionTimePanel", "UI/Fonts/EurostileExt-Reg.otf", hr));
    const ShadowScope clock_shadow(clock_look, sc);
    const int tw_digits = draw::text_w(clock, 1);
    const int tw = tw_digits + (OMC_ENV_ONCE("OMC_CLOCK_LABEL_TIGHT") ? 0 : int(8.0 * sc + 0.5));
    if (OMC_ENV_ONCE("OMC_ENV_TRACE") && !clock_traced_) {
        clock_traced_ = true;
        std::fprintf(stderr, "[clock] '%s' digits %d px, space %d px, em %d px\n", clock.c_str(), tw_digits, draw::text_w(" ", 1), fpx);
    }
    const int x0 = pass.px(290.0 + edge_left()), y0 = pass.px(1200.0 - 302.0 - 44.0), y1 = pass.px(1200.0 - 302.0);
    const int tx = pass.px(305.0 + edge_left());
    const int x1 = tx + tw + pass.px(10.0);
    if (plate.ok() && plate.w >= 2 && plate.h >= 2)
        draw_clock_plate(pen, plate, x0, y0, x1 - x0, y1 - y0, std::min(pass.px(double(int(plate.w) / 2)), (x1 - x0) / 2), sc);
    int lr, lg, lb;
    label_rgb(clock_look, hr, lr, lg, lb);
    const int ink_dx = OMC_ENV_ONCE("OMC_CLOCK_LABEL_TIGHT") ? 0 : int(2.0 * sc + 0.5);
    pen.text(tx + ink_dx, (pass.px(1200.0 - 302.0 - 37.0) + pass.px(1200.0 - 302.0 - 4.0)) / 2 - fpx / 2 - pass.px(3.0), clock.c_str(), 1, lr, lg, lb);
    draw::set_forced_font_px(saved_px);
}

void HudView::draw_alliance_button(const MatchContext& ctx, HudPass& pass) {
    if (OMC_ENV_ONCE("OMC_NO_ALLIANCE_BUTTON")) return;
    const int ar = pass.race;
    const char* suf = ar == 1 ? "_protoss" : ar == 2 ? "_zerg" : "";
    const HudButton* hb = pass.buttons.find(HudButtonId::Alliance);
    const HudButton* hov = pass.buttons.hovered();
    const bool over = hb && hov && hov->id == HudButtonId::Alliance;
    const std::string ap = std::string("Assets/Textures/ui_alliance_button_") + (over ? "normaloverpressedover" : "normalpressed") + suf + ".dds";
    const IconAtlas::Icon& both = icons.get(*ctx.store, ap.c_str());
    if (!hb || !both.ok() || both.h < 2) return;
    IconAtlas::Icon& half = alliance_halves_[ap + (hb->toggled ? "+" : "-")];
    if (half.rgba.empty()) {
        half.w = both.w;
        half.h = both.h / 2;
        const std::ptrdiff_t n = std::ptrdiff_t(std::size_t(half.w) * half.h * 4);
        const std::ptrdiff_t off = hb->toggled ? n : 0;
        half.rgba.assign(both.rgba.begin() + off, both.rgba.begin() + off + n);
    }
    pass.pen.icon(half, hb->rect.x0, hb->rect.y0, hb->rect.x1, hb->rect.y1);
}

void HudView::draw_social_badge(const MatchContext& ctx, HudPass& pass, double x0, double y0) {
    const HudPen& pen = pass.pen;
    const IconAtlas::Icon& badge = icons.get(*ctx.store, kCounter);
    if (!badge.ok()) return;
    const double sc = pass.scale();
    const int hr = pass.race, bri = race_row(hr);
    const double ftop = y0 + 36.0 - 51.0;
    const int cx0 = pass.px(x0 + 50.0 - 2.0 - 28.0), cy0 = pass.px(ftop + 1.0), cx1 = pass.px(x0 + 48.0), cy1 = pass.px(ftop + 26.0);
    pen.nine(badge, (x0 + 20.0) * sc, (ftop + 1.0) * sc, (x0 + 48.0) * sc, (ftop + 26.0) * sc, double(badge.w) * 0.5 * double(pen.view_h) / 2160.0, kCountTint[bri][0] / 255.0f, kCountTint[bri][1] / 255.0f,
              kCountTint[bri][2] / 255.0f, 0.0f);
    const LabelLook charge_look = look(ctx, "IdleButtonCharge", hr);
    const int fpx = std::max(6, pass.px(charge_look.set && charge_look.height > 0 ? double(charge_look.height) : 16.0));
    const int saved_px = draw::forced_font_px();
    draw::set_forced_font_px(fpx);
    const FaceScope count_face(style_font(ctx, "IdleButtonCharge", "UI/Fonts/Eurostile-Reg.otf", hr));
    const ShadowScope count_shadow(look(ctx, "IdleButtonCharge", hr), sc);
    const int nw = draw::text_w("0", 1);
    pen.text((cx0 + cx1) / 2 - 1 - nw / 2, (cy0 + cy1) / 2 - 1 - fpx / 2, "0", 1, 235, 236, 236);
    draw::set_forced_font_px(saved_px);
}

void HudView::draw_menu_label(const MatchContext& ctx, HudPass& pass, double x0, double y0, double width) {
    const HudPen& pen = pass.pen;
    const double sc = pass.scale();
    const int hr = pass.race;
    const LabelLook menu_look = look(ctx, "MenuBarButton", hr);
    const int fpx = std::max(6, pass.px(menu_look.set && menu_look.height > 0 ? double(menu_look.height) : 16.0));
    const int saved_px = draw::forced_font_px();
    draw::set_forced_font_px(fpx);
    const FaceScope menu_face(OMC_ENV_ONCE("OMC_MENU_LABEL_DEFAULT_FACE") ? nullptr : style_font(ctx, "MenuBarButton", "UI/Fonts/Eurostile-Bol.otf", hr));
    const ShadowScope menu_shadow(menu_look, sc);
    const int mw = draw::text_w("Menu", 1);
    int lr, lg, lb;
    label_rgb(menu_look, hr, lr, lg, lb);
    pen.text((pass.px(x0) + pass.px(x0 + width)) / 2 - mw / 2, (pass.px(y0) + pass.px(y0 + 36.0)) / 2 - fpx / 2 - 1, "Menu", 1, lr, lg, lb);
    draw::set_forced_font_px(saved_px);
}

void HudView::draw_menu_bar(const MatchContext& ctx, HudPass& pass, double bottom, double inset) {
    if (pass.presentation.hides(UiFrame::MenuBar)) return;
    const HudPen& pen = pass.pen;
    const int hr = pass.race;
    const double canvas_w = double(ref_height()) * double(pen.view_w) / double(pen.view_h) - inset;
    const std::string p = skin_tex(hr, "menubar_background");
    const double bx0 = canvas_w - 241.0, by0 = bottom - 56.0;
    pen.icon(icons.get(*ctx.store, p.c_str()), pass.px(bx0), pass.px(by0), pass.px(canvas_w), pass.px(bottom));
    const std::string nb = skin_tex(hr, "menubutton_normal");
    const double kBtnX[4] = {bx0 + 9.0, bx0 + 59.0, bx0 + 110.0, canvas_w - 10.0 - 70.0};
    const double kBtnW[4] = {36.0, 36.0, 36.0, 70.0};
    const char* kBtnIcon[3] = {"Assets/Textures/ui_console_icon_help.dds", "Assets/Textures/ui_console_icon_chat.dds",
                               "Assets/Textures/ui_console_icon_social.dds"};
    for (int i = 0; i < 4; ++i) {
        const double x0 = kBtnX[i], y0 = by0 + 9.0;
        const HudButtonId kMenuIds[4] = {HudButtonId::MenuHelp, HudButtonId::MenuChat, HudButtonId::MenuSocial, HudButtonId::MenuMenu};
        const HudButton* hb = pass.buttons.find(kMenuIds[i]);
        const IconAtlas::Icon& mst = icons.get(*ctx.store, skin_tex(hr, (std::string("menubutton_") + hud_look_suffix(hb ? pass.buttons.look(*hb) : HudLook::Normal)).c_str()).c_str());
        pen.icon(mst.ok() ? mst : icons.get(*ctx.store, nb.c_str()), pass.px(x0), pass.px(y0), pass.px(x0 + kBtnW[i]), pass.px(y0 + 36.0));
        if (i < 3) {
            static const bool kMenuTintOld = std::getenv("OMC_MENU_ICON_TINT_OLD") != nullptr;
            int mc[3] = {0, 200, 120};
            if (!kMenuTintOld) hud_console_color(*ctx.store, hr, "ColorMenuButtonIcon", mc);
            pen.tinted(icons.get(*ctx.store, kBtnIcon[i]), pass.px(x0 + 2.0), pass.px(y0 + 2.0), pass.px(x0 + 34.0), pass.px(y0 + 34.0),
                             float(mc[0]) / 255.0f, float(mc[1]) / 255.0f, float(mc[2]) / 255.0f);
        }
        if (i == 2 && !OMC_ENV_ONCE("OMC_NO_SOCIAL_BADGE")) draw_social_badge(ctx, pass, x0, y0);
        if (i == 3) draw_menu_label(ctx, pass, x0, y0, kBtnW[i]);
    }
}

void HudView::draw_touch_plus(const MatchContext& ctx, HudPass& pass) {
    const HudButton* b = pass.buttons.find(HudButtonId::TouchPlus);
    if (!b) return;
    const HudPen& pen = pass.pen;
    const IconAtlas::Icon& face = icons.get(*ctx.store, skin_tex(pass.race, (std::string("minimapbutton_") + hud_look_suffix(pass.buttons.look(*b))).c_str()).c_str());
    pen.icon(face.ok() ? face : icons.get(*ctx.store, skin_tex(pass.race, "minimapbutton_normal").c_str()), b->rect.x0, b->rect.y0, b->rect.x1, b->rect.y1);
    int rgb[3] = {40, 125, 75};
    hud_console_color(*ctx.store, pass.race, "StandardButtonBorder", rgb);
    const int cx = (b->rect.x0 + b->rect.x1) / 2, cy = (b->rect.y0 + b->rect.y1) / 2, arm = b->rect.w() / 4, thick = std::max(1, b->rect.w() / 16);
    const int light = b->toggled ? 255 : 0;
    for (const HudRect& r : {HudRect{cx - arm, cy - thick, cx + arm, cy + thick}, HudRect{cx - thick, cy - arm, cx + thick, cy + arm}})
        draw::fill(pen.out, pen.view_w, pen.view_h, r.x0, r.y0, r.x1, r.y1, std::uint8_t(std::max(rgb[0], light)), std::uint8_t(std::max(rgb[1], light)),
                   std::uint8_t(std::max(rgb[2], light)), 255);
}

void HudView::draw_console_widgets(const MatchContext& ctx, HudPass& pass) {
    if (ctx.cfg.human_player >= 0 && ctx.store && pass.console.authored && !OMC_ENV_ONCE("OMC_NO_CONSOLE_WIDGET_ART")) {
        pass.cell_art = icons.get(*ctx.store, skin_tex(pass.race, "commandbutton_normal")).ok();
        draw_minimap_buttons(ctx, pass);
        draw_helper_buttons(ctx, pass);
        draw_clock(ctx, pass);
        draw_alliance_button(ctx, pass);
        draw_menu_bar(ctx, pass, 1200.0 - 267.0, edge_right());
        draw_touch_plus(ctx, pass);
    }
    pass.lap.lap("ov.widget_art");
}

void HudView::make_ahead(const MatchContext& ctx, int race) {
    if (!ctx.store) return;
    load_overlay_font(ctx);
    if (!OMC_ENV_ONCE("OMC_MENU_LABEL_DEFAULT_FACE")) style_font(ctx, "MenuBarButton", "UI/Fonts/Eurostile-Bol.otf", race);
    for (const char* part : {"menubar_background", "menubutton_normal", "commandbutton_normal", "minimapbutton_normal", "helperbutton_background", "timer_background"})
        icons.get(*ctx.store, skin_tex(race, part));
    for (const char* icon : {"Assets/Textures/ui_console_icon_help.dds", "Assets/Textures/ui_console_icon_chat.dds", "Assets/Textures/ui_console_icon_social.dds",
                             "Assets/Textures/waypointline.dds", kCounter})
        icons.get(*ctx.store, icon);
    int rgb[3] = {0, 0, 0};
    hud_console_color(*ctx.store, race, "ColorMenuButtonIcon", rgb);
}

}
