#include "omc/app/planet_window.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

#include "omc/app/hud_message_log.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/core/xml.hpp"

namespace omc::app {

namespace {

constexpr const char* kTemplate = "PlanetPanel/PlanetPanelTemplate";
constexpr const char* kLaunchText = "@UI/PlanetPanelLaunch";
constexpr const char* kCloseText = "@UI/Close_Control";
constexpr float kPlanetStep = 220.0f;
constexpr int kLevels = 4;
constexpr float kLineBox = 1.42f, kLineStep = 1.22f, kSubtitleLine = 1.27f;
constexpr std::uint8_t kSpeakerRgb[3] = {0xe8, 0xc0, 0x28};
constexpr float kMenuItem = 34.0f, kMenuInset = 16.0f;

constexpr int kHidden = 0, kEmphasized = 2;

enum ContactState { kContactOff = 0, kContactBlinks = 1, kContactPlay = 2, kContactTalks = 3, kContactGone = 4 };

bool lone_old() {
    const char* e = std::getenv("OMC_LONE_PLANET_OLD");
    return e && *e && *e != '0';
}

bool states_old() {
    const char* e = std::getenv("OMC_PLANET_STATES_OLD");
    return e && *e && *e != '0';
}

std::string plain(const std::string& marked) {
    std::string out;
    std::size_t from = 0;
    for (std::size_t at; (at = marked.find("<n/>", from)) != std::string::npos; from = at + 4) out += strip_text_markup(marked.substr(from, at - from)) + '\n';
    return out + strip_text_markup(marked.substr(from));
}

std::string level_ref(int level) { return "@UI/Difficulty0" + std::to_string(level) + "Campaign"; }

std::string field(const campaign::MissionScript::Planet& p, const char* key) {
    const auto it = p.text.find(key);
    return it == p.text.end() ? std::string() : it->second;
}

void put(ui::Frame& f, const char* name, const std::string& value) {
    f.props.erase(std::remove_if(f.props.begin(), f.props.end(), [&](const core::XmlNode& n) { return n.name == name; }), f.props.end());
    f.props.push_back(core::XmlNode{name, {{"val", value}}, {}, {}});
}

void put_texture(ui::Frame& f, const std::string& value) {
    f.props.erase(std::remove_if(f.props.begin(), f.props.end(), [](const core::XmlNode& n) { return n.name == "Texture"; }), f.props.end());
    f.props.push_back(core::XmlNode{"Texture", {{"val", value}, {"layer", "0"}}, {}, {}});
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

ui::Frame* child(ui::Frame& f, const std::string& name) {
    for (ui::Frame& c : f.children)
        if (c.name == name) return &c;
    return nullptr;
}

void drop(ui::Frame& f, const std::string& name) {
    f.children.erase(std::remove_if(f.children.begin(), f.children.end(), [&](const ui::Frame& c) { return c.name == name; }), f.children.end());
}

void say(ui::Frame& root, const char* name, const std::string& text) {
    if (ui::Frame* f = child(root, name)) put(*f, "Text", text);
}

void info_rows(ui::Frame& root, const campaign::MissionScript::Planet* p) {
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
        const std::string text = p ? plain(field(*p, row.text_key)) : std::string();
        ui::Frame* title = child(root, row.title);
        ui::Frame* body = child(root, row.text);
        if (text.empty() || !title || !body) {
            drop(root, row.title);
            drop(root, row.text);
            continue;
        }
        put(*title, "Text", strip_text_markup(field(*p, row.title_key)));
        put(*body, "Text", text);
        const float more = kLineStep * float(std::count(text.begin(), text.end(), '\n'));
        put(*title, "Height", std::to_string(16.0f * kLineBox));
        put(*body, "Height", std::to_string(row.size * (kLineBox + more)));
        if (!above.empty()) anchor_to(*title, above, "20");
        above = row.text;
    }
}

bool inside(const ui::Rect& r, float x, float y) { return r.w > 0.0f && x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }

std::vector<std::string> broken(RetailGlue& glue, const std::string& text, const std::string& style, float k, float room) {
    return wrap_text(text, int(room), [&](const std::string& s) { return int(glue.text_width(s, style, k)); });
}

float blink(double clock_ms) { return 0.5f - 0.5f * float(std::cos(clock_ms * 2.0 * 3.14159265358979 / 1000.0)); }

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

int PlanetWindow::turned(const Panel& panel, int first, int way) {
    return shelf(panel, first + way * (states_old() ? 1 : kPage), false).first;
}

void PlanetWindow::close() {
    menu_ = down_ = false;
    pressed_ = hover_ = Hot{};
    first_ = followed_ = 0;
    tag_.clear();
}

bool PlanetWindow::arrange(RetailGlue& glue, const Panel& panel, std::uint32_t w, std::uint32_t h) {
    if (!w || !h || !glue.ready()) return false;
    const bool plain_states = states_old();
    shelf_ = shelf(panel, first_, !plain_states && panel.selected != followed_);
    first_ = shelf_.first;
    followed_ = panel.selected;
    std::vector<const Planet*> shown;
    for (const std::size_t i : shelf_.shown) shown.push_back(&panel.planets[i]);
    const Planet* chosen = nullptr;
    for (const Planet& p : panel.planets)
        if (p.id == panel.selected && (plain_states || !lone_old() || p.state != kHidden)) chosen = &p;
    const int on_page = shelf_.on_page;

    std::string tag = "planets|" + panel.background + "|" + std::to_string(panel.selected) + "|" + std::to_string(first_) + "|" +
                      std::to_string(panel.contact_state) + "|" + std::to_string(int(panel.back_enabled)) + "|" + std::to_string(difficulty_);
    for (const Planet& p : panel.planets) {
        tag += "|" + std::to_string(p.id) + ":" + std::to_string(p.state);
        for (const auto& [k, v] : p.text) tag += "\x1f" + k + "\x1e" + v;
    }
    const std::string sized = tag + "|" + std::to_string(w) + "x" + std::to_string(h);
    if (sized == tag_ && !scene_.frames.empty()) return true;

    const RetailGlue::Edit edit = [&](ui::Frame& root) {
        put(root, "Visible", "true");
        for (const char* name : {"PlanetPanelTooltip", "SubtitleAnchor"}) drop(root, name);
        say(root, "TitleLabel", "@UI/PlanetPanelTitle");
        info_rows(root, chosen);
        say(root, "ContactTextLabel", chosen ? strip_text_markup(field(*chosen, "ContactName")) : std::string());
        say(root, "TechnologyTextLabel", chosen ? strip_text_markup(field(*chosen, "TechnologyName")) : std::string());
        say(root, "TechnologyDescriptionLabel", chosen ? plain(field(*chosen, "TechnologyText")) : std::string());
        if (chosen) drop(root, "SelectPlanetLabel");
        if (int(shown.size()) <= kPage) {
            drop(root, "DecrementArrowButton");
            drop(root, "IncrementArrowButton");
        }
        if (panel.contact_state == kContactTalks || panel.contact_state == kContactGone) drop(root, "ContactPlayButton");
        if (panel.contact_state != kContactTalks) drop(root, "ContactStopButton");
        if (!panel.back_enabled && plain_states) drop(root, "CloseButton");
        if (ui::Frame* back = child(root, "FullscreenBackgroundImage"); back && !panel.background.empty()) put_texture(*back, panel.background);
        if (ui::Frame* icon = child(root, "TechnologyImage")) {
            const std::string file = chosen ? field(*chosen, "TechnologyIconFilePath") : std::string();
            if (file.empty()) drop(root, "TechnologyImage");
            else put_texture(*icon, file);
        }
        if (ui::Frame* pull = child(root, "DifficultyPulldown")) {
            drop(*pull, "MenuListBox");
            if (ui::Frame* box = child(*pull, "ItemContainer")) box->type = "Label";
            const ui::PaintImage arrow = glue.image("@@UI/DifficultyPulldownArrow");
            for (const char* part : {"PulldownArrow", "PulldownArrowHover"})
                if (ui::Frame* a = child(*pull, part); a && arrow.ok()) put(*a, "Height", std::to_string(arrow.h / 2));
        }
        if (ui::Frame* guide = child(root, "PlanetGuideFrame")) put(*guide, "Width", std::to_string(kPlanetStep * float(on_page)));
        for (int i = 0; i < kPage; ++i) {
            const std::string name = "PlanetFrame" + std::to_string(i);
            ui::Frame* f = child(root, name);
            if (!f) continue;
            if (i >= on_page) {
                put(*f, "Visible", "false");
                continue;
            }
            const Planet& p = *shown[std::size_t(first_ + i)];
            put(*f, "Visible", "true");
            const bool on = p.id == panel.selected;
            for (const char* part : {"SelectedDescriptionLabel", "SelectedNameLabel", "SelectedPortrait", "SelectedPlanetTextLabel"})
                if (ui::Frame* c = child(*f, part)) put(*c, "Visible", on ? "true" : "false");
            if (ui::Frame* c = child(*f, "SelectedBorderImage")) put(*c, "Visible", on || (!plain_states && p.state == kEmphasized) ? "true" : "false");
            for (const char* part : {"NameLabel", "Portrait", "PlanetTextLabel", "Button"})
                if (ui::Frame* c = child(*f, part)) put(*c, "Visible", on ? "false" : "true");
            say(*f, "NameLabel", strip_text_markup(field(p, "PlanetName")));
            say(*f, "SelectedNameLabel", strip_text_markup(field(p, "PlanetName")));
            say(*f, "SelectedDescriptionLabel", strip_text_markup(field(p, "DescriptionText")));
            say(*f, "PlanetTextLabel", strip_text_markup(field(p, "PlanetText")));
            say(*f, "SelectedPlanetTextLabel", strip_text_markup(field(p, "PlanetText")));
        }
    };
    const RetailGlue::Scene* made = glue.scene(kTemplate, w, h, tag, edit);
    if (!made || made->frames.empty()) return false;
    scene_ = *made;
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
            p.style = "@@PlanetPanelLaunchButton";
        }
        if (f.name == "BackgroundPortrait" && chosen) shots_.push_back({i, PlanetPicture::Planet, field(*chosen, "BackgroundModelLink")});
        if (f.name == "ContactPortrait" && chosen) shots_.push_back({i, PlanetPicture::Contact, field(*chosen, "ContactModelLink")});
        if (f.name == "TechnologyUnitModelFrame" && chosen) shots_.push_back({i, PlanetPicture::Unit, field(*chosen, "TechnologyUnitLink")});
        static constexpr struct {
            const char* name;
            Spot spot;
        } kSpots[] = {{"LaunchButton", Spot::Launch},          {"ContactPlayButton", Spot::Contact},     {"ContactStopButton", Spot::Contact}, {"CloseButton", Spot::Close},
                      {"DifficultyPulldown", Spot::Difficulty}, {"DecrementArrowButton", Spot::Before}, {"IncrementArrowButton", Spot::After}};
        for (const auto& s : kSpots)
            if (f.name == s.name) hots_.push_back({px(i), s.spot, 0, f.name});
    }
    for (std::size_t i = 0; i < shots_.size(); ++i) {
        scene_.props[shots_[i].frame].layer[0].texture = shots_[i].link.empty() ? std::string() : "@shot" + std::to_string(i);
        scene_.props[shots_[i].frame].has_color = false;
    }
    return true;
}

