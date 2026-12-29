#include "match_internal.hpp"

namespace omc::app {

namespace {

int label_px(const LabelLook& l, double sc) {
    return std::max(6, int(double(l.height) * sc + 0.5));
}

void wrap_words(const std::string& text, int wrap_px, std::vector<std::string>& lines) {
    std::string cur, word;
    auto flush_word = [&]() {
        if (word.empty()) return;
        const std::string trial = cur.empty() ? word : cur + " " + word;
        if (!cur.empty() && draw::text_w(trial, 1) > wrap_px) {
            lines.push_back(cur);
            cur = word;
        } else {
            cur = trial;
        }
        word.clear();
    };
    for (char ch : text) {
        if (ch == ' ') flush_word();
        else word.push_back(ch);
    }
    flush_word();
    lines.push_back(cur);
}

void draw_back(const HudPen& pen, int x0, int y0, int w, int h) {
    draw::fill(pen.out, pen.view_w, pen.view_h, x0, y0, x0 + w, y0 + h, 12, 16, 26, 235);
    draw::box(pen.out, pen.view_w, pen.view_h, x0, y0, x0 + w, y0 + h, 90, 120, 170);
}

std::vector<std::string> split_lines(const std::string& body) {
    std::vector<std::string> lines;
    std::string cur;
    for (char ch : body) {
        if (ch == '\n') { lines.push_back(cur); cur.clear(); }
        else cur += ch;
    }
    lines.push_back(cur);
    return lines;
}

}

float HudView::width_ref(const MatchContext& ctx, const LabelLook& l, double sc, const std::string& text) {
    draw::set_forced_font_px(label_px(l, sc));
    const FaceScope face(style_face(ctx, l.font));
    return float(double(draw::text_w(text, 1)) / sc);
}

std::vector<std::string> HudView::wrap_label(const MatchContext& ctx, const LabelLook& l, double sc, const std::string& text, float width) {
    draw::set_forced_font_px(label_px(l, sc));
    const FaceScope face(style_face(ctx, l.font));
    const int wrap_px = int(double(width) * sc);
    std::vector<std::string> lines;
    for (std::size_t at = 0, end = 0; end != std::string::npos; at = end + 1) {
        end = text.find('\n', at);
        wrap_words(text.substr(at, end == std::string::npos ? end : end - at), wrap_px, lines);
    }
    return lines;
}

bool HudView::tooltip_styles(const MatchContext& ctx, const HudPass& pass, TipText& text) {
    text.sc = pass.scale();
    text.race = int(pass.console.race);
    const std::string head_style = command_tooltip_style(*ctx.store, "NameLabel");
    const std::string text_style = command_tooltip_style(*ctx.store, "TipLabel");
    const std::string req_style = command_tooltip_style(*ctx.store, "RequirementsLabel");
    const std::string res_style = command_tooltip_style(*ctx.store, "TimeLabel");
    if (head_style.empty() || text_style.empty()) return false;
    text.head = look(ctx, head_style, text.race);
    text.body = look(ctx, text_style, text.race);
    text.req = look(ctx, req_style.empty() ? text_style : req_style, text.race);
    text.res = look(ctx, res_style.empty() ? text_style : res_style, text.race);
    return text.head.set && text.body.set && text.head.height > 0 && text.body.height > 0;
}

bool HudView::tooltip_measure(const MatchContext& ctx, const TooltipInfo& t, TipText& text) {
    std::string tip_text = t.description;
    if (t.kills >= 0) tip_text += (tip_text.empty() ? "" : "\n") + std::string("Kills: ") + std::to_string(t.kills);
    if (t.rank >= 0) tip_text += (tip_text.empty() ? "" : "\n") + std::string("Rank: ") + std::to_string(t.rank);
    const std::string req_text = t.requirement.empty() ? std::string() : t.requires_label + t.requirement;
    text.hotkey = t.hotkey.empty() ? std::string() : " (" + t.hotkey + ")";
    char time_buf[32] = {0};
    if (t.build_time > 0) std::snprintf(time_buf, sizeof time_buf, "%.0f", double(t.build_time));
    text.time = time_buf;
    const CommandTooltipBox probe = command_tooltip_box(*ctx.store, {{"AnchorFrame", 0, 0}, {"TipLabel", 0, 1}});
    const CommandTooltipBox::Item* probe_tip = probe.find("TipLabel");
    const float text_w = probe_tip ? probe_tip->rect.x1 - probe_tip->rect.x0 : 0.0f;
    if (!(text_w > 0)) return false;
    const auto width = [&](const LabelLook& l, const std::string& s) { return width_ref(ctx, l, text.sc, s); };
    const float head_h = float(text.head.height), body_h = float(text.body.height);
    text.line_ref = body_h + std::max(1.0f, body_h / 5.0f);
    std::vector<CommandTooltipFrameSize> shown;
    shown.push_back({"AnchorFrame", 0, 0});
    shown.push_back({"NameLabel", width(text.head, t.name), head_h});
    if (!text.hotkey.empty()) shown.push_back({"HotkeyLabel", width(text.head, text.hotkey), head_h});
    if (t.minerals > 0) text.costs.push_back({"0", std::to_string(t.minerals)});
    if (t.gas > 0) text.costs.push_back({"1", std::to_string(t.gas)});
    if (!text.costs.empty() || t.supply > 0) shown.push_back({"ResourceAnchorFrame", 0, 0});
    for (const auto& c : text.costs) {
        shown.push_back({"ResourceIcon" + c.first, 0, 0});
        shown.push_back({"ResourceLabel" + c.first, width(text.res, c.second), 0});
    }
    if (t.supply > 0) {
        shown.push_back({"SupplyIcon", 0, 0});
        shown.push_back({"SupplyLabel", width(text.res, std::to_string(t.supply)), 0});
    }
    if (t.energy > 0) {
        shown.push_back({"VitalAnchorFrame", 0, 0});
        shown.push_back({"VitalIcon2", 0, 0});
        shown.push_back({"VitalLabel2", width(text.res, std::to_string(t.energy)), 0});
    }
    if (!text.time.empty()) {
        shown.push_back({"TimeIcon", 0, 0});
        shown.push_back({"TimeLabel", width(text.res, text.time), body_h});
    }
    if (!req_text.empty()) {
        text.req_lines = wrap_label(ctx, text.req, text.sc, req_text, text_w);
        shown.push_back({"RequirementsLabel", 0, float(text.req_lines.size()) * text.line_ref});
    }
    if (!tip_text.empty()) {
        text.tip_lines = wrap_label(ctx, text.body, text.sc, tip_text, text_w);
        shown.push_back({"TipLabel", 0, float(text.tip_lines.size()) * text.line_ref});
    }
    text.box = command_tooltip_box(*ctx.store, shown);
    return text.box.ok;
}

void HudView::tooltip_place(const HudPass& pass, const TipText& text, int pw, int ph) {
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    int x0 = int(pass.mouse_x) + 14, y0 = int(pass.mouse_y) - ph - 8;
    static const bool kTipAnchorOld = std::getenv("OMC_TOOLTIP_ANCHOR_OLD") != nullptr;
    if (!kTipAnchorOld && authored && authored->command_tooltip.ok()) {
        x0 = int(double(authored->command_tooltip.x1) * text.sc + 0.5) - pw;
        y0 = int(double(authored->command_tooltip.y1) * text.sc + 0.5) - ph;
    } else {
        if (x0 + pw > int(view_w)) x0 = int(view_w) - pw;
        if (y0 < 0) y0 = int(pass.mouse_y) + 18;
    }
    if (y0 + ph > int(view_h)) y0 = int(view_h) - ph;
    if (x0 + pw > int(view_w)) x0 = int(view_w) - pw;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    tooltip_x = x0;
    tooltip_y = y0;
}

void HudView::tooltip_back(const MatchContext& ctx, HudPass& pass, const TipText& text, int pw, int ph) {
    const HudPen& pen = pass.pen;
    const int x0 = tooltip_x, y0 = tooltip_y;
    static const bool kBorderOld = std::getenv("OMC_TOOLTIP_BORDER_OLD") != nullptr;
    const std::string border_path = kBorderOld ? std::string() : ctx.cat->resolve_asset("@@@UI/Game_Console_Tooltip_Background", text.suffix);
    const IconAtlas::Icon* border =
        border_path.empty() || border_path[0] == '@' ? nullptr : &icons.get(*ctx.store, border_path.c_str());
    const std::array<IconAtlas::Icon, 9>* pieces = border && border->ok() ? &border_pieces(border_path, *border) : nullptr;
    tooltip_border = pieces != nullptr;
    if (!pieces) return draw_back(pen, x0, y0, pw, ph);
    const int sp = int(border->w / 4);
    const int d = std::max(1, std::min(int(double(sp) * text.sc + 0.5), std::min(pw, ph) / 2));
    const auto& pc = *pieces;
    pen.icon(pc[8], x0 + d, y0 + d, x0 + pw - d, y0 + ph - d);
    pen.icon(pc[4], x0, y0 + d, x0 + d, y0 + ph - d);
    pen.icon(pc[5], x0 + pw - d, y0 + d, x0 + pw, y0 + ph - d);
    pen.icon(pc[6], x0 + d, y0, x0 + pw - d, y0 + d);
    pen.icon(pc[7], x0 + d, y0 + ph - d, x0 + pw - d, y0 + ph);
    pen.icon(pc[0], x0, y0, x0 + d, y0 + d);
    pen.icon(pc[1], x0 + pw - d, y0, x0 + pw, y0 + d);
    pen.icon(pc[2], x0, y0 + ph - d, x0 + d, y0 + ph);
    pen.icon(pc[3], x0 + pw - d, y0 + ph - d, x0 + pw, y0 + ph);
}

void HudView::tooltip_icon(const MatchContext& ctx, HudPass& pass, const TipText& text, const std::string& frame, const std::string& ref) {
    const CommandTooltipBox::Item* it = text.box.find(frame);
    if (!it) return;
    const std::string path = ctx.cat->resolve_asset(it->texture.empty() ? ref : it->texture, text.suffix);
    if (path.empty() || path[0] == '@') return;
    const auto at = [&text](int origin, float v) { return origin + int(double(v) * text.sc + 0.5); };
    pass.pen.icon(icons.get(*ctx.store, path), at(tooltip_x, it->rect.x0), at(tooltip_y, it->rect.y0), at(tooltip_x, it->rect.x1),
                  at(tooltip_y, it->rect.y1));
}

void HudView::tooltip_label(const MatchContext& ctx, HudPass& pass, const TipText& text, const std::string& frame, const LabelLook& l,
                            const std::vector<std::string>& lines, float step) {
    const HudPen& pen = pass.pen;
    const CommandTooltipBox::Item* it = text.box.find(frame);
    if (!it) return;
    draw::set_forced_font_px(label_px(l, text.sc));
    const FaceScope f(style_face(ctx, l.font));
    const ShadowScope sh(l, text.sc);
    const auto at = [&text](int origin, float v) { return origin + int(double(v) * text.sc + 0.5); };
    const float single = lines.size() == 1 ? (it->rect.y1 - it->rect.y0 - float(l.height)) * 0.5f : 0.0f;
    for (std::size_t i = 0; i < lines.size(); ++i)
        pen.text(at(tooltip_x, it->rect.x0), at(tooltip_y, it->rect.y0 + std::max(0.0f, single) + float(i) * step), lines[i], 1,
                       l.r, l.g, l.b);
}

bool HudView::draw_command_tooltip(const MatchContext& ctx, HudPass& pass, const TooltipInfo& t) {
    TipText text;
    if (!tooltip_styles(ctx, pass, text)) return false;
    text.suffix = ui::layout_race_suffix(text.race);
    const int saved_px = draw::forced_font_px();
    if (!tooltip_measure(ctx, t, text)) {
        draw::set_forced_font_px(saved_px);
        return false;
    }
    const int pw = int(double(text.box.w) * text.sc + 0.5), ph = int(double(text.box.h) * text.sc + 0.5);
    tooltip_place(pass, text, pw, ph);
    tooltip_back(ctx, pass, text, pw, ph);
    const auto icon = [&](const std::string& frame, const std::string& ref) { tooltip_icon(ctx, pass, text, frame, ref); };
    const auto label = [&](const std::string& frame, const LabelLook& l, const std::vector<std::string>& lines, float step) {
        tooltip_label(ctx, pass, text, frame, l, lines, step);
    };
    label("NameLabel", text.head, {t.name}, 0.0f);
    if (!text.hotkey.empty()) label("HotkeyLabel", text.head, {text.hotkey}, 0.0f);
    for (const auto& c : text.costs) {
        icon("ResourceIcon" + c.first, "@@UI/ResourceIcon" + c.first);
        label("ResourceLabel" + c.first, text.res, {c.second}, 0.0f);
    }
    if (t.supply > 0) {
        icon("SupplyIcon", "@@UI/ResourceFrameSupplyIcon");
        label("SupplyLabel", text.res, {std::to_string(t.supply)}, 0.0f);
    }
    if (t.energy > 0) {
        icon("VitalIcon2", "@@UI/ResourceIconEnergy");
        label("VitalLabel2", text.res, {std::to_string(t.energy)}, 0.0f);
    }
    if (!text.time.empty()) {
        icon("TimeIcon", "@@UI/ResourceIconTime");
        label("TimeLabel", text.res, {text.time}, 0.0f);
    }
    if (!text.req_lines.empty()) label("RequirementsLabel", text.req, text.req_lines, text.line_ref);
    if (!text.tip_lines.empty()) label("TipLabel", text.body, text.tip_lines, text.line_ref);
    draw::set_forced_font_px(saved_px);
    tooltip = text.box;
    return true;
}

void HudView::draw_plain_tooltip(HudPass& pass, const TooltipInfo& tip) {
    const HudPen& pen = pass.pen;
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    const std::vector<std::string> lines = split_lines(build_tooltip(tip));
    const int sc = 1;
    const int pad = 5, lh = ui::kFontH * sc + 3;
    int tw = 0;
    for (const std::string& ln : lines) tw = std::max(tw, draw::text_w(ln, sc));
    const int pw = tw + pad * 2;
    const int ph = int(lines.size()) * lh - 3 + pad * 2;
    int x0 = int(pass.mouse_x) + 14, y0 = int(pass.mouse_y) - ph - 8;
    if (x0 + pw > int(view_w)) x0 = int(view_w) - pw;
    if (y0 < 0) y0 = int(pass.mouse_y) + 18;
    if (y0 + ph > int(view_h)) y0 = int(view_h) - ph;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    draw_back(pen, x0, y0, pw, ph);
    for (std::size_t li = 0; li < lines.size(); ++li) {
        std::uint8_t r = 205, g = 218, b = 236;
        if (li == 0) { r = 235; g = 242; b = 255; }
        else if (lines[li].rfind("Requires:", 0) == 0) { r = 236; g = 120; b = 110; }
        pen.text(x0 + pad, y0 + pad + int(li) * lh, lines[li], sc, r, g, b);
    }
}

void HudView::draw_button_tooltip(const MatchContext& ctx, HudPass& pass) {
    const HudButton* hb = pass.buttons.hovered();
    if (!hb || !ctx.cat || hb->tooltip_key.empty()) return;
    const std::vector<std::string> raw = hud_tooltip_lines(ctx.cat->strings(), ctx.cat->hotkeys(), hb->tooltip_key);
    if (raw.empty()) return;
    const HudPen& pen = pass.pen;
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    const double tsc = double(view_h) / double(ref_height());
    const bool mm = hb->id == HudButtonId::MinimapPing || hb->id == HudButtonId::MinimapTerrain || hb->id == HudButtonId::MinimapColor;
    const LabelLook tl = look(ctx, "@@@StandardTooltip", pass.race);
    const int fpx = std::max(6, int(double(tl.height > 0 ? tl.height : 20) * tsc + 0.5));
    const int saved_px = draw::forced_font_px();
    draw::set_forced_font_px(fpx);
    const FaceScope tip_face(style_face(ctx, tl.font));
    const ShadowScope tip_shadow(tl, tsc);
    const int wrap_w = int((mm ? 320.0 : 450.0) * tsc + 0.5), pad = int(15.0 * tsc + 0.5);
    std::vector<std::string> lines;
    for (const std::string& ln : raw) wrap_words(ln, wrap_w, lines);
    const int lh = fpx + std::max(1, fpx / 5);
    int tw = 0;
    for (const std::string& ln : lines) tw = std::max(tw, draw::text_w(ln, 1));
    const int pw = tw + pad * 2, ph = int(lines.size()) * lh + pad * 2;
    int x0 = hb->rect.x0, y0 = hb->rect.y0 - ph - 2;
    if (y0 < 0) y0 = hb->rect.y1 + 2;
    if (x0 + pw > int(view_w)) x0 = int(view_w) - pw;
    if (y0 + ph > int(view_h)) y0 = int(view_h) - ph;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    draw_back(pen, x0, y0, pw, ph);
    for (std::size_t li = 0; li < lines.size(); ++li)
        pen.text(x0 + pad, y0 + pad + int(li) * lh, lines[li], 1, tl.set ? tl.r : 132, tl.set ? tl.g : 210,
                       tl.set ? tl.b : 255);
    draw::set_forced_font_px(saved_px);
}

void HudView::draw_tooltip(const MatchContext& ctx, HudPass& pass, const std::optional<TooltipInfo>& tip) {
    static const bool kTipBoxOld = std::getenv("OMC_CARD_TOOLTIP_BOX_OLD") != nullptr;
    tooltip = CommandTooltipBox{};
    tooltip_border = false;
    if (!tip) return draw_button_tooltip(ctx, pass);
    if (!kTipBoxOld && ctx.cat && draw_command_tooltip(ctx, pass, *tip)) return;
    draw_plain_tooltip(pass, *tip);
}

}
