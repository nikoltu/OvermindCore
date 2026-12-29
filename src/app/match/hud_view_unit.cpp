#include "match_internal.hpp"

namespace omc::app {

namespace {

constexpr double kPaneShadowLead = 0.145;
constexpr int kPaneLeadRefH = 720;

bool literal_text() {
    static const bool on = std::getenv("OMC_PANE_TEXT_LITERAL_OLD") != nullptr;
    return on;
}

void life_rgb(float f, int& r, int& g, int& b) {
    if (f > 0.6f) { r = 70; g = 220; b = 90; }
    else if (f > 0.3f) { r = 230; g = 210; b = 70; }
    else { r = 225; g = 75; b = 60; }
}

void vital_life_rgb(double lf, int& vr, int& vg, int& vb) {
    if (OMC_ENV_ONCE("OMC_VITAL_ROWS_FIXED")) life_rgb(float(lf), vr, vg, vb);
    else if (lf >= 0.75) { vr = 22; vg = 229; vb = 0; }
    else if (lf >= 0.5) { vr = 229; vg = 221; vb = 0; }
    else if (lf >= 0.25) { vr = 229; vg = 129; vb = 0; }
    else { vr = 208; vg = 34; vb = 0; }
}

void draw_life_bar(const HudPen& pen, const HudUnitPane& pane, float hpf) {
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    std::vector<std::uint8_t>& out = pen.out;
    int r = 0, g = 0, b = 0;
    life_rgb(hpf, r, g, b);
    const int fill_x1 = pane.life_bar.x0 + int((pane.life_bar.x1 - pane.life_bar.x0) * hpf + 0.5f);
    for (int y = pane.life_bar.y0; y < pane.life_bar.y1; ++y)
        for (int x = pane.life_bar.x0; x < pane.life_bar.x1; ++x) {
            if (x < 0 || y < 0 || x >= int(view_w) || y >= int(view_h)) continue;
            const std::size_t di = (std::size_t(y) * view_w + std::size_t(x)) * 4;
            const bool edge = y == pane.life_bar.y0 || y == pane.life_bar.y1 - 1 || x == pane.life_bar.x0 || x == pane.life_bar.x1 - 1;
            const bool filled = x < fill_x1;
            const int cr = edge ? 30 : filled ? r : 18, cg = edge ? 34 : filled ? g : 20, cb = edge ? 40 : filled ? b : 26;
            out[di] = std::uint8_t(cr); out[di + 1] = std::uint8_t(cg); out[di + 2] = std::uint8_t(cb); out[di + 3] = 255;
        }
}

const WireMask& wire_mask(std::unordered_map<std::uint64_t, WireMask>& cache, const formats::Model* m,
                          int W, int H) {
    auto it = cache.find(model_cache_key(m));
    if (it != cache.end() && it->second.w == W && it->second.h == H) return it->second;
    WireMask wm; wm.w = W; wm.h = H; wm.cov.assign(std::size_t(W) * H, 0);
    if (m && m->vertex_count > 2 && !m->positions.empty()) {
        float mnx = 1e30f, mxx = -1e30f, mnz = 1e30f, mxz = -1e30f;
        for (std::uint32_t i = 0; i < m->vertex_count; ++i) {
            const float x = m->positions[3 * i], z = m->positions[3 * i + 2];
            mnx = x < mnx ? x : mnx; mxx = x > mxx ? x : mxx;
            mnz = z < mnz ? z : mnz; mxz = z > mxz ? z : mxz;
        }
        const float spanx = std::max(mxx - mnx, 1e-3f), spanz = std::max(mxz - mnz, 1e-3f);
        const float availW = W * 0.84f, availH = H * 0.84f;
        const float s = std::min(availW / spanx, availH / spanz);
        const float ox = (W - spanx * s) * 0.5f, oy = (H - spanz * s) * 0.5f;
        auto proj = [&](std::uint32_t i, float& sx, float& sy) {
            sx = ox + (m->positions[3 * i] - mnx) * s;
            sy = oy + (mxz - m->positions[3 * i + 2]) * s;
        };
        auto raster = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
            if (a >= m->vertex_count || b >= m->vertex_count || c >= m->vertex_count) return;
            float ax, ay, bx, by, cx, cy;
            proj(a, ax, ay); proj(b, bx, by); proj(c, cx, cy);
            int x0 = std::max(0, int(std::floor(std::min(ax, std::min(bx, cx)))));
            int x1 = std::min(W - 1, int(std::ceil(std::max(ax, std::max(bx, cx)))));
            int y0 = std::max(0, int(std::floor(std::min(ay, std::min(by, cy)))));
            int y1 = std::min(H - 1, int(std::ceil(std::max(ay, std::max(by, cy)))));
            const float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
            if (std::fabs(area) < 1e-6f) return;
            for (int y = y0; y <= y1; ++y)
                for (int x = x0; x <= x1; ++x) {
                    const float px = x + 0.5f, py = y + 0.5f;
                    const float w0 = ((bx - px) * (cy - py) - (by - py) * (cx - px)) / area;
                    const float w1 = ((cx - px) * (ay - py) - (cy - py) * (ax - px)) / area;
                    const float w2 = 1.0f - w0 - w1;
                    if (w0 >= -0.001f && w1 >= -0.001f && w2 >= -0.001f)
                        wm.cov[std::size_t(y) * W + x] = 255;
                }
        };
        for (const formats::M3Region& r : m->regions) {
            const std::uint32_t end = r.first_index + r.num_indices;
            for (std::uint32_t k = r.first_index; k + 2 < end && k + 2 < m->indices.size(); k += 3)
                raster(m->indices[k] + r.first_vertex, m->indices[k + 1] + r.first_vertex,
                       m->indices[k + 2] + r.first_vertex);
        }
    }
    WireMask& slot = cache[model_cache_key(m)];
    slot = std::move(wm);
    return slot;
}

void draw_shield_edge(const HudPen& pen, const WireMask& msk, int mx0, int my0) {
    const std::uint32_t view_w = pen.view_w, view_h = pen.view_h;
    std::vector<std::uint8_t>& out = pen.out;
    for (int y = 0; y < msk.h; ++y)
        for (int x = 0; x < msk.w; ++x) {
            if (!msk.cov[std::size_t(y) * msk.w + x]) continue;
            const bool edge =
                x == 0 || y == 0 || x == msk.w - 1 || y == msk.h - 1 ||
                !msk.cov[std::size_t(y) * msk.w + (x - 1)] ||
                !msk.cov[std::size_t(y) * msk.w + (x + 1)] ||
                !msk.cov[std::size_t(y - 1) * msk.w + x] ||
                !msk.cov[std::size_t(y + 1) * msk.w + x];
            if (!edge) continue;
            const int px = mx0 + x, py = my0 + y;
            if (px < 0 || py < 0 || px >= int(view_w) || py >= int(view_h)) continue;
            std::size_t di = (std::size_t(py) * view_w + px) * 4;
            out[di] = 90; out[di + 1] = 160; out[di + 2] = 255; out[di + 3] = 255;
        }
}

}

