#include "omc/app/graphics_locks.hpp"
#include "omc/app/shell_glue_skin.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

#include "omc/app/shell_retail.hpp"
#include "omc/app/ui_repaint.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/menu_layers.hpp"

namespace omc::app::shell {

namespace {

ui::Rect to_ui(Rect r) { return ui::Rect{float(r.x0), float(r.y0), float(r.w()), float(r.h())}; }

std::string upper(std::string s) {
    for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

}

bool GlueSkin::label_old() {
    static const bool old = std::getenv("OMC_SKIN_LABEL_OLD") != nullptr;
    return old;
}

bool GlueSkin::switched_off() {
    static const bool off = std::getenv("OMC_GLUE_SKIN_OLD") != nullptr;
    return off;
}

bool GlueSkin::background(Ui& ui) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || !backdrop_ || GlueBackdrop::switched_off()) return false;
    const std::uint32_t w = ui.view_w(), h = ui.view_h();
    const Rect win = ui.window();
    const std::uint32_t fw = std::uint32_t(win.w()), fh = std::uint32_t(win.h());
    const GlueBackdrop::Frame* f = nullptr;
    {
        OMC_PROF_SCOPE("ui.backdrop");
        f = backdrop_(fw, fh);
    }
    if (render::menu_layers().on) return true;
    ui_repaint().note_backdrop(f, f ? f->t_ms : -1.0, f ? f->w : 0, f ? f->h : 0);
    if (!f || f->w != fw || f->h != fh || out->size() < f->rgba.size()) return false;
    OMC_PROF_SCOPE("ui.backdrop_copy");
    const ui::PaintRegion& pr = ui::paint_region();
    if (fw != w || fh != h) {
        const int x0 = std::max(pr.x0, win.x0), y0 = std::max(pr.y0, win.y0), x1 = std::min(pr.x1, win.x1), y1 = std::min(pr.y1, win.y1);
        for (int y = y0; y < y1 && x1 > x0; ++y) {
            const std::size_t from = (std::size_t(y - win.y0) * fw + std::size_t(x0 - win.x0)) * 4;
            std::copy_n(f->rgba.begin() + std::ptrdiff_t(from), std::size_t(x1 - x0) * 4, out->begin() + std::ptrdiff_t((std::size_t(y) * w + std::size_t(x0)) * 4));
        }
        return true;
    }
    const int x0 = std::max(pr.x0, 0), y0 = std::max(pr.y0, 0), x1 = std::min(pr.x1, int(w)), y1 = std::min(pr.y1, int(h));
    if (x0 == 0 && y0 == 0 && x1 == int(w) && y1 == int(h)) {
        std::copy(f->rgba.begin(), f->rgba.end(), out->begin());
        return true;
    }
    for (int y = y0; y < y1 && x1 > x0; ++y) {
        const std::size_t o = (std::size_t(y) * w + std::size_t(x0)) * 4;
        std::copy(f->rgba.begin() + std::ptrdiff_t(o), f->rgba.begin() + std::ptrdiff_t(o + std::size_t(x1 - x0) * 4), out->begin() + std::ptrdiff_t(o));
    }
    return true;
}

bool GlueSkin::panel(Ui& ui, Rect r) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || r.empty()) return false;
    return rg_.paint_template_at("StandardBattlenetTemplates/BattlenetStandardContentContainerTemplate", to_ui(r), *out, ui.view_w(), ui.view_h(),
                                 std::string(), ui::FrameLook{}) > 0;
}

