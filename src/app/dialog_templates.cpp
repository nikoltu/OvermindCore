#include "omc/app/dialog_templates.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

#include "omc/app/dialog_view.hpp"
#include "omc/app/panel_label.hpp"
#include "omc/core/xml.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::app {

using namespace campaign;

namespace {

constexpr char kSkin[] = "Terr";

template <typename Node, typename Child>
Node walk_path(Node from, Node none, const std::string& path, const Child& child) {
    for (std::size_t at = 0; at < path.size() && from != none;) {
        const std::size_t end = std::min(path.find('/', at), path.size());
        if (end > at) from = child(from, path.substr(at, end - at));
        at = end + 1;
    }
    return from;
}

ui::Frame* child_label(ui::Frame& f) {
    if (f.type == "Label") return &f;
    if (ui::Frame* named = panel_child(f, "Label")) return named;
    for (ui::Frame& c : f.children)
        if (ui::Frame* found = child_label(c)) return found;
    return nullptr;
}

int scene_child(const RetailGlue::Scene& s, int from, const std::string& name) {
    const int depth = s.frames[std::size_t(from)].depth;
    for (std::size_t j = std::size_t(from) + 1; j < s.frames.size() && s.frames[j].depth > depth; ++j)
        if (s.frames[j].depth == depth + 1 && s.frames[j].name == name) return int(j);
    return -1;
}

std::size_t slot_of(const DialogTemplates::Parts& parts, std::int32_t id) {
    std::size_t k = 0;
    while (k < parts.size() && parts[k]->id != id) ++k;
    return k;
}

bool value_old() {
    static const bool old = std::getenv("OMC_TEMPLATE_VALUE_OLD") != nullptr;
    return old;
}

std::string words_of(const DialogItem& i, int player, const DialogTemplates::Typed& typed) {
    if (value_old()) return i.text.of(player);
    if (typed.item == i.id) return typed.text + "|";
    const std::int32_t at = i.selected.of(player);
    if (i.type == DialogItemType::PullDown && at >= 0 && std::size_t(at) < i.entries.of(player).size()) return i.entries.of(player)[std::size_t(at)];
    return i.text.of(player);
}

void put_picture(ui::Frame& button, const char* part, const DialogImage& image) {
    ui::Frame* f = image.ref.empty() ? nullptr : panel_child(button, part);
    if (f) panel_put_layer(*f, "Texture", image.ref);
}

void dress(ui::Frame& f, const DialogItem& i, int player, const DialogTemplates::Typed& typed) {
    if (!i.visible.of(player)) panel_put(f, "Visible", "false");
    else if (i.visible_set || !i.part_of) panel_put(f, "Visible", "true");
    const DialogSize& size = i.size.of(player);
    if (size.w > 0) panel_put(f, "Width", std::to_string(size.w));
    if (size.h > 0) panel_put(f, "Height", std::to_string(size.h));
    ui::Frame* label = child_label(f);
    const std::string words = words_of(i, player, typed);
    if (label && (!words.empty() || (i.type == DialogItemType::Edit && !value_old()))) panel_put(*label, "Text", panel_text(words));
    if (label && !i.style.of(player).empty()) panel_put(*label, "Style", i.style.of(player));
    if ((f.type == "Button" || f.type == "CheckBox") && !value_old()) {
        put_picture(f, "NormalImage", i.image.of(player));
        put_picture(f, "HoverImage", i.hover_image.of(player).ref.empty() ? i.image.of(player) : i.hover_image.of(player));
    }
    if (f.type != "Image") return;
    if (!i.image.of(player).ref.empty()) panel_put_layer(f, "Texture", i.image.of(player).ref);
    if (const DialogColor& c = i.color.of(player); c.set) panel_put(f, "Color", std::to_string(c.r) + "," + std::to_string(c.g) + "," + std::to_string(c.b));
}

std::string tag_of(const DialogTemplates::Parts& parts, int player, const DialogTemplates::Typed& typed) {
    std::string tag = "control";
    for (const DialogItem* i : parts) {
        const DialogSize& s = i->size.of(player);
        const DialogColor& c = i->color.of(player);
        for (const std::string& word : {std::to_string(i->id), i->part, words_of(*i, player, typed), i->style.of(player), i->image.of(player).ref, i->hover_image.of(player).ref,
                                        std::to_string(s.w) + "x" + std::to_string(s.h),
                                        c.set ? std::to_string(c.r) + "," + std::to_string(c.g) + "," + std::to_string(c.b) : std::string(),
                                        std::string(i->visible.of(player) ? "on" : "off") + (i->visible_set ? "!" : "")})
            tag += '\x1f' + word;
    }
    return tag;
}

void drop_anchors(ui::Frame& f) {
    f.props.erase(std::remove_if(f.props.begin(), f.props.end(), [](const core::XmlNode& n) { return n.name == "Anchor"; }), f.props.end());
}

bool look_old() {
    static const bool old = std::getenv("OMC_TEMPLATE_LOOK_OLD") != nullptr;
    return old;
}

bool model_old() {
    static const bool old = std::getenv("OMC_TEMPLATE_MODEL_OLD") != nullptr;
    return old;
}

bool scene_old() {
    static const bool old = std::getenv("OMC_CUTSCENE_FRAME_OLD") != nullptr;
    return old;
}

bool model_frame(const std::string& type) { return type == "Portrait" || type == "Model"; }

std::string value_of(const ui::Frame& f, const char* prop) {
    const core::XmlNode* n = f.prop(prop);
    return n ? n->attr_or("val", "") : std::string();
}

void trace(const char* what, const std::string& name) {
    static const bool on = std::getenv("OMC_DIALOG_TEMPLATE_TRACE") != nullptr;
    if (on) std::fprintf(stderr, "[dialog] %s %s\n", what, name.c_str());
}

}