int HudView::PaneText::centred_x(int w, int em_px) const {
    if (!solved) return (x0 + x1) / 2 - w / 2;
    static const bool kLeadEmOld = std::getenv("OMC_PANE_LEAD_EM_OLD") != nullptr;
    const double lead_scale = kLeadEmOld ? 1.0 : double(kPaneLeadRefH) / double(view_h);
    return int(std::floor(centre - 0.5 * double(w) - kPaneShadowLead * double(em_px) * lead_scale + 0.5));
}

void HudView::draw_vitals(const MatchContext& ctx, HudPass& pass, const UnitLook& u) {
    const HudPen& pen = pass.pen;
    const sim::Unit& su = ctx.world.unit(u.id);
    const HudAuthoredRects* ar = pass.console.authored;
    const LabelLook vl = look(ctx, ar->style_vital, pass.race);
    const double vsc = pass.scale();
    struct Row { const HudAuthoredRects::R& rect; double cur, max; };
    const Row rows[3] = {{ar->vital_shield, su.shields.to_double(), su.shields_max.to_double()},
                         {ar->vital_life, su.hp.to_double(), su.hp_max.to_double()},
                         {ar->vital_energy, su.energy.to_double(), su.energy_max.to_double()}};
    const bool vital_shuffle = !OMC_ENV_ONCE("OMC_VITAL_ROWS_FIXED");
    int vital_slot = 0;
    for (const Row& row : rows) {
        if (row.max <= 0.0 || !row.rect.ok()) continue;
        const HudAuthoredRects::R& place = (vital_shuffle && rows[vital_slot].rect.ok()) ? rows[vital_slot].rect : row.rect;
        ++vital_slot;
        const HudRect lr{int(place.x0 * vsc + 0.5), int(place.y0 * vsc + 0.5),
                         int(place.x1 * vsc + 0.5), int(place.y1 * vsc + 0.5)};
        if (lr.w() <= 0 || lr.h() <= 0) continue;
        char vt[48];
        static const bool vital_no_gap = std::getenv("OMC_VITAL_NO_GAP") != nullptr;
        std::snprintf(vt, sizeof(vt), vital_no_gap ? "%d/%d" : "%d/ %d", int(row.cur + 0.5), int(row.max + 0.5));
        static const bool vital_whole_px = std::getenv("OMC_VITAL_WHOLE_PX") != nullptr;
        draw::set_forced_font_px(vital_whole_px ? int(14.0 * vsc + 0.5) : render::OverlayFont::fractional(14.0 * vsc));
        const FaceScope vital_face(style_face(ctx, vl.font));
        const int vw = draw::text_w(vt, 1);
        const int vx = (!vl.set || vl.centred) ? lr.x0 + (lr.w() - vw) / 2 : lr.x0;
        const int vy = lr.y0 + std::max(0, (lr.h() - ui::kFontH) / 2);
        if (OMC_ENV_ONCE("OMC_LABEL_FACE_TRACE") && &row == &rows[1])
            std::fprintf(stderr, "[labelface] vital rect %d %d %d %d text y %d px %d\n", lr.x0, lr.y0, lr.x1, lr.y1, vy, int(14.0 * vsc + 0.5));
        int vr = vl.set ? vl.r : 220, vg = vl.set ? vl.g : 226, vb = vl.set ? vl.b : 235;
        if (&row == &rows[1]) vital_life_rgb(row.max > 0.0 ? row.cur / row.max : 1.0, vr, vg, vb);
        draw::text_shadow_off() = !vital_whole_px;
        pen.text(vx, vy, vt, 1, vr, vg, vb);
        draw::text_shadow_off() = false;
        draw::set_forced_font_px(pass.forced_px);
    }
}

