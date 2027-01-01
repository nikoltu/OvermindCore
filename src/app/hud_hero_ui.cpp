#include "omc/app/hud_hero_ui.hpp"

#include <algorithm>
#include <string>

#include "omc/app/hud_mission_ui.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/ui_hotkeys.hpp"
#include "omc/data/catalog.hpp"

namespace omc::app {

using namespace hero_hud;

HudRect hero_button_rect(std::uint32_t view_w, std::uint32_t view_h, int index) {
    HudRect r;
    r.x0 = int(view_w) - mission_hud_px(view_h, kButtonFromRight);
    r.y0 = mission_hud_px(view_h, kButtonY) - index * mission_hud_px(view_h, kButtonStackStep);
    r.x1 = r.x0 + mission_hud_px(view_h, kButtonW);
    r.y1 = r.y0 + mission_hud_px(view_h, kButtonH);
    return r;
}

HudRect hero_life_rect(std::uint32_t view_h, const HudRect& button) {
    HudRect r = button;
    r.y0 = button.y1 + mission_hud_px(view_h, kLifeBarGap);
    r.y1 = r.y0 + std::max(3, mission_hud_px(view_h, kLifeBarH));
    return r;
}

HudRect hero_button_touch_rect(std::uint32_t view_w, std::uint32_t view_h, const HudRect& button) {
    const int gap = mission_hud_px(view_h, kButtonStackStep) - button.h();
    HudRect r = button;
    r.x0 -= gap;
    r.x1 = int(view_w);
    r.y1 = hero_life_rect(view_h, button).y1;
    r.y0 = r.y1 - button.h() - gap;
    return r;
}

static bool in_round(const HudRect& r, int radius, int x, int y) {
    if (x < r.x0 || y < r.y0 || x >= r.x1 || y >= r.y1) return false;
    const int cx = std::max(r.x0 + radius, std::min(r.x1 - 1 - radius, x)), cy = std::max(r.y0 + radius, std::min(r.y1 - 1 - radius, y));
    const int dx = x - cx, dy = y - cy;
    return dx * dx + dy * dy <= radius * radius;
}

void hero_button_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const HudRect& r,
                      const IconAtlas::Icon* icon, const char* key, float life, bool lit) {
    const int border = std::max(1, mission_hud_px(view_h, kButtonBorder));
    const int radius = mission_hud_px(view_h, kButtonRadius);
    const HudRect in{r.x0 + border, r.y0 + border, r.x1 - border, r.y1 - border};
    std::vector<std::uint8_t> face(std::size_t(std::max(0, r.w())) * std::size_t(std::max(0, r.h())) * 4, 0);
    draw::fill(face, r.w(), r.h(), 0, 0, r.w(), r.h(), kInsideRgb[0], kInsideRgb[1], kInsideRgb[2], 255);
    if (icon && icon->ok())
        draw::blit_fit(face, r.w(), r.h(), border, border, r.w() - border, r.h() - border, icon->rgba.data(), icon->w, icon->h, draw::Fit::Cover);
    const std::uint8_t* edge = lit ? kBorderLitRgb : kBorderRgb;
    for (int y = r.y0; y < r.y1; ++y)
        for (int x = r.x0; x < r.x1; ++x) {
            if (!in_round(r, radius, x, y)) continue;
            const std::uint8_t* p = in_round(in, std::max(0, radius - border), x, y)
                                        ? &face[(std::size_t(y - r.y0) * std::size_t(r.w()) + std::size_t(x - r.x0)) * 4]
                                        : edge;
            draw::px(out, view_w, view_h, x, y, p[0], p[1], p[2], 255);
        }
    if (key && *key)
        draw::text_em(out, view_w, view_h, r.x0 + mission_hud_px(view_h, kKeyDx), r.y0 + mission_hud_px(view_h, kKeyDy), key,
                      std::max(8, mission_hud_px(view_h, kKeyTextSize)), 0.0f, kKeyRgb[0], kKeyRgb[1], kKeyRgb[2]);
    const HudRect bar = hero_life_rect(view_h, r);
    draw::fill(out, view_w, view_h, bar.x0, bar.y0, bar.x1, bar.y1, kLifeBackRgb[0], kLifeBackRgb[1], kLifeBackRgb[2], 255);
    const int full = bar.w() - 2, fill = std::max(1, int(float(full) * std::clamp(life, 0.0f, 1.0f) + 0.5f));
    draw::fill(out, view_w, view_h, bar.x0 + 1, bar.y0 + 1, bar.x0 + 1 + fill, bar.y1 - 1, kLifeRgb[0], kLifeRgb[1], kLifeRgb[2], 255);
}

void hero_cells_draw(std::vector<std::uint8_t>& out, std::uint32_t view_w, std::uint32_t view_h, const ConsolePanel* console,
                     const std::vector<bool>& heroes) {
    if (hud_switch_set("OMC_HERO_CELL_OLD")) return;
    const int border = std::max(2, mission_hud_px(view_h, kCellBorder));
    for (std::size_t i = 0; i < heroes.size(); ++i) {
        if (!heroes[i]) continue;
        const HudRect s = hud_group_slot(view_w, view_h, int(i), console);
        for (int k = 0; k < border && s.w() > 2 * k && s.h() > 2 * k; ++k)
            draw::box(out, view_w, view_h, s.x0 + k, s.y0 + k, s.x1 - k, s.y1 - k, kCellRgb[0], kCellRgb[1], kCellRgb[2]);
    }
}

