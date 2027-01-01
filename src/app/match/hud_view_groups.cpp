#include "match_internal.hpp"

namespace omc::app {

namespace {

constexpr float kGroupW = 82.0f, kGroupH = 64.0f;

}

std::string HudView::group_button_art(const MatchContext& ctx, HudPass& pass) {
    const std::string race_sfx = ui::layout_race_suffix(pass.console.race);
    std::string normal =
        ctx.cat->resolve_asset("@@@UI/Game_Console_Buttons_ControlGroup_Normal", race_sfx, race_sfx);
    if (normal.empty() || normal[0] == '@') {
        const int hr2 = pass.race;
        const std::string skinned = std::string("Assets/Textures/ui_console_controlgroupbutton_normal_") +
                                    (hr2 == 1 ? "defaultprotoss" : hr2 == 2 ? "defaultzerg" : "defaultterran") + ".dds";
        if (icons.get(*ctx.store, skinned.c_str()).ok()) normal = skinned;
    }
    if (normal.empty() || normal[0] == '@')
        normal = ctx.cat->resolve_asset("@@UI/ControlGroupButtonNormal", race_sfx);
    return !normal.empty() && normal[0] != '@' ? normal : std::string();
}

void HudView::draw_group_index(const MatchContext& ctx, HudPass& pass, const char* index, float bx, float by) {
    const HudPen& pen = pass.pen;
    const double sc = pass.scale();
    const LabelLook il = look(ctx, authored ? authored->style_group_index : std::string(),
        pass.race);
    const FaceScope index_face(style_face(ctx, il.font));
    const ShadowScope index_shadow(il, sc);
    pen.text(int((bx + kGroupW * 0.5f) * sc + 0.5) - draw::text_w(index, 1) / 2,
                   int((by + kGroupH - 6.0f - 20.0f) * sc + 0.5), index, 1,
                   il.set ? il.r : 200, il.set ? il.g : 208, il.set ? il.b : 220);
}

void HudView::draw_group_count(const MatchContext& ctx, HudPass& pass, const char* count, float bx, float by) {
    const HudPen& pen = pass.pen;
    const double sc = pass.scale();
    const LabelLook cl = look(ctx, authored ? authored->style_group_count : std::string(),
        pass.race);
    static const bool kCountStyleOld = std::getenv("OMC_GROUP_COUNT_STYLE_OLD") != nullptr;
    if (kCountStyleOld || !cl.set || cl.height <= 0) {
        pen.text(int((bx + 44.0f) * sc + 0.5),
                       int((by + 10.0f) * sc + 0.5), count, 2, cl.set ? cl.r : 230,
                       cl.set ? cl.g : 232, cl.set ? cl.b : 236);
    } else {
        const FaceScope count_face(style_face(ctx, cl.font));
        const ShadowScope count_shadow(cl, sc);
        const int saved_cpx = draw::forced_font_px();
        const int cfpx = std::max(6, int(double(cl.height) * sc + 0.5));
        draw::set_forced_font_px(cfpx);
        static const bool kCountPosOld = std::getenv("OMC_GROUP_COUNT_POS_OLD") != nullptr;
        const HudAuthoredRects::R* cbox = authored && authored->group_count_box.ok() ? &authored->group_count_box : nullptr;
        if (!kCountPosOld && cbox) {
            const int ccx = int((bx + (cbox->x0 + cbox->x1) * 0.5f) * sc + 0.5), ccy = int((by + (cbox->y0 + cbox->y1) * 0.5f) * sc + 0.5);
            pen.text(ccx - draw::text_w(count, 1) / 2, ccy - cfpx / 2, count, 1, cl.r, cl.g, cl.b);
        } else {
            pen.text(int((bx + 44.0f) * sc + 0.5), int((by + 10.0f) * sc + 0.5), count, 1, cl.r, cl.g, cl.b);
        }
        draw::set_forced_font_px(saved_cpx);
    }
}

void HudView::draw_control_groups(const MatchContext& ctx, HudPass& pass) {
    group_buttons.clear();
    empty_group_tab = HudRect{0, 0, 0, 0};
    empty_group_slot = 1;
    if (ctx.cfg.human_player < 0 || !ctx.store || !ctx.cat || !pass.console.authored || pass.presentation.hides(UiFrame::ControlGroups) ||
        !pass.console.authored->control_group.ok())
        return;
    const HudPen& pen = pass.pen;
    const double sc = pass.scale();
    const HudAuthoredRects::R& panel = pass.console.authored->control_group;
    const std::string normal = group_button_art(ctx, pass);
    const bool have_normal = !normal.empty();
    const float step = kGroupW - 6.0f;
    float bx = panel.x0;
    const float by = panel.y1 - kGroupH;
    const int order[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 0};
    bool any_group = false;
    for (int slot : order)
        if (!pass.groups.recall(slot).empty()) any_group = true;
    const bool bare_tab = !any_group && !OMC_ENV_ONCE("OMC_NO_EMPTY_GROUP_TAB");
    const bool offer = !touch_groups_old() && pass.content.selection_owned > 0 && !OMC_ENV_ONCE("OMC_NO_EMPTY_GROUP_TAB");
    if (offer)
        for (int k = 9; k >= 0; --k)
            if (pass.groups.recall(order[k]).empty()) empty_group_slot = order[k];
    for (int slot : order) {
        const std::vector<std::uint32_t> ids = pass.groups.recall(slot);
        if (ids.empty() && (bare_tab || offer) && slot == empty_group_slot && !(offer && empty_group_tab.w() > 0)) {
            if (offer && bx + kGroupW > panel.x1 + 0.5f) break;
            const int rx0 = int(bx * sc + 0.5), ry0 = int(by * sc + 0.5), rx1 = int((bx + kGroupW) * sc + 0.5), ry1 = int((by + kGroupH) * sc + 0.5);
            if (have_normal) pen.icon(icons.get(*ctx.store, normal.c_str()), rx0, ry0, rx1, ry1);
            empty_group_tab = HudRect{rx0, ry0, rx1, ry1};
            draw_group_index(ctx, pass, std::to_string(slot).c_str(), bx, by);
            if (offer) bx += step;
            continue;
        }
        if (ids.empty()) continue;
        if (bx + kGroupW > panel.x1 + 0.5f) break;
        HudGroupButton b;
        b.slot = slot;
        b.count = int(ids.size());
        b.rect = {int(bx * sc + 0.5), int(by * sc + 0.5), int((bx + kGroupW) * sc + 0.5), int((by + kGroupH) * sc + 0.5)};
        const std::uint32_t lead = ids.front();
        if (lead < ctx.world.units().size()) {
            b.unit = ctx.world.units()[lead].catalog_id;
            if (auto ic = ctx.cat->button_icon(b.unit)) b.icon = *ic;
        }
        if (have_normal) pen.icon(icons.get(*ctx.store, normal.c_str()), b.rect.x0, b.rect.y0, b.rect.x1, b.rect.y1);
        if (!b.icon.empty())
            pen.icon(icons.get(*ctx.store, b.icon.c_str()), int((bx + 9.0f) * sc + 0.5), int((by + 9.0f) * sc + 0.5),
                      int((bx + 37.0f) * sc + 0.5), int((by + 37.0f) * sc + 0.5));
        char count[16];
        std::snprintf(count, sizeof count, "%d", b.count);
        draw_group_count(ctx, pass, count, bx, by);
        char index[4];
        std::snprintf(index, sizeof index, "%d", slot);
        draw_group_index(ctx, pass, index, bx, by);
        group_buttons.push_back(std::move(b));
        bx += step;
    }
}

void HudView::draw_alerts(const MatchContext& ctx, HudPass& pass) {
    pass.lap.lap("ov.groups");
    alert_items.clear();
    if (pass.alert_panel && !pass.alerts_off) {
        const HudPen& pen = pass.pen;
        const std::uint32_t view_h = pen.view_h;
        const double sc = double(view_h) / double(ref_height());
        const HudAuthoredRects::R& panel = authored->alert;
        const float item_h = 52.0f;
        const int fit = int((panel.y1 - panel.y0) / item_h);
        const std::vector<HudMessage>& all = pass.messages.all();
        int drawn = 0;
        for (auto it = all.rbegin(); it != all.rend() && drawn < fit; ++it) {
            if (it->zone != MsgZone::Alert) continue;
            const float iy = panel.y0 + float(drawn) * item_h;
            HudAlertItem item;
            item.text = it->text;
            if (it->count > 1) item.text += " x" + std::to_string(it->count);
            item.icon = it->icon;
            item.ttl = it->ttl;
            item.has_target = it->has_target;
            item.tx = it->tx;
            item.ty = it->ty;
            item.rect = {int(panel.x0 * sc + 0.5), int(iy * sc + 0.5), int(panel.x1 * sc + 0.5), int((iy + item_h) * sc + 0.5)};
            const float ix = panel.x0 + 10.0f, icy = iy + item_h * 0.5f;
            if (!item.icon.empty())
                pen.icon(icons.get(*ctx.store, item.icon.c_str()), int(ix * sc + 0.5), int((icy - 24.0f) * sc + 0.5),
                          int((ix + 48.0f) * sc + 0.5), int((icy + 24.0f) * sc + 0.5));
            pen.text(int((ix + 48.0f + 10.0f) * sc + 0.5), int((icy - 6.0f) * sc + 0.5), item.text.c_str(), 1, 230, 232, 236);
            alert_items.push_back(std::move(item));
            ++drawn;
        }
    }
    pass.lap.lap("ov.alerts");
}

void HudView::draw_page_buttons(const MatchContext& ctx, HudPass& pass) {
    const HudPen& pen = pass.pen;
    page_buttons.clear();
    const int group_pages = pass.group_pages;
    const int shown = (pass.group_pages < 1 && !pass.group_pane.empty() && !OMC_ENV_ONCE("OMC_NO_GROUP_PORTRAIT")) ? 1 : pass.group_pages;
    if ((group_pages > 1 || shown == 1) && ctx.store && ctx.cat && pass.console.authored && pass.console.authored->page_buttons_ok) {
        const double sc = pass.scale();
        const std::string normal = ctx.cat->resolve_asset("@@UI/GroupPageButtonNormal");
        const std::string hover = ctx.cat->resolve_asset("@@UI/GroupPageButtonHover");
        for (int p = 0; p < std::max(group_pages, shown); ++p) {
            const HudAuthoredRects::R& q = pass.console.authored->page_buttons[p];
            HudPageButton pb;
            pb.page = p;
            pb.rect = {int(q.x0 * sc + 0.5), int(q.y0 * sc + 0.5), int(q.x1 * sc + 0.5), int(q.y1 * sc + 0.5)};
            const std::string& img = p == group_page ? hover : normal;
            if (!img.empty() && img[0] != '@') {
                const IconAtlas::Icon& tab = icons.get(*ctx.store, img.c_str());
                if (tab.ok() && tab.h >= 2 && pb.rect.w() > 0 && pb.rect.h() > 0 && !OMC_ENV_ONCE("OMC_NO_GROUP_PORTRAIT")) {
                    int tc[3] = {40, 125, 75};
                    hud_console_color(*ctx.store, pass.console.race, "StandardBorder", tc);
                    pen.upper_half(tab, {pb.rect.x0, pb.rect.y0, pb.rect.x1, pb.rect.y1}, tc);
                } else {
                    pen.icon(tab, pb.rect.x0, pb.rect.y0, pb.rect.x1, pb.rect.y1);
                }
            }
            const std::string label = std::to_string(p + 1);
            pen.text((pb.rect.x0 + pb.rect.x1) / 2 - draw::text_w(label, 1) / 2,
                           (pb.rect.y0 + pb.rect.y1) / 2 - 6, label, 1, 220, 224, 232);
            page_buttons.push_back(pb);
        }
    }
    pass.lap.lap("ov.alerts_pages");
}

bool HudView::draw_group_wireframe(const MatchContext& ctx, HudPass& pass, const std::string& type, float glf, const HudRect& s) {
    const HudPen& pen = pass.pen;
    const std::string wf_name = ctx.cat->unit_wireframe_image(type).value_or(std::string());
    const IconAtlas::Icon& gwf = icons.get(*ctx.store, wf_name);
    if (wf_name.empty() || !gwf.ok()) return false;
    const int ghr = pass.race;
    const std::string cellp = std::string("Assets/Textures/ui_console_commandbutton_normal_") +
                              (ghr == 1 ? "defaultprotoss" : ghr == 2 ? "defaultzerg" : "defaultterran") + ".dds";
    bool framed = false;
    if (!OMC_ENV_ONCE("OMC_NO_GROUP_PORTRAIT")) {
        const std::string fpath = ctx.cat->resolve_asset("@@UI/ButtonBorderQueueActiveNormal", ui::layout_race_suffix(pass.console.race));
        const IconAtlas::Icon* ft = (!fpath.empty() && fpath[0] != '@') ? &icons.get(*ctx.store, fpath.c_str()) : nullptr;
        if (ft && ft->ok() && ft->h >= 2 && s.w() > 0 && s.h() > 0) {
            int fc[3] = {155, 255, 190};
            hud_console_color(*ctx.store, pass.console.race, "StandardButtonIcon", fc);
            pen.upper_half(*ft, s, fc);
            framed = true;
        }
    }
    if (!framed) pen.icon(icons.get(*ctx.store, cellp.c_str()), s.x0, s.y0, s.x1, s.y1);
    float tr = 0.0f, tg = 1.0f, tb = 0.0f;
    if (glf <= 0.3f) { tr = 0.88f; tg = 0.29f; tb = 0.24f; }
    else if (glf <= 0.6f) { tr = 0.90f; tg = 0.82f; tb = 0.27f; }
    const bool mask = ctx.cat->unit_race_index(type) != 2;
    const int inset = framed ? std::max(1, s.w() / 20) : std::max(2, s.w() / 10);
    pen.tinted(gwf, s.x0 + inset, s.y0 + inset, s.x1 - inset, s.y1 - inset,
                     mask ? tr : 1.0f, mask ? tg : 1.0f, mask ? tb : 1.0f);
    return true;
}

void HudView::draw_group_pane(const MatchContext& ctx, HudPass& pass) {
    if (pass.group_pane.empty() || !ctx.store) return;
    const HudPen& pen = pass.pen;
    const auto& groups = pass.armed.groups;
    const std::size_t lead = groups.active < groups.subgroups.size() ? groups.active : 0;
    const std::size_t n_active = groups.subgroups.empty() ? pass.group_pane.size() : groups.subgroups[lead].units.size();
    for (std::size_t i = 0; i < pass.group_pane.size(); ++i) {
        const HudRect s = hud_group_slot(pen.view_w, pen.view_h, int(i), &pass.console);
        if (s.w() <= 0) continue;
        const std::uint32_t id = pass.group_pane[i];
        const sim::Unit& gu = ctx.world.unit(id);
        const float life = gu.hp_max.raw() > 0 ? float(gu.hp.to_double() / gu.hp_max.to_double()) : 1.0f;
        if (pass.cell_art && ctx.cat && draw_group_wireframe(ctx, pass, gu.catalog_id, life, s)) continue;
        pen.wash(s, 22, 28, 40);
        const std::string& tok =
            id < pass.layout.unit_type.size() ? pass.layout.unit_type[id] : std::string();
        if (ctx.cat && !tok.empty())
            if (auto ic = ctx.cat->button_icon(tok))
                if (!ic->empty())
                    pen.icon(icons.get(*ctx.store, ic->c_str()), s.x0 + 1, s.y0 + 1, s.x1 - 1,
                              s.y1 - 1);
        const float lf = life < 0 ? 0 : (life > 1 ? 1 : life);
        std::uint8_t lr = 70, lg = 220, lb = 90;
        if (lf <= 0.3f) { lr = 225; lg = 75; lb = 60; }
        else if (lf <= 0.6f) { lr = 230; lg = 210; lb = 70; }
        pen.bar(s, lf, lr, lg, lb);
        const bool active = i < n_active;
        pen.box(s.x0, s.y0, s.x1, s.y1, active ? 150 : 60, active ? 175 : 70, active ? 215 : 88);
    }
}

void HudView::draw_behaviors(const MatchContext& ctx, HudPass& pass) {
    pass.lap.lap("ov.group_pane");
    if (pass.info_off || !ctx.store || !ctx.cat || pass.single == sim::kNoTarget || !ctx.world.unit(pass.single).alive) return;
    const HudPen& pen = pass.pen;
    std::vector<std::uint32_t> shown;
    int slot = 0;
    for (const sim::BehaviorInstance& bi : ctx.world.unit(pass.single).behaviors) {
        if (slot >= 6) break;
        if (!bi.src || bi.innate || std::find(shown.begin(), shown.end(), bi.src) != shown.end()) continue;
        shown.push_back(bi.src);
        const std::string& bid = pass.rules.behavior_id_of_tag(ctx, bi.src);
        if (bid.empty()) continue;
        const auto ic = ctx.cat->behavior_info_icon(bid);
        if (!ic || ic->empty()) continue;
        const HudRect s = hud_behavior_slot(pen.view_w, pen.view_h, slot, &pass.console);
        if (s.w() <= 0) break;
        pen.icon(icons.get(*ctx.store, ic->c_str()), s.x0, s.y0, s.x1, s.y1);
        ++slot;
    }
}

}
