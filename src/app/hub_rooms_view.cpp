#include "omc/app/hub_rooms_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

#include "omc/app/panel_label.hpp"

namespace omc::app {

using campaign::HubAction;
using campaign::HubLayer;
using campaign::HubLayerKind;
using campaign::HubMenu;
using campaign::HubObject;
using campaign::HubPhase;
using campaign::HubRoom;
using campaign::HubRooms;
using namespace console;
using ui::PaintImage;
using ui::PaintTarget;
using ui::Rect;

namespace {

constexpr double kTipMs = 450.0;
constexpr double kHoldMs = 250.0;
constexpr double kLingerMs = 2500.0;
constexpr int kEntries = int(HubMenu::Count);

bool same(const HubHot& a, const HubHot& b) { return a.kind == b.kind && a.id == b.id; }

bool within(const HubOutline& o, float x, float y) {
    bool in = false;
    for (std::size_t i = 0, j = o.size() - 1; i < o.size(); j = i++)
        if ((o[i].second > y) != (o[j].second > y) && x < (o[j].first - o[i].first) * (y - o[i].second) / (o[j].second - o[i].second) + o[i].first) in = !in;
    return in;
}

Rect grown(Rect r, float least) {
    const float gx = std::max(0.0f, least - r.w) * 0.5f, gy = std::max(0.0f, least - r.h) * 0.5f;
    return {r.x - gx, r.y - gy, r.w + 2 * gx, r.h + 2 * gy};
}

bool touches(Rect a, Rect b) { return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h; }

const HubLayer* top_layer(const HubRooms& m) { return m.layers().empty() ? nullptr : &m.layers().back(); }

bool is_film(const HubLayer* l) { return l && (l->kind == HubLayerKind::Film || l->kind == HubLayerKind::Conversation); }

}

HubLabels hub_labels() { return {"Continue", "Load", "Save", "Options", "Quit to menu", "Menu", "Back", "Skip"}; }

bool HubRoomsView::Shape::operator==(const Shape& o) const {
    return id == o.id && unit == o.unit && enabled == o.enabled && fresh == o.fresh && label == o.label && tip == o.tip && outlines == o.outlines;
}

struct HubRoomsView::Build : Pen {
    HubRoomsView& v;
    const HubRooms& m;
    std::vector<std::uint8_t>* out;

    Build(HubRoomsView& view, const HubRooms& model, std::vector<std::uint8_t>* rgba) : Pen(view.canvas_, rgba != nullptr, view.dp_), v(view), m(model), out(rgba) {}

    const std::string& label(HubLabel l) const { return v.labels_[std::size_t(l)]; }

    void add(HubHot::Kind kind, std::int32_t id, Rect r, bool enabled, const std::string& tip = {}, const std::string& frame = {}) const {
        if (!drawing()) v.hots_.push_back({kind, id, r, clip, enabled, tip, frame});
    }

    float heat(HubHot::Kind kind, std::int32_t id) const {
        const auto is = [&](const HubHot& h) { return h.kind == kind && h.id == id; };
        if (v.pressed_ok_ && is(v.pressed_)) return 1.0f;
        return v.has_focus_ && is(v.focus_) ? 0.9f : v.has_over_ && is(v.over_) ? 0.5f : 0.0f;
    }

    void mark(float x, float y, float size) const { diamond(x, y, size, {110, 66, 20}, kWarn); }

    std::vector<std::int32_t> rooms() const {
        std::vector<std::int32_t> ids = m.rooms();
        ids.erase(std::remove_if(ids.begin(), ids.end(), [&](std::int32_t id) { return !m.room(id)->shown; }), ids.end());
        return ids;
    }

    std::int32_t here() const { return m.target() ? m.target() : m.current(); }

    void key(Rect r, const std::string& s, HubHot::Kind kind, std::int32_t id, bool enabled, bool on, const std::string& tip = {}, float along = 0.5f) const {
        const float h = enabled ? heat(kind, id) : 0.0f;
        plate(r, 11 * u, on ? Color{24, 74, 122} : mix(kPanelTop, kBlue, 0.3f * h), on ? Color{11, 36, 70} : kPanelLow, on ? kCyan : mix(kSteel, kCyan, h),
              on ? 1.0f : enabled ? 0.65f + 0.35f * h : 0.4f, on ? 0.4f : 0.25f * h);
        text_in(inset(r, 12 * u), s, body, on ? kIce : enabled ? mix(kText, kIce, h) : mix(kDim, kPanelLow, 0.35f), true, along);
        add(kind, id, r, enabled, tip);
    }

