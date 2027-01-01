#include "omc/app/mercenary_window.hpp"

#include "omc/app/touch_reach.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

#include "omc/app/menu_ahead.hpp"
#include "omc/app/panel_label.hpp"
#include "omc/app/window_fit.hpp"
#include "omc/core/xml.hpp"
#include "omc/ui/paint_probe.hpp"

namespace omc::app {

namespace {

using campaign::StoryAccess;
using campaign::StoryEntry;
using campaign::StoryKind;
using campaign::StoryNumber;
using campaign::StoryPanel;
using campaign::StoryPanels;
using campaign::StoryText;
using State = MercenaryWindowShelf::State;

constexpr const char* kTemplate = "MercenaryPanel/MercenaryPanelTemplate";
constexpr const char* kCloseText = "@UI/Close_Control";
constexpr const char* kShut = "LockedCard";
constexpr std::pair<const char*, StoryText> kFlows[] = {{"UnitLabel", StoryText::Tech}, {"AvailabilityLabel", StoryText::Place}, {"SpecialLabel", StoryText::TechText}, {"DescriptionLabel", StoryText::Text}};

std::vector<PanelRun> flow_runs(std::string marked, const std::string& style) {
    while (marked.size() > 4 && marked.compare(marked.size() - 4, 4, "<n/>") == 0) marked.resize(marked.size() - 4);
    return panel_runs(marked, style);
}

std::string grouped(std::int64_t v) {
    std::string s = std::to_string(v < 0 ? -v : v);
    for (int at = int(s.size()) - 3; at > 0; at -= 3) s.insert(std::size_t(at), ",");
    return v < 0 ? "-" + s : s;
}

std::uint32_t ink_of(const std::string& hex) { return hex.size() == 6 ? std::uint32_t(std::strtoul(hex.c_str(), nullptr, 16)) : 0xffffffu; }

bool inside(const ui::Rect& r, float x, float y) { return r.w > 0.0f && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

int card_number(const std::string& name) {
    const std::string stem = "MercenaryFrame";
    const int n = name.size() == stem.size() + 1 && name.compare(0, stem.size(), stem) == 0 ? name.back() - '0' : -1;
    return n >= 0 && n < MercenaryWindow::kSlots ? n : -1;
}

void show(ui::Frame& root, const char* name, bool on) {
    if (ui::Frame* f = panel_child(root, name)) panel_put(*f, "Visible", on ? "true" : "false");
}

}

bool MercenaryWindow::old() {
    const char* e = std::getenv("OMC_MERCENARY_WINDOW_OLD");
    return e && *e && *e != '0';
}

MercenaryWindowShelf MercenaryWindow::shelf(const StoryPanels& model) {
    MercenaryWindowShelf s;
    s.slots.resize(std::size_t(kSlots));
    const std::vector<std::int32_t> ids = model.visible_entries(0, StoryKind::Troop);
    for (std::size_t i = 0; i < s.slots.size() && i < ids.size(); ++i) {
        const StoryAccess a = model.access(0, ids[i]);
        s.slots[i].id = ids[i];
        s.slots[i].still = model.still(ids[i]);
        s.slots[i].state = a == StoryAccess::Taken                               ? State::Hired
                           : a == StoryAccess::Locked || a == StoryAccess::ShutOut ? State::Locked
                           : a == StoryAccess::TooExpensive                        ? State::TooExpensive
                           : model.fresh(ids[i])                                   ? State::New
                                                                                   : State::Open;
    }
    const std::int32_t item = model.selected(0, StoryPanel::Troops);
    if (const StoryEntry* e = model.find(item); e && e->kind == StoryKind::Troop && model.visible(item, 0)) {
        s.item = item;
        s.buys = model.access(0, item) == StoryAccess::Open;
    }
    return s;
}

void MercenaryWindow::close() {
    down_ = false;
    pressed_ = hover_ = Hot{};
    tag_.clear();
    if (film_) film_->close();
    kept_.forget();
}

void MercenaryWindow::edit_card(ui::Frame& card, const StoryPanels& model, const MercenaryWindowShelf::Slot& slot) {
    panel_put(card, "Visible", slot.id ? "true" : "false");
    if (!slot.id) return;
    const StoryEntry& e = *model.find(slot.id);
    const bool known = slot.state != State::Locked;
    for (const char* name : {"TitleNormalLabel", "TitleHoverLabel"}) panel_say(card, name, known ? panel_text(e.text(StoryText::Name)) : std::string());
    show(card, "LockedImage", !known);
    show(card, "HiredLabel", slot.state == State::Hired);
    show(card, "Portrait", known && !slot.still);
    show(card, "PortraitImage", known && slot.still);
    if (ui::Frame* picture = panel_child(card, "PortraitImage"); picture && slot.still) panel_put_layer(*picture, "Texture", e.text(StoryText::Image));
}

void MercenaryWindow::edit(RetailGlue& glue, ui::Frame& root, const StoryPanels& model, const MercenaryWindowShelf& shelf) {
    panel_put(root, "Visible", "true");
    if (ui::Frame* field = panel_child(root, "MoviePortrait"); field && !WindowFilm::old()) panel_drop(*field, "MoviePortraitMovieFrame");
    std::string hired;
    for (int i = 0; i < kSlots; ++i) {
        ui::Frame* card = panel_child(root, "MercenaryFrame" + std::to_string(i));
        if (!card) continue;
        const ui::Frame* foot = panel_child(*card, "HiredLabel");
        if (const core::XmlNode* words = foot ? foot->prop("Text") : nullptr; words && hired.empty()) hired = words->attr_or("val", "");
        edit_card(*card, model, shelf.slots[std::size_t(i)]);
    }
    const StoryEntry* item = model.find(shelf.item);
    const std::pair<const char*, StoryText> lines[] = {{"NameLabel", StoryText::Name},
                                                       {"UnitLabel", StoryText::Tech},
                                                       {"AvailabilityLabel", StoryText::Place},
                                                       {"SpecialLabel", StoryText::TechText},
                                                       {"DescriptionLabel", StoryText::Text}};
    for (const auto& [name, field] : lines) panel_say(root, name, item ? panel_text(item->text(field)) : std::string());
    ui::Frame* info = panel_child(root, "SelectionInfoFrame");
    if (!info) return;
    if (ui::Frame* credits = panel_child(*info, "CreditsLabel")) credits->type = "Label";
    panel_say(*info, "CreditsLabel", grouped(model.balance(0)));
    if (!item) {
        for (const char* name : {"CostBackgroundImage", "CostHeadingLabel", "CostLabel"}) panel_drop(*info, name);
        return;
    }
    const bool taken = model.access(0, shelf.item) == StoryAccess::Taken;
    const std::string told = panel_text(model.cost_text(shelf.item));
    panel_say(*info, "CostLabel", !told.empty() ? told : taken ? glue.text(hired) : grouped(item->number(StoryNumber::Price)));
    if (taken) panel_drop(*info, "CostHeadingLabel");
}

std::vector<std::pair<int, std::string>> MercenaryWindow::models(const StoryPanels& model) {
    std::vector<std::pair<int, std::string>> out;
    for (const MercenaryWindowShelf::Slot& slot : shelf(model).slots)
        if (slot.id && !slot.still && slot.state != State::Locked && !model.find(slot.id)->text(StoryText::Model).empty())
            out.push_back({int(PlanetPicture::Planet), model.find(slot.id)->text(StoryText::Model)});
    return out;
}

bool MercenaryWindow::arrange(RetailGlue& glue, const StoryPanels& model, std::uint32_t w, std::uint32_t h) {
    try {
        return arrange_whole(glue, model, w, h);
    } catch (const MenuPending&) {
        if (!tag_.empty() && scene_.view_w == w && scene_.view_h == h) return true;
        down_ = true;
        throw;
    }
}

bool MercenaryWindow::arrange_whole(RetailGlue& glue, const StoryPanels& model, std::uint32_t w, std::uint32_t h) {
    if (!w || !h || !glue.ready()) return false;
    MercenaryWindowShelf next = shelf(model);
    const std::string tag = "mercenary|" + std::to_string(model.revision()) + "|" + std::to_string(model.balance(0)) + "|" + std::to_string(next.item);
    const std::string sized = tag + "|" + RetailGlue::size_tag(w, h);
    if (sized == tag_ && !scene_.frames.empty()) return true;
    const RetailGlue::Scene* made = glue.window_scene(kTemplate, w, h, tag, [&]() -> RetailGlue::WindowEdit {
        return [model, next](RetailGlue& g, RetailGlue::Scene&, ui::Frame& root) { edit(g, root, model, next); };
    });
    if (!made || made->frames.empty()) return false;
    const StoryEntry* told = model.find(next.item);
    glue.need(*made);
    for (const auto& [name, field] : kFlows)
        for (std::size_t i = 0; told && i < made->frames.size(); ++i)
            if (made->frames[i].name == name) panel_need(glue, flow_runs(told->text(field), made->props[i].style));
    const bool measured = !told || !model.still(next.item) || glue.image(told->text(StoryText::Image)).ok();
    if (glue.find(*made, "Portrait") >= 0)
        for (const MercenaryWindowShelf::Slot& slot : next.slots)
            if (slot.id && !slot.still && slot.state != State::Locked) glue.need_model(int(PlanetPicture::Planet), model.find(slot.id)->text(StoryText::Model));
    glue.hold(tag_.empty() && measured);
    shelf_ = std::move(next);
    closable_ = model.closable(StoryPanel::Troops);
    scene_ = *made;
    fill_sides(scene_);
    tag_ = sized;

    hots_.clear();
    shots_.clear();
    titles_.clear();
    inks_.clear();
    const float k = scene_.scale();
    const MercenaryWindowShelf::Slot* card = nullptr;
    std::string owner;
    int depth = 0, chosen = -1;
    std::size_t film = scene_.frames.size();
    for (std::size_t i = 0; i < scene_.frames.size(); ++i) {
        ui::SolvedFrame& f = scene_.frames[i];
        const ui::Rect r{f.rect.x * k, f.rect.y * k, f.rect.w * k, f.rect.h * k};
        if (card && f.depth <= depth) card = nullptr;
        if (const int n = card_number(f.name); n >= 0) {
            card = &shelf_.slots[std::size_t(n)];
            depth = f.depth;
            owner = "CardButton" + std::to_string(n);
        } else if (card) {
            if (!card->id) continue;
            const std::string look = std::string(card->state == State::Hired ? "Hired" : card->state == State::TooExpensive ? "Insufficient" : "Available") + (card->id == shelf_.item ? "Pressed" : "");
            if (f.name == "NormalImage" || f.name == "HoverImage" || f.name == "TitleBackgroundNormalImage" || f.name == "TitleBackgroundHoverImage") {
                const std::uint32_t c = ink_of(glue.constant("MercenaryFrameButton" + look));
                scene_.props[i].has_color = true;
                scene_.props[i].r = std::uint8_t(c >> 16);
                scene_.props[i].g = std::uint8_t(c >> 8);
                scene_.props[i].b = std::uint8_t(c);
            } else if (f.name == "TitleNormalLabel" || f.name == "TitleHoverLabel") {
                inks_[i] = ink_of(glue.constant("MercenaryFrameText" + look));
            }
            if (card->state == State::Locked) {
                if (f.name == "Button") f.name = kShut;
            } else if (f.name == "Button") {
                f.name = owner;
                hots_.push_back({r, Spot::Card, card->id, owner, card->id == shelf_.item});
            } else if (f.name == "TitleNormalLabel" || f.name == "TitleHoverLabel") {
                titles_.push_back({i, owner, f.name == "TitleHoverLabel"});
            } else if (f.name == "Portrait" && !card->still) {
                if (card->id == shelf_.item) chosen = int(shots_.size());
                shots_.push_back({i, model.find(card->id)->text(StoryText::Model)});
            }
        } else if (f.name == "CostLabel" && shelf_.item) {
            const StoryAccess a = model.access(0, shelf_.item);
            inks_[i] = ink_of(glue.constant(a == StoryAccess::Taken ? "MercenaryPanelCostHired" : a == StoryAccess::TooExpensive ? "MercenaryPanelCostInsufficient" : "MercenaryPanelCostAvailable"));
        } else if (f.name == "MoviePortrait") {
            film = i;
        } else if (f.name == "PurchaseButton") {
            hots_.push_back({r, Spot::Buy, shelf_.item, f.name, false});
        } else if (f.name == "CloseButton") {
            hots_.push_back({r, Spot::Close, 0, f.name, false});
        }
    }
    texts_.clear();
    float down = 0.0f;
    for (const auto& [name, field] : kFlows)
        for (std::size_t i = 0; told && i < scene_.frames.size(); ++i) {
            ui::SolvedFrame& f = scene_.frames[i];
            if (f.name != name) continue;
            if (told->text(field).empty()) {
                down -= f.rect.h;
                continue;
            }
            Told t{i, flow_runs(told->text(field), scene_.props[i].style)};
            f.rect.y += down;
            const float tall = panel_flow(glue, nullptr, t.runs, {0.0f, 0.0f, f.rect.w * k, 0.0f}, k) / k;
            down += tall - f.rect.h;
            f.rect.h = tall;
            texts_.push_back(std::move(t));
        }
    for (std::size_t i = 0; i < shots_.size(); ++i) {
        scene_.props[shots_[i].frame].layer[0].texture = shots_[i].link.empty() ? std::string() : "@shot" + std::to_string(i);
        scene_.props[shots_[i].frame].has_color = false;
    }
    field_ = film;
    if (film < scene_.frames.size()) {
        field_box_ = scene_.frames[film].rect;
        std::string& picture = scene_.props[film].layer[0].texture;
        scene_.props[film].has_color = false;
        picture.clear();
        if (chosen >= 0) {
            const std::size_t from = shots_[std::size_t(chosen)].frame;
            picture = scene_.props[from].layer[0].texture;
            scene_.frames[film].rect = WindowFilm::fitted(scene_.frames[film].rect, scene_.frames[from].rect.w, scene_.frames[from].rect.h);
        } else if (model.still(shelf_.item)) {
            picture = model.find(shelf_.item)->text(StoryText::Image);
            const ui::PaintImage im = glue.image(picture);
            scene_.frames[film].rect = WindowFilm::fitted(scene_.frames[film].rect, float(im.w), float(im.h));
        }
        still_ = picture;
        still_box_ = scene_.frames[film].rect;
    }
    panel_grey_buttons(scene_, [&](const std::string& name) { return (name == "PurchaseButton" && !shelf_.buys) || (name == "CloseButton" && !closable_); });
    return true;
}

const MercenaryWindow::Hot* MercenaryWindow::under(float x, float y) const {
    for (const Hot& h : hots_)
        if (inside(h.rect, x, y)) return &h;
    return touch_nearest(hots_, x, y, touch_reach(scene_.view_h), [](const Hot& h) { return h.spot != Spot::None; });
}

MercenaryWindowAct MercenaryWindow::step(RetailGlue& glue, const StoryPanels& model, std::uint32_t w, std::uint32_t h, const PlanetWindowInput& in) {
    using Kind = MercenaryWindowAct::Kind;
    clock_ms_ = in.clock_ms;
    const bool fresh = tag_.empty();
    if (!arrange(glue, model, w, h)) return {};
    if (fresh && in.down && !window_held_old()) down_ = true;
    const Hot* at = under(in.x, in.y);
    hover_ = at ? *at : Hot{};
    const bool pressed = in.down && !down_, released = !in.down && down_;
    down_ = in.down;
    if (pressed) pressed_ = hover_;
    if (released) {
        const Hot was = std::exchange(pressed_, Hot{});
        if (was.spot != hover_.spot || was.entry != hover_.entry) return {};
        switch (was.spot) {
            case Spot::Card: return was.on ? MercenaryWindowAct{} : MercenaryWindowAct{Kind::Select, was.entry};
            case Spot::Buy: return shelf_.buys ? MercenaryWindowAct{Kind::Buy, shelf_.item} : MercenaryWindowAct{};
            case Spot::Close: return closable_ ? MercenaryWindowAct{Kind::Close, 0} : MercenaryWindowAct{};
            default: return {};
        }
    }
    const std::string shut = glue.text("@UI/Close_Hotkey");
    const bool key = !shut.empty() && std::find(in.keys.begin(), in.keys.end(), shut) != in.keys.end();
    if ((in.escape || key) && closable_) return {Kind::Close, 0};
    if (in.enter && !window_keys_old() && shelf_.buys) return {Kind::Buy, shelf_.item};
    return {};
}

bool MercenaryWindow::paint(RetailGlue& glue, const StoryPanels& model, const PlanetPictures& pictures, std::vector<std::uint8_t>& out,
                            std::uint32_t w, std::uint32_t h) {
    if (!arrange(glue, model, w, h)) return false;
    const RetailGlue::AtOnce now(glue, true);
    const float k = scene_.scale();
    std::vector<ui::PaintImage> images(shots_.size());
    for (std::size_t i = 0; i < shots_.size(); ++i) {
        const ui::Rect& r = scene_.frames[shots_[i].frame].rect;
        if (pictures && !shots_[i].link.empty()) images[i] = pictures(PlanetPicture::Planet, shots_[i].link, int(std::lround(r.w * k)), int(std::lround(r.h * k)));
    }
    const StoryEntry* item = model.find(shelf_.item);
    const ui::PaintImage film = WindowFilm::play(film_, glue.storage(), film_sound_, shelf_.item, item ? item->text(StoryText::Film) : std::string(), clock_ms_);
    const bool playing = film.ok() && field_ < scene_.frames.size();
    if (field_ < scene_.frames.size()) {
        scene_.frames[field_].rect = playing ? WindowFilm::fitted(field_box_, float(film.w), float(film.h)) : still_box_;
        scene_.props[field_].layer[0].texture = playing ? kFilmRef : still_;
    }
    const auto all = [&](std::vector<std::uint8_t>& to) {
        if (ui::PaintProbe& probe = ui::paint_probe(); probe.on)
            for (std::size_t i = 0; i < images.size(); ++i) {
                if (!images[i].ok()) continue;
                ui::PaintHash id;
                id.every(images[i].rgba->data(), images[i].rgba->size());
                WindowFilm::note(glue.px_rect(scene_, int(shots_[i].frame)), id.h);
                if (!playing && still_ == "@shot" + std::to_string(i)) WindowFilm::note(glue.px_rect(scene_, int(field_)), id.h);
            }
        if (playing) WindowFilm::note(glue.px_rect(scene_, int(field_)), film_->serial());
        draw(glue, images, film, to, w, h);
    };
    if (WindowFilm::old()) KeptPaint::black(out, w, h), all(out);
    else kept_.run_solid(out, w, h, all);
    return true;
}

void MercenaryWindow::draw(RetailGlue& glue, const std::vector<ui::PaintImage>& images, const ui::PaintImage& film, std::vector<std::uint8_t>& out,
                           std::uint32_t w, std::uint32_t h) const {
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
    env.skip = [&](const ui::SolvedFrame& f) {
        if (f.type == "BlurFrame" || f.type == "FlashFrame") return true;
        if (f.type != "Label") return false;
        for (const Title& t : titles_)
            if (&scene_.frames[t.frame] == &f) return t.hover != (t.owner == hover_.owner);
        return false;
    };
    env.look = [&](const std::string& owner) {
        ui::FrameLook look;
        look.hover = owner == hover_.owner ? 1.0f : 0.0f;
        look.pressed = pressed_.spot != Spot::None && owner == pressed_.owner && owner == hover_.owner;
        for (const Hot& hot : hots_)
            if (hot.on && hot.owner == owner) look.pressed = true;
        if (owner == "PurchaseButton") look.disabled = !shelf_.buys;
        if (owner == "CloseButton") look.disabled = !closable_;
        if (owner == kShut) look.disabled = true;
        return look;
    };
    const std::string shut = glue.text(kCloseText);
    const int shut_hot = glue.hot_letter(kCloseText);
    const PanelCanvas canvas{out, w, h, k};
    env.label = [&](const ui::SolvedFrame& f, const ui::PaintProps& p, int x0, int y0, int x1, int y1, const ui::FrameLook& look, float alpha) {
        for (const Told& t : texts_)
            if (&scene_.frames[t.frame] == &f) {
                const ui::Rect box{float(x0), float(y0), float(x1 - x0), float(y1 - y0)};
                panel_flow(glue, &canvas, t.runs, box, panel_flow_fit(glue, t.runs, f, box, k));
                return;
            }
        const auto ink = inks_.find(std::size_t(&f - scene_.frames.data()));
        panel_label(glue, canvas, f, p, {float(x0), float(y0), float(x1 - x0), float(y1 - y0)}, look, alpha, f.text == shut ? shut_hot : -1, ink == inks_.end() ? nullptr : &ink->second);
    };
    ui::paint_layout(target, scene_.frames, scene_.props, env);
}

}