DialogTemplates::Parts DialogTemplates::parts_of(const DialogSystem& dialogs, const DialogItem& root) {
    Parts out{&root};
    for (const auto& [id, i] : dialogs.items())
        if (i.part_of && slot_of(out, i.part_of) < out.size()) out.push_back(&i);
    return out;
}

bool DialogTemplates::worded(std::int32_t root, std::size_t part) const {
    const auto it = shown_.find(root);
    if (it == shown_.end() || part >= it->second.frames.size() || it->second.frames[part] < 0) return false;
    const std::vector<ui::SolvedFrame>& frames = it->second.scene.frames;
    const std::size_t from = std::size_t(it->second.frames[part]);
    for (std::size_t j = from; j < frames.size() && (j == from || frames[j].depth > frames[from].depth); ++j)
        if (frames[j].type == "Label") return true;
    return false;
}

RetailGlue* DialogTemplates::glue() {
    RetailGlue* now = glue_ ? glue_() : nullptr;
    if (now != last_) {
        sizes_.clear();
        named_.clear();
        one_state_.clear();
        shown_.clear();
    }
    last_ = now;
    return now && now->ready() ? now : nullptr;
}

DialogSize DialogTemplates::natural(const std::string& look) {
    RetailGlue* g = glue();
    if (!g) return {};
    const auto known = sizes_.find(look);
    if (known != sizes_.end()) return known->second;
    DialogSize out;
    ui::Frame f;
    if (g->instance(look, f)) {
        const core::XmlNode *w = f.prop("Width"), *h = f.prop("Height");
        if (w) out.w = std::atoi(w->attr_or("val", "0").c_str());
        if (h) out.h = std::atoi(h->attr_or("val", "0").c_str());
    }
    return sizes_[look] = out;
}

bool DialogTemplates::arrange(const Parts& parts, const ui::Rect& at, int player, std::uint32_t w, std::uint32_t h, std::map<std::int32_t, ui::Rect>& rects,
                              const Typed& typed) {
    RetailGlue* g = glue();
    if (!g || !w || !h || at.w <= 0.0f || at.h <= 0.0f) return false;
    const RetailGlue::AtOnce now(*g);
    const RetailGlue::SkinScope skin(*g, kSkin);
    const DialogItem& root = *parts.front();
    const std::string tag = tag_of(parts, player, typed) + '\x1f' + std::to_string(at.w) + "x" + std::to_string(at.h);
    Shown& s = shown_[root.id];
    s.used = true;
    if (s.tag != tag + std::to_string(w) + "x" + std::to_string(h)) {
        const RetailGlue::Scene* made = g->scene(root.look, w, h, tag, [&](ui::Frame& frame) {
            const auto child = [](ui::Frame* f, const std::string& name) { return panel_child(*f, name); };
            std::vector<ui::Frame*> found{&frame};
            for (std::size_t k = 1; k < parts.size(); ++k)
                found.push_back(walk_path(found[slot_of(parts, parts[k]->part_of)], static_cast<ui::Frame*>(nullptr), parts[k]->part, child));
            for (std::size_t k = 0; k < parts.size(); ++k)
                if (found[k]) dress(*found[k], *parts[k], player, typed);
            drop_anchors(frame);
            panel_put(frame, "Width", std::to_string(at.w));
            panel_put(frame, "Height", std::to_string(at.h));
        });
        Shown fresh;
        if (!look_old()) {
            fresh.anim = std::move(s.anim);
            fresh.hovered = std::move(s.hovered);
            fresh.since_ms = s.since_ms;
        }
        s = std::move(fresh);
        s.tag = tag + std::to_string(w) + "x" + std::to_string(h);
        trace(made ? "drawn from template" : "no template", root.look);
        named(root.look);
        if (made) s.scene = *made;
        if (made) s.frames.push_back(0);
        for (std::size_t k = 1; made && k < parts.size(); ++k) {
            s.frames.push_back(walk_path(s.frames[slot_of(parts, parts[k]->part_of)], -1, parts[k]->part,
                                         [&](int from, const std::string& name) { return scene_child(s.scene, from, name); }));
            if (s.frames.back() < 0) trace("no such part", parts[k]->part);
        }
    }
    if (s.scene.frames.empty()) return false;
    const float dx = at.x - s.scene.frames.front().rect.x, dy = at.y - s.scene.frames.front().rect.y;
    if (dx != 0.0f || dy != 0.0f) {
        for (ui::SolvedFrame& f : s.scene.frames) {
            f.rect.x += dx;
            f.rect.y += dy;
        }
        s.bound = false;
    }
    for (std::size_t k = 1; k < parts.size(); ++k)
        if (s.frames[k] >= 0) rects[parts[k]->id] = s.scene.frames[std::size_t(s.frames[k])].rect;
    return true;
}