    void outline(const Shape& s, bool lit) const {
        for (const HubOutline& o : s.outlines) shape(o, std::max(1.5f, (lit ? 2.6f : 1.4f) * u), lit ? kIce : kCyan, lit ? 1.0f : 0.5f, kCyan, lit ? 0.14f : 0.04f);
    }

    Rect place(const Shape& s, const std::vector<Rect>& taken) const {
        const float h = v.touch_ ? tap : line_of(body) + 14 * u;
        const float w = std::max(v.touch_ ? tap : 0.0f, std::min(clip.w * 0.4f, width(s.label, body, true) + 34 * u + (s.fresh ? body : 0)));
        const bool above = v.bar_.h > 0 && v.bar_.y + v.bar_.h * 0.5f < clip.h * 0.5f;
        const float roof = (above ? v.bar_.y + v.bar_.h : 0.0f) + 6 * u, floor = (v.bar_.h > 0 && !above ? v.bar_.y : clip.h) - 6 * u;
        Rect r{std::round(s.bounds.x + (s.bounds.w - w) * 0.5f), std::round(s.bounds.y - h - 16 * u), w, h};
        r.x = std::clamp(r.x, 6 * u, std::max(6 * u, clip.w - w - 6 * u));
        r.y = std::clamp(r.y, roof, std::max(roof, floor - h));
        const float step = h * 0.25f;
        Rect best = r;
        for (int i = 0; i < 60; ++i) {
            best.y = r.y + float((i + 1) / 2) * step * (i & 1 ? 1.0f : -1.0f);
            if (best.y < roof || best.y + h > floor) continue;
            if (std::none_of(taken.begin(), taken.end(), [&](const Rect& t) { return touches(inset(t, -2 * u), best); })) return best;
        }
        return r;
    }

    void labels() const {
        std::vector<Rect> taken;
        for (Shape& s : v.shapes_) {
            const bool lit = s.id == v.lit_, named = (lit || v.all_) && !s.label.empty();
            if (!drawing()) s.plate = named ? place(s, taken) : Rect{};
            if (lit || v.all_) outline(s, lit && s.enabled);
            if (!named) {
                if (s.fresh) mark(s.bounds.x + s.bounds.w * 0.5f, std::max(20 * u, s.bounds.y - 18 * u), std::max(9 * u, 6 * dp));
                continue;
            }
            const Rect r = s.plate;
            taken.push_back(r);
            const float cx = std::clamp(s.bounds.x + s.bounds.w * 0.5f, r.x + 10 * u, r.x + r.w - 10 * u);
            if (r.y + r.h < s.bounds.y) stroke(cx, r.y + r.h, cx, s.bounds.y + 4 * u, 1.6f * u, lit ? kIce : kCyan, 0.8f);
            const float h = heat(HubHot::Kind::Object, s.id);
            plate(r, 9 * u, lit ? Color{24, 74, 122} : kPanelTop, kPanelLow, s.enabled ? (lit ? kCyan : kSteel) : kSteel, s.enabled ? 1.0f : 0.5f, lit ? 0.2f + 0.3f * h : 0.0f, 0.94f);
            Rect in = inset(r, 14 * u);
            in.y = r.y;
            in.h = r.h;
            if (s.fresh) {
                mark(r.x + 14 * u + body * 0.35f, r.y + r.h * 0.5f, body * 0.36f);
                in.x += body;
                in.w -= body;
            }
            text_in(in, s.label, body, s.enabled ? kIce : kDim, true, 0.5f);
            if (v.all_) add(HubHot::Kind::Object, s.id, r, s.enabled, s.tip);
        }
    }

    void board() const {
        const float pad = gap, w = std::max(330 * u, 210 * dp), h = tap * kEntries + pad * 0.6f * (kEntries - 1) + 2 * pad;
        Rect r{clip.w - w - 14 * u, v.bar_.y - h - gap * 0.6f, w, h};
        r.y = std::max(4.0f, r.y);
        const float tall = std::min(tap, (v.bar_.y - gap * 0.6f - r.y - 2 * pad - pad * 0.6f * (kEntries - 1)) / kEntries);
        v.board_ = r;
        plate(r, 18 * u, kPanelTop, kPanelLow, kCyan, 0.8f, 0.2f, 0.97f);
        for (int i = 0; i < kEntries; ++i)
            key({r.x + pad, r.y + pad + float(i) * (tall + pad * 0.6f), w - 2 * pad, tall}, label(HubLabel(i)), HubHot::Kind::Entry, i, m.menu_enabled(HubMenu(i)), false);
    }