void HudView::draw_unit_name(const MatchContext& ctx, HudPass& pass, const PaneText& text, const HudUnitPane& pane) {
    const HudPen& pen = pass.pen;
    const double sc = text.sc;
    const LabelLook nl = look(ctx, authored ? authored->style_unit_name : std::string(), pass.race);
    const int name_y = int((pass.console.authored->info.y0 + 10.0f) * sc + 0.5);
    draw::set_forced_font_px(int((!literal_text() && nl.set && nl.height > 0 ? double(nl.height) : 24.0) * sc + 0.5));
    {
        static const bool kNameFaceOld = std::getenv("OMC_NAME_LABEL_FACE_OLD") != nullptr;
        const FaceScope name_face(kNameFaceOld ? nullptr : style_face(ctx, nl.font));
        const ShadowScope name_shadow(nl, sc);
        const int name_w = draw::text_w(pane.name, 1);
        const int name_x = std::max(text.x0, text.centred_x(name_w, draw::forced_font_px()));
        pen.text(name_x, name_y, pane.name.c_str(), 1,
                       nl.set ? nl.r : 230, nl.set ? nl.g : 232, nl.set ? nl.b : 236);
    }
    draw::set_forced_font_px(pass.forced_px);
}

void HudView::draw_unit_info(const MatchContext& ctx, HudPass& pass, const UnitLook& u, const PaneText& text, HudUnitPane& pane) {
    const HudPen& pen = pass.pen;
    const sim::Unit& su = ctx.world.unit(u.id);
    char info[96];
    const int armor_v = int(su.armor.to_double() + 0.5);
    const int armor_l = int(su.armor_level.to_double() + 0.5);
    std::string armor_word = "Armor";
    if (ctx.cat)
        if (auto an = ctx.cat->unit_life_armor_name(su.catalog_id)) armor_word = std::move(*an);
    if (armor_l > 0)
        std::snprintf(info, sizeof info, "%s %d (+%d)", armor_word.c_str(), armor_v, armor_l);
    else
        std::snprintf(info, sizeof info, "%s %d", armor_word.c_str(), armor_v);
    pane.info = info;
    const LabelLook fl = look(ctx, authored ? authored->style_unit_info : std::string(),
        pass.race);
    if (OMC_ENV_ONCE("OMC_PANE_LIFE_BAR"))
        pen.text(pane.life_bar.x1 + 8, pane.life_bar.y0,
                       pane.info.c_str(), 1, fl.set ? fl.r : 210, fl.set ? fl.g : 214,
                       fl.set ? fl.b : 220);
    if (!(su.attributes & sim::kAttrStructure) && ctx.cat && pass.queue.empty()) draw_unit_kills(ctx, pass, u, text, fl, pane);
}