void DialogTemplates::paint(const Parts& parts, int player, const Moment& now, std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h) {
    RetailGlue* g = glue();
    const auto it = shown_.find(parts.front()->id);
    if (!g || it == shown_.end() || it->second.frames.size() != parts.size()) return;
    const RetailGlue::AtOnce at_once(*g);
    const RetailGlue::SkinScope skin(*g, kSkin);
    Shown& s = it->second;
    s.anim.words = [g](const std::string& ref) { return !ref.empty() && ref[0] == '@' ? panel_text(g->text(ref)) : panel_text(ref); };
    if (!s.bound) s.anim.bind(s.scene.frames, s.scene.props, now.ms);
    if (!s.bound)
        for (const std::string& what : s.anim.unread()) trace("animation not read", parts.front()->look + " " + what);
    s.bound = true;
    std::map<std::string, ui::FrameLook> looks;
    std::map<std::size_t, std::string> own_names;
    for (std::size_t k = 0; k < parts.size(); ++k) {
        if (s.frames[k] < 0) continue;
        const std::size_t at = std::size_t(s.frames[k]);
        const ui::SolvedFrame& f = s.scene.frames[at];
        std::string name = f.name;
        if (!look_old() && (f.type == "Button" || f.type == "CheckBox")) own_names[at] = name += '\x1f' + std::to_string(parts[k]->id);
        ui::FrameLook& look = looks[name];
        if (!look_old()) look.toggled = parts[k]->checked.of(player) ? 1.0f : 0.0f;
        look.disabled = !parts[k]->enabled.of(player);
        look.hover = !look.disabled && now.hover == parts[k]->id ? 1.0f : 0.0f;
        look.pressed = !look.disabled && now.press == parts[k]->id && now.hover == now.press;
        if (look_old()) {
            s.anim.hover(name, look.hover > 0.0f);
        } else if (bool& was = s.hovered[parts[k]->id]; was != (look.hover > 0.0f)) {
            was = !was;
            s.anim.raise(at, was ? "OnMouseEnter" : "OnMouseLeave");
        }
    }
    s.anim.step(now.ms);
    for (const std::string& name : s.anim.take_sounds())
        if (sound) sound(name[0] == '@' ? name.substr(1) : name);
    std::vector<ui::SolvedFrame> frames = s.anim.frames();
    for (const auto& [at, name] : own_names) frames[at].name = name;
    std::vector<ui::PaintProps> props = s.anim.props();
    std::map<std::size_t, std::uint32_t> inks;
    for (std::size_t k = 0; k < parts.size(); ++k) {
        if (s.frames[k] < 0) continue;
        const float seen = 1.0f - float(parts[k]->transparency_at(player, now.tick)) / 100.0f;
        const float part = k ? seen : seen * now.alpha;
        const std::size_t from = std::size_t(s.frames[k]);
        const DialogColor& c = parts[k]->color.of(player);
        const bool grey = parts[k]->desaturated.of(player) && !value_old();
        for (std::size_t j = from; j < frames.size() && (j == from || frames[j].depth > frames[from].depth); ++j) {
            props[j].group_alpha *= part;
            if (c.set && frames[j].type == "Label" && !value_old()) inks[j] = std::uint32_t(c.r) << 16 | std::uint32_t(c.g) << 8 | c.b;
            for (ui::PaintLayer& layer : props[j].layer)
                if (grey && !layer.texture.empty() && layer.texture[0] != '\x1f') layer.texture = '\x1f' + layer.texture;
        }
        if (frames[from].type == "Image" && props[from].state_count > 1 && one_state(*g, parts[k]->image.of(player).ref)) props[from].state_count = 1;
    }
    for (ui::PaintProps& p : props)
        for (ui::PaintLayer& layer : p.layer)
            if (p.grey && !layer.texture.empty() && layer.texture[0] != '\x1f') layer.texture = '\x1f' + layer.texture;
    std::map<std::string, ui::PaintImage> pictures;
    if (s.since_ms < 0.0 || s.since_ms > now.ms) s.since_ms = now.ms;
    std::vector<std::string> path;
    int hidden_from = -1;
    const std::string& look_name = parts.front()->look;
    for (std::size_t j = 0; j < frames.size(); ++j) {
        path.resize(std::min(path.size(), std::size_t(std::max(0, frames[j].depth - frames.front().depth))));
        const std::string at = path.empty() ? std::string() : path.back();
        path.push_back(j ? at + "/" + s.scene.frames[j].name : std::string());
        if (hidden_from >= 0 && frames[j].depth <= hidden_from) hidden_from = -1;
        if (hidden_from < 0 && props[j].hidden) hidden_from = frames[j].depth;
        const float px = now.scale > 0.0f ? now.scale : s.scene.scale();
        const bool film = frames[j].type == "CutsceneFrame" && scene && !scene_old() && hidden_from < 0;
        if (!film && !(model_frame(frames[j].type) && picture && !model_old())) continue;
        const auto& known = named(look_name);
        const auto n = known.find(path.back());
        if (n == known.end() || (film ? n->second.scene : n->second.model).empty()) continue;
        PortraitShot shot;
        shot.portrait = shots_.emplace(std::to_string(parts.front()->id) + path.back(), -1 - std::int32_t(shots_.size())).first->second;
        shot.model = n->second.model;
        shot.camera = n->second.camera;
        shot.shown = true;
        shot.animation_seconds = std::max(0.0, now.ms) / 1000.0;
        shot.w = std::uint32_t(std::max(1L, std::lround(frames[j].rect.w * px)));
        shot.h = std::uint32_t(std::max(1L, std::lround(frames[j].rect.h * px)));
        const ui::PaintImage made = film ? scene(n->second.scene, shot.w, shot.h, now.ms - s.since_ms) : picture(shot);
        if (!made.ok()) continue;
        const std::string ref = "\x1e" + std::to_string(j);
        pictures[ref] = made;
        frames[j].type = "Image";
        props[j].layer[0] = ui::PaintLayer{};
        props[j].layer[0].texture = ref;
        props[j].has_color = false;
    }
    const float k = now.scale > 0.0f ? now.scale : s.scene.scale();
    ui::PaintTarget target;
    target.rgba = &rgba;
    target.w = w;
    target.h = h;
    ui::PaintEnv env;
    env.sx = env.sy = env.tex_scale = k;
    env.image = [g, &pictures](const std::string& ref) {
        if (const auto made = pictures.find(ref); made != pictures.end()) return made->second;
        return !ref.empty() && ref[0] == '\x1f' ? panel_image(*g, panel_grey(ref.substr(1))) : g->image(ref);
    };
    env.skip = [](const ui::SolvedFrame& f) { return f.type == "BlurFrame" || f.type == "FlashFrame" || f.type == "Portrait" || f.type == "Model" || f.type == "CutsceneFrame"; };
    env.look = [&looks](const std::string& owner) {
        const auto found = looks.find(owner);
        return found == looks.end() ? ui::FrameLook{} : found->second;
    };
    const PanelCanvas canvas{rgba, w, h, k};
    env.label = [&](const ui::SolvedFrame& f, const ui::PaintProps& p, int x0, int y0, int x1, int y1, const ui::FrameLook& look, float alpha) {
        const auto ink = inks.find(std::size_t(&f - frames.data()));
        const std::uint32_t* own = ink == inks.end() ? nullptr : &ink->second;
        const ui::Rect box{float(x0), float(y0), float(x1 - x0), float(y1 - y0)};
        if (p.style_to.empty()) {
            panel_label(*g, canvas, f, p, box, look, alpha, -1, own);
            return;
        }
        ui::PaintProps to = p;
        to.style = p.style_to;
        const ui::FontStyle &a = g->style(p.style), &b = g->style(to.style);
        if (a.font == b.font && a.height == b.height && a.glow == b.glow && a.shadow == b.shadow && a.uppercase == b.uppercase && !own) {
            const auto mixed = [&](std::uint8_t x, std::uint8_t y) { return std::uint32_t(std::lround(float(x) + (float(y) - float(x)) * p.style_mix)); };
            const std::uint32_t between = mixed(a.r, b.r) << 16 | mixed(a.g, b.g) << 8 | mixed(a.b, b.b);
            panel_label(*g, canvas, f, p, box, look, alpha, -1, &between);
            return;
        }
        panel_label(*g, canvas, f, p, box, look, alpha * (1.0f - p.style_mix), -1, own);
        panel_label(*g, canvas, f, to, box, look, alpha * p.style_mix, -1, own);
    };
    ui::paint_layout(target, frames, props, env);
}