    void bar() const {
        const HubLayer* top = top_layer(m);
        v.bar_ = v.tabs_ = v.board_ = {};
        if (is_film(top)) {
            if (!m.back_open()) return;
            const std::string& s = label(HubLabel::Skip);
            const float w = std::max(tap * 1.6f, width(s, body, true) + 50 * u);
            key({clip.w - w - 18 * u, clip.h - tap - 18 * u, w, tap}, s, HubHot::Kind::Back, top->id, true, false);
            return;
        }
        const float pad = 6 * u, h = tap + 2 * pad;
        const Rect r{8 * u, clip.h - h - 8 * u, clip.w - 16 * u, h};
        v.bar_ = r;
        plate(r, 16 * u, kPanelTop, kPanelLow, kSteel, 0.9f, 0.12f, 0.95f);
        const float y = r.y + pad;
        float left = r.x + 14 * u;
        if (m.back_open()) {
            const std::string& s = label(HubLabel::Back);
            const float w = width(s, body, true) + 84 * u, cx = left + 28 * u, cy = y + tap * 0.5f, a = tap * 0.15f;
            key({left, y, w, tap}, s, HubHot::Kind::Back, top->id, true, false, {}, 0.8f);
            stroke(cx + a * 0.6f, cy - a, cx - a * 0.6f, cy, 3 * u, kCyan, 1);
            stroke(cx - a * 0.6f, cy, cx + a * 0.6f, cy + a, 3 * u, kCyan, 1);
            left += w + gap;
        }
        const std::string& name = label(HubLabel::Menu);
        const float mw = width(name, body, true) + 84 * u, mx = r.x + r.w - 14 * u - mw;
        const std::vector<std::int32_t> ids = rooms();
        const float space = gap * 0.6f;
        std::vector<float> wide;
        float all = 0;
        for (std::int32_t id : ids) {
            wide.push_back(std::clamp(width(m.room(id)->name, body, true) + 48 * u, tap * 1.4f, 340 * u));
            all += wide.back() + space;
        }
        v.tabs_ = {left, y, mx - gap - left, tap};
        v.slide_end_ = std::max(0.0f, std::ceil(all - space - v.tabs_.w));
        const Rect old = clip;
        clip = meet(old, v.tabs_);
        float x = left - std::round(v.slide_);
        for (std::size_t i = 0; i < ids.size(); ++i) {
            const HubRoom& room = *m.room(ids[i]);
            const bool on = room.id == here();
            const Rect t{x, y, wide[i], tap};
            std::string tip = room.tip;
            if (tip.empty() && width(room.name, body, true) > t.w - 24 * u) tip = room.name;
            key(t, room.name, HubHot::Kind::Room, room.id, on || m.room_open(room.id), on, tip);
            if (room.fresh) mark(t.x + t.w - 15 * u, t.y + 15 * u, std::max(6.5f * u, 4.5f * dp));
            x += wide[i] + space;
        }
        clip = old;
        key({mx, y, mw, tap}, name, HubHot::Kind::Menu, 0, m.menu_open(), v.menu_, {}, 0.8f);
        for (int i = -1; i <= 1; ++i) stroke(mx + 18 * u, y + tap * 0.5f + float(i) * 7 * u, mx + 38 * u, y + tap * 0.5f + float(i) * 7 * u, 2.4f * u, m.menu_open() ? kCyan : kSteel, 1);
        for (const bool end : {false, true}) {
            if (end ? v.slide_ >= v.slide_end_ : v.slide_ <= 0) continue;
            const float ax = end ? v.tabs_.x + v.tabs_.w - 8 * u : v.tabs_.x + 8 * u, ay = y + tap * 0.5f, d = end ? 6 * u : -6 * u;
            fill({end ? v.tabs_.x + v.tabs_.w - 24 * u : v.tabs_.x, y, 24 * u, tap}, kPanelLow, 0.85f);
            stroke(ax - d, ay - 9 * u, ax, ay, 3 * u, kCyan, 1);
            stroke(ax, ay, ax - d, ay + 9 * u, 3 * u, kCyan, 1);
        }
    }

