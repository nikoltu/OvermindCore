#include "omc/app/store_window.hpp"

#include "omc/app/touch_reach.hpp"
#include "omc/platform/touch_gestures.hpp"
#include "omc/platform/touch_input.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

#include "omc/app/menu_ahead.hpp"
#include "omc/app/panel_label.hpp"
#include "omc/app/panel_tip.hpp"
#include "omc/app/window_fit.hpp"

namespace omc::app {

namespace {

using campaign::StoryAccess;
using campaign::StoryEntry;
using campaign::StoryKind;
using campaign::StoryNumber;
using campaign::StoryPanel;
using campaign::StoryPanels;
using campaign::StoryText;

constexpr const char* kTemplate = "PurchasePanel/PurchasePanelTemplate";
constexpr const char* kCloseText = "@UI/Close_Control";
constexpr const char *kOpenTint = "00ffff", *kChosenTint = "00ff00", *kTakenTint = "4b7c8d", *kDearTint = "ab3131";

std::string grouped(std::int64_t v) {
    std::string s = std::to_string(v < 0 ? -v : v);
    for (int at = int(s.size()) - 3; at > 0; at -= 3) s.insert(std::size_t(at), ",");
    return v < 0 ? "-" + s : s;
}

void tint(ui::Frame& f, const char* colour) { panel_put_layer(f, "LayerColor", colour); }

bool film_old() { return std::getenv("OMC_STORE_FILM_OLD") || WindowFilm::old(); }

constexpr const char *kBackView = "TechBackDrop", *kNoUnit = "InvisiblePylon";

bool blank(const std::string& picture) { return picture.empty() || picture.find("blank.") != std::string::npos; }

bool inside(const ui::Rect& r, float x, float y) { return r.w > 0.0f && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

}

bool StoreWindow::old() {
    const char* e = std::getenv("OMC_STORE_WINDOW_OLD");
    return e && *e && *e != '0';
}

std::string StoreWindow::film_of(const StoryPanels& model, std::int32_t item) {
    const StoryEntry* e = film_old() ? nullptr : model.find(item);
    return e ? e->text(StoryText::Film) : std::string();
}

const char* StoreWindow::tint_of(StoryAccess a, bool chosen) {
    if (chosen) return kChosenTint;
    if (a == StoryAccess::Open) return kOpenTint;
    const bool off = a == StoryAccess::Taken || ((a == StoryAccess::Locked || a == StoryAccess::ShutOut) && !std::getenv("OMC_STORE_LOCKED_OLD"));
    return off ? kTakenTint : kDearTint;
}

StoreWindowShelf StoreWindow::shelf(const StoryPanels& model) {
    StoreWindowShelf s;
    const std::int32_t chosen = model.selected_category(0);
    for (const std::int32_t id : model.visible_entries(0, StoryKind::Category)) {
        const StoryEntry* e = model.find(id);
        const std::string& name = e->text(StoryText::Place);
        auto it = std::find_if(s.tabs.begin(), s.tabs.end(), [&](const StoreWindowShelf::Tab& t) { return t.name == name; });
        if (it == s.tabs.end()) it = s.tabs.insert(s.tabs.end(), {name, model.extra(id, campaign::StoryExtra::Rank), {}});
        it->groups.push_back(id);
    }
    std::stable_sort(s.tabs.begin(), s.tabs.end(), [](const auto& a, const auto& b) { return a.slot < b.slot; });
    for (std::size_t i = 0; i < s.tabs.size(); ++i)
        if (std::find(s.tabs[i].groups.begin(), s.tabs[i].groups.end(), chosen) != s.tabs[i].groups.end()) s.open = int(i);
    const std::int32_t item = model.selected(0, StoryPanel::Store);
    if (const StoryEntry* e = model.find(item); e && e->kind == StoryKind::Item) s.item = item;
    return s;
}

void StoreWindow::close() {
    tapped_ = Hot{};
    down_ = false;
    pressed_ = hover_ = Hot{};
    tag_.clear();
    if (film_) film_->close();
    kept_.forget();
}

void StoreWindow::edit_group(RetailGlue& glue, ui::Frame& group, const StoryPanels& model, const StoreWindowShelf& shelf, std::int32_t id) {
    const StoryEntry* e = model.find(id);
    panel_put(group, "Visible", "true");
    panel_say(group, "NameLabel", panel_text(e->text(StoryText::Name)));
    const std::vector<std::int32_t> items = model.visible_entries(0, StoryKind::Item, id);
    const bool all = !items.empty() && std::all_of(items.begin(), items.end(), [&](std::int32_t i) { return model.access(0, i) == StoryAccess::Taken; });
    if (ui::Frame* border = panel_child(group, "BorderImage")) {
        panel_native_size(glue, *border, "@@UI/PurchasePanelGroupBorder", 2);
        tint(*border, all ? kTakenTint : kOpenTint);
    }
    if (ui::Frame* icon = panel_child(group, "IconImage")) {
        const std::string& file = e->text(StoryText::Image);
        if (blank(file)) panel_drop(group, "IconImage");
        else {
            panel_put_layer(*icon, "Texture", file);
            panel_native_size(glue, *icon, file, 1);
        }
    }
    for (int i = 0; i < kItems; ++i) {
        ui::Frame* slot = panel_child(group, "PurchaseItemFrame" + std::to_string(i));
        if (!slot) continue;
        if (std::size_t(i) >= items.size()) {
            panel_put(*slot, "Visible", "false");
            continue;
        }
        const std::int32_t item = items[std::size_t(i)];
        const char* colour = tint_of(model.access(0, item), item == shelf.item);
        panel_put(*slot, "Visible", "true");
        if (ui::Frame* icon = panel_child(*slot, "IconImage")) {
            const std::string& file = model.find(item)->text(StoryText::Image);
            panel_put_layer(*icon, "Texture", file);
            panel_native_size(glue, *icon, file, 1);
            tint(*icon, colour);
        }
        if (ui::Frame* button = panel_child(*slot, "Button"))
            for (const char* part : {"NormalImage", "HoverImage"})
                if (ui::Frame* art = panel_child(*button, part)) tint(*art, colour);
    }
}

void StoreWindow::edit(RetailGlue& glue, ui::Frame& root, const StoryPanels& model, const StoreWindowShelf& shelf) {
    panel_put(root, "Visible", "true");
    panel_drop(root, "PurchasePanelTooltip");
    if (ui::Frame* field = film_old() ? nullptr : panel_child(root, "MoviePortrait")) {
        panel_put(*field, "Visible", "true");
        field->children.clear();
    } else {
        panel_drop(root, "MoviePortrait");
    }
    const StoreWindowShelf::Tab* open = shelf.tabs.empty() ? nullptr : &shelf.tabs[std::size_t(shelf.open)];
    for (int i = 0; i < kTabs; ++i) {
        ui::Frame* tab = panel_child(root, "PurchaseCategoryFrame" + std::to_string(i));
        if (!tab) continue;
        const bool here = std::size_t(i) < shelf.tabs.size();
        panel_put(*tab, "Visible", here ? "true" : "false");
        if (ui::Frame* button = here ? panel_child(*tab, "Button") : nullptr) panel_say(*button, "ButtonLabel", panel_text(shelf.tabs[std::size_t(i)].name));
    }
    for (int i = 0; i < kGroups; ++i) {
        ui::Frame* group = panel_child(root, "PurchaseGroupFrame" + std::to_string(i));
        if (!group) continue;
        if (open && std::size_t(i) < open->groups.size()) edit_group(glue, *group, model, shelf, open->groups[std::size_t(i)]);
        else panel_put(*group, "Visible", "false");
    }
    const StoryEntry* item = model.find(shelf.item);
    panel_say(root, "NameLabel", item ? panel_text(item->text(StoryText::Name)) : std::string());
    panel_say(root, "DescriptionLabel", item ? panel_text(item->text(StoryText::Text)) : std::string());
    if (item) panel_drop(root, "NoSelectionLabel");
    ui::Frame* info = panel_child(root, "SelectionInfoFrame");
    if (!info) return;
    if (ui::Frame* credits = panel_child(*info, "CreditsLabel")) credits->type = "Label";
    panel_say(*info, "CreditsLabel", grouped(model.balance(0)));
    if (!item) {
        for (const char* name : {"CostBackgroundImage", "CostHeadingLabel", "CostLabel"}) panel_drop(*info, name);
        return;
    }
    const StoryAccess a = model.access(0, shelf.item);
    panel_say(*info, "CostLabel", a == StoryAccess::Taken ? "@UI/PurchasePanelAlreadyPurchased" : grouped(item->number(StoryNumber::Price)));
    if (a == StoryAccess::Taken) panel_drop(*info, "CostHeadingLabel");
}

std::vector<std::pair<int, std::string>> StoreWindow::models(const StoryPanels& model) {
    std::vector<std::pair<int, std::string>> out = {{int(PlanetPicture::Planet), kBackView}};
    const StoreWindowShelf now = shelf(model);
    if (now.tabs.empty()) return out;
    for (const std::int32_t of : now.tabs[std::size_t(now.open)].groups)
        if (const std::string& link = model.find(of)->text(StoryText::Model); !link.empty() && link != kNoUnit) out.push_back({int(PlanetPicture::Unit), link});
    return out;
}

bool StoreWindow::arrange(RetailGlue& glue, const StoryPanels& model, std::uint32_t w, std::uint32_t h) {
    try {
        return arrange_whole(glue, model, w, h);
    } catch (const MenuPending&) {
        if (!tag_.empty() && scene_.view_w == w && scene_.view_h == h) return true;
        down_ = true;
        throw;
    }
}

bool StoreWindow::arrange_whole(RetailGlue& glue, const StoryPanels& model, std::uint32_t w, std::uint32_t h) {
    if (!w || !h || !glue.ready()) return false;
    StoreWindowShelf next = shelf(model);
    const std::string tag = "store|" + std::to_string(model.revision()) + "|" + std::to_string(model.balance(0));
    const std::string sized = tag + "|" + RetailGlue::size_tag(w, h);
    if (sized == tag_ && !scene_.frames.empty()) return true;
    const RetailGlue::Scene* made = glue.window_scene(kTemplate, w, h, tag, [&]() -> RetailGlue::WindowEdit {
        return [model, next](RetailGlue& g, RetailGlue::Scene&, ui::Frame& root) { edit(g, root, model, next); };
    });
    if (!made || made->frames.empty()) return false;
    glue.need(*made);
    for (const StoreWindowShelf::Tab& t : next.tabs)
        for (const std::int32_t of : t.groups) {
            panel_tip_need(glue, model, of);
            for (const std::int32_t id : model.visible_entries(0, StoryKind::Item, of)) panel_tip_need(glue, model, id);
        }
    if (glue.find(*made, "BackgroundPortrait") >= 0) glue.need_model(int(PlanetPicture::Planet), kBackView);
    if (!next.tabs.empty() && glue.find(*made, "UnitModelFrame") >= 0)
        for (const std::int32_t of : next.tabs[std::size_t(next.open)].groups)
            if (const std::string& link = model.find(of)->text(StoryText::Model); link != kNoUnit) glue.need_model(int(PlanetPicture::Unit), link);
    glue.hold(tag_.empty());
    shelf_ = std::move(next);
    usable_ = shelf_.item && model.access(0, shelf_.item) == StoryAccess::Open;
    closable_ = model.closable(StoryPanel::Store);
    scene_ = *made;
    fill_sides(scene_);
    tag_ = sized;

    hots_.clear();
    shots_.clear();
    field_ = scene_.frames.size();
    std::vector<Hot> cards;
    const float k = scene_.scale();
    const StoreWindowShelf::Tab* open = shelf_.tabs.empty() ? nullptr : &shelf_.tabs[std::size_t(shelf_.open)];
    int tab = -1, group = -1, item = -1, tab_depth = 0, group_depth = 0, item_depth = 0;
    const auto number = [](const std::string& name, const char* stem) {
        const std::string s = stem;
        return name.size() == s.size() + 1 && name.compare(0, s.size(), s) == 0 ? name.back() - '0' : -1;
    };
    for (std::size_t i = 0; i < scene_.frames.size(); ++i) {
        ui::SolvedFrame& f = scene_.frames[i];
        const ui::Rect r{f.rect.x * k, f.rect.y * k, f.rect.w * k, f.rect.h * k};
        if (tab >= 0 && f.depth <= tab_depth) tab = -1;
        if (item >= 0 && f.depth <= item_depth) item = -1;
        if (group >= 0 && f.depth <= group_depth) group = item = -1;
        if (const int n = number(f.name, "PurchaseCategoryFrame"); n >= 0) {
            tab = n;
            tab_depth = f.depth;
        } else if (const int g = number(f.name, "PurchaseGroupFrame"); g >= 0) {
            group = g;
            group_depth = f.depth;
            if (open && std::size_t(g) < open->groups.size()) cards.push_back({r, Spot::Group, open->groups[std::size_t(g)], "GroupCard" + std::to_string(g), false});
        } else if (const int t = number(f.name, "PurchaseItemFrame"); t >= 0) {
            item = t;
            item_depth = f.depth;
        } else if (tab >= 0 && std::size_t(tab) < shelf_.tabs.size() && f.name == "Button") {
            f.name = "TabButton" + std::to_string(tab);
            hots_.push_back({r, Spot::Tab, shelf_.tabs[std::size_t(tab)].groups.front(), f.name, tab == shelf_.open});
        } else if (group >= 0 && open && std::size_t(group) < open->groups.size()) {
            const std::int32_t of = open->groups[std::size_t(group)];
            const std::vector<std::int32_t> items = model.visible_entries(0, StoryKind::Item, of);
            if (item >= 0 && std::size_t(item) < items.size() && f.name == "Button") {
                f.name = "ItemButton" + std::to_string(group) + "_" + std::to_string(item);
                hots_.push_back({r, Spot::Item, items[std::size_t(item)], f.name, items[std::size_t(item)] == shelf_.item});
            }
            if (item < 0 && f.name == "UnitModelFrame") shots_.push_back({i, PlanetPicture::Unit, model.find(of)->text(StoryText::Model)});
        } else if (f.name == "BackgroundPortrait") {
            shots_.push_back({i, PlanetPicture::Planet, kBackView});
        } else if (f.name == "MoviePortrait") {
            field_ = i;
            field_box_ = f.rect;
            scene_.props[i].has_color = false;
            scene_.props[i].layer[0].texture = kFilmRef;
        } else if (f.name == "PurchaseButton") {
            hots_.push_back({r, Spot::Buy, shelf_.item, f.name, false});
        } else if (f.name == "CloseButton") {
            hots_.push_back({r, Spot::Close, 0, f.name, false});
        }
    }
    hots_.insert(hots_.end(), cards.begin(), cards.end());
    for (std::size_t i = 0; i < shots_.size(); ++i) {
        const bool none = shots_[i].link.empty() || shots_[i].link == kNoUnit;
        scene_.props[shots_[i].frame].layer[0].texture = none ? std::string() : "@shot" + std::to_string(i);
        scene_.props[shots_[i].frame].has_color = false;
    }
    panel_grey_buttons(scene_, [&](const std::string& name) { return (name == "PurchaseButton" && !usable_) || (name == "CloseButton" && !closable_); });
    return true;
}

const StoreWindow::Hot* StoreWindow::under(float x, float y) const {
    for (const Hot& h : hots_)
        if (h.spot != Spot::Group && inside(h.rect, x, y)) return &h;
    if (const Hot* near = touch_nearest(hots_, x, y, touch_reach(scene_.view_h), [](const Hot& h) { return h.spot != Spot::Group; })) return near;
    for (const Hot& h : hots_)
        if (inside(h.rect, x, y)) return &h;
    return nullptr;
}

void StoreWindow::hold(const StoryPanels& model) {
    static const bool old = std::getenv("OMC_STORE_GROUP_HOLD_OLD") != nullptr;
    if (old || held_ || !down_ || !omc::platform::touch_mode_on() || touch_tips_old() || pressed_.spot != Spot::Item || pressed_.entry != hover_.entry || clock_ms_ - press_ms_ < omc::platform::TouchConfig{}.long_press_ms) return;
    const campaign::StoryEntry* item = model.find(pressed_.entry);
    if (!item || panel_tip_text(model, item->parent, true).empty()) return;
    held_ = true;
    tapped_ = Hot{};
    tapped_.spot = Spot::Group;
    tapped_.entry = item->parent;
}

StoreWindowAct StoreWindow::step(RetailGlue& glue, const StoryPanels& model, std::uint32_t w, std::uint32_t h, const PlanetWindowInput& in) {
    using Kind = StoreWindowAct::Kind;
    const bool fresh = tag_.empty();
    if (!arrange(glue, model, w, h)) return {};
    if (fresh && in.down && !window_held_old()) down_ = true;
    clock_ms_ = in.clock_ms;
    const Hot* at = under(in.x, in.y);
    hover_ = at ? *at : Hot{};
    x_ = in.x;
    y_ = in.y;
    const bool pressed = in.down && !down_, released = !in.down && down_;
    down_ = in.down;
    if (pressed) pressed_ = hover_, press_ms_ = in.clock_ms, held_ = false;
    hold(model);
    if (released) {
        const Hot was = std::exchange(pressed_, Hot{});
        if (std::exchange(held_, false)) return {};
        const Hot before = std::exchange(tapped_, Hot{});
        if (was.spot != hover_.spot || was.entry != hover_.entry) return {};
        if (!touch_tips_old() && (was.spot == Spot::Item || was.spot == Spot::Group) && (before.spot != was.spot || before.entry != was.entry) &&
            !panel_tip_text(model, was.entry, true).empty()) {
            tapped_ = was;
            return {};
        }
        switch (was.spot) {
            case Spot::Tab: return was.on ? StoreWindowAct{} : StoreWindowAct{Kind::Select, was.entry};
            case Spot::Item: return {Kind::Select, was.entry};
            case Spot::Buy: return usable_ ? StoreWindowAct{Kind::Buy, shelf_.item} : StoreWindowAct{};
            case Spot::Close: return closable_ ? StoreWindowAct{Kind::Close, 0} : StoreWindowAct{};
            default: return {};
        }
    }
    const std::string shut = glue.text("@UI/Close_Hotkey");
    const bool key = !shut.empty() && std::find(in.keys.begin(), in.keys.end(), shut) != in.keys.end();
    if ((in.escape || key) && closable_) return {Kind::Close, 0};
    if (in.enter && !window_keys_old() && usable_) return {Kind::Buy, shelf_.item};
    return {};
}

bool StoreWindow::paint(RetailGlue& glue, const StoryPanels& model, const PlanetPictures& pictures, std::vector<std::uint8_t>& out,
                        std::uint32_t w, std::uint32_t h) {
    if (!arrange(glue, model, w, h)) return false;
    const RetailGlue::AtOnce now(glue, true);
    const float k = scene_.scale();
    std::vector<ui::PaintImage> images(shots_.size());
    for (std::size_t i = 0; i < shots_.size(); ++i) {
        const ui::Rect& r = scene_.frames[shots_[i].frame].rect;
        if (pictures && !scene_.props[shots_[i].frame].layer[0].texture.empty())
            images[i] = pictures(shots_[i].kind, shots_[i].link, int(std::lround(r.w * k)), int(std::lround(r.h * k)));
    }
    const ui::PaintImage film = WindowFilm::play(film_, glue.storage(), film_sound_, shelf_.item, film_of(model, shelf_.item), clock_ms_);
    if (film.ok() && field_ < scene_.frames.size()) scene_.frames[field_].rect = WindowFilm::fitted(field_box_, float(film.w), float(film.h));
    const auto all = [&](std::vector<std::uint8_t>& to) {
        if (ui::paint_probe().on)
            for (std::size_t i = 0; i < images.size(); ++i) {
                if (!images[i].ok()) continue;
                ui::PaintHash id;
                id.every(images[i].rgba->data(), images[i].rgba->size());
                WindowFilm::note(glue.px_rect(scene_, int(shots_[i].frame)), id.h);
            }
        if (film.ok() && field_ < scene_.frames.size()) WindowFilm::note(glue.px_rect(scene_, int(field_)), film_->serial());
        draw(glue, model, images, film, to, w, h);
    };
    if (WindowFilm::old() || KeptPaint::canvas_old()) KeptPaint::black(out, w, h), all(out);
    else kept_.run_solid(out, w, h, all);
    return true;
}

void StoreWindow::draw(RetailGlue& glue, const StoryPanels& model, const std::vector<ui::PaintImage>& images, const ui::PaintImage& film,
                       std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) const {
    const float k = scene_.scale();
    ui::PaintTarget target;
    target.rgba = &out;
    target.w = w;
    target.h = h;
    ui::PaintEnv env;
    env.sx = env.sy = env.tex_scale = k;
    env.image = [&](const std::string& ref) {
        if (ref == kFilmRef) return film;
        if (ref.rfind("@shot", 0) == 0) return images[std::size_t(std::atoi(ref.c_str() + 5))];
        return panel_image(glue, ref);
    };
    env.skip = [](const ui::SolvedFrame& f) { return f.type == "BlurFrame" || f.type == "FlashFrame"; };
    env.look = [&](const std::string& owner) {
        ui::FrameLook look;
        look.hover = owner == hover_.owner ? 1.0f : 0.0f;
        look.pressed = pressed_.spot != Spot::None && owner == pressed_.owner && owner == hover_.owner;
        for (const Hot& hot : hots_)
            if (hot.on && hot.owner == owner) look.pressed = true;
        if (owner == "PurchaseButton") look.disabled = !usable_;
        if (owner == "CloseButton") look.disabled = !closable_;
        return look;
    };
    const std::string shut = glue.text(kCloseText);
    const int shut_hot = glue.hot_letter(kCloseText);
    const PanelCanvas canvas{out, w, h, k};
    env.label = [&](const ui::SolvedFrame& f, const ui::PaintProps& p, int x0, int y0, int x1, int y1, const ui::FrameLook& look, float alpha) {
        panel_label(glue, canvas, f, p, {float(x0), float(y0), float(x1 - x0), float(y1 - y0)}, look, alpha, f.text == shut ? shut_hot : -1);
    };
    ui::paint_layout(target, scene_.frames, scene_.props, env);
    if (tapped_.spot == Spot::Group && hover_.spot != Spot::Group) panel_tip(glue, canvas, panel_tip_text(model, tapped_.entry, true), x_, y_);
    else if (hover_.spot == Spot::Item || hover_.spot == Spot::Group) panel_tip(glue, canvas, panel_tip_text(model, hover_.entry, down_ || (tapped_.spot == hover_.spot && tapped_.entry == hover_.entry)), x_, y_);
}

}