const std::map<std::string, DialogTemplates::Named>& DialogTemplates::named(const std::string& look) {
    const auto known = named_.find(look);
    if (known != named_.end()) return known->second;
    std::map<std::string, Named>& out = named_[look];
    ui::Frame root;
    if (!last_ || !last_->instance(look, root)) return out;
    const std::function<void(const ui::Frame&, const std::string&)> walk = [&](const ui::Frame& f, const std::string& path) {
        Named n;
        if (f.type == "FlashFrame" || f.type == "BlurFrame") trace("part not drawn", look + path + " " + f.type);
        if (f.type == "CutsceneFrame") {
            n.scene = value_of(f, "File");
            std::replace(n.scene.begin(), n.scene.end(), '\\', '/');
            trace(n.scene.empty() ? "scene part without a file" : "scene part", look + path + " " + n.scene);
        }
        if (model_frame(f.type)) {
            n.model = value_of(f, "Model");
            n.camera = value_of(f, "Camera");
            std::string given;
            for (const core::XmlNode& p : f.props) given += " " + p.name;
            trace(n.model.empty() ? "model part without a model, it gives" : "model part", look + path + given);
        }
        for (const core::XmlNode& p : f.props) {
            if (p.name.find("Sound") == std::string::npos) continue;
            trace("sound", look + path + " " + p.name + " " + p.attr_or("val", ""));
            if (p.name.find("Click") != std::string::npos) n.click = p.attr_or("val", "");
        }
        if (!n.model.empty() || !n.click.empty() || !n.scene.empty()) out[path] = n;
        for (const ui::Frame& c : f.children) walk(c, path + "/" + c.name);
    };
    walk(root, std::string());
    return out;
}