void HudView::draw_unit_kills(const MatchContext& ctx, HudPass& pass, const UnitLook& u, const PaneText& text, const LabelLook& fl,
                              HudUnitPane& pane) {
    const HudPen& pen = pass.pen;
    const int race = u.race;
    const double sc = text.sc;
    const HudAuthoredRects::R& ip = pass.console.authored->info;
    const std::string* ks = ctx.cat->strings().find("e_gameUIStringKillsColon");
    const std::string* rs = ctx.cat->strings().find("e_gameUIStringRankColon");
    const char* rsfx = race == 1 ? "Prot" : race == 2 ? "Zerg" : "Terr";
    const std::string* rn = app::kill_rank_name(*ctx.cat, ctx.world.unit(u.id).catalog_id, pass.content.lead_kills, rsfx);
    const std::string lab[2] = {ks ? *ks : std::string("Kills: "), rs ? *rs : std::string("Rank: ")};
    const std::string val[2] = {std::to_string(pass.content.lead_kills), rn ? *rn : std::string()};
    pane.kills_line = lab[0] + val[0];
    if (!val[1].empty()) pane.rank_line = lab[1] + val[1];
    if (!literal_text() && fl.set) {
        pane.label_rgb[0] = fl.r;
        pane.label_rgb[1] = fl.g;
        pane.label_rgb[2] = fl.b;
    }
    const FaceScope info_scope(style_face(ctx, fl.font));
    const ShadowScope info_shadow(fl, sc);
    const int ifpx = std::max(6, int((fl.height > 0 ? double(fl.height) : 16.0) * sc + 0.5));
    draw::set_forced_font_px(ifpx);
    const int bottom = int((ip.y0 + 110.0f) * sc + 0.5);
    for (int li = 0; li < 2; ++li) {
        if (li == 1 && val[1].empty()) continue;
        const int lw = draw::text_w(lab[li], 1), vw = draw::text_w(val[li], 1);
        const int lx = text.centred_x(lw + vw, ifpx);
        static const bool info_low = std::getenv("OMC_PANE_INFO_LOW") != nullptr;
        const int ly = bottom - ifpx - (info_low ? 2 : 2 + int(5.0 * sc + 0.5)) - (li == 0 ? int(20.0 * sc + 0.5) : 0);
        if (!literal_text() && fl.set)
            pen.text(lx, ly, lab[li].c_str(), 1, fl.r, fl.g, fl.b);
        else
            pen.text(lx, ly, lab[li].c_str(), 1, race == 1 ? 110 : race == 2 ? 245 : 155,
                           race == 1 ? 170 : race == 2 ? 140 : 255, race == 1 ? 255 : race == 2 ? 70 : 190);
        const int vg = info_low ? 236 : 255;
        pen.text(lx + lw, ly, val[li].c_str(), 1, vg, info_low ? 238 : 255, info_low ? 240 : 255);
    }
    draw::set_forced_font_px(pass.forced_px);
}

