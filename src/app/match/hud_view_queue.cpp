#include "match_internal.hpp"

namespace omc::app {

namespace {

void draw_queue_bar(const HudPen& pen, const HudRect& at, float progress, double qs, bool old_bar, const int pborder[3], const int pfill[3]) {
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    std::vector<std::uint8_t>& out = pen.out;
    const int bx0 = at.x0, bx1 = at.x1, by0 = at.y0, by1 = at.y1;
    const int inset = old_bar ? 1 : std::max(1, int(4.0 * qs + 0.5));
    const float pf = progress < 0.0f ? 0.0f : (progress > 1.0f ? 1.0f : progress);
    const int fillx = bx0 + inset + int(float(bx1 - bx0 - 2 * inset) * pf + 0.5f);
    for (int y = by0; y < by1 && y < int(view_h); ++y)
        for (int x = bx0; x < bx1 && x < int(view_w); ++x) {
            if (x < 0 || y < 0) continue;
            const std::size_t di = (std::size_t(y) * view_w + std::size_t(x)) * 4;
            const bool corner = !old_bar && (x == bx0 || x == bx1 - 1) && (y == by0 || y == by1 - 1);
            if (corner) continue;
            const bool edge = y == by0 || y == by1 - 1 || x == bx0 || x == bx1 - 1;
            const bool on = !edge && x < fillx && x >= bx0 + inset && y >= by0 + inset && y < by1 - inset;
            out[di] = std::uint8_t(edge ? pborder[0] : on ? pfill[0] : 10);
            out[di + 1] = std::uint8_t(edge ? pborder[1] : on ? pfill[1] : 14);
            out[di + 2] = std::uint8_t(edge ? pborder[2] : on ? pfill[2] : 12);
            out[di + 3] = 255;
        }
}

void box_rgb(const HudPen& pen, const HudRect& s, const int rgb[3], int num = 1, int den = 1) {
    pen.box(s.x0, s.y0, s.x1, s.y1, std::uint8_t(rgb[0] * num / den), std::uint8_t(rgb[1] * num / den), std::uint8_t(rgb[2] * num / den));
}

}

void HudView::draw_slot_icon(const MatchContext& ctx, HudPass& pass, const HudRect& s, const std::string& unit_id) {
    const HudPen& pen = pass.pen;
    if (unit_id.empty()) return;
    std::optional<std::string> ic = ctx.cat->button_icon(unit_id);
    if ((!ic || ic->empty()) && ctx.cat->find("CUpgrade", unit_id))
        ic = ctx.cat->scalar("CUpgrade", unit_id, "Icon");
    if (ic && !ic->empty()) pen.icon(icons.get(*ctx.store, ic->c_str()), s.x0 + 1, s.y0 + 1, s.x1 - 1, s.y1 - 1);
}

bool HudView::draw_queue_border(const MatchContext& ctx, HudPass& pass, const HudRect& s, int slot_no, const int tint[3]) {
    if (!ctx.cat || OMC_ENV_ONCE("OMC_QUEUE_SLOT_BOXES") || s.w() <= 0 || s.h() <= 0) return false;
    char key[64];
    if (slot_no <= 1) std::snprintf(key, sizeof key, "@@UI/ButtonBorderQueueActiveNormal");
    else std::snprintf(key, sizeof key, "@@UI/ButtonBorderQueueInactive%02dNormal", slot_no);
    const std::string path = ctx.cat->resolve_asset(key, ui::layout_race_suffix(pass.console.race));
    if (path.empty() || path[0] == '@') return false;
    const IconAtlas::Icon& tex = icons.get(*ctx.store, path.c_str());
    if (!tex.ok() || tex.h < 2) return false;
    pass.pen.upper_half(tex, s, tint);
    return true;
}

void HudView::draw_queue_rest(const MatchContext& ctx, HudPass& pass) {
    const HudPen& pen = pass.pen;
    const double qs = pass.scale();
    int icon_col[3] = {155, 255, 190};
    hud_console_color(*ctx.store, pass.console.race, "StandardButtonIcon", icon_col);
    for (int q = 1; q <= 4; ++q) {
        if (std::size_t(q) < pass.queue.size()) continue;
        const HudRect s = hud_queue_slot(pen.view_w, pen.view_h, q, &pass.console);
        if (s.w() <= 0) continue;
        pen.wash(s, 22, 28, 40);
        if (draw_queue_border(ctx, pass, s, q + 1, icon_col)) continue;
        pen.box(s.x0, s.y0, s.x1, s.y1, std::uint8_t(icon_col[0]), std::uint8_t(icon_col[1]), std::uint8_t(icon_col[2]));
        pen.box(s.x0 + 1, s.y0 + 1, s.x1 - 1, s.y1 - 1, std::uint8_t(icon_col[0]), std::uint8_t(icon_col[1]), std::uint8_t(icon_col[2]));
        const std::string num = std::to_string(q + 1);
        const int npx = std::max(8, int(36.0 * qs + 0.5));
        draw::set_forced_font_px(npx);
        const int nw = draw::text_w(num, 1);
        pen.text((s.x0 + s.x1) / 2 - nw / 2, (s.y0 + s.y1) / 2 - npx / 2, num.c_str(), 1,
                       std::uint8_t(icon_col[0]), std::uint8_t(icon_col[1]), std::uint8_t(icon_col[2]));
    }
}

void HudView::draw_queue_activity(const MatchContext& ctx, HudPass& pass) {
    const HudPen& pen = pass.pen;
    const HudQueueSlot& first = pass.queue[0];
    const double qs = pass.scale();
    int pfill[3] = {155, 255, 190}, pborder[3] = {40, 125, 75};
    hud_console_color(*ctx.store, pass.console.race, "StandardProgressFill", pfill);
    hud_console_color(*ctx.store, pass.console.race, "StandardProgressBorder", pborder);
    const HudRect a = hud_queue_slot(pen.view_w, pen.view_h, 0, &pass.console);
    if (a.w() <= 0) return;
    const int bx0 = a.x1 + int(4.0 * qs + 0.5), bx1 = bx0 + int(128.0 * qs + 0.5);
    const bool old_bar = OMC_ENV_ONCE("OMC_QUEUE_SLOT_BOXES") != nullptr;
    const int by1 = a.y1 - int(4.0 * qs + 0.5), by0 = by1 - std::max(3, int((old_bar ? 8.0 : 13.0) * qs + 0.5));
    draw_queue_bar(pen, {bx0, by0, bx1, by1}, first.progress, qs, old_bar, pborder, pfill);
    const std::string& akey = first.activity.empty() ? std::string("UI/Training") : first.activity;
    std::string word = akey == "UI/Training" ? "Training" : akey.substr(akey.rfind('/') + 1);
    if (const std::string* w = ctx.cat->strings().find(akey)) word = *w;
    const LabelLook al = look(ctx, "QueueActivity", pass.race);
    const FaceScope activity_face(old_bar ? nullptr : style_face(ctx, al.font));
    const ShadowScope activity_shadow(old_bar ? LabelLook{} : al, qs);
    const int lpx = std::max(6, int((!old_bar && al.height > 0 ? double(al.height) : 14.0) * qs + 0.5));
    draw::set_forced_font_px(lpx);
    const bool styled = al.set && !old_bar;
    pen.text(bx0 + (old_bar ? 0 : int(4.0 * qs + 0.5)), by0 - int((old_bar ? 2.0 : 12.0) * qs + 0.5) - lpx - 1, word.c_str(), 1, styled ? al.r : 214,
                   styled ? al.g : 226, styled ? al.b : 220);
}

void HudView::draw_queue_slots(const MatchContext& ctx, HudPass& pass, const int border[3]) {
    const HudPen& pen = pass.pen;
    const bool old_pane = OMC_ENV_ONCE("OMC_QUEUE_PANE_OLD") != nullptr;
    int colour[3] = {155, 255, 190};
    hud_console_color(*ctx.store, pass.console.race, "StandardButtonIcon", colour);
    for (std::size_t q = 0; q < pass.queue.size() && q < 8; ++q) {
        const HudQueueSlot& slot = pass.queue[q];
        const HudRect s = hud_queue_slot(pen.view_w, pen.view_h, int(q), &pass.console);
        if (s.w() <= 0) continue;
        pen.wash(s, 22, 28, 40);
        draw_slot_icon(ctx, pass, s, slot.subject);
        if (slot.progress > 0.0f && old_pane) pen.bar(s, slot.progress, 0, 200, 200);
        if (draw_queue_border(ctx, pass, s, 1, colour)) continue;
        box_rgb(pen, s, border, q == 0 ? 3 : 2, 3);
    }
}

void HudView::draw_equipment_level(const MatchContext& ctx, HudPass& pass, const HudRect& s, int level) {
    const HudPen& pen = pass.pen;
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    std::vector<std::uint8_t>& out = pen.out;
    char lv[8];
    std::snprintf(lv, sizeof lv, "%d", level);
    if (ctx.cat && !OMC_ENV_ONCE("OMC_NO_EQUIPMENT_BORDER")) {
        const double esc = double(view_h) / double(ref_height());
        const LabelLook ll = look(ctx, "EquipmentIconLevel", pass.race);
        const FaceScope level_face(style_face(ctx, ll.font));
        const ShadowScope level_shadow(ll, esc);
        const int saved_lpx = draw::forced_font_px();
        const int lpx = std::max(6, int((ll.height > 0 ? double(ll.height) : 16.0) * esc + 0.5));
        draw::set_forced_font_px(lpx);
        const int lw2 = draw::text_w(lv, 1);
        pen.text(s.x1 - int(8.0 * esc + 0.5) - lw2, s.y1 - int(8.0 * esc + 0.5) - lpx, lv, 1,
                       ll.set ? ll.r : 255, ll.set ? ll.g : 255, ll.set ? ll.b : 255);
        draw::set_forced_font_px(saved_lpx);
    } else {
        const int lw = draw::text_w(lv, 1);
        const int bx1 = s.x1 - 2, by1 = s.y1 - 2, bx0 = bx1 - lw - 6, by0 = by1 - ui::kFontH - 2;
        for (int y = std::max(0, by0); y < by1 && y < int(view_h); ++y)
            for (int x = std::max(0, bx0); x < bx1 && x < int(view_w); ++x) {
                const std::size_t di = (std::size_t(y) * view_w + std::size_t(x)) * 4;
                out[di] = 8; out[di + 1] = 10; out[di + 2] = 12; out[di + 3] = 255;
            }
        pen.text(bx0 + 3, by0 + 1, lv, 1, 235, 236, 210);
    }
}

void HudView::draw_equipment(const MatchContext& ctx, HudPass& pass) {
    const HudPen& pen = pass.pen;
    for (std::size_t q = 0; q < equipment.size(); ++q) {
        const HudRect s = hud_equipment_cell(pen.view_w, pen.view_h, int(q), &pass.console, int(equipment.size()));
        if (s.w() <= 0) continue;
        if (equipment[q].icon.empty() || !ctx.store) continue;
        const IconAtlas::Icon& ic = icons.get(*ctx.store, equipment[q].icon);
        if (!ic.ok()) continue;
        pen.icon(ic, s.x0 + 2, s.y0 + 2, s.x1 - 2, s.y1 - 2);
        if (ctx.cat && !OMC_ENV_ONCE("OMC_NO_EQUIPMENT_BORDER")) {
            const std::string esfx = ui::layout_race_suffix(pass.console.race);
            std::string border = ctx.cat->resolve_asset("@@@UI/ButtonBorderEquipment", esfx, esfx);
            if (border.empty() || border[0] == '@') border = ctx.cat->resolve_asset("@@UI/ButtonBorderEquipment", esfx);
            if (OMC_ENV_ONCE("OMC_LABEL_FACE_TRACE") && q == 0) std::fprintf(stderr, "[labelface] equipment border %s\n", border.c_str());
            if (!border.empty() && border[0] != '@') {
                int bc[3] = {40, 125, 75};
                hud_console_color(*ctx.store, pass.console.race, "StandardButtonBorder", bc);
                const IconAtlas::Icon& bi = icons.get(*ctx.store, border.c_str());
                if (bi.ok()) pen.tinted(bi, s.x0, s.y0, s.x1, s.y1, float(bc[0]) / 255.0f, float(bc[1]) / 255.0f, float(bc[2]) / 255.0f);
            }
        }
        draw_equipment_level(ctx, pass, s, equipment[q].level);
    }
}

void HudView::draw_cargo(const MatchContext& ctx, HudPass& pass, const int border[3]) {
    const HudPen& pen = pass.pen;
    const std::vector<std::uint32_t> hold = ctx.world.passengers(pass.own_single);
    for (std::size_t c = 0; c < hold.size() && c < 8; ++c) {
        const HudRect s = hud_cargo_slot(pen.view_w, pen.view_h, int(c), &pass.console);
        if (s.w() <= 0) continue;
        const sim::Unit& pu = ctx.world.unit(hold[c]);
        pen.wash(s, 22, 28, 40);
        draw_slot_icon(ctx, pass, s, pu.catalog_id);
        const float lf = pu.hp_max.raw() > 0 ? float(pu.hp.to_double() / pu.hp_max.to_double()) : 1.0f;
        pen.bar(s, lf, lf <= 0.3f ? 225 : (lf <= 0.6f ? 230 : 70), lf <= 0.3f ? 75 : (lf <= 0.6f ? 210 : 220),
                 lf <= 0.3f ? 60 : (lf <= 0.6f ? 70 : 90));
        box_rgb(pen, s, border);
    }
}

void HudView::draw_single_slots(const MatchContext& ctx, HudPass& pass) {
    if (!pass.info_off && ctx.store && ctx.cat && pass.own_single != sim::kNoTarget) {
        int border[3] = {60, 70, 88};
        hud_console_color(*ctx.store, pass.console.race, "StandardButtonBorder", border);
        if (!pass.queue.empty() && !OMC_ENV_ONCE("OMC_QUEUE_PANE_OLD")) {
            const int saved_px = draw::forced_font_px();
            draw_queue_rest(ctx, pass);
            draw_queue_activity(ctx, pass);
            draw::set_forced_font_px(saved_px);
        }
        if (!pass.foreign) draw_queue_slots(ctx, pass, border);
        draw_equipment(ctx, pass);
        if (!pass.foreign) draw_cargo(ctx, pass, border);
    }
    pass.lap.lap("ov.single_panes");
}

}