ui::Rect PlanetWindow::menu_rect() const {
    const float k = scene_.scale();
    const float tall = (2.0f * kMenuInset + kMenuItem * float(kLevels)) * k;
    for (const Hot& h : hots_)
        if (h.spot == Spot::Difficulty) return {h.rect.x, h.rect.y - tall, h.rect.w, tall};
    return {};
}

const PlanetWindow::Hot* PlanetWindow::under(float x, float y) const {
    static thread_local Hot row;
    if (menu_) {
        const ui::Rect m = menu_rect();
        if (inside(m, x, y)) {
            const float k = scene_.scale(), item = kMenuItem * k;
            row = {m, Spot::Level, std::clamp(1 + int((y - m.y - kMenuInset * k) / item), 1, kLevels), "level"};
            return &row;
        }
    }
    for (const Hot& h : hots_)
        if (inside(h.rect, x, y)) return &h;
    return nullptr;
}

PlanetWindowAct PlanetWindow::step(RetailGlue& glue, const Panel& panel, std::uint32_t w, std::uint32_t h, const PlanetWindowInput& in) {
    using Kind = PlanetWindowAct::Kind;
    clock_ms_ = in.clock_ms;
    if (!arrange(glue, panel, w, h)) return {};
    const Hot* at = under(in.x, in.y);
    hover_ = at ? *at : Hot{};
    const bool pressed = in.down && !down_, released = !in.down && down_;
    down_ = in.down;
    if (pressed) pressed_ = hover_;

    PlanetWindowAct act;
    const auto launch = [&] {
        if (panel.selected) act = {Kind::Launch, panel.selected};
    };
    if (released) {
        const Hot was = std::exchange(pressed_, Hot{});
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
    if (text.empty() || planet.w <= 0.0f || out.size() < std::size_t(w) * h * 4) return;
    constexpr const char* kStyle = "@@SubtitlePanel";
    constexpr float kSide = 40.0f, kEdge = 15.0f;
    const float k = scene_.scale();
    const std::string name = speaker.empty() ? std::string() : speaker + ": ";
    const std::vector<std::string> lines = broken(glue, name + text, kStyle, k, planet.w / k - 2.0f * (kSide + kEdge));
    float wide = 0.0f;
    for (const std::string& l : lines) wide = std::max(wide, glue.text_width(l, kStyle, k));
    const ui::FontStyle& st = glue.style(kStyle);
    const float line = kSubtitleLine * float(st.height) * k, edge = kEdge * k;
    const ui::Rect box{planet.x + kSide * k, launch.y + 10.0f * k - 2.0f * edge - line * float(lines.size()), wide * k + 2.0f * edge, line * float(lines.size()) + 2.0f * edge};
    ui::PaintTarget target;
    target.rgba = &out;
    target.w = w;
    target.h = h;
    if (const ui::PaintImage im = glue.image("@@UI/SubtitleBorder"); im.ok())
        ui::blit_border(target, int(box.x), int(box.y), int(box.x + box.w), int(box.y + box.h), im, true, k, 255, 255, 255, 1.0f, false);
    const int x0 = int(box.x + edge), x1 = int(box.x + box.w);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const int y0 = int(box.y + edge + line * float(i)), y1 = int(box.y + edge + line * float(i + 1));
        glue.draw_label(out, w, h, x0, y0, x1, y1, lines[i], kStyle, k, ui::FrameLook{}, 1.0f);
        if (i || name.empty()) continue;
        const int em = std::max(1, int(std::lround(float(st.height) * k)));
        const render::OverlayFont* kept = draw::active_font();
        const bool shade = draw::text_shadow_off();
        if (const render::OverlayFont* f = glue.font(st)) draw::set_active_font(f);
        draw::text_shadow_off() = true;
        draw::text_em(out, w, h, x0, (y0 + y1 - draw::text_h_em(em)) / 2, name, em, 0.0f, kSpeakerRgb[0], kSpeakerRgb[1], kSpeakerRgb[2]);
        draw::text_shadow_off() = shade;
        draw::set_active_font(kept);
    }
}