void HudView::draw_unit_type(const MatchContext& ctx, HudPass& pass, const UnitLook& u, const PaneText& text, HudUnitPane& pane) {
    const HudPen& pen = pass.pen;
    const double sc = text.sc;
    const HudAuthoredRects::R& ip = pass.console.authored->info;
    if (!literal_text() && ctx.cat) {
        for (const std::string& a : pass.attributes) {
            if (!pane.type.empty()) pane.type += " - ";
            pane.type += a;
        }
    } else {
        static const std::pair<std::uint32_t, const char*> kAttr[] = {
            {sim::kAttrLight, "Light"}, {sim::kAttrArmored, "Armored"}, {sim::kAttrBiological, "Biological"},
            {sim::kAttrMechanical, "Mechanical"}, {sim::kAttrMassive, "Massive"}, {sim::kAttrPsionic, "Psionic"},
            {sim::kAttrStructure, "Structure"}};
        for (const auto& [bit, label] : kAttr)
            if (ctx.world.unit(u.id).attributes & bit) {
                if (!pane.type.empty()) pane.type += " - ";
                pane.type += label;
            }
    }
    if (pane.type.empty() || !pass.queue.empty()) return;
    const LabelLook tl = look(ctx, authored ? authored->style_unit_type : std::string(),
        pass.race);
    draw::set_forced_font_px(int((!literal_text() && tl.set && tl.height > 0 ? double(tl.height) : 18.0) * sc + 0.5));
    const auto* body_face = draw::active_font();
    if (!literal_text()) {
        if (!tl.font.empty())
            if (const render::OverlayFont* hf = style_face(ctx, tl.font)) draw::set_active_font(hf);
    } else if (const render::OverlayFont* hf = style_face(ctx, tl.font.empty() ? std::string("UI/Fonts/Eurostile-Bol.otf") : tl.font)) {
        draw::set_active_font(hf);
    }
    const ShadowScope type_shadow(tl, sc);
    const int type_w = draw::text_w(pane.type, 1);
    const int type_x = (tl.set && tl.centred) ? std::max(text.x0, text.centred_x(type_w, draw::forced_font_px())) : text.x0;
    pen.text(type_x, int((ip.y0 + 176.0f) * sc + 0.5),
                   pane.type.c_str(), 1, tl.set ? tl.r : 190, tl.set ? tl.g : 196,
                   tl.set ? tl.b : 208);
    draw::set_active_font(body_face);
    draw::set_forced_font_px(pass.forced_px);
}

void HudView::draw_unit_text(const MatchContext& ctx, HudPass& pass, const UnitLook& u) {
    const HudAuthoredRects::R& ip = pass.console.authored->info;
    const HudAuthoredRects::R& upr = pass.console.authored->unit_pane;
    static const bool kCentreOld = std::getenv("OMC_PANE_TEXT_CENTRE_OLD") != nullptr;
    const double sc = pass.scale();
    HudUnitPane pane;
    pane.name = u.name;
    pane.pane = {int(ip.x0 * sc + 0.5), int(ip.y0 * sc + 0.5), int(ip.x1 * sc + 0.5), int(ip.y1 * sc + 0.5)};
    PaneText text;
    text.sc = sc;
    text.view_h = pass.pen.view_h;
    text.solved = !kCentreOld && upr.ok();
    text.x0 = text.solved ? int(upr.x0 * sc + 0.5) : int((ip.x1 - 402.0f) * sc + 0.5);
    text.x1 = text.solved ? int(upr.x1 * sc + 0.5) : pane.pane.x1;
    text.centre = text.solved ? 0.5 * double(upr.x0 + upr.x1) * sc : 0.0;
    draw_unit_name(ctx, pass, text, pane);
    const float bar_top = ip.y0 + 10.0f + 26.0f;
    pane.life_bar = {int(ip.x0 * sc + 0.5), int(bar_top * sc + 0.5), int((ip.x0 + 128.0f) * sc + 0.5), int((bar_top + 16.0f) * sc + 0.5)};
    pane.life_frac = u.life;
    if (OMC_ENV_ONCE("OMC_PANE_LIFE_BAR")) draw_life_bar(pass.pen, pane, u.life);
    draw_unit_info(ctx, pass, u, text, pane);
    draw_unit_type(ctx, pass, u, text, pane);
    unit_pane = std::move(pane);
}

bool HudView::draw_unit_wireframe(const MatchContext& ctx, HudPass& pass, const UnitLook& u) {
    const sim::Unit& su = ctx.world.unit(u.id);
    if (!ctx.store || su.catalog_id.empty()) return false;
    const HudPen& pen = pass.pen;
    const int race = u.race;
    std::string wf_name;
    if (ctx.cat)
        if (auto image = ctx.cat->unit_wireframe_image(su.catalog_id)) wf_name = *image;
    if (wf_name.empty()) {
        static const char* const kRaceTok[3] = {"terran", "protoss", "zerg"};
        std::string unit_tok = su.catalog_id;
        for (char& c : unit_tok) c = char(std::tolower((unsigned char)c));
        wf_name = std::string("wireframe-") +
                  kRaceTok[race < 0 || race > 2 ? 0 : race] + "-" + unit_tok;
    }
    const IconAtlas::Icon& wf = icons.get(*ctx.store, wf_name);
    if (!wf.ok()) return false;
    const HudRect wr = hud_unit_wireframe_rect(pen.view_w, pen.view_h, &pass.console);
    const HudRect dst = wr.w() > 0 ? wr : HudRect{u.panel.x0 + 4, u.panel.y0 + 12, u.panel.x0 + u.panel.w() - 4, u.panel.y0 + u.panel.h() - 4};
    const bool greyscale_mask = race != 2;
    pen.tinted(wf, dst.x0, dst.y0, dst.x1, dst.y1,
                     greyscale_mask ? 0.0f : 1.0f, 1.0f,
                     greyscale_mask ? 0.0f : 1.0f);
    return true;
}

