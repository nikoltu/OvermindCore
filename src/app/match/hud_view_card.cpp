#include "match_internal.hpp"

namespace omc::app {

namespace {

bool order_shown(const MatchContext& ctx, const std::string& icon) {
    std::string icn = icon;
    for (char& ch : icn) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    auto has = [&](const char* s) { return icn.find(s) != std::string::npos; };
    for (std::uint32_t sid : ctx.selection) {
        if (sid >= ctx.world.units().size()) continue;
        const sim::Unit& sun = ctx.world.unit(sid);
        if (!sun.alive || sun.orders.empty()) continue;
        const sim::OrderType ot = sun.orders.front().type;
        if ((ot == sim::OrderType::Move && has("command-move")) || (ot == sim::OrderType::HoldPosition && has("holdposition")) ||
            (ot == sim::OrderType::Patrol && has("patrol")) ||
            ((ot == sim::OrderType::AttackMove || ot == sim::OrderType::Attack) && has("command-attack")) ||
            (ot == sim::OrderType::Gather && sun.carrying <= 0 && has("gather")) ||
            (ot == sim::OrderType::Gather && sun.carrying > 0 && has("returncargo")) ||
            (ot == sim::OrderType::Repair && has("repair")))
            return true;
    }
    return false;
}

bool order_armed(const ArmedCommand& armed, std::uint32_t ability) {
    if (OMC_ENV_ONCE("OMC_ARMED_CELL_OLD") || !armed.moving()) return false;
    return ability == (armed.move ? kMeleeAbilMove : armed.attack ? kMeleeAbilAttack : kMeleeAbilPatrol);
}

std::string cell_art(int race, bool active) {
    return std::string(active ? "Assets/Textures/ui_console_commandbutton_highlighted_" : "Assets/Textures/ui_console_commandbutton_normal_") +
           (race == 1 ? "defaultprotoss" : race == 2 ? "defaultzerg" : "defaultterran") + ".dds";
}

bool white_picture(const IconAtlas::Icon& ic) {
    bool white_art = ic.ok();
    for (std::size_t q = 0; white_art && q + 3 < ic.rgba.size(); q += 4 * 7)
        if (ic.rgba[q + 3] > 64) {
            const int mx = std::max({int(ic.rgba[q]), int(ic.rgba[q + 1]), int(ic.rgba[q + 2])});
            const int mn = std::min({int(ic.rgba[q]), int(ic.rgba[q + 1]), int(ic.rgba[q + 2])});
            if (mx - mn > 24) white_art = false;
        }
    return white_art;
}

void draw_ghost(const HudPen& pen, const IconAtlas::Icon& ghost, const HudRect& c) {
    if (!ghost.ok() || c.x1 <= c.x0 || c.y1 <= c.y0) return;
    if (!pen.blit_old) return hud_blit::ghost(pen.canvas(), ghost, {c.x0, c.y0, c.x1, c.y1});
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    std::vector<std::uint8_t>& out = pen.out;
    for (int y = c.y0; y < c.y1 && y < int(view_h); ++y)
        for (int x = c.x0; x < c.x1 && x < int(view_w); ++x) {
            if (x < 0 || y < 0) continue;
            const int sx = (x - c.x0) * int(ghost.w) / (c.x1 - c.x0), sy = (y - c.y0) * int(ghost.h) / (c.y1 - c.y0);
            const std::size_t si = (std::size_t(sy) * ghost.w + std::size_t(sx)) * 4;
            const float a = 0.04f * ghost.rgba[si + 3] / 255.0f;
            const float l = 0.299f * ghost.rgba[si] + 0.587f * ghost.rgba[si + 1] + 0.114f * ghost.rgba[si + 2];
            const std::size_t di = (std::size_t(y) * view_w + std::size_t(x)) * 4;
            for (int k = 0; k < 3; ++k) out[di + k] = std::uint8_t(l * a + out[di + k] * (1.0f - a) + 0.5f);
        }
}

void draw_autocast_ring(const HudPen& pen, const HudRect& c) {
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    std::vector<std::uint8_t>& out = pen.out;
    for (int y = c.y0; y < c.y1 && y < int(view_h); ++y)
        for (int x = c.x0; x < c.x1 && x < int(view_w); ++x) {
            if (x < 0 || y < 0) continue;
            if (x > c.x0 + 1 && x < c.x1 - 2 && y > c.y0 + 1 && y < c.y1 - 2) continue;
            const std::size_t di = (std::size_t(y) * view_w + x) * 4;
            out[di] = 40; out[di + 1] = 220; out[di + 2] = 90; out[di + 3] = 255;
        }
}

void draw_cooldown(const HudPen& pen, const HudRect& c, float left) {
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    std::vector<std::uint8_t>& out = pen.out;
    const float ccx = 0.5f * float(c.x0 + c.x1), ccy = 0.5f * float(c.y0 + c.y1);
    for (int y = c.y0; y < c.y1 && y < int(view_h); ++y)
        for (int x = c.x0; x < c.x1 && x < int(view_w); ++x) {
            if (x < 0 || y < 0) continue;
            if (!cooldown_sweep_covers(ccx, ccy, float(x) + 0.5f, float(y) + 0.5f,
                                       left))
                continue;
            const std::size_t di = (std::size_t(y) * view_w + x) * 4;
            out[di] = std::uint8_t(out[di] * 0.35f);
            out[di + 1] = std::uint8_t(out[di + 1] * 0.35f);
            out[di + 2] = std::uint8_t(out[di + 2] * 0.35f);
        }
}

void draw_grey(const HudPen& pen, const HudRect& c) {
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    std::vector<std::uint8_t>& out = pen.out;
    for (int y = c.y0; y < c.y1 && y < int(view_h); ++y)
        for (int x = c.x0; x < c.x1 && x < int(view_w); ++x) {
            if (x < 0 || y < 0) continue;
            const std::size_t di = (std::size_t(y) * view_w + x) * 4;
            const float l = 0.58f * (0.299f * out[di] + 0.587f * out[di + 1] + 0.114f * out[di + 2]);
            out[di] = out[di + 1] = out[di + 2] = std::uint8_t(l + 0.5f);
        }
}

void draw_dark(const HudPen& pen, const HudRect& c) {
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    std::vector<std::uint8_t>& out = pen.out;
    for (int y = c.y0; y < c.y1 && y < int(view_h); ++y)
        for (int x = c.x0; x < c.x1 && x < int(view_w); ++x) {
            if (x < 0 || y < 0) continue;
            const std::size_t di = (std::size_t(y) * view_w + x) * 4;
            out[di] = std::uint8_t(out[di] * 0.45f);
            out[di + 1] = std::uint8_t(out[di + 1] * 0.45f);
            out[di + 2] = std::uint8_t(out[di + 2] * 0.45f);
        }
}

void draw_key(const HudPen& pen, const HudRect& c, const std::string& key) {
    const bool old = OMC_ENV_ONCE("OMC_CARD_TINT_OLD") != nullptr;
    pen.text(c.x0 + (old ? 3 : 5), c.y0 + (old ? 2 : 4), key, 1, 240, 250, 242);
}

void draw_key_plate(const HudPen& pen, const HudRect& c, const std::string& cell_key) {
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    std::vector<std::uint8_t>& out = pen.out;
    const int tx = c.x0 + 5, ty = c.y0 + 5;
    const int pw = draw::text_w(cell_key, 1) + 3;
    for (int y = ty; y < ty + 12 && y < int(view_h); ++y)
        for (int x = tx; x < tx + pw && x < int(view_w); ++x) {
            if (x < 0 || y < 0) continue;
            const std::size_t di = (std::size_t(y) * view_w + std::size_t(x)) * 4;
            for (int k = 0; k < 3; ++k) out[di + k] = std::uint8_t(out[di + k] * 0.53f + 0.5f);
        }
    pen.text(tx, ty, cell_key.c_str(), 1, 240, 250, 242);
}

}

void HudView::draw_cell_base(const MatchContext& ctx, HudPass& pass, const CommandButton& btn, const CellLook& cell) {
    const HudPen& pen = pass.pen;
    const HudRect& c = cell.at;
    int r = 20, g = 24, b = 32;
    if (btn.state == ButtonState::Disabled) { r = 40; g = 22; b = 22; }
    else if (btn.state != ButtonState::Empty) { r = 26; g = 34; b = 48; }
    if (pass.cell_art) {
        const IconAtlas::Icon& art = icons.get(*ctx.store, cell_art(pass.race, cell.active));
        if (btn.state != ButtonState::Empty) pen.icon(art, c.x0, c.y0, c.x1, c.y1);
        else draw_ghost(pen, art, c);
    }
    if (!pass.cell_art || (btn.state == ButtonState::Disabled && !cell.grey)) pen.wash(c, r, g, b);
    if (cell.mark.autocast && btn.state != ButtonState::Empty) draw_autocast_ring(pen, c);
}

void HudView::draw_cell_icon(const MatchContext& ctx, HudPass& pass, const CommandButton& btn, const CellLook& cell) {
    const HudPen& pen = pass.pen;
    const HudRect& c = cell.at;
    const IconAtlas::Icon& card_ic = icons.get(*ctx.store, btn.icon.c_str());
    const bool white_art = white_picture(card_ic);
    const bool terran_card = pass.cell_art && pass.race == 0 && white_art && !cell.active;
    float tr = 1.0f, tg = 1.0f, tb = 1.0f;
    if (OMC_ENV_ONCE("OMC_CARD_TINT_OLD")) {
        if (terran_card) { tr = 136.0f / 255.0f; tg = 227.0f / 255.0f; tb = 162.0f / 255.0f; }
    } else if (pass.cell_art && white_art && !cell.active) {
        int ic3[3] = {155, 255, 190};
        hud_console_color(*ctx.store, pass.console.race, "StandardButtonIcon", ic3);
        tr = float(ic3[0]) / 255.0f; tg = float(ic3[1]) / 255.0f; tb = float(ic3[2]) / 255.0f;
    }
    static const int kIconInset = std::getenv("OMC_CARD_ICON_INSET") ? std::atoi(std::getenv("OMC_CARD_ICON_INSET")) : 0;
    pen.tinted(card_ic, c.x0 + kIconInset, c.y0 + kIconInset, c.x1 - kIconInset, c.y1 - kIconInset, tr, tg, tb);
    const std::string cell_key = !btn.hotkey.empty() ? btn.hotkey : (btn.is_cancel && !OMC_ENV_ONCE("OMC_CANCEL_RED_BOX") ? std::string("Esc") : std::string());
    static const bool kLetterPlate = std::getenv("OMC_CARD_LETTER_BARE") == nullptr && std::getenv("OMC_CARD_TINT_OLD") == nullptr;
    if (kLetterPlate && pass.cell_art && !cell_key.empty() && cell_key.size() <= 3) {
        draw_key_plate(pen, c, cell_key);
    } else if (pass.cell_art && !cell_key.empty() && cell_key.size() <= 3) {
        draw_key(pen, c, cell_key);
    }
}

void HudView::draw_cell_charges(const MatchContext& ctx, HudPass& pass, const CommandButton& btn, const CellLook& cell) {
    const HudPen& pen = pass.pen;
    const HudRect& c = cell.at;
    const LabelLook cl = look(ctx, "GameButtonCharge", int(pass.console.race));
    const double bsc = double(c.w()) / 76.0;
    draw::set_forced_font_px(render::OverlayFont::fractional(double(cl.set && cl.height > 0 ? cl.height : 16) * bsc));
    {
        const FaceScope charge_face(style_face(ctx, cl.set && !cl.font.empty() ? cl.font : std::string("UI/Fonts/Eurostile-Bol.otf")));
        const ShadowScope charge_shadow(cl, bsc);
        const std::string n = std::to_string(btn.charges);
        const int nw = draw::text_w(n, 1);
        const int nh = int(double(cl.set && cl.height > 0 ? cl.height : 16) * bsc + 0.5);
        const int off = int(8.0 * bsc + 0.5);
        pen.text(c.x1 - off - nw, c.y1 - off - nh, n.c_str(), 1, cl.r, cl.g, cl.b);
    }
    draw::set_forced_font_px(0);
}

void HudView::draw_cell_shade(HudPass& pass, const CommandButton& btn, const CellLook& cell) const {
    const HudPen& pen = pass.pen;
    const HudRect& c = cell.at;
    if (cell.mark.cooldown > 0.0f) draw_cooldown(pen, c, cell.mark.cooldown);
    if (btn.state == ButtonState::Disabled && cell.grey) {
        draw_grey(pen, c);
        if (!btn.hotkey.empty() && btn.hotkey.size() <= 2) draw_key(pen, c, btn.hotkey);
    } else if (btn.state == ButtonState::Disabled) {
        draw_dark(pen, c);
    }
    if (!pass.cell_art || (btn.is_cancel && OMC_ENV_ONCE("OMC_CANCEL_RED_BOX")))
        pen.box(c.x0, c.y0, c.x1, c.y1, btn.is_cancel ? 200 : 130, btn.is_cancel ? 90 : 160, btn.is_cancel ? 90 : 200);
}

void HudView::draw_card(const MatchContext& ctx, HudPass& pass, const CommandCard& card,
                        const std::array<HudCardMark, CommandCard::kSlots>& marks) {
    if (pass.presentation.hides(UiFrame::CommandCard)) return;
    const HudPen& pen = pass.pen;
    for (int i = 0; i < CommandCard::kSlots; ++i) {
        const CommandButton& btn = card.slots[i];
        CellLook cell;
        cell.at = hud_command_cell(pen.view_w, pen.view_h, i, &pass.console);
        if (cell.at.w() <= 0) continue;
        cell.grey = pass.cell_art && !OMC_ENV_ONCE("OMC_DISABLED_CELL_DARK");
        cell.mark = marks[std::size_t(i)];
        cell.active = pass.cell_art && btn.state == ButtonState::Enabled && !btn.icon.empty() && !OMC_ENV_ONCE("OMC_NO_ACTIVE_ORDER_CELL") &&
                      (order_shown(ctx, btn.icon) || order_armed(pass.armed, btn.ability) || (cell.mark.lit && std::fmod(ctx.clock_ms, 500.0) < 250.0));
        draw_cell_base(ctx, pass, btn, cell);
        if (btn.state != ButtonState::Empty && !btn.icon.empty()) {
            draw_cell_icon(ctx, pass, btn, cell);
            if (btn.charges >= 0) draw_cell_charges(ctx, pass, btn, cell);
            draw_cell_shade(pass, btn, cell);
        } else if (!pass.cell_art) {
            pen.box(cell.at.x0, cell.at.y0, cell.at.x1, cell.at.y1, 60, 70, 88);
        }
    }
}

}