std::string DialogTemplates::click_sound(const DialogSystem& dialogs, std::int32_t item) {
    static const bool old = std::getenv("OMC_TEMPLATE_SOUND_OLD") != nullptr;
    std::string path;
    const DialogItem* i = dialogs.item(item);
    for (; i && i->part_of; i = dialogs.item(i->part_of)) path = "/" + i->part + path;
    if (old || !i || i->look.empty() || !glue()) return {};
    const auto& known = named(i->look);
    const auto n = known.find(path);
    return n == known.end() ? std::string() : n->second.click;
}

bool DialogTemplates::stopped(const DialogSystem& dialogs, std::int32_t item) const {
    std::int32_t root = item;
    for (const DialogItem* i = dialogs.item(item); i && i->part_of; i = dialogs.item(i->part_of)) root = i->part_of;
    const DialogItem* top = dialogs.item(root);
    const auto it = shown_.find(root);
    if (!top || it == shown_.end() || !it->second.bound) return false;
    const std::size_t k = slot_of(parts_of(dialogs, *top), item);
    if (k >= it->second.frames.size() || it->second.frames[k] < 0) return false;
    const std::size_t at = std::size_t(it->second.frames[k]);
    return at < it->second.anim.props().size() && it->second.anim.props()[at].disabled;
}

bool DialogTemplates::one_state(RetailGlue& glue, const std::string& ref) {
    static const bool old = std::getenv("OMC_TEMPLATE_BUTTON_STATES_OLD") != nullptr;
    if (old || ref.empty()) return false;
    if (const auto known = one_state_.find(ref); known != one_state_.end()) return known->second;
    const ui::PaintImage sheet = glue.image(ref);
    return sheet.ok() && (one_state_[ref] = !halves_alike(sheet));
}

void DialogTemplates::keep(const DialogSystem& dialogs) {
    for (auto it = shown_.begin(); it != shown_.end();) {
        const bool stays = dialogs.item(it->first) && (it->second.used || look_old());
        it->second.used = false;
        it = stays ? std::next(it) : shown_.erase(it);
    }
}

}