    void from_template(const HubTemplate& t0) const {
        const float s = clip.h / t0.ref_height;
        std::vector<ui::PaintProps> props;
        std::vector<ui::SolvedFrame> frames = ui::solve_layout(t0.root, {0, 0, clip.w / s, t0.ref_height}, panel_solve_options(t0.glue, t0.options, s), &props);
        const std::vector<std::int32_t> ids = rooms();
        const HubLayer* top = top_layer(m);
        const bool film = is_film(top);
        std::vector<bool> gone(frames.size(), false);
        struct Look {
            HubHot::Kind kind;
            std::int32_t id;
            bool on, off;
        };
        std::map<std::string, Look> looks;
        for (std::size_t i = 0; i < frames.size(); ++i) {
            ui::SolvedFrame& f = frames[i];
            const auto b = std::find_if(t0.bindings.begin(), t0.bindings.end(), [&](const HubBinding& x) { return x.frame == f.name; });
            if (b == t0.bindings.end()) continue;
            const Rect r{f.rect.x * s, f.rect.y * s, f.rect.w * s, f.rect.h * s};
            const auto say = [&](const std::string& words) {
                f.text = words;
                props[i].has_text = true;
            };
            const auto live = [&](HubHot::Kind kind, std::int32_t id, bool usable, bool on, const std::string& tip) {
                add(kind, id, grown(r, kTapDp * dp), usable, tip, f.name);
                looks.insert_or_assign(f.name, Look{kind, id, on, !usable});
            };
            const HubRoom* room = b->index >= 0 && std::size_t(b->index) < ids.size() ? m.room(ids[std::size_t(b->index)]) : nullptr;
            const bool entry = v.menu_ && b->index >= 0 && b->index < kEntries;
            switch (b->slot) {
                case HubSlot::RoomName: say(m.room(here()) ? m.room(here())->name : std::string()); break;
                case HubSlot::Bar:
                    if (film) gone[i] = true;
                    else v.bar_ = r;
                    break;
                case HubSlot::Room:
                    if (!room || film) gone[i] = true;
                    else live(HubHot::Kind::Room, room->id, room->id == here() || m.room_open(room->id), room->id == here(), room->tip);
                    break;
                case HubSlot::RoomLabel: say(room ? room->name : std::string()); break;
                case HubSlot::RoomMark: gone[i] = !room || !room->fresh || film; break;
                case HubSlot::Menu:
                    if (film) gone[i] = true;
                    else live(HubHot::Kind::Menu, 0, m.menu_open(), v.menu_, {});
                    break;
                case HubSlot::MenuBoard:
                    if (v.menu_) v.board_ = r;
                    else gone[i] = true;
                    break;
                case HubSlot::Entry:
                    if (entry) live(HubHot::Kind::Entry, b->index, m.menu_enabled(HubMenu(b->index)), false, {});
                    else gone[i] = true;
                    break;
                case HubSlot::EntryLabel: say(b->index >= 0 && b->index < kEntries ? label(HubLabel(b->index)) : std::string()); break;
                case HubSlot::Back:
                    if (m.back_open()) live(HubHot::Kind::Back, top->id, true, false, {});
                    else gone[i] = true;
                    break;
                case HubSlot::BackLabel: say(label(film ? HubLabel::Skip : HubLabel::Back)); break;
                default: break;
            }
        }
        if (!drawing()) return;
        ui::PaintEnv env;
        env.sx = env.sy = env.tex_scale = s;
        env.image = t0.image;
        env.skip = [&](const ui::SolvedFrame& f) { return bool(gone[std::size_t(&f - frames.data())]); };
        env.look = [&](const std::string& owner) {
            ui::FrameLook look;
            const auto it = looks.find(owner);
            if (it == looks.end()) return look;
            look.toggled = it->second.on ? 1.0f : 0.0f;
            look.disabled = it->second.off;
            look.hover = std::min(1.0f, 2.0f * heat(it->second.kind, it->second.id));
            look.pressed = v.pressed_ok_ && v.pressed_.kind == it->second.kind && v.pressed_.id == it->second.id;
            return look;
        };
        env.label = t0.label ? t0.label : [&](const ui::SolvedFrame& f, const ui::PaintProps& p, int x0, int y0, int x1, int y1, const ui::FrameLook& look, float) {
            words({float(x0), float(y0), float(x1 - x0), float(y1 - y0)}, f.text, look.disabled ? kDim : p.has_color ? Color{p.r, p.g, p.b} : kText);
        };
        PaintTarget target;
        target.rgba = out;
        target.w = std::uint32_t(v.w_);
        target.h = std::uint32_t(v.h_);
        target.clip_x0 = target.clip_y0 = 0;
        target.clip_x1 = v.w_;
        target.clip_y1 = v.h_;
        ui::paint_layout(target, frames, props, env);
    }

