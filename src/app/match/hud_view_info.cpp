#include "match_internal.hpp"

namespace omc::app {

namespace {

struct Progress {
    float frac = -1.0f;
    std::string subject;
};

Progress progress_of(const MatchContext& ctx, std::uint32_t sel) {
    Progress p;
    sim::Fixed f;
    std::string rid;
    if (ctx.world.unit(sel).constructing) {
        p.frac = float(ctx.world.build_progress(sel).to_double());
        p.subject = ctx.world.unit(sel).catalog_id;
    } else if (ctx.world.pending_progress(sel, f)) {
        if (OMC_ENV_ONCE("OMC_QUEUE_PROGRESS_PANE")) {
            p.frac = float(f.to_double());
            const std::vector<sim::World::QueueSlotView> q = ctx.world.queue_view(sel);
            if (!q.empty()) p.subject = q.front().catalog_id;
        }
    } else if (OMC_ENV_ONCE("OMC_RESEARCH_PANE_OLD") && ctx.world.research_progress(ctx.cfg.human_player, f, rid)) {
        p.frac = float(f.to_double());
        p.subject = rid;
    }
    return p;
}

}

void HudView::draw_progress(const MatchContext& ctx, HudPass& pass) {
    const HudPen& pen = pass.pen;
    const HudRect pb = hud_progress_bar_rect(pen.view_w, pen.view_h, &pass.console);
    if (pass.info_off || pass.foreign || ctx.cfg.human_player < 0 || pass.own_single == sim::kNoTarget || pb.w() <= 0 || pb.h() <= 0) return;
    const std::uint32_t sel = pass.own_single;
    const Progress p = progress_of(ctx, sel);
    if (p.frac < 0.0f) return;
    const float frac = p.frac > 1.0f ? 1.0f : p.frac;
    static const int kBorder[3][3] = {{40, 125, 75}, {35, 125, 255}, {230, 95, 5}};
    static const int kFill[3][3] = {{155, 255, 190}, {110, 170, 255}, {245, 140, 70}};
    const int ri = race_index(ctx.cat, ctx.world.unit(sel).catalog_id,
                              sel < pass.layout.unit_type.size() ? pass.layout.unit_type[sel]
                                                             : std::string());
    const int rc = ri < 0 || ri > 2 ? 0 : ri;
    int border[3] = {kBorder[rc][0], kBorder[rc][1], kBorder[rc][2]};
    int fill[3] = {kFill[rc][0], kFill[rc][1], kFill[rc][2]};
    if (ctx.store) {
        hud_console_color(*ctx.store, rc, "StandardProgressBorder", border);
        hud_console_color(*ctx.store, rc, "StandardProgressFill", fill);
    }
    pen.solid(pb.x0, pb.y0, pb.x1, pb.y1, border);
    if (ctx.store && ctx.cat && !p.subject.empty()) {
        const HudRect bt = hud_progress_button_rect(pen.view_w, pen.view_h, &pass.console);
        if (bt.w() > 0 && bt.h() > 0)
            if (auto ic = ctx.cat->button_icon(p.subject); ic && !ic->empty())
                pen.icon(icons.get(*ctx.store, ic->c_str()), bt.x0, bt.y0, bt.x1, bt.y1);
    }
    const float kFillInset = 0.03125f;
    const int ix = int(float(pb.w()) * kFillInset + 0.5f);
    const int iy = int(float(pb.h()) * kFillInset + 0.5f);
    const int fx0 = pb.x0 + ix, fy0 = pb.y0 + iy, fy1 = pb.y1 - iy;
    const int fw = int(float(pb.w() - 2 * ix) * frac + 0.5f);
    pen.solid(fx0, fy0, fx0 + fw, fy1, fill);
}

void HudView::draw_resource_icons(const MatchContext& ctx, HudPass& pass) {
    if (ctx.cfg.human_player < 0 || !ctx.store || !ctx.cat || !pass.console.authored || !pass.console.authored->resource_icons_ok) return;
    const HudPen& pen = pass.pen;
    const int rr = pass.race;
    const char* suffix = rr == 1 ? "_Prot" : rr == 2 ? "_Zerg" : "_Terr";
    const char* kTokens[3] = {"@@UI/ResourceIcon0", "@@UI/ResourceIcon1",
                              "@@UI/ResourceFrameSupplyIcon"};
    const HudAuthoredRects::R* kRects[3] = {&pass.console.authored->resource_icon[0],
                                            &pass.console.authored->resource_icon[1],
                                            &pass.console.authored->supply_icon};
    const double sc = pass.scale();
    for (int i = 0; i < 3; ++i) {
        const HudAuthoredRects::R& q = *kRects[i];
        if (!q.ok()) continue;
        if ((i < 2 && pass.presentation.resources_hidden) || (i == 2 && pass.presentation.supply_hidden)) continue;
        std::string path = ctx.cat->resolve_asset(std::string(kTokens[i]) + suffix);
        if (i < 2 && !OMC_ENV_ONCE("OMC_RESOURCE_ICON_PLATES")) {
            const std::string bare = ctx.cat->resolve_asset(std::string(i == 0 ? "@@UI/ResourceIconNoBackground0" : "@@UI/ResourceIconNoBackground1") + suffix);
            if (!bare.empty() && bare[0] != '@' && icons.get(*ctx.store, bare.c_str()).ok()) path = bare;
        }
        if (path.empty() || path[0] == '@') continue;
        pen.icon(icons.get(*ctx.store, path.c_str()), int(q.x0 * sc + 0.5),
                  int(q.y0 * sc + 0.5), int(q.x1 * sc + 0.5), int(q.y1 * sc + 0.5));
    }
}

std::string HudView::harvest_text(const MatchContext& ctx, const HarvestSpot& hl, std::string& icon_ref, std::size_t& value_at) const {
    const char* key = hl.res == 0 ? "UI/HarvesterCountMinerals" : "UI/HarvesterCountVespene";
    std::string text = "Workers: %current%/%ideal%";
    value_at = std::string::npos;
    if (const std::string* s = ctx.cat->strings().find(key)) {
        text.clear();
        for (std::size_t i = 0; i < s->size();) {
            if ((*s)[i] == '<') {
                const std::size_t e = s->find('>', i);
                if (e == std::string::npos) break;
                const std::string tag = s->substr(i, e - i + 1);
                if (value_at == std::string::npos && tag.compare(0, 3, "<c ") == 0 &&
                    tag.find("%colorValue%") != std::string::npos)
                    value_at = text.size();
                const std::size_t p = tag.find("path=\"");
                if (tag.compare(0, 4, "<img") == 0 && p != std::string::npos) {
                    const std::size_t q = tag.find('"', p + 6);
                    if (q != std::string::npos) icon_ref = tag.substr(p + 6, q - p - 6);
                }
                i = e + 1;
            } else {
                text.push_back((*s)[i++]);
            }
        }
    }
    auto subst = [&](const char* tok, int v) {
        const std::size_t p = text.find(tok);
        if (p != std::string::npos) text.replace(p, std::strlen(tok), std::to_string(v));
    };
    subst("%current%", hl.cur);
    subst("%ideal%", hl.ideal);
    while (!text.empty() && text.front() == ' ') {
        text.erase(text.begin());
        if (value_at != std::string::npos && value_at > 0) --value_at;
    }
    return text;
}

void HudView::draw_harvest_label(const MatchContext& ctx, HudPass& pass, const HarvestSpot& hl, int fpx, const std::string& hsfx) {
    const HudPen& pen = pass.pen;
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    std::vector<std::uint8_t>& out = pen.out;
    const double hsc = pass.scale();
    std::string icon_ref;
    std::size_t value_at = std::string::npos;
    const std::string text = harvest_text(ctx, hl, icon_ref, value_at);
    static const bool kHarvestColorOld = std::getenv("OMC_HARVEST_COLOR_OLD") != nullptr;
    if (kHarvestColorOld || value_at > text.size()) value_at = text.size();
    const std::string prefix = text.substr(0, value_at), value = text.substr(value_at);
    const bool over = hl.cur > hl.ideal && !kHarvestColorOld;
    const std::uint8_t vr = over ? 167 : 232, vg = over ? 57 : 232, vb = over ? 78 : 232;
    std::string icon_path;
    if (!icon_ref.empty()) {
        icon_path = ctx.cat->resolve_asset(icon_ref, hsfx);
        if (!icon_path.empty() && icon_path[0] == '@') icon_path.clear();
    }
    const int isz = icon_path.empty() ? 0 : int(20.0 * hsc + 0.5);
    const int gap = isz > 0 ? int(6.0 * hsc + 0.5) : 0, pad = int(6.0 * hsc + 0.5);
    const int tw = draw::text_w(text, 1);
    const int w = pad + isz + gap + tw + pad, h = std::max(isz, fpx) + int(8.0 * hsc + 0.5);
    const int x0 = hl.sx - w / 2, y0 = hl.sy + h / 2;
    static const bool kPlateOpaque = std::getenv("OMC_HARVEST_PLATE_OPAQUE") != nullptr;
    for (int y = std::max(0, y0); y < std::min(int(view_h), y0 + h); ++y)
        for (int x = std::max(0, x0); x < std::min(int(view_w), x0 + w); ++x) {
            if (hud_covers_point(view_w, view_h, &pass.console, float(x), float(y))) continue;
            const std::size_t di = (std::size_t(y) * view_w + std::size_t(x)) * 4;
            if (out[di + 3] == 0 && !kPlateOpaque) {
                out[di] = out[di + 1] = out[di + 2] = 0;
                out[di + 3] = 102;
                continue;
            }
            for (int c = 0; c < 3; ++c) out[di + c] = std::uint8_t(out[di + c] / 2);
            out[di + 3] = 255;
        }
    HudHarvestLabel rec;
    rec.resource = hl.res;
    rec.current = hl.cur;
    rec.ideal = hl.ideal;
    rec.prefix = prefix;
    rec.value = value;
    rec.value_rgb[0] = vr;
    rec.value_rgb[1] = vg;
    rec.value_rgb[2] = vb;
    rec.rect = {x0, y0, x0 + w, y0 + h};
    if (y0 >= 0 && y0 + h < int(view_h) && !hud_covers_point(view_w, view_h, &pass.console, float(hl.sx), float(y0 + h))) {
        if (isz > 0)
            pen.icon(icons.get(*ctx.store, icon_path.c_str()), x0 + pad, y0 + (h - isz) / 2, x0 + pad + isz, y0 + (h - isz) / 2 + isz);
        const int tx = x0 + pad + isz + gap, ty = y0 + (h - fpx) / 2 - int(2.5 * hsc + 0.5);
        if (!prefix.empty()) pen.text(tx, ty, prefix, 1, 232, 232, 232);
        if (!value.empty())
            pen.text(tx + (prefix.empty() ? 0 : draw::text_w(prefix, 1)), ty, value, 1, vr, vg, vb);
        rec.drawn = true;
    }
    harvest_labels.push_back(std::move(rec));
}

void HudView::draw_harvest_labels(const MatchContext& ctx, HudPass& pass, const std::vector<HarvestSpot>& spots) {
    if (spots.empty() || !ctx.store || !ctx.cat) return;
    const double hsc = pass.scale();
    const std::string hsfx = ui::layout_race_suffix(pass.console.race);
    const int saved_px = draw::forced_font_px();
    const int fpx = std::max(6, int(16.0 * hsc + 0.5));
    draw::set_forced_font_px(fpx);
    const LabelLook tag_look = look(ctx, "TextTag", int(pass.console.race));
    const FaceScope harvest_face(OMC_ENV_ONCE("OMC_HARVEST_LABEL_DEFAULT_FACE")
                                     ? nullptr
                                     : style_face(ctx, tag_look.set && !tag_look.font.empty() ? tag_look.font : std::string("UI/Fonts/EurostileExt-Reg.otf")));
    const ShadowScope harvest_shadow(tag_look, hsc);
    for (const HarvestSpot& spot : spots) draw_harvest_label(ctx, pass, spot, fpx, hsfx);
    draw::set_forced_font_px(saved_px);
}

}