static std::optional<std::string> hero_icon_name(const data::Catalog& cat, const std::string& unit) {
    static const bool old = hud_switch_set("OMC_HERO_ICON_OLD");
    if (!old)
        if (auto own = cat.unit_hero_icon(unit)) return own;
    return cat.button_icon(unit);
}

bool MeleeGame::unit_is_hero(const sim::Unit& u) {
    if (const auto it = hero_types_.find(u.catalog_id); it != hero_types_.end()) return it->second;
    if (!cat_ || !cat_->find("CUnit", u.catalog_id)) return false;
    bool hero = false;
    for (const core::XmlNode& n : cat_->resolved("CUnit", u.catalog_id))
        if (n.name == "FlagArray" && n.attr_or("index", "") == "Hero") hero = n.attr_or("value", "1") != "0";
    hero_types_[u.catalog_id] = hero;
    return hero;
}

void MeleeGame::own_heroes(std::vector<std::uint32_t>& ids) {
    ids.clear();
    if (cfg_.human_player < 0 || hud_switch_set("OMC_HERO_BUTTON_OLD")) return;
    for (const sim::Unit& u : world_.units()) {
        if (!u.alive || u.player != cfg_.human_player || !unit_is_hero(u)) continue;
        ids.push_back(u.id);
        if (ids.size() == std::size_t(kHudHeroButtons)) return;
    }
}

bool MeleeGame::select_hero(std::size_t index) {
    if (index >= hud_heroes_.size()) return false;
    const std::uint32_t id = hud_heroes_[index];
    if (id >= world_.units().size()) return false;
    const sim::Unit& u = world_.unit(id);
    if (!u.alive || u.hidden || (u.loaded && world_.cargo_hidden())) return false;
    set_selection({id});
    if (take_double_tap(kHeroTapSlot + int(id))) {
        const float x = float(u.x.to_double()), y = float(u.y.to_double());
        camera_.control.focus = {x, y, ground_z_at(x, y)};
    }
    return true;
}

void MeleeGame::hero_buttons_refresh(std::uint32_t view_w, std::uint32_t view_h) {
    if (hud_heroes_ms_ != clock_ms_ || hud_heroes_units_ != world_.units().size()) {
        own_heroes(hud_heroes_);
        hud_heroes_ms_ = clock_ms_;
        hud_heroes_units_ = world_.units().size();
    } else {
        hud_heroes_.erase(std::remove_if(hud_heroes_.begin(), hud_heroes_.end(),
                                         [this](std::uint32_t id) {
                                             const sim::Unit& u = world_.unit(id);
                                             return !u.alive || u.player != cfg_.human_player;
                                         }),
                          hud_heroes_.end());
    }
    if (mission_view_.presentation.console_hidden || mission_view_.presentation.hides(UiFrame::Heroes)) return;
    for (std::size_t i = 0; i < hud_heroes_.size(); ++i) {
        HudButton b;
        b.id = HudButtonId(int(HudButtonId::Hero0) + int(i));
        b.rect = hero_button_rect(view_w - std::uint32_t(hud_.edges.right), view_h, int(i));
        if (pointer_.touch_on) b.hit = hero_button_touch_rect(view_w, view_h, b.rect);
        hud_buttons_.add(b);
    }
}

void MeleeGame::hero_buttons_draw(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    for (std::size_t i = 0; i < hud_heroes_.size(); ++i) {
        const HudButton* b = hud_buttons_.find(HudButtonId(int(HudButtonId::Hero0) + int(i)));
        if (!b) continue;
        const sim::Unit& u = world_.unit(hud_heroes_[i]);
        const IconAtlas::Icon* icon = nullptr;
        if (cat_ && ui_store_)
            if (const auto name = hero_icon_name(*cat_, u.catalog_id); name && !name->empty()) icon = &icons_.get(*ui_store_, name->c_str());
        const float life = u.hp_max.raw() > 0 ? float(u.hp.to_double() / u.hp_max.to_double()) : 1.0f;
        hero_button_draw(out, view_w, view_h, b->rect, icon, hero_key(i).c_str(), life, hud_buttons_.look(*b) != HudLook::Normal);
    }
}

std::string MeleeGame::hero_key(std::size_t index) const {
    const std::string* spec = cat_ ? cat_->hotkeys().find("UI/Hotkey/HeroSelect" + std::to_string(index)) : nullptr;
    if (spec) return spec->substr(0, spec->find(','));
    return index == 0 ? kHotkey : "";
}

void MeleeGame::hero_hotkey(const render::InputState& in) {
    for (std::size_t i = 0; i < hud_heroes_.size(); ++i) {
        const std::string name = "HeroSelect" + std::to_string(i);
        const bool named = cat_ && cat_->hotkeys().find("UI/Hotkey/" + name);
        if (named ? ui_hotkey_fires(cat_->hotkeys(), name.c_str(), in) : i == 0 && hotkey_spec_fires(kHotkey, in)) {
            select_hero(i);
            return;
        }
    }
}

}