    void run() const {
        if (!drawing()) v.hots_.clear();
        if (v.template_ && !drawing()) {
            v.bar_ = v.board_ = v.tabs_ = {};
            from_template(*v.template_);
            std::vector<HubHot> front;
            front.swap(v.hots_);
            labels();
            v.hots_.insert(v.hots_.end(), front.begin(), front.end());
            return;
        }
        if (!drawing()) {
            bar();
            std::vector<HubHot> front;
            front.swap(v.hots_);
            labels();
            v.hots_.insert(v.hots_.end(), front.begin(), front.end());
            if (v.menu_) board();
            return;
        }
        labels();
        if (v.dark_ > 0.0f && v.own_fade_) fill({0, 0, clip.w, clip.h}, {0, 0, 0}, v.dark_);
        if (v.template_) {
            from_template(*v.template_);
        } else {
            bar();
            if (v.menu_) board();
        }
        tooltip(v.tip_, v.last_x_, v.last_y_, v.touch_);
    }
};

HubRoomsView::HubRoomsView() : labels_(hub_labels()) { canvas_.set_clear(); }

void HubRoomsView::resize(int w, int h, float px_per_dp) {
    w = std::max(w, 320);
    h = std::max(h, 240);
    const float dp = px_per_dp > 0.0f ? px_per_dp : 1.0f;
    if (w == w_ && h == h_ && dp == dp_) return;
    w_ = w;
    h_ = h;
    dp_ = dp;
    canvas_.resize(w, h);
    canvas_.forget();
    shown_room_ = 0;
    image_known_ = false;
    dirty_ = true;
}

void HubRoomsView::set_pictures(Pictures p) {
    pictures_ = std::move(p);
    shown_room_ = 0;
    image_known_ = false;
    dirty_ = true;
}

void HubRoomsView::set_font(Font f) {
    canvas_.set_font(std::move(f));
    dirty_ = true;
}

void HubRoomsView::set_labels(HubLabels labels) {
    labels_ = std::move(labels);
    dirty_ = true;
}

void HubRoomsView::set_template(std::shared_ptr<const HubTemplate> t) {
    template_ = std::move(t);
    canvas_.forget();
    dirty_ = true;
}

void HubRoomsView::gather(const HubRooms& m, const HubFrame& frame) {
    std::vector<Shape> next;
    const HubLayer* top = top_layer(m);
    if (m.current() && !top && m.phase() == HubPhase::Still)
        for (std::int32_t id : m.objects(m.current())) {
            const HubObject& o = *m.object(id);
            if (!o.shown) continue;
            Shape s;
            s.id = id;
            s.unit = o.unit;
            s.enabled = o.enabled;
            s.fresh = o.fresh;
            s.label = o.label;
            s.tip = o.tip;
            for (const campaign::HubPolygon& p : o.polygons) {
                HubOutline line;
                for (const auto& c : p) line.emplace_back(float(c.first) * float(w_) / float(campaign::kHubSpan), float(c.second) * float(h_) / float(campaign::kHubSpan));
                s.outlines.push_back(std::move(line));
            }
            if (o.unit)
                for (const HubUnit& unit : frame.units)
                    if (unit.unit == o.unit)
                        for (const HubOutline& line : unit.outlines)
                            if (line.size() >= 3) s.outlines.push_back(line);
            if (s.outlines.empty()) continue;
            float x0 = 1e18f, y0 = 1e18f, x1 = -1e18f, y1 = -1e18f;
            for (const HubOutline& line : s.outlines)
                for (const auto& c : line) {
                    x0 = std::min(x0, c.first), x1 = std::max(x1, c.first);
                    y0 = std::min(y0, c.second), y1 = std::max(y1, c.second);
                }
            s.bounds = {x0, y0, x1 - x0, y1 - y0};
            if (x1 <= 0 || y1 <= 0 || x0 >= float(w_) || y0 >= float(h_)) continue;
            next.push_back(std::move(s));
        }
    if (next == shapes_) return;
    shapes_ = std::move(next);
    dirty_ = true;
}

void HubRoomsView::rebuild(const HubRooms& m) {
    if (!m.menu_open()) menu_ = false;
    if (shapes_.empty() || menu_) {
        all_ = false;
        lit_ = 0;
    }
    Build(*this, m, nullptr).run();
    const std::int32_t here = m.target() ? m.target() : m.current();
    if (here != shown_room_) {
        shown_room_ = here;
        for (const HubHot& h : hots_)
            if (h.kind == HubHot::Kind::Room && h.id == here) {
                if (h.rect.x < tabs_.x) slide_ += h.rect.x - tabs_.x - 30.0f * dp_;
                else if (h.rect.x + h.rect.w > tabs_.x + tabs_.w) slide_ += h.rect.x + h.rect.w - tabs_.x - tabs_.w + 30.0f * dp_;
            }
        Build(*this, m, nullptr).run();
    }
    const HubRoom* room = m.room(m.current());
    const std::string image = room ? room->image : std::string();
    if (!image_known_ || image != shown_image_) {
        image_known_ = true;
        shown_image_ = image;
        if (pictures_ && !image.empty()) canvas_.set_ground(pictures_(image, w_, h_));
        else canvas_.set_clear();
    }
    const float held = std::clamp(slide_, 0.0f, slide_end_);
    if (held != slide_) {
        slide_ = held;
        Build(*this, m, nullptr).run();
    }
    if (has_focus_ && focus_.kind == HubHot::Kind::Object ? std::none_of(shapes_.begin(), shapes_.end(), [&](const Shape& s) { return s.id == focus_.id; })
                                                          : std::none_of(hots_.begin(), hots_.end(), [&](const HubHot& h) { return same(h, focus_); }))
        has_focus_ = false;
}

int HubRoomsView::hit(float x, float y) const {
    for (std::size_t i = hots_.size(); i-- > 0;)
        if (holds(hots_[i].clip, x, y) && holds(hots_[i].rect, x, y)) return int(i);
    return -1;
}

std::int32_t HubRoomsView::object_at(float x, float y, bool touch, const HubFrame& frame) const {
    const std::uint32_t unit = frame.pick ? frame.pick(x, y) : 0;
    for (std::size_t i = shapes_.size(); i-- > 0;) {
        const Shape& s = shapes_[i];
        if (unit && s.unit == unit) return s.id;
        for (const HubOutline& o : s.outlines)
            if (within(o, x, y)) return s.id;
    }
    if (!touch) return 0;
    std::int32_t best = 0;
    float least = 1e18f;
    for (const Shape& s : shapes_) {
        const Rect r = grown(s.bounds, kTapDp * dp_);
        if ((s.bounds.w >= r.w && s.bounds.h >= r.h) || !holds(r, x, y)) continue;
        const float dx = x - r.x - r.w * 0.5f, dy = y - r.y - r.h * 0.5f, d = dx * dx + dy * dy;
        if (d < least) {
            least = d;
            best = s.id;
        }
    }
    return best;
}

bool HubRoomsView::locate(float x, float y, bool touch, const HubFrame& frame, HubHot& out) const {
    if (x < 0 || y < 0 || x >= float(w_) || y >= float(h_)) return false;
    const int i = hit(x, y);
    if (i >= 0) {
        if (menu_ && hots_[std::size_t(i)].kind != HubHot::Kind::Entry && hots_[std::size_t(i)].kind != HubHot::Kind::Menu) return false;
        out = hots_[std::size_t(i)];
        return true;
    }
    if (menu_ || holds(bar_, x, y)) return false;
    const std::int32_t id = object_at(x, y, touch, frame);
    for (const Shape& s : shapes_)
        if (s.id == id) {
            out = {};
            out.kind = HubHot::Kind::Object;
            out.id = id;
            out.rect = s.bounds;
            out.enabled = s.enabled;
            out.tip = s.tip;
            return true;
        }
    return false;
}

void HubRoomsView::send(HubAction action, std::int32_t target) {
    campaign::HubInput in;
    in.player = player_;
    in.action = action;
    in.target = target;
    out_.push_back(in);
}

void HubRoomsView::loaded(std::int32_t room) { send(HubAction::Loaded, room); }

std::vector<campaign::HubInput> HubRoomsView::take_inputs(std::int32_t tick) {
    std::vector<campaign::HubInput> out;
    out.swap(out_);
    for (campaign::HubInput& in : out) in.tick = tick;
    return out;
}

void HubRoomsView::show_labels(double until) {
    if (shapes_.empty()) return;
    all_ = true;
    all_until_ = until;
    dirty_ = true;
}

void HubRoomsView::activate(const HubRooms& m, const HubHot& hot) {
    dirty_ = true;
    if (!hot.enabled) return;
    switch (hot.kind) {
        case HubHot::Kind::Object:
            if (m.object_open(hot.id)) send(HubAction::Click, hot.id);
            break;
        case HubHot::Kind::Room:
            if (m.room_open(hot.id)) send(HubAction::Enter, hot.id);
            break;
        case HubHot::Kind::Menu:
            menu_ = !menu_ && m.menu_open();
            has_focus_ = false;
            break;
        case HubHot::Kind::Entry:
            menu_ = has_focus_ = false;
            send(HubAction::Menu, hot.id);
            break;
        case HubHot::Kind::Back:
            if (m.back_open()) send(HubAction::Back, hot.id);
            break;
    }
}

void HubRoomsView::keys(const HubRooms& m, const HubViewInput& in) {
    const auto focus = [&](const HubHot& h) {
        focus_ = h;
        has_focus_ = true;
        dirty_ = true;
    };
    if (in.escape) {
        dirty_ = true;
        if (menu_) menu_ = has_focus_ = false;
        else if (m.back_open()) send(HubAction::Back, m.layers().back().id);
        else if (m.menu_open()) menu_ = true;
        return;
    }
    if (in.enter && has_focus_) return activate(m, HubHot(focus_));
    std::vector<HubHot> list;
    if (!menu_)
        for (const Shape& s : shapes_) {
            HubHot h;
            h.id = s.id;
            h.rect = s.bounds;
            h.enabled = s.enabled;
            h.tip = s.tip;
            if (s.enabled) list.push_back(h);
        }
    const std::size_t objects = list.size();
    for (const HubHot& h : hots_)
        if (h.kind != HubHot::Kind::Object && h.enabled && (menu_ ? h.kind == HubHot::Kind::Entry : true)) list.push_back(h);
    const auto at = std::find_if(list.begin(), list.end(), [&](const HubHot& h) { return has_focus_ && same(h, focus_); });
    const int n = int(list.size()), now = at == list.end() ? -1 : int(at - list.begin());
    if ((in.tab || in.shift_tab) && n > 0) {
        focus(list[std::size_t(now < 0 ? (in.shift_tab ? n - 1 : 0) : (now + (in.shift_tab ? n - 1 : 1)) % n)]);
        const Rect r = focus_.rect;
        if (focus_.kind == HubHot::Kind::Room) slide_ += r.x < tabs_.x ? r.x - tabs_.x : std::max(0.0f, r.x + r.w - tabs_.x - tabs_.w);
    }
    if (!menu_ && (in.page_up || in.page_down || in.digit > 0)) {
        const std::vector<std::int32_t> ids = Build(*this, m, nullptr).rooms();
        if (in.digit > 0) {
            if (std::size_t(in.digit) <= ids.size() && m.room_open(ids[std::size_t(in.digit) - 1])) send(HubAction::Enter, ids[std::size_t(in.digit) - 1]);
        } else {
            const auto it = std::find(ids.begin(), ids.end(), m.current());
            const int step = in.page_down ? 1 : -1;
            for (int i = int(it - ids.begin()) + step; it != ids.end() && i >= 0 && i < int(ids.size()); i += step)
                if (m.room_open(ids[std::size_t(i)])) {
                    send(HubAction::Enter, ids[std::size_t(i)]);
                    break;
                }
        }
    }
    const int dx = int(in.right) - int(in.left), dy = int(in.below) - int(in.up);
    if (!dx && !dy) return;
    if (menu_) {
        if (n > 0 && dy) focus(list[std::size_t(now < 0 ? (dy > 0 ? 0 : n - 1) : std::clamp(now + dy, 0, n - 1))]);
        return;
    }
    if (!objects) return;
    if (now < 0 || std::size_t(now) >= objects) return focus(list[0]);
    const Rect from = list[std::size_t(now)].rect;
    int best = -1;
    float least = 1e18f;
    for (std::size_t i = 0; i < objects; ++i) {
        const Rect r = list[i].rect;
        const float ex = r.x + r.w * 0.5f - from.x - from.w * 0.5f, ey = r.y + r.h * 0.5f - from.y - from.h * 0.5f;
        const float along = dx ? ex * float(dx) : ey * float(dy), side = std::abs(dx ? ey : ex);
        if (int(i) == now || along <= 1.0f || along + 2 * side >= least) continue;
        least = along + 2 * side;
        best = int(i);
    }
    if (best >= 0) focus(list[std::size_t(best)]);
}

void HubRoomsView::update(const HubRooms& m, int player, const HubViewInput& in, const HubFrame& frame) {
    if (w_ <= 0) return;
    player_ = player;
    if (revision_ != m.revision()) {
        revision_ = m.revision();
        dirty_ = true;
    }
    const float dark = m.darkness(frame.tick_part);
    if (dark != dark_) {
        dark_ = dark;
        dirty_ = true;
    }
    if (in.touch != touch_) {
        touch_ = in.touch;
        dirty_ = true;
    }
    gather(m, frame);
    if (dirty_) rebuild(m);

    const bool moved = in.x != last_x_ || in.y != last_y_;
    const float before_x = last_x_;
    if (moved || in.down != down_) still_ms_ = in.clock_ms;
    last_x_ = in.x;
    last_y_ = in.y;
    const bool was_over = has_over_;
    const HubHot old = over_;
    has_over_ = !(in.touch && !in.down && !down_) && locate(in.x, in.y, in.touch, frame, over_);
    if (moved && has_over_ && !in.touch) has_focus_ = false;

    if (in.down && !down_) {
        press_x_ = in.x;
        press_y_ = in.y;
        press_ms_ = in.clock_ms;
        held_ = drag_ = false;
        drag_tabs_ = holds(tabs_, in.x, in.y);
        pressed_ok_ = has_over_;
        if (has_over_) pressed_ = over_;
        has_focus_ = false;
        dirty_ = true;
    } else if (in.down) {
        const float far = std::max(std::abs(in.x - press_x_), std::abs(in.y - press_y_));
        if (!drag_ && drag_tabs_ && slide_end_ > 0 && far > 10.0f * dp_) {
            drag_ = true;
            pressed_ok_ = false;
        }
        if (drag_ && in.x != before_x) {
            slide_ += before_x - in.x;
            dirty_ = true;
        }
        const bool room = !menu_ && !holds(bar_, press_x_, press_y_);
        if (in.touch && room && !held_ && !drag_ && in.clock_ms - press_ms_ >= kHoldMs) {
            held_ = true;
            show_labels(-1.0);
        }
    } else if (down_) {
        const bool click = pressed_ok_ && has_over_ && !drag_ && !held_ && same(over_, pressed_);
        if (click) activate(m, HubHot(pressed_));
        else if (menu_ && !has_over_ && !drag_ && !holds(board_, in.x, in.y)) menu_ = false;
        else if (held_) show_labels(in.clock_ms + kLingerMs);
        else if (in.touch && !pressed_ok_ && !has_over_ && !drag_ && !menu_ && !holds(bar_, in.x, in.y)) show_labels(in.clock_ms + kLingerMs);
        if (in.touch) has_over_ = false;
        pressed_ok_ = drag_ = held_ = drag_tabs_ = false;
        dirty_ = true;
    }
    down_ = in.down;
    if (all_ && !in.down && all_until_ >= 0 && in.clock_ms >= all_until_) {
        all_ = false;
        dirty_ = true;
    }
    if (in.wheel != 0.0f && holds(bar_, in.x, in.y) && slide_end_ > 0) {
        slide_ -= in.wheel * kTapDp * 1.5f * dp_;
        dirty_ = true;
    }
    keys(m, in);

    const std::int32_t lit = has_over_ && over_.kind == HubHot::Kind::Object ? over_.id : has_focus_ && focus_.kind == HubHot::Kind::Object ? focus_.id : 0;
    if (lit != lit_) {
        lit_ = lit;
        dirty_ = true;
    }
    if (was_over != has_over_ || (has_over_ && !same(old, over_))) dirty_ = true;
    std::string tip;
    if (!in.touch && !in.down && has_over_ && in.clock_ms - still_ms_ >= kTipMs) tip = over_.tip;
    if (tip != tip_) {
        tip_ = tip;
        dirty_ = true;
    }
    if (dirty_) {
        gather(m, frame);
        rebuild(m);
        dirty_ = false;
        changed_ = true;
    }
}

void HubRoomsView::paint(const HubRooms& m, std::vector<std::uint8_t>& rgba) {
    if (w_ <= 0) return;
    const std::size_t need = std::size_t(w_) * std::size_t(h_) * 4;
    if (rgba.size() != need) rgba.assign(need, 0);
    if (template_) canvas_.ground(rgba);
    canvas_.begin(template_ ? &rgba : nullptr);
    Build(*this, m, &rgba).run();
    canvas_.end(rgba);
    changed_ = false;
}

}
