#include "omc/app/research_window.hpp"

#include "omc/app/touch_reach.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "omc/app/menu_ahead.hpp"
#include "omc/app/panel_label.hpp"
#include "omc/app/panel_tip.hpp"
#include "omc/app/window_fit.hpp"
#include "omc/core/xml.hpp"

namespace omc::app {

namespace {

using campaign::StoryAccess;
using campaign::StoryEntry;
using campaign::StoryKind;
using campaign::StoryNumber;
using campaign::StoryPanel;
using campaign::StoryPanels;
using campaign::StoryText;

constexpr const char* kTemplate = "ResearchPanel/ResearchPanelTemplate";
constexpr const char* kQuestionTemplate = "ResearchPanel/ResearchConfirmationDialogTemplate";
constexpr const char* kCloseText = "@UI/Close_Control";
constexpr const char* kGrey = "@grey|";

bool inside(const ui::Rect& r, float x, float y) { return r.w > 0.0f && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

int number_after(const std::string& name, const std::string& stem) {
    return name.size() == stem.size() + 1 && name.compare(0, stem.size(), stem) == 0 && name.back() >= '0' && name.back() <= '9' ? name.back() - '0' : -1;
}

void show(ui::Frame& root, const std::string& name, bool on) {
    if (ui::Frame* f = panel_child(root, name)) panel_put(*f, "Visible", on ? "true" : "false");
}

void say_number(RetailGlue& glue, ui::Frame& root, const char* name, std::int32_t n, const char* own = "") {
    ui::Frame* f = panel_child(root, name);
    if (!f) return;
    const core::XmlNode* words = f->prop("Text");
    panel_put(*f, "Text", ResearchWindow::counted(glue.text(words ? words->attr_or("val", own) : own), n));
}

std::vector<int> seats(const StoryPanels& model, const std::vector<std::int32_t>& ids, int most) {
    std::vector<int> out, plain;
    for (const std::int32_t id : ids) {
        const std::int32_t slot = model.find(id)->number(StoryNumber::Order);
        plain.push_back(int(plain.size()));
        if (slot >= 0 && slot < most && std::find(out.begin(), out.end(), int(slot)) == out.end()) out.push_back(int(slot));
    }
    return out.size() == ids.size() ? out : plain;
}

template <class T>
const T* seated(const std::vector<T>& list, int seat) {
    const auto it = std::find_if(list.begin(), list.end(), [seat](const T& t) { return t.seat == seat; });
    return it == list.end() ? nullptr : &*it;
}

}

const ResearchWindowShelf::Track* ResearchWindowShelf::track_at(int seat) const { return seated(tracks, seat); }
const ResearchWindowShelf::Tier* ResearchWindowShelf::tier_at(const Track& track, int seat) { return seated(track.tiers, seat); }
const ResearchWindowShelf::Option* ResearchWindowShelf::option_at(const Tier& tier, int seat) { return seated(tier.options, seat); }

int ResearchWindowShelf::side_of(std::int32_t option) const {
    for (const Track& track : tracks)
        for (const Tier& tier : track.tiers)
            for (const Option& o : tier.options)
                if (o.id == option) return track.seat;
    return -1;
}

bool ResearchWindow::old() {
    const char* e = std::getenv("OMC_RESEARCH_WINDOW_OLD");
    return e && *e && *e != '0';
}

ResearchWindowShelf ResearchWindow::shelf(const StoryPanels& model) {
    ResearchWindowShelf s;
    const std::vector<std::int32_t> tracks = model.visible_entries(0, StoryKind::Track);
    const std::vector<int> track_seats = seats(model, tracks, kTracks);
    for (std::size_t t = 0; t < tracks.size(); ++t) {
        ResearchWindowShelf::Track track;
        track.id = tracks[t];
        track.seat = track_seats[t];
        track.level = model.find(track.id)->number(StoryNumber::Points);
        track.lit = std::clamp(int(track.level), 0, kLevels);
        const std::vector<std::int32_t> tiers = model.visible_entries(0, StoryKind::Level, track.id);
        const std::vector<int> tier_seats = seats(model, tiers, kTiers);
        for (std::size_t l = 0; l < tiers.size(); ++l) {
            ResearchWindowShelf::Tier tier;
            tier.id = tiers[l];
            tier.seat = tier_seats[l];
            tier.need = model.find(tier.id)->number(StoryNumber::Points);
            tier.reached = model.access(0, tier.id) != StoryAccess::Locked;
            const std::vector<std::int32_t> options = model.visible_entries(0, StoryKind::Option, tier.id);
            const std::vector<int> option_seats = seats(model, options, kOptions);
            for (std::size_t o = 0; o < options.size(); ++o) {
                tier.options.push_back({options[o], option_seats[o], model.access(0, options[o])});
                tier.open = tier.open || tier.options.back().access == StoryAccess::Open;
            }
            track.tiers.push_back(std::move(tier));
        }
        s.tracks.push_back(std::move(track));
    }
    const std::int32_t item = model.selected(0, StoryPanel::Research);
    if (const StoryEntry* e = model.find(item); e && e->kind == StoryKind::Option && model.visible(item, 0)) {
        s.item = item;
        s.buys = model.access(0, item) == StoryAccess::Open;
        s.asks = s.buys && !e->text(StoryText::ContactText).empty();
    }
    return s;
}

std::string ResearchWindow::counted(const std::string& words, std::int32_t n) {
    const std::string number = std::to_string(n);
    if (std::all_of(words.begin(), words.end(), [](char c) { return c == ' ' || (c >= '0' && c <= '9'); })) return number;
    const std::size_t from = words.find('%'), to = from == std::string::npos ? from : words.find('%', from + 1);
    if (to != std::string::npos) return words.substr(0, from) + number + words.substr(to + 1);
    return words + (words.back() == ' ' ? "" : " ") + number;
}

void ResearchWindow::close() {
    tapped_ = Hot{};
    down_ = false;
    asking_ = 0;
    pressed_ = hover_ = Hot{};
    tag_.clear();
    question_tag_.clear();
    if (film_) film_->close();
    kept_.forget();
}

void ResearchWindow::edit_track(RetailGlue& glue, ui::Frame& frame, const StoryPanels& model, const ResearchWindowShelf::Track& track) {
    panel_put(frame, "Visible", "true");
    panel_say(frame, "NameLabel", panel_text(model.find(track.id)->text(StoryText::Name)));
    say_number(glue, frame, "CurrentLevelLabel", track.level, "@UI/ResearchPanelCurrentResearchLevel");
    for (int i = 0; i < kLevels; ++i) show(frame, "CurrentLevelActiveImage" + std::to_string(i), i < track.lit);
    for (int i = 0; i < kTiers; ++i) {
        ui::Frame* row = panel_child(frame, "ResearchTierFrame" + std::to_string(i));
        if (!row) continue;
        const ResearchWindowShelf::Tier* tier = ResearchWindowShelf::tier_at(track, i);
        panel_put(*row, "Visible", tier ? "true" : "false");
        if (!tier) continue;
        say_number(glue, *row, "RequiredLevelLabel", tier->need);
        for (const char* part : {"LeftConnectorImage", "RightConnectorImage", "SelectLabel"}) show(*row, part, tier->open);
        show(*row, "RequiredLevelLabel", !tier->open);
        for (int o = 0; o < kOptions; ++o) {
            ui::Frame* cell = panel_child(*row, "ResearchItemFrame" + std::to_string(o));
            if (!cell) continue;
            const ResearchWindowShelf::Option* option = ResearchWindowShelf::option_at(*tier, o);
            panel_put(*cell, "Visible", option ? "true" : "false");
            if (!option) continue;
            if (ui::Frame* icon = panel_child(*cell, "IconImage")) panel_put_layer(*icon, "Texture", model.find(option->id)->text(StoryText::Image));
            show(*cell, "PurchasedImage", option->access == StoryAccess::Taken);
        }
    }
}

void ResearchWindow::edit(RetailGlue& glue, ui::Frame& root, const StoryPanels& model, const ResearchWindowShelf& shelf) {
    panel_put(root, "Visible", "true");
    for (const char* name : {"ProtossResearchTooltip", "ZergResearchTooltip"}) panel_drop(root, name);
    ui::Frame* field = panel_child(root, "MoviePortrait");
    if (field && !WindowFilm::old()) {
        panel_put(*field, "Visible", "true");
        field->children.clear();
    } else {
        show(root, "MoviePortrait", false);
    }
    for (int i = 0; i < kTracks; ++i) {
        ui::Frame* frame = panel_child(root, "ResearchCategoryFrame" + std::to_string(i));
        if (!frame) continue;
        if (const ResearchWindowShelf::Track* track = shelf.track_at(i)) edit_track(glue, *frame, model, *track);
        else panel_put(*frame, "Visible", "false");
    }
    const StoryEntry* item = model.find(shelf.item);
    panel_say(root, "NameLabel", item ? panel_text(item->text(StoryText::Name)) : std::string());
    panel_say(root, "DescriptionLabel", item ? panel_text(item->text(StoryText::Text)) : std::string());
    if (item) panel_drop(root, "NoSelectionLabel");
    const auto native = [&](const auto& self, ui::Frame& f) -> void {
        const core::XmlNode *states = f.prop("StateCount"), *texture = f.prop("Texture");
        if (f.type == "Image" && states && texture && !f.prop("TextureType") && !f.prop("Height")) panel_native_size(glue, f, texture->attr_or("val", ""), std::atoi(states->attr_or("val", "1").c_str()));
        for (ui::Frame& c : f.children) self(self, c);
    };
    native(native, root);
    const bool second = item && shelf.track_at(1) && shelf.side_of(shelf.item) == 1;
    if (ui::Frame* button = panel_child(root, "ResearchButton"))
        for (const char* look : {"Normal", "Hover"})
            if (ui::Frame* art = panel_child(*button, std::string(look) + "Image")) {
                art->props.erase(std::remove_if(art->props.begin(), art->props.end(), [](const core::XmlNode& p) { return p.name == "LayerCount" || (p.name != "StateCount" && p.name != "Tiled" && p.attr_or("layer", "0") != "0"); }), art->props.end());
                panel_put_layer(*art, "Texture", "@@UI/ResearchPanelResearchButton" + std::string(look) + (second ? "Zerg" : "Protoss"));
            }
}

bool ResearchWindow::arrange(RetailGlue& glue, const StoryPanels& model, std::uint32_t w, std::uint32_t h) {
    try {
        return arrange_whole(glue, model, w, h);
    } catch (const MenuPending&) {
        if (!tag_.empty() && scene_.view_w == w && scene_.view_h == h) return true;
        down_ = true;
        throw;
    }
}

bool ResearchWindow::arrange_whole(RetailGlue& glue, const StoryPanels& model, std::uint32_t w, std::uint32_t h) {
    if (!w || !h || !glue.ready()) return false;
    ResearchWindowShelf next = shelf(model);
    if (asking_ && (asking_ != next.item || !next.asks)) asking_ = 0;
    const std::string tag = "research|" + std::to_string(model.revision()) + "|" + std::to_string(next.item);
    const std::string sized = tag + "|" + RetailGlue::size_tag(w, h);
    if (sized == tag_ && !scene_.frames.empty()) return arrange_question(glue, model, w, h);
    const RetailGlue::Scene* made = glue.window_scene(kTemplate, w, h, tag, [&]() -> RetailGlue::WindowEdit {
        return [model, next](RetailGlue& g, RetailGlue::Scene&, ui::Frame& root) { edit(g, root, model, next); };
    });
    if (!made || made->frames.empty()) return false;
    std::vector<PanelRun> told;
    if (const StoryEntry* item = model.find(next.item)) told = panel_runs(item->text(StoryText::Text), "ResearchPanelSelectedDescription");
    glue.need(*made);
    panel_need(glue, told);
    for (const ResearchWindowShelf::Track& t : next.tracks)
        for (const ResearchWindowShelf::Tier& l : t.tiers)
            for (const ResearchWindowShelf::Option& o : l.options) panel_tip_need(glue, model, o.id);
    glue.hold(tag_.empty());
    shelf_ = std::move(next);
    closable_ = model.closable(StoryPanel::Research);
    told_ = std::move(told);
    scene_ = *made;
    fill_sides(scene_);
    tag_ = sized;

    hots_.clear();
    field_ = scene_.frames.size();
    const float k = scene_.scale();
    const ResearchWindowShelf::Track* track = nullptr;
    const ResearchWindowShelf::Tier* tier = nullptr;
    const ResearchWindowShelf::Option* option = nullptr;
    int track_depth = 0, tier_depth = 0, option_depth = 0;
    for (std::size_t i = 0; i < scene_.frames.size(); ++i) {
        ui::SolvedFrame& f = scene_.frames[i];
        const ui::Rect r{f.rect.x * k, f.rect.y * k, f.rect.w * k, f.rect.h * k};
        if (option && f.depth <= option_depth) option = nullptr;
        if (tier && f.depth <= tier_depth) tier = nullptr, option = nullptr;
        if (track && f.depth <= track_depth) track = nullptr, tier = nullptr, option = nullptr;
        if (const int n = number_after(f.name, "ResearchCategoryFrame"); n >= 0) {
            track = shelf_.track_at(n);
            track_depth = f.depth;
        } else if (const int l = number_after(f.name, "ResearchTierFrame"); track && l >= 0) {
            tier = ResearchWindowShelf::tier_at(*track, l);
            tier_depth = f.depth;
        } else if (const int o = number_after(f.name, "ResearchItemFrame"); tier && o >= 0) {
            option = ResearchWindowShelf::option_at(*tier, o);
            option_depth = f.depth;
        } else if (option) {
            std::string& ref = scene_.props[i].layer[0].texture;
            const bool dull = option->access == StoryAccess::ShutOut;
            if (dull && f.type == "Image" && !ref.empty()) ref = kGrey + ref;
            if (f.name != "Button") continue;
            f.name = "OptionButton" + std::to_string(option->id);
            hots_.push_back({r, Spot::Item, option->id, f.name, option->id == shelf_.item});
        } else if (f.name == "MoviePortrait") {
            field_ = i;
            field_box_ = f.rect;
            scene_.props[i].has_color = false;
            scene_.props[i].layer[0].texture = kFilmRef;
        } else if (f.name == "ResearchButton") {
            hots_.push_back({r, Spot::Buy, shelf_.item, f.name, false});
        } else if (f.name == "CloseButton") {
            hots_.push_back({r, Spot::Close, 0, f.name, false});
        }
    }
    panel_grey_buttons(scene_, [&](const std::string& name) { return (name == "ResearchButton" && !shelf_.buys) || (name == "CloseButton" && !closable_); });
    return arrange_question(glue, model, w, h);
}

bool ResearchWindow::arrange_question(RetailGlue& glue, const StoryPanels& model, std::uint32_t w, std::uint32_t h) {
    if (!asking_) return true;
    const std::string sized = tag_ + kAsk;
    if (sized == question_tag_) return true;
    const RetailGlue::Scene* made = glue.window_scene(kQuestionTemplate, w, h, "research|ask|" + tag_, [&]() -> RetailGlue::WindowEdit {
        return [words = panel_text(model.find(asking_)->text(StoryText::ContactText))](RetailGlue&, RetailGlue::Scene& s, ui::Frame& root) {
            s.marks["placed"] = root.prop("Anchor") ? 1.0f : 0.0f;
            panel_put(root, "Visible", "true");
            panel_say(root, "MessageLabel", words);
        };
    });
    if (!made || made->frames.empty()) return false;
    glue.need(*made);
    glue.hold();
    const auto mark = made->marks.find("placed");
    const bool placed = mark != made->marks.end() && mark->second > 0.0f;
    question_ = *made;
    question_tag_ = sized;
    answers_.clear();
    const ui::Rect box = question_.frames.front().rect;
    const float dx = placed ? 0.0f : (question_.canvas_w - box.w) * 0.5f - box.x, dy = placed ? 0.0f : (question_.canvas_h - box.h) * 0.5f - box.y;
    const float k = question_.scale();
    for (ui::SolvedFrame& f : question_.frames) {
        f.rect.x += dx;
        f.rect.y += dy;
        if (f.name == "Button" || f.name == "SecondButton")
            answers_.push_back({{f.rect.x * k, f.rect.y * k, f.rect.w * k, f.rect.h * k}, f.name == "Button" ? Spot::Yes : Spot::No, asking_, f.name, false});
    }
    return true;
}

const ResearchWindow::Hot* ResearchWindow::under(float x, float y) const {
    for (const Hot& h : asks() ? answers_ : hots_)
        if (inside(h.rect, x, y)) return &h;
    return touch_nearest(asks() ? answers_ : hots_, x, y, touch_reach(scene_.view_h), [](const Hot& h) { return h.spot != Spot::None; });
}

ResearchWindowAct ResearchWindow::step(RetailGlue& glue, const StoryPanels& model, std::uint32_t w, std::uint32_t h, const PlanetWindowInput& in) {
    using Kind = ResearchWindowAct::Kind;
    clock_ms_ = in.clock_ms;
    const bool fresh = tag_.empty();
    if (!arrange(glue, model, w, h)) return {};
    if (fresh && in.down && !window_held_old()) down_ = true;
    const Hot* at = under(in.x, in.y);
    hover_ = at ? *at : Hot{};
    x_ = in.x;
    y_ = in.y;
    const bool pressed = in.down && !down_, released = !in.down && down_;
    down_ = in.down;
    if (pressed) pressed_ = hover_;
    const auto buy = [&]() -> ResearchWindowAct {
        if (!shelf_.buys) return {};
        if (!shelf_.asks) return {Kind::Buy, shelf_.item};
        asking_ = shelf_.item;
        hover_ = Hot{};
        try {
            if (arrange_question(glue, model, w, h)) return {Kind::Question, asking_};
        } catch (const MenuPending&) {
            return {Kind::Question, asking_};
        }
        asking_ = 0;
        return {};
    };
    if (released) {
        const Hot was = std::exchange(pressed_, Hot{});
        const Hot before = std::exchange(tapped_, Hot{});
        if (was.spot != hover_.spot || was.entry != hover_.entry) return {};
        if (!touch_tips_old() && (was.spot == Spot::Item) && (before.spot != was.spot || before.entry != was.entry) &&
            !panel_tip_text(model, was.entry, true).empty()) {
            tapped_ = was;
            return {};
        }
        switch (was.spot) {
            case Spot::Item: return was.on ? ResearchWindowAct{} : ResearchWindowAct{Kind::Select, was.entry};
            case Spot::Buy: return buy();
            case Spot::Yes: asking_ = 0; return {Kind::Buy, was.entry};
            case Spot::No: asking_ = 0; return {Kind::Question, was.entry};
            case Spot::Close: return closable_ ? ResearchWindowAct{Kind::Close, 0} : ResearchWindowAct{};
            default: return {};
        }
    }
    const bool enter = in.enter && !window_keys_old();
    if (asks()) {
        if (enter) return {Kind::Buy, std::exchange(asking_, 0)};
        if (!in.escape) return {};
        pressed_ = Hot{};
        return {Kind::Question, std::exchange(asking_, 0)};
    }
    const std::string shut = glue.text("@UI/Close_Hotkey");
    const bool key = !shut.empty() && std::find(in.keys.begin(), in.keys.end(), shut) != in.keys.end();
    if ((in.escape || key) && closable_) return {Kind::Close, 0};
    return enter ? buy() : ResearchWindowAct{};
}

void ResearchWindow::draw(RetailGlue& glue, const RetailGlue::Scene& scene, bool covered, const ui::PaintImage& film, std::vector<std::uint8_t>& out,
                          std::uint32_t w, std::uint32_t h) const {
    const float k = scene.scale();
    ui::PaintTarget target;
    target.rgba = &out;
    target.w = w;
    target.h = h;
    ui::PaintEnv env;
    env.sx = env.sy = env.tex_scale = k;
    env.image = [&](const std::string& ref) { return ref == kFilmRef ? film : panel_image(glue, ref); };
    env.skip = [](const ui::SolvedFrame& f) { return f.type == "BlurFrame" || f.type == "FlashFrame"; };
    env.look = [&](const std::string& owner) {
        ui::FrameLook look;
        look.hover = !covered && owner == hover_.owner ? 1.0f : 0.0f;
        look.pressed = !covered && pressed_.spot != Spot::None && owner == pressed_.owner && owner == hover_.owner;
        for (const Hot& hot : hots_)
            if (hot.on && hot.owner == owner) look.pressed = true;
        if (owner == "ResearchButton") look.disabled = !shelf_.buys;
        if (owner == "CloseButton") look.disabled = !closable_;
        return look;
    };
    const std::string shut = glue.text(kCloseText);
    const int shut_hot = glue.hot_letter(kCloseText);
    const PanelCanvas canvas{out, w, h, k};
    env.label = [&](const ui::SolvedFrame& f, const ui::PaintProps& p, int x0, int y0, int x1, int y1, const ui::FrameLook& look, float alpha) {
        if (f.name == "DescriptionLabel" && !told_.empty()) {
            const ui::Rect box{float(x0), float(y0), float(x1 - x0), float(y1 - y0)};
            panel_flow(glue, &canvas, told_, box, panel_flow_fit(glue, told_, f, box, k));
            return;
        }
        panel_label(glue, canvas, f, p, {float(x0), float(y0), float(x1 - x0), float(y1 - y0)}, look, alpha, f.text == shut ? shut_hot : -1);
    };
    ui::paint_layout(target, scene.frames, scene.props, env);
}

bool ResearchWindow::paint(RetailGlue& glue, const StoryPanels& model, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) {
    if (!arrange(glue, model, w, h)) return false;
    const RetailGlue::AtOnce now(glue, true);
    const StoryEntry* item = model.find(shelf_.item);
    const ui::PaintImage film = WindowFilm::play(film_, glue.storage(), film_sound_, shelf_.item, item ? item->text(StoryText::Film) : std::string(), clock_ms_);
    const bool playing = film.ok() && field_ < scene_.frames.size();
    if (playing) scene_.frames[field_].rect = WindowFilm::fitted(field_box_, float(film.w), float(film.h));
    const auto all = [&](std::vector<std::uint8_t>& to) {
        if (playing) WindowFilm::note(glue.px_rect(scene_, int(field_)), film_->serial());
        draw(glue, scene_, asks(), film, to, w, h);
        if (asks()) draw(glue, question_, false, {}, to, w, h);
        else if (hover_.spot == Spot::Item) panel_tip(glue, {to, w, h, scene_.scale()}, panel_tip_text(model, hover_.entry, down_ || (tapped_.spot == hover_.spot && tapped_.entry == hover_.entry)), x_, y_);
    };
    if (WindowFilm::old()) KeptPaint::black(out, w, h), all(out);
    else kept_.run_solid(out, w, h, all);
    return true;
}

}