void HudView::draw_unit_mask(const MatchContext& ctx, HudPass& pass, const UnitLook& u, const formats::Model& model) {
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    std::vector<std::uint8_t>& out = pass.pen.out;
    const int race = u.race;
    const float hpf = u.life;
    const WireMask& msk = wire_mask(wire_masks_, &model, u.panel.w() - 8, u.panel.h() - 16);
    const int mx0 = u.panel.x0 + 4, my0 = u.panel.y0 + 12;
    int r, g, b; life_rgb(hpf, r, g, b);
    for (int y = 0; y < msk.h; ++y)
        for (int x = 0; x < msk.w; ++x) {
            if (!msk.cov[std::size_t(y) * msk.w + x]) continue;
            int cr = r, cg = g, cb = b;
            if (race == 2) {
                const float f = hpf * (0.65f + 0.35f * (1.0f - float(y) / std::max(1, msk.h)));
                life_rgb(f, cr, cg, cb);
            }
            const int px = mx0 + x, py = my0 + y;
            if (px < 0 || py < 0 || px >= int(view_w) || py >= int(view_h)) continue;
            std::size_t di = (std::size_t(py) * view_w + px) * 4;
            out[di] = std::uint8_t(cr); out[di + 1] = std::uint8_t(cg);
            out[di + 2] = std::uint8_t(cb); out[di + 3] = 255;
        }
    if (race == 1 && ctx.world.unit(u.id).shields.raw() > 0) draw_shield_edge(pass.pen, msk, mx0, my0);
}

void HudView::draw_unit(const MatchContext& ctx, HudPass& pass) {
    if (pass.info_off || ctx.cfg.human_player < 0 || pass.own_single == sim::kNoTarget) return;
    const HudPen& pen = pass.pen;
    const sim::Unit& su = ctx.world.unit(pass.own_single);
    UnitLook u;
    u.id = pass.own_single;
    const std::string tok = u.id < pass.layout.unit_type.size() ? pass.layout.unit_type[u.id] : "";
    u.race = race_index(ctx.cat, su.catalog_id, tok);
    const float life = su.hp_max.raw() > 0 ? float(su.hp.to_double() / su.hp_max.to_double()) : 1.0f;
    u.life = life < 0 ? 0 : (life > 1 ? 1 : life);
    u.panel = hud_unit_panel_rect(pen.view_w, pen.view_h, &pass.console);
    u.name = tok;
    if (ctx.cat)
        if (auto nm = ctx.cat->unit_display_name(su.catalog_id)) u.name = std::move(*nm);
    if (!u.name.empty() && !pass.unit_pane) pen.text(u.panel.x0 + 3, u.panel.y0 + 2, u.name, 1, 200, 208, 220);
    if (pass.console.authored) draw_vitals(ctx, pass, u);
    if (pass.unit_pane) draw_unit_text(ctx, pass, u);
    if (OMC_ENV_ONCE("OMC_PORTRAIT_TRACE"))
        std::fprintf(stderr, "portrait: unit_pane %d models %d store %d rect ok %d (%.1f %.1f %.1f %.1f) renderer %d unit %s\n", int(pass.unit_pane),
                     int(ctx.models != nullptr), int(ctx.store != nullptr), int(pass.console.authored && pass.console.authored->portrait.ok()),
                     pass.console.authored ? double(pass.console.authored->portrait.x0) : 0.0, pass.console.authored ? double(pass.console.authored->portrait.y0) : 0.0,
                     pass.console.authored ? double(pass.console.authored->portrait.x1) : 0.0, pass.console.authored ? double(pass.console.authored->portrait.y1) : 0.0,
                     int(bool(portrait_renderer)), su.catalog_id.c_str());
    if (pass.unit_pane) draw_portrait(ctx, pass, su.catalog_id);
    const formats::Model* model = u.id < pass.driver.actors.size() ? pass.driver.actors[u.id].model : nullptr;
    if (!draw_unit_wireframe(ctx, pass, u) && model) draw_unit_mask(ctx, pass, u, *model);
}

}