int GlueSkin::button(Ui& ui, Rect r, const std::string& label, ButtonKind kind, float hover, bool pressed, bool enabled) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || r.empty()) return 0;
    const char* tpl = "StandardBattlenetTemplates/BattlenetStandardButtonTemplate";
    if (kind == ButtonKind::Primary) tpl = "StandardBattlenetTemplates/BattlenetAlternateButtonTemplate";
    else if (kind == ButtonKind::Ghost) tpl = "StandardBattlenetTemplates/BattlenetSmallButtonTemplate";
    else if (kind == ButtonKind::Menu) tpl = "StandardBattlenetTemplates/BattlenetMediumButtonTemplate";
    ui::FrameLook look;
    look.hover = hover;
    look.pressed = pressed;
    look.disabled = !enabled;
    if (label_old()) {
        const std::string text = kind == ButtonKind::Menu ? std::string() : upper(label);
        if (rg_.paint_template_at(tpl, to_ui(r), *out, ui.view_w(), ui.view_h(), text, look) <= 0) return 0;
        return kind == ButtonKind::Menu || label.empty() ? 1 : 2;
    }
    const char* style = kind == ButtonKind::Primary ? "BattlenetAlternateButton" : kind == ButtonKind::Ghost ? "BattlenetSmallButton" : "BattlenetStandardButton";
    const float k = RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH * ui.zoom();
    float fit = 1.0f;
    if (kind != ButtonKind::Menu && !label.empty()) {
        const float avail = float(r.w() - ui.px(ui.touch_row(0) > 0 ? 32.0f : 12.0f));
        const float tw = rg_.text_width(kind == ButtonKind::Ghost ? label : upper(label), style, k) * k;
        if (tw > avail && avail > 0.0f) fit = avail / tw;
        for (int i = 0; i < 12 && avail > 0.0f && rg_.text_width(kind == ButtonKind::Ghost ? label : upper(label), style, k * fit) * k * fit > avail; ++i) fit *= 0.95f;
    }
    const bool own = kind != ButtonKind::Menu && !label.empty() && (fit < 1.0f || ui.zoom() != 1.0f);
    const std::string text = kind == ButtonKind::Menu || own ? std::string() : label;
    if (rg_.paint_template_at(tpl, to_ui(r), *out, ui.view_w(), ui.view_h(), text, look) <= 0) return 0;
    if (own) {
        const int pad = ui.px(6.0f);
        rg_.draw_label(*out, ui.view_w(), ui.view_h(), r.x0 + pad, r.y0, r.x1 - pad, r.y1, label, style, k * fit, look, 1.0f);
        return 2;
    }
    if (kind == ButtonKind::Menu && !label.empty()) {
        const int x0 = r.x0 + ui.px(24.0f);
        const int tw = int(std::lround(rg_.text_width(upper(label), "BattlenetMediumButton", k) * k)) + 2;
        rg_.draw_label(*out, ui.view_w(), ui.view_h(), x0, r.y0, x0 + tw, r.y1, label, "BattlenetMediumButton", k, look, 1.0f);
    }
    return label.empty() ? 1 : 2;
}

const RetailGlue::ListGeom& GlueSkin::list_geom(const std::string& tpl) {
    static const bool old = std::getenv("OMC_GLUE_LIST_GEOM_OLD") != nullptr;
    const auto it = geoms_.find(tpl);
    if (it != geoms_.end() && !old) return it->second;
    if (geoms_.size() >= 64) geoms_.clear();
    return geoms_[tpl] = rg_.pulldown_list(tpl);
}

bool GlueSkin::pulldown_old() {
    static const bool old = std::getenv("OMC_GLUE_PULLDOWN_OLD") != nullptr;
    return old;
}

constexpr const char* kLobbyPulldown = "LobbyAttributePulldown/LobbyAttributePulldownTemplate";

bool GlueSkin::pulldown(Ui& ui, Rect r, const std::string& label, float hover, bool enabled) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || r.empty() || pulldown_old()) return false;
    const std::string tpl = ui.pulldown_template().empty() ? std::string(kLobbyPulldown) : ui.pulldown_template();
    const RetailGlue::ListGeom& lg = list_geom(tpl);
    const RetailGlue::Scene* s = rg_.scene(tpl, ui.view_w(), ui.view_h());
    const int ic = s ? rg_.find(*s, "ItemContainer") : -1;
    if (ic < 0) return false;
    const bool hov = enabled && hover > 0.5f;
    ui::FrameLook look;
    look.disabled = !enabled;
    const auto skip = [hov](const ui::SolvedFrame& f) {
        if (f.type == "ListBox") return true;
        const bool hover_art = f.name == "PulldownBackgroundHover" || f.name == "PulldownArrowHover";
        const bool normal_art = f.name == "PulldownBackground" || f.name == "PulldownArrow";
        return hov ? normal_art : hover_art;
    };
    if (rg_.paint_template_at(tpl, to_ui(r), *out, ui.view_w(), ui.view_h(), std::vector<std::pair<std::string, std::string>>{}, look, skip) <= 0) return false;
    const ui::Rect root = s->frames[0].rect, c = s->frames[std::size_t(ic)].rect;
    const float k = s->scale();
    const int x0 = r.x0 + int(std::lround((c.x - root.x) * k)), y0 = r.y0 + int(std::lround((c.y - root.y) * k));
    const int x1 = r.x1 - int(std::lround((root.x + root.w - c.x - c.w) * k)), y1 = r.y1 - int(std::lround((root.y + root.h - c.y - c.h) * k));
    rg_.set_warn_tint(ui.pulldown_warn());
    if (!label.empty() && x1 > x0 && y1 > y0) rg_.draw_label(*out, ui.view_w(), ui.view_h(), x0, y0, x1, y1, label, lg.value_style.empty() ? std::string("BattlenetSmallPulldown") : lg.value_style, k, look, 1.0f);
    rg_.set_warn_tint(false);
    return true;
}

