#include "omc/app/shell_glue_skin.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

#include "omc/app/shell_retail.hpp"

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
    const float k = float(ui.view_h()) / RetailGlue::kRefH;
    float fit = 1.0f;
    if (kind != ButtonKind::Menu && !label.empty()) {
        const float avail = float(r.w() - ui.px(12.0f));
        const float tw = rg_.text_width(kind == ButtonKind::Ghost ? label : upper(label), style, k) * k;
        if (tw > avail && avail > 0.0f) fit = avail / tw;
    }
    const std::string text = kind == ButtonKind::Menu || fit < 1.0f ? std::string() : label;
    if (rg_.paint_template_at(tpl, to_ui(r), *out, ui.view_w(), ui.view_h(), text, look) <= 0) return 0;
    if (fit < 1.0f) {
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
