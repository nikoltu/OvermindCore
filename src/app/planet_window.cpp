#include "omc/app/planet_window.hpp"

#include "omc/app/touch_reach.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

#include "omc/app/film_caption.hpp"
#include "omc/app/hud_message_log.hpp"
#include "omc/app/menu_ahead.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/panel_label.hpp"
#include "omc/app/window_fit.hpp"
#include "omc/core/xml.hpp"

namespace omc::app {

namespace {

constexpr const char* kTemplate = "PlanetPanel/PlanetPanelTemplate";
constexpr const char* kLaunchText = "@UI/PlanetPanelLaunch";
constexpr const char* kCloseText = "@UI/Close_Control";
constexpr const char* kNoPlanetView = "PlanetViewGalaxy";
constexpr const char* kLevelStyle = "@@PlanetPanelLaunchButton";
constexpr const char *kMenuArt = "@@UI/DifficultyPulldownMenuBackground", *kMenuChosen = "@@UI/DifficultyPulldownMenuSelected", *kMenuHover = "@@UI/DifficultyPulldownMenuHover";
constexpr float kPlanetStep = 220.0f;
constexpr int kLevels = 4;
constexpr float kLineBox = 1.42f, kLineStep = 1.22f;
constexpr float kMenuItem = 34.0f, kMenuInset = 16.0f;

constexpr int kHidden = 0, kEmphasized = 2;

enum ContactState { kContactOff = 0, kContactBlinks = 1, kContactPlay = 2, kContactTalks = 3, kContactGone = 4 };

bool lone_old() {
    const char* e = std::getenv("OMC_LONE_PLANET_OLD");
    return e && *e && *e != '0';
}

bool look_old() {
    const char* e = std::getenv("OMC_PLANET_LOOK_OLD");
    return e && *e && *e != '0';
}

bool states_old() {
    const char* e = std::getenv("OMC_PLANET_STATES_OLD");
    return e && *e && *e != '0';
}

bool launches(const campaign::MissionScript::PlanetPanel& panel) {
    return panel.selected != 0 && (panel.dismiss_enabled || campaign::native_switch("OMC_PLANET_DISMISS_OLD"));
}

std::string level_ref(int level) { return "@UI/Difficulty0" + std::to_string(level) + "Campaign"; }

std::string field(const campaign::MissionScript::Planet& p, const char* key) {
    const auto it = p.text.find(key);
    return it == p.text.end() ? std::string() : it->second;
}

void anchor_to(ui::Frame& f, const std::string& relative, const char* top_offset) {
    for (core::XmlNode& n : f.props) {
        if (n.name != "Anchor") continue;
        const bool top = n.attr_or("side", "") == "Top";
        for (auto& [k, v] : n.attrs) {
            if (k == "relative") v = "$parent/" + relative;
            if (k == "offset" && top) v = top_offset;
        }
    }
}

bool frame_old() {
    static const bool old = std::getenv("OMC_PLANET_FRAME_OLD") != nullptr;
    return old;
}

std::string wrapping_style(const std::string& marked) {
    static const std::string head = "<s val=\"", tail = "</s>";
    if (frame_old() || marked.compare(0, head.size(), head) != 0 || marked.size() < head.size() + tail.size()) return {};
    if (marked.compare(marked.size() - tail.size(), tail.size(), tail) != 0) return {};
    const std::size_t end = marked.find('"', head.size());
    return end == std::string::npos ? std::string() : marked.substr(head.size(), end - head.size());
}

const ui::FontStyle& label_style(RetailGlue& glue, const ui::Frame& label) {
    const core::XmlNode* named = label.prop("Style");
    return glue.style(named ? named->attr_or("val", "") : std::string());
}

float row_line(RetailGlue& glue, const ui::Frame& label, float size, float old_factor) {
    const ui::FontStyle& st = label_style(glue, label);
    return font_line_old() || !st.ok() ? size * old_factor : font_line(glue, st, old_factor);
}

float row_size(RetailGlue& glue, const ui::Frame& label, float size) {
    const ui::FontStyle& st = label_style(glue, label);
    return font_line_old() || !st.ok() ? size : float(st.height);
}

void info_rows(RetailGlue& glue, ui::Frame& root, const campaign::MissionScript::Planet* p) {
    static constexpr struct {
        const char *title, *text, *title_key, *text_key;
        float size;
    } kRows[] = {{"MissionTitleLabel", "MissionTextLabel", "MissionTitle", "MissionName", 35.0f},
                 {"ObjectiveTitleLabel", "ObjectiveTextLabel", "PrimaryObjectiveTitle", "PrimaryObjectiveText", 24.0f},
                 {"BonusObjectiveTitleLabel", "BonusObjectiveTextLabel", "SecondaryObjectiveTitle", "SecondaryObjectiveText", 24.0f},
                 {"RewardTitleLabel", "RewardTextLabel", "RewardTitle", "RewardText", 24.0f},
                 {"ResearchTitleLabel", "ResearchTextLabel", "ResearchTitle", "ResearchText", 24.0f},
                 {"BonusTitleLabel", "BonusTextLabel", "BonusTitle", "BonusText", 24.0f}};
    std::string above;
    for (const auto& row : kRows) {
        const std::string text = p ? panel_text(field(*p, row.text_key)) : std::string();
        ui::Frame* title = panel_child(root, row.title);
        ui::Frame* body = panel_child(root, row.text);
        if (text.empty() || !title || !body) {
            panel_drop(root, row.title);
            panel_drop(root, row.text);
            continue;
        }
        panel_put(*title, "Text", strip_text_markup(field(*p, row.title_key)));
        panel_put(*body, "Text", text);
        const std::string style = wrapping_style(field(*p, row.text_key));
        if (!style.empty()) panel_put(*body, "Style", style);
        const float line = row_line(glue, *body, row.size, kLineBox), more = row_line(glue, *body, row.size, kLineStep) * float(std::count(text.begin(), text.end(), '\n'));
        const float sunk = style.empty() ? 0.0f : (line - row_size(glue, *body, row.size)) * 0.5f;
        panel_put(*title, "Height", std::to_string(row_line(glue, *title, 16.0f, kLineBox) + sunk));
        panel_put(*body, "Height", std::to_string(line + more));
        if (!above.empty()) anchor_to(*title, above, "20");
        above = row.text;
    }
}

bool inside(const ui::Rect& r, float x, float y) { return r.w > 0.0f && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

float blink(double clock_ms) { return 0.5f - 0.5f * float(std::cos(clock_ms * 2.0 * 3.14159265358979 / 1000.0)); }

}

bool window_keys_old() {
    static const bool old = std::getenv("OMC_WINDOW_KEYS_OLD") != nullptr;
    return old;
}

bool window_held_old() {
    static const bool old = std::getenv("OMC_WINDOW_HELD_OLD") != nullptr;
    return old;
}

bool PlanetWindow::old() {
    const char* e = std::getenv("OMC_PLANET_WINDOW_OLD");
    return e && *e && *e != '0';
}

PlanetShelf PlanetWindow::shelf(const Panel& panel, int first, bool follow) {
    PlanetShelf s;
    int chosen = -1;
    for (std::size_t i = 0; i < panel.planets.size(); ++i) {
        if (panel.planets[i].state == kHidden) continue;
        if (panel.planets[i].id == panel.selected) chosen = int(s.shown.size());
        s.shown.push_back(i);
    }
    const int all = int(s.shown.size()), last = std::max(0, all - kPage);
    if (follow && chosen >= 0 && (chosen < first || chosen >= first + kPage)) first = chosen / kPage * kPage;
    s.first = std::clamp(first, 0, last);
    s.on_page = std::min(kPage, all);
    s.before = s.first > 0;
    s.after = s.first < last;
    return s;
}

void PlanetWindow::tint(std::vector<std::uint8_t>& rgba, std::uint32_t rgb) {
    if (rgb == Panel::kNoTint) return;
    for (std::size_t i = 0; i + 3 < rgba.size(); i += 4)
        for (std::size_t c = 0; c < 3; ++c) rgba[i + c] = std::uint8_t(rgba[i + c] * ((rgb >> (16 - 8 * c)) & 0xff) / 255);
}

int PlanetWindow::turned(const Panel& panel, int first, int way) {
    return shelf(panel, first + way * (states_old() ? 1 : kPage), false).first;
}

void PlanetWindow::close() {
    menu_ = down_ = false;
    pressed_ = hover_ = Hot{};
    first_ = followed_ = 0;
    tag_.clear();
    kept_.forget();
}

bool PlanetWindow::arrange(RetailGlue& glue, const Panel& panel, std::uint32_t w, std::uint32_t h) {
    try {
        return arrange_whole(glue, panel, w, h);
    } catch (const MenuPending&) {
        if (!tag_.empty() && scene_.view_w == w && scene_.view_h == h) return true;
        down_ = true;
        throw;
    }
}

static void fill_places(RetailGlue& glue, ui::Frame& root, const PlanetWindow::Panel& panel, const PlanetShelf& next,
                        const std::vector<const PlanetWindow::Planet*>& shown, bool plain_states) {
    using Planet = PlanetWindow::Planet;
    constexpr int kPage = PlanetWindow::kPage;
    for (int i = 0; i < kPage; ++i) {
        const std::string name = "PlanetFrame" + std::to_string(i);
        ui::Frame* f = panel_child(root, name);
        if (!f) continue;
        if (i >= next.on_page) {
            panel_put(*f, "Visible", "false");
            continue;
        }
        const Planet& p = *shown[std::size_t(next.first + i)];
        panel_put(*f, "Visible", "true");
        if (ui::Frame* button = look_old() ? nullptr : panel_child(*f, "Button")) {
            if (ui::Frame* art = panel_child(*button, "NormalImage")) panel_native_size(glue, *art, "@@UI/PlanetPanelPlanetButtonNormal", 2);
            if (ui::Frame* art = panel_child(*button, "HoverImage")) panel_native_size(glue, *art, "@@UI/PlanetPanelPlanetButtonHover", 2);
        }
        const bool on = p.id == panel.selected;
        for (const char* part : {"SelectedDescriptionLabel", "SelectedNameLabel", "SelectedPortrait", "SelectedPlanetTextLabel"})
            if (ui::Frame* c = panel_child(*f, part)) panel_put(*c, "Visible", on ? "true" : "false");
        if (ui::Frame* c = panel_child(*f, "SelectedBorderImage")) panel_put(*c, "Visible", on || (!plain_states && p.state == kEmphasized) ? "true" : "false");
        for (const char* part : {"NameLabel", "Portrait", "PlanetTextLabel", "Button"})
            if (ui::Frame* c = panel_child(*f, part)) panel_put(*c, "Visible", on ? "false" : "true");
        panel_say(*f, "NameLabel", strip_text_markup(field(p, "PlanetName")));
        panel_say(*f, "SelectedNameLabel", strip_text_markup(field(p, "PlanetName")));
        panel_say(*f, "SelectedDescriptionLabel", strip_text_markup(field(p, "DescriptionText")));
        panel_say(*f, "PlanetTextLabel", strip_text_markup(field(p, "PlanetText")));
        panel_say(*f, "SelectedPlanetTextLabel", strip_text_markup(field(p, "PlanetText")));
    }
}

bool PlanetWindow::arrange_whole(RetailGlue& glue, const Panel& panel, std::uint32_t w, std::uint32_t h) {
    if (!w || !h || !glue.ready()) return false;
    const bool plain_states = states_old();
    const PlanetShelf next = shelf(panel, first_, !plain_states && panel.selected != followed_);
    first_ = next.first;
    followed_ = panel.selected;
    const auto shown_of = [plain_states](const Panel& from, const PlanetShelf& on, std::vector<const Planet*>& shown) {
        const Planet* chosen = nullptr;
        for (const std::size_t i : on.shown) shown.push_back(&from.planets[i]);
        for (const Planet& p : from.planets)
            if (p.id == from.selected && (plain_states || !lone_old() || p.state != kHidden)) chosen = &p;
        return chosen;
    };
    std::vector<const Planet*> shown;
    const Planet* const chosen = shown_of(panel, next, shown);
    const int on_page = next.on_page;

    std::string tag = "planets|" + panel.background + "|" + std::to_string(panel.selected) + "|" + std::to_string(first_) + "|" +
                      std::to_string(panel.contact_state) + "|" + std::to_string(int(panel.back_enabled)) + std::to_string(int(panel.dismiss_enabled)) + "|" + std::to_string(difficulty_);
    for (const Planet& p : panel.planets) {
        tag += "|" + std::to_string(p.id) + ":" + std::to_string(p.state);
        for (const auto& [k, v] : p.text) tag += "\x1f" + k + "\x1e" + v;
    }
    tag += "|" + panel.contact_model;
    const std::string sized = tag + "|" + RetailGlue::size_tag(w, h);
    if (sized == tag_ && !scene_.frames.empty()) {
        shelf_ = next;
        return true;
    }

    const auto edit = [&]() -> RetailGlue::WindowEdit { return [panel, next, shown_of, plain_states](RetailGlue& glue, RetailGlue::Scene&, ui::Frame& root) {
        std::vector<const Planet*> shown;
        const Planet* const chosen = shown_of(panel, next, shown);
        const int on_page = next.on_page;
        panel_put(root, "Visible", "true");
        for (const char* name : {"PlanetPanelTooltip", "SubtitleAnchor"}) panel_drop(root, name);
        panel_say(root, "TitleLabel", "@UI/PlanetPanelTitle");
        info_rows(glue, root, chosen);
        panel_say(root, "ContactTextLabel", chosen ? strip_text_markup(field(*chosen, "ContactName")) : std::string());
        panel_say(root, "TechnologyTextLabel", chosen ? strip_text_markup(field(*chosen, "TechnologyName")) : std::string());
        panel_say(root, "TechnologyDescriptionLabel", chosen ? panel_text(field(*chosen, "TechnologyText")) : std::string());
        if (chosen) panel_drop(root, "SelectPlanetLabel");
        if (int(shown.size()) <= kPage && (plain_states || look_old())) {
            panel_drop(root, "DecrementArrowButton");
            panel_drop(root, "IncrementArrowButton");
        }
        if (!frame_old())
            for (const char* button : {"DecrementArrowButton", "IncrementArrowButton"})
                if (ui::Frame* f = panel_child(root, button))
                    for (const char* part : {"NormalImage", "HoverImage"})
                        if (ui::Frame* image = panel_child(*f, part)) {
                            panel_put(*image, "Width", "80");
                            panel_put(*image, "Height", "80");
                        }
        if (panel.contact_state == kContactTalks || panel.contact_state == kContactGone) panel_drop(root, "ContactPlayButton");
        if (panel.contact_state != kContactTalks) panel_drop(root, "ContactStopButton");
        if (!panel.back_enabled && plain_states) panel_drop(root, "CloseButton");
        if (ui::Frame* back = panel_child(root, "FullscreenBackgroundImage"); back && !panel.background.empty()) panel_put_layer(*back, "Texture", panel.background);
        if (ui::Frame* icon = panel_child(root, "TechnologyImage")) {
            const std::string file = chosen ? field(*chosen, "TechnologyIconFilePath") : std::string();
            if (file.empty()) panel_drop(root, "TechnologyImage");
            else panel_put_layer(*icon, "Texture", file);
        }
        if (ui::Frame* pull = panel_child(root, "DifficultyPulldown")) {
            panel_drop(*pull, "MenuListBox");
            if (ui::Frame* box = panel_child(*pull, "ItemContainer")) box->type = "Label";
            const ui::PaintImage arrow = glue.image("@@UI/DifficultyPulldownArrow");
            for (const char* part : {"PulldownArrow", "PulldownArrowHover"})
                if (ui::Frame* a = panel_child(*pull, part); a && arrow.ok()) panel_put(*a, "Height", std::to_string(arrow.h / 2));
        }
        if (ui::Frame* guide = panel_child(root, "PlanetGuideFrame")) panel_put(*guide, "Width", std::to_string(kPlanetStep * float(on_page)));
        fill_places(glue, root, panel, next, shown, plain_states);
    }; };
    const RetailGlue::Scene* made = glue.window_scene(kTemplate, w, h, tag, edit);
    if (!made || made->frames.empty()) return false;
    glue.need(*made);
    glue.need_font(kLevelStyle);
    for (const char* ref : {kMenuArt, kMenuChosen, kMenuHover}) glue.image(ref);
    subtitle_need(glue);
    const auto shot = [&](const char* name, PlanetPicture kind, const std::string& link) {
        if (glue.find(*made, name) >= 0) glue.need_model(int(kind), link);
    };
    for (int i = 0; i < on_page && std::size_t(next.first + i) < shown.size(); ++i) shot("Portrait", PlanetPicture::Icon, field(*shown[std::size_t(next.first + i)], "PlanetModelLink"));
    if (chosen || !look_old()) shot("BackgroundPortrait", PlanetPicture::Planet, chosen ? field(*chosen, "BackgroundModelLink") : std::string(kNoPlanetView));
    if (chosen || !panel.contact_model.empty()) shot("ContactPortrait", PlanetPicture::Contact, panel.contact_model.empty() ? field(*chosen, "ContactModelLink") : panel.contact_model);
    if (chosen) shot("TechnologyUnitModelFrame", PlanetPicture::Unit, field(*chosen, "TechnologyUnitLink"));
    glue.hold(tag_.empty());
    scene_ = *made;
    fill_sides(scene_);
    shelf_ = next;
    tag_ = sized;

    hots_.clear();
    shots_.clear();
    const auto px = [&](std::size_t i) {
        const ui::Rect& r = scene_.frames[i].rect;
        const float k = scene_.scale();
        return ui::Rect{r.x * k, r.y * k, r.w * k, r.h * k};
    };
    int slot = -1, slot_depth = 0;
    for (std::size_t i = 0; i < scene_.frames.size(); ++i) {
        ui::SolvedFrame& f = scene_.frames[i];
        ui::PaintProps& p = scene_.props[i];
        if (slot >= 0 && f.depth <= slot_depth) slot = -1;
        if (f.name.size() == 12 && f.name.rfind("PlanetFrame", 0) == 0) {
            slot = f.name.back() - '0';
            slot_depth = f.depth;
            continue;
        }
        if (slot >= on_page) continue;
        const Planet* here = slot >= 0 ? shown[std::size_t(first_ + slot)] : nullptr;
        if (here) {
            if (f.name == "Button" && here->id != panel.selected) {
                f.name = "PlanetButton" + std::to_string(slot);
                hots_.push_back({px(i), Spot::Planet, here->id, f.name});
            }
            if (f.name == (here->id == panel.selected ? "SelectedPortrait" : "Portrait")) shots_.push_back({i, PlanetPicture::Icon, field(*here, "PlanetModelLink")});
            continue;
        }
        if (f.name == "ItemContainer") {
            f.text = glue.text(level_ref(difficulty_));
            p.has_text = true;
            p.style = kLevelStyle;
        }
        if (f.name == "BackgroundPortrait" && chosen) shots_.push_back({i, PlanetPicture::Planet, field(*chosen, "BackgroundModelLink")});
        if (f.name == "BackgroundPortrait" && !chosen && !look_old()) shots_.push_back({i, PlanetPicture::Planet, kNoPlanetView});
        if (f.name == "ContactPortrait" && (chosen || !panel.contact_model.empty()))
            shots_.push_back({i, PlanetPicture::Contact, panel.contact_model.empty() ? field(*chosen, "ContactModelLink") : panel.contact_model});
        if (f.name == "TechnologyUnitModelFrame" && chosen) shots_.push_back({i, PlanetPicture::Unit, field(*chosen, "TechnologyUnitLink")});
        static constexpr struct {
            const char* name;
            Spot spot;
        } kSpots[] = {{"LaunchButton", Spot::Launch},          {"ContactPlayButton", Spot::Contact},     {"ContactStopButton", Spot::Contact}, {"CloseButton", Spot::Close},
                      {"DifficultyPulldown", Spot::Difficulty}, {"DecrementArrowButton", Spot::Before}, {"IncrementArrowButton", Spot::After}};
        for (const auto& s : kSpots)
            if (f.name == s.name) hots_.push_back({px(i), s.spot, 0, f.name});
    }
    gather_tips(glue, panel);
    for (std::size_t i = 0; i < shots_.size(); ++i) {
        scene_.props[shots_[i].frame].layer[0].texture = shots_[i].link.empty() ? std::string() : "@shot" + std::to_string(i);
        scene_.props[shots_[i].frame].has_color = false;
    }
    if (!look_old())
        panel_grey_buttons(scene_, [&](const std::string& name) {
            if (name == "ContactPlayButton") return panel.contact_state == kContactOff;
            return (name == "LaunchButton" && !launches(panel)) || (name == "CloseButton" && !panel.back_enabled);
        });
    return true;
}

float PlanetWindow::menu_item() const {
    const float finger = 2.0f * touch_reach(scene_.view_h) / std::max(0.001f, scene_.scale());
    float room = 0.0f;
    for (const Hot& h : hots_)
        if (h.spot == Spot::Difficulty) room = (h.rect.y / std::max(0.001f, scene_.scale()) - 2.0f * kMenuInset) / float(kLevels);
    return std::max(kMenuItem, std::min(finger, room));
}

ui::Rect PlanetWindow::menu_rect() const {
    const float k = scene_.scale();
    const float tall = (2.0f * kMenuInset + menu_item() * float(kLevels)) * k;
    for (const Hot& h : hots_)
        if (h.spot == Spot::Difficulty) return {h.rect.x, h.rect.y - tall, h.rect.w, tall};
    return {};
}

const PlanetWindow::Hot* PlanetWindow::under(float x, float y) const {
    static thread_local Hot row;
    if (menu_) {
        const ui::Rect m = menu_rect();
        if (inside(m, x, y)) {
            const float k = scene_.scale(), item = menu_item() * k;
            row = {m, Spot::Level, std::clamp(1 + int((y - m.y - kMenuInset * k) / item), 1, kLevels), "level"};
            return &row;
        }
    }
    for (const Hot& h : hots_)
        if (inside(h.rect, x, y)) return &h;
    return touch_nearest(hots_, x, y, touch_reach(scene_.view_h), [](const Hot& h) { return h.spot != Spot::None; });
}

PlanetWindowAct PlanetWindow::step(RetailGlue& glue, const Panel& panel, std::uint32_t w, std::uint32_t h, const PlanetWindowInput& in) {
    using Kind = PlanetWindowAct::Kind;
    clock_ms_ = in.clock_ms;
    x_ = in.x;
    y_ = in.y;
    const bool fresh = tag_.empty();
    if (!arrange(glue, panel, w, h)) return {};
    if (fresh && in.down && !window_held_old()) down_ = true;
    const Hot* at = under(in.x, in.y);
    hover_ = at ? *at : Hot{};
    const bool pressed = in.down && !down_, released = !in.down && down_;
    down_ = in.down;
    if (pressed) pressed_ = hover_;
    static const bool wheel_old = std::getenv("OMC_PANEL_LIST_KEYS_OLD") != nullptr;
    const auto has = [&](const char* key) { return std::find(in.keys.begin(), in.keys.end(), key) != in.keys.end(); };
    if (const int way = wheel_old || menu_ ? 0 : in.wheel < 0.0f || has("PageDown") ? 1 : in.wheel > 0.0f || has("PageUp") ? -1 : 0) first_ = turned(panel, first_, way);

    PlanetWindowAct act;
    const auto launch = [&] {
        if (launches(panel)) act = {Kind::Launch, panel.selected};
    };
    if (released) {
        const Hot was = std::exchange(pressed_, Hot{});
        const std::string before = std::exchange(tapped_, std::string());
        if (!touch_tips_old() && !menu_ && was.spot == hover_.spot && was.value == hover_.value && (was.spot == Spot::None || was.spot == Spot::Planet)) {
            const bool planet = was.spot == Spot::Planet;
            const Tip* tip = planet ? tip_at(was.rect.x + 0.5f * was.rect.w, was.rect.y + 0.5f * was.rect.h) : tip_at(in.x, in.y);
            if (tip && tip->text != before) {
                tapped_ = tip->text;
                return act;
            }
        }
        if (was.spot != hover_.spot || was.value != hover_.value || was.spot == Spot::None) {
            menu_ = false;
            return act;
        }
        const bool open = menu_;
        menu_ = false;
        switch (was.spot) {
            case Spot::Launch: launch(); break;
            case Spot::Contact:
                if (panel.contact_state != kContactOff) act.kind = Kind::Contact;
                break;
            case Spot::Close:
                if (panel.back_enabled) act.kind = Kind::Close;
                break;
            case Spot::Difficulty: menu_ = !open; break;
            case Spot::Level: difficulty_ = was.value; break;
            case Spot::Planet: act = {Kind::Select, was.value}; break;
            case Spot::Before: first_ = turned(panel, first_, -1); break;
            case Spot::After: first_ = turned(panel, first_, 1); break;
            default: break;
        }
        return act;
    }
    const auto key = [&](const char* ref) {
        const std::string want = glue.text(ref);
        return !want.empty() && std::find(in.keys.begin(), in.keys.end(), want) != in.keys.end();
    };
    if (in.escape && menu_) menu_ = false;
    else if ((in.escape || key("@UI/Close_Hotkey")) && panel.back_enabled) act.kind = Kind::Close;
    else if (in.enter || key("@UI/PlanetPanelLaunch_Hotkey")) launch();
    return act;
}

ui::Rect PlanetWindow::place(const std::string& name) const {
    const float k = scene_.scale();
    for (const ui::SolvedFrame& f : scene_.frames)
        if (f.name == name) return {f.rect.x * k, f.rect.y * k, f.rect.w * k, f.rect.h * k};
    return {};
}

void PlanetWindow::subtitle(RetailGlue& glue, const std::string& speaker, const std::string& text, std::vector<std::uint8_t>& out, std::uint32_t w,
                            std::uint32_t h) const {
    const ui::Rect planet = place("BackgroundPortrait"), launch = place("LaunchButton");
    if (planet.w <= 0.0f) return;
    const RetailGlue::AtOnce now(glue);
    constexpr float kSide = 40.0f;
    const float k = scene_.scale();
    subtitle_box(glue, {{speaker, text}}, {planet.x + kSide * k, launch.y + 10.0f * k, planet.w - 2.0f * kSide * k, k}, out, w, h);
}

bool PlanetWindow::paint(RetailGlue& glue, const Panel& panel, const PlanetPictures& pictures, std::vector<std::uint8_t>& out, std::uint32_t w,
                         std::uint32_t h, const KeptPaint::Draw& over) {
    if (!arrange(glue, panel, w, h)) return false;
    const RetailGlue::AtOnce now(glue, true);
    const float k = scene_.scale();
    std::vector<ui::PaintImage> images(shots_.size());
    for (std::size_t i = 0; i < shots_.size(); ++i) {
        const ui::Rect& r = scene_.frames[shots_[i].frame].rect;
        if (pictures && !shots_[i].link.empty()) images[i] = pictures(shots_[i].kind, shots_[i].link, int(std::lround(r.w * k)), int(std::lround(r.h * k)));
    }
    kept_.run_solid(out, w, h, [&](std::vector<std::uint8_t>& to) {
        draw(glue, panel, images, to, w, h);
        if (over) over(to);
    });
    return true;
}

void PlanetWindow::draw(RetailGlue& glue, const Panel& panel, const std::vector<ui::PaintImage>& images, std::vector<std::uint8_t>& out, std::uint32_t w,
                        std::uint32_t h) {
    const float k = scene_.scale();
    if (ui::PaintProbe& probe = ui::paint_probe(); probe.on)
        for (std::size_t i = 0; i < images.size(); ++i) {
            if (!images[i].ok()) continue;
            const ui::Rect r = glue.px_rect(scene_, int(shots_[i].frame));
            ui::PaintHash id;
            id.every(images[i].rgba->data(), images[i].rgba->size());
            probe.note(int(r.x), int(r.y), int(r.x + r.w) + 1, int(r.y + r.h) + 1, id.h);
        }
    ui::PaintTarget target;
    target.rgba = &out;
    target.w = w;
    target.h = h;
    ui::PaintEnv env;
    env.sx = env.sy = env.tex_scale = k;
    env.image = [&](const std::string& ref) {
        if (ref.rfind("@shot", 0) == 0) return images[std::size_t(std::atoi(ref.c_str() + 5))];
        return panel_image(glue, ref);
    };
    const bool plain_states = states_old();
    const auto emphasized = [&](int id) {
        return std::any_of(panel.planets.begin(), panel.planets.end(), [id](const Planet& p) { return p.id == id && p.state == kEmphasized; });
    };
    const bool over_level = hover_.spot == Spot::Difficulty;
    env.skip = [&](const ui::SolvedFrame& f) {
        if (f.type == "BlurFrame") return true;
        if (f.name == "PulldownArrow") return over_level;
        return f.name == "PulldownArrowHover" && !over_level;
    };
    env.look = [&](const std::string& owner) {
        ui::FrameLook look;
        look.hover = owner == hover_.owner ? 1.0f : 0.0f;
        look.pressed = pressed_.spot != Spot::None && owner == pressed_.owner && owner == hover_.owner;
        if (owner == "ContactPlayButton") {
            look.disabled = panel.contact_state == kContactOff;
            if (panel.contact_state == kContactBlinks) look.hover = std::max(look.hover, blink(clock_ms_));
        }
        if (owner == "CloseButton") look.disabled = !panel.back_enabled;
        if (!plain_states) {
            if (owner == "DecrementArrowButton") look.disabled = !shelf_.before;
            if (owner == "IncrementArrowButton") look.disabled = !shelf_.after;
            for (const Hot& hot : hots_)
                if (hot.spot == Spot::Planet && hot.owner == owner && emphasized(hot.value)) look.hover = std::max(look.hover, blink(clock_ms_));
        }
        if (owner == "LaunchButton") look.disabled = !launches(panel);
        return look;
    };
    const std::string launch = glue.text(kLaunchText), shut = glue.text(kCloseText);
    const int launch_hot = glue.hot_letter(kLaunchText), shut_hot = glue.hot_letter(kCloseText);
    const PanelCanvas canvas{out, w, h, k};
    env.label = [&](const ui::SolvedFrame& f, const ui::PaintProps& p, int x0, int y0, int x1, int y1, const ui::FrameLook& look, float alpha) {
        const int hot = f.text == launch ? launch_hot : f.text == shut ? shut_hot : -1;
        panel_label(glue, canvas, f, p, {float(x0), float(y0), float(x1 - x0), float(y1 - y0)}, look, alpha, hot);
    };
    ui::paint_layout(target, scene_.frames, scene_.props, env);
    if (!menu_) draw_tip(glue, out, w, h);

    if (menu_) {
        const ui::Rect m = menu_rect();
        const auto art = [&](const char* ref, const ui::Rect& r, bool rotated) {
            if (const ui::PaintImage im = glue.image(ref); im.ok())
                ui::blit_border(target, int(r.x), int(r.y), int(r.x + r.w), int(r.y + r.h), im, rotated, k, 0x7d, 0xd1, 0xe9, 1.0f, false);
        };
        art(kMenuArt, m, true);
        const float item = menu_item() * k;
        for (int level = 1; level <= kLevels; ++level) {
            const ui::Rect r{m.x + kMenuInset * k, m.y + kMenuInset * k + item * float(level - 1), m.w - 2.0f * kMenuInset * k, item};
            const ui::Rect mark{r.x - 10.0f * k, r.y - 4.0f * k, r.w + 20.0f * k, r.h + 8.0f * k};
            const bool hot = hover_.spot == Spot::Level && hover_.value == level;
            if (level == difficulty_) art(kMenuChosen, mark, false);
            if (hot) art(kMenuHover, mark, false);
            glue.draw_label(out, w, h, int(r.x), int(r.y), int(r.x + r.w), int(r.y + r.h), glue.text(level_ref(level)), kLevelStyle, k, ui::FrameLook{}, 1.0f);
        }
    }
}

}