bool GlueSkin::pulldown_geom(Ui& ui, PulldownGeom& g) {
    if (pulldown_old()) return false;
    const std::string tpl = ui.pulldown_template().empty() ? std::string(kLobbyPulldown) : ui.pulldown_template();
    const RetailGlue::ListGeom& lg = list_geom(tpl);
    if (!lg.ok) return false;
    g.tpl = tpl;
    const float k = RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH;
    const auto s = [k](float v) { return int(std::lround(v * k)); };
    g.item_h = std::max(1, s(lg.item_h));
    g.gap = s(lg.gap);
    g.top = s(lg.top);
    g.left = s(lg.left);
    g.bottom = s(lg.bottom);
    g.right = s(lg.right);
    return true;
}

bool GlueSkin::pulldown_menu(Ui& ui, Rect lr, const std::vector<std::string>& rows, const PulldownGeom& g, int sel, int hot) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || lr.empty() || pulldown_old()) return false;
    const RetailGlue::ListGeom& lg = list_geom(g.tpl.empty() ? std::string(kLobbyPulldown) : g.tpl);
    const std::string bg = lg.background.empty() ? std::string("StandardBattlenetTemplates/BattlenetPulldownMenuBackground") : lg.background;
    const std::string sel_art = lg.selected.empty() ? std::string("StandardBattlenetTemplates/BattlenetPulldownMenuSelected") : lg.selected;
    const std::string hot_art = lg.hover.empty() ? std::string("StandardBattlenetTemplates/BattlenetPulldownMenuHover") : lg.hover;
    const std::string row_style = lg.menu_style.empty() ? std::string("StandardPulldownMenu_Bnet") : lg.menu_style;
    if (rg_.paint_template_at(bg, to_ui(lr), *out, ui.view_w(), ui.view_h(), std::string(),
                              ui::FrameLook{}) <= 0)
        return false;
    const float k = RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH;
    const int inset = int(std::lround(10.0f * k));
    for (int i = 0; i < int(rows.size()); ++i) {
        const Rect row = g.row(lr, i);
        if (i == sel || i == hot)
            rg_.paint_template_at(i == sel ? sel_art : hot_art,
                                  to_ui(row), *out, ui.view_w(), ui.view_h(), std::string(), ui::FrameLook{});
        rg_.draw_label(*out, ui.view_w(), ui.view_h(), row.x0 + inset, row.y0, row.x1 - inset, row.y1, rows[std::size_t(i)], row_style, k,
                       ui::FrameLook{}, item_locked(ui.pulldown_locked(), i) ? 0.35f : 1.0f);
    }
    return true;
}

bool GlueSkin::item(Ui& ui, Rect r, bool selected, float hover) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out || r.empty()) return false;
    if (selected)
        rg_.paint_template_at("StandardBattlenetTemplates/BattlenetStandardListBoxItemSelectedImage", to_ui(r), *out, ui.view_w(), ui.view_h(), std::string(),
                              ui::FrameLook{});
    else if (hover > 0.0f)
        rg_.paint_template_at("StandardBattlenetTemplates/BattlenetStandardListBoxItemHoverImage", to_ui(r), *out, ui.view_w(), ui.view_h(), std::string(),
                              ui::FrameLook{});
    return true;
}

}