bool PlanetWindow::paint(RetailGlue& glue, const Panel& panel, const PlanetPictures& pictures, std::vector<std::uint8_t>& out, std::uint32_t w,
                         std::uint32_t h) {
    if (!arrange(glue, panel, w, h)) return false;
    out.assign(std::size_t(w) * h * 4, 0);
    for (std::size_t i = 3; i < out.size(); i += 4) out[i] = 255;

    const float k = scene_.scale();
    std::vector<ui::PaintImage> images(shots_.size());
    for (std::size_t i = 0; i < shots_.size(); ++i) {
        const ui::Rect& r = scene_.frames[shots_[i].frame].rect;
        if (pictures && !shots_[i].link.empty()) images[i] = pictures(shots_[i].kind, shots_[i].link, int(std::lround(r.w * k)), int(std::lround(r.h * k)));
    }
    ui::PaintTarget target;
    target.rgba = &out;
    target.w = w;
    target.h = h;
    ui::PaintEnv env;
    env.sx = env.sy = env.tex_scale = k;
    env.image = [&](const std::string& ref) {
        if (ref.rfind("@shot", 0) == 0) return images[std::size_t(std::atoi(ref.c_str() + 5))];
        return glue.image(ref);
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
        if (owner == "LaunchButton") look.disabled = panel.selected == 0;
        return look;
    };
    const std::string launch = glue.text(kLaunchText), shut = glue.text(kCloseText);
    const int launch_hot = glue.hot_letter(kLaunchText), shut_hot = glue.hot_letter(kCloseText);
    env.label = [&](const ui::SolvedFrame& f, const ui::PaintProps& p, int x0, int y0, int x1, int y1, const ui::FrameLook& look, float alpha) {
        const int hot = f.text == launch ? launch_hot : f.text == shut ? shut_hot : -1;
        const ui::FontStyle& st = glue.style(p.style);
        const float step = kLineStep * float(st.height) * k, seen = std::clamp(alpha * float(st.has_color ? st.a : 255) / 255.0f, 0.0f, 1.0f);
        const std::vector<std::string> lines = hot >= 0 ? std::vector<std::string>{f.text} : broken(glue, f.text, p.style, k, float(x1 - x0) / k + 1.0f);
        const float tall = step * float(lines.size() > 1 ? lines.size() - 1 : 0);
        const float up = st.vjustify == "Middle" ? tall * 0.5f : st.vjustify == "Bottom" ? tall : 0.0f;
        const int pad = std::max(4, int(8.0f * k));
        const int top = std::clamp(int(float(y0) - up) - pad, 0, int(h)), low = std::clamp(int(float(y1) + tall) + pad, top, int(h));
        const std::size_t from = std::size_t(top) * w * 4, count = std::size_t(low - top) * w * 4;
        under_.assign(out.begin() + std::ptrdiff_t(from), out.begin() + std::ptrdiff_t(from + count));
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const int dy = int(std::lround(step * float(i) - up));
            glue.draw_label(out, w, h, x0, y0 + dy, x1, y1 + dy, lines[i], p.style, k, look, 1.0f, hot);
        }
        if (seen < 1.0f)
            for (std::size_t i = 0; i < count; ++i)
                if (out[from + i] != under_[i]) out[from + i] = std::uint8_t(std::lround(float(under_[i]) + (float(out[from + i]) - float(under_[i])) * seen));
    };
    ui::paint_layout(target, scene_.frames, scene_.props, env);

    if (menu_) {
        const ui::Rect m = menu_rect();
        const auto art = [&](const char* ref, const ui::Rect& r, bool rotated) {
            if (const ui::PaintImage im = glue.image(ref); im.ok())
                ui::blit_border(target, int(r.x), int(r.y), int(r.x + r.w), int(r.y + r.h), im, rotated, k, 0x7d, 0xd1, 0xe9, 1.0f, false);
        };
        art("@@UI/DifficultyPulldownMenuBackground", m, true);
        const float item = kMenuItem * k;
        for (int level = 1; level <= kLevels; ++level) {
            const ui::Rect r{m.x + kMenuInset * k, m.y + kMenuInset * k + item * float(level - 1), m.w - 2.0f * kMenuInset * k, item};
            const ui::Rect mark{r.x - 10.0f * k, r.y - 4.0f * k, r.w + 20.0f * k, r.h + 8.0f * k};
            const bool hot = hover_.spot == Spot::Level && hover_.value == level;
            if (level == difficulty_) art("@@UI/DifficultyPulldownMenuSelected", mark, false);
            if (hot) art("@@UI/DifficultyPulldownMenuHover", mark, false);
            glue.draw_label(out, w, h, int(r.x), int(r.y), int(r.x + r.w), int(r.y + r.h), glue.text(level_ref(level)), "@@PlanetPanelLaunchButton", k, ui::FrameLook{}, 1.0f);
        }
    }
    return true;
}

}
