#include "omc/app/story_panels_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/panel_label.hpp"

namespace omc::app {

using campaign::StoryAccess;
using campaign::StoryAction;
using campaign::StoryEntry;
using campaign::StoryKind;
using campaign::StoryLine;
using campaign::StoryList;
using campaign::StoryMissionState;
using campaign::StoryNumber;
using campaign::StoryPanel;
using campaign::StoryPanels;
using campaign::StoryText;
using namespace console;
using ui::PaintImage;
using ui::PaintTarget;
using ui::Rect;

namespace {

constexpr double kTipMs = 450.0;
constexpr double kHoldMs = 400.0;

bool same(const StoryHot& a, const StoryHot& b) { return a.kind == b.kind && a.entry == b.entry && a.frame == b.frame; }

std::string grouped(std::int64_t v) {
    std::string s = std::to_string(v);
    for (int at = int(s.size()) - 3; at > (v < 0 ? 1 : 0); at -= 3) s.insert(std::size_t(at), " ");
    return s;
}

bool tips_old() {
    const char* e = std::getenv("OMC_STORY_TIPS_OLD");
    return e && *e && *e != '0';
}

std::string two(int v) { return (v < 10 ? "0" : "") + std::to_string(v); }

std::string duration(int s) {
    s = std::max(0, s);
    return (s >= 3600 ? std::to_string(s / 3600) + ":" + two(s / 60 % 60) : std::to_string(s / 60)) + ":" + two(s % 60);
}

}

StoryLabels story_labels() {
    return {"Missions", "Store", "Research", "Troops", "Report", "Archive", "Launch", "Play again", "Buy", "Hire", "Take", "Confirm: this is final",
            "Play", "Continue", "New", "Done", "Locked", "Bought", "Hired", "Taken", "Ruled out", "Too expensive", "Needs", "Points needed",
            "Points", "Objectives", "Rewards", "Statistics", "Contact", "Technology", "Difficulty", "Victory", "Defeat", "Time", "or",
            "Nothing here yet", "Choosing this rules out"};
}

struct StoryPanelsView::Build : console::Pen {
    StoryPanelsView& v;
    const StoryPanels& m;
    const PaintTarget* t;

    Build(StoryPanelsView& view, const StoryPanels& model, const PaintTarget* target, bool paint = false)
        : console::Pen(view.canvas_, paint, view.dp_), v(view), m(model), t(target) {}

    const std::string& label(StoryLabel l) const { return v.labels_[std::size_t(l)]; }
    const StoryEntry* entry(std::int32_t id) const { return m.find(id); }

    void add(Rect r, StoryHot::Kind kind, std::int32_t entry, int region, bool enabled, std::string tip = {}, std::string frame = {}) const {
        StoryHot h;
        h.rect = r;
        h.clip = clip;
        h.kind = kind;
        h.entry = entry;
        h.region = region;
        h.enabled = enabled;
        h.tip = std::move(tip);
        h.frame = std::move(frame);
        if (!drawing()) v.hots_.push_back(std::move(h));
    }

    float heat(StoryHot::Kind kind, std::int32_t entry) const {
        const auto is = [&](int i) { return i >= 0 && std::size_t(i) < v.hots_.size() && v.hots_[std::size_t(i)].kind == kind && v.hots_[std::size_t(i)].entry == entry; };
        if (v.pressed_ok_ && v.pressed_.kind == kind && v.pressed_.entry == entry) return 1.0f;
        return is(v.focus_) ? 0.9f : is(v.hover_) ? 0.5f : 0.0f;
    }

    PaintImage fetch(const StoryEntry& e, StoryText image, StoryText model, StoryText film, Rect r) const {
        if (!v.pictures_) return {};
        const std::pair<StoryText, StoryPicture> order[] = {{film, StoryPicture::Film}, {model, StoryPicture::Model}, {image, StoryPicture::Image}};
        for (const auto& [field, kind] : order) {
            if (field == StoryText::Count || e.text(field).empty() || (kind != StoryPicture::Image && m.still(e.id))) continue;
            const PaintImage img = v.pictures_(kind, e.text(field), int(r.w), int(r.h), v.clock_);
            if (kind != StoryPicture::Image && img.ok()) v.moving_ = true;
            if (img.ok()) return img;
        }
        return {};
    }

    void picture(Rect r, const StoryEntry& e, bool large, bool dim = false) const {
        const float cut = std::min(12.0f * u, r.w * 0.14f);
        plate(r, cut, {10, 24, 46}, kWell, kSteel, 0.75f);
        const Rect in = inset(r, std::max(2.0f, 3.0f * u));
        const PaintImage img = fetch(e, StoryText::Image, large ? StoryText::Model : StoryText::Count, large ? StoryText::Film : StoryText::Count, in);
        if (img.ok()) image(in, img, true, dim ? 0.45f : 1.0f, cut);
        else if (e.kind == StoryKind::Mission) planet(in, e.id);
        else emblem(in, e.text(StoryText::Name), dim ? kDim : kCyan);
    }

    void coin(float x, float y, float size, StoryColor c) const {
        const float h = size * 0.5f, w = std::max(1.2f, size * 0.11f), cx = x + h, cy = y + h;
        stroke(cx, y, x + size * 0.92f, cy, w, c, 1);
        stroke(x + size * 0.92f, cy, cx, y + size, w, c, 1);
        stroke(cx, y + size, x + size * 0.08f, cy, w, c, 1);
        stroke(x + size * 0.08f, cy, cx, y, w, c, 1);
        stroke(cx, cy - h * 0.35f, cx, cy + h * 0.35f, w, c, 1);
    }

    std::string cost_of(const StoryEntry& e) const {
        const std::string s = m.cost_text(e.id), n = grouped(e.number(StoryNumber::Price));
        return s.empty() ? n : s.find_first_of("0123456789") == std::string::npos ? s + " " + n : s;
    }
    float price_width(const std::string& s, float px) const { return px * 1.15f + width(s, px, true); }
    void price(float x, float y, const std::string& s, float px, StoryColor c) const {
        coin(x, y + px * 0.27f, px * 0.8f, c);
        text(x + px * 1.15f, y, s, px, c, true);
    }

    void mark_new(Rect r, const StoryEntry& e) const {
        if (!m.fresh(e.id)) return;
        const std::string s = upper(label(StoryLabel::New));
        const float w = width(s, small * 0.8f, true) + 12 * u, h = small * 1.2f;
        const Rect b{r.x + r.w - w - 3 * u, r.y + 3 * u, w, h};
        plate(b, 4 * u, {70, 52, 24}, {36, 26, 12}, kWarn, 0.9f);
        text_in(b, s, small * 0.8f, kWarn, true, 0.5f);
    }

    std::string status(const StoryEntry& e, StoryColor& c) const {
        const StoryAccess a = m.access(v.player_, e.id);
        c = kDim;
        if (e.kind == StoryKind::Mission) {
            if (a == StoryAccess::Taken) return c = kGood, label(StoryLabel::Done);
            if (a == StoryAccess::Locked) return label(StoryLabel::Locked);
            if (e.number(StoryNumber::State) == std::int32_t(StoryMissionState::New)) return c = kWarn, label(StoryLabel::New);
            return {};
        }
        if (e.kind == StoryKind::Report) return c = e.number(StoryNumber::Won) ? kGood : kWarn, label(e.number(StoryNumber::Won) ? StoryLabel::Won : StoryLabel::Lost);
        if (a == StoryAccess::Taken)
            return c = kGood, label(e.kind == StoryKind::Option ? StoryLabel::Taken : e.kind == StoryKind::Troop ? StoryLabel::Hired : StoryLabel::Bought);
        if (a == StoryAccess::ShutOut) return label(StoryLabel::ShutOut);
        if (a == StoryAccess::Locked) return label(StoryLabel::Locked);
        if (a == StoryAccess::TooExpensive) c = kWarn;
        return {};
    }

    std::string reason(const StoryEntry& e) const {
        const StoryAccess a = m.access(v.player_, e.id);
        if (a == StoryAccess::TooExpensive) return label(StoryLabel::TooExpensive);
        if (a == StoryAccess::ShutOut) return tips_old() || e.text(StoryText::Tip).empty() ? label(StoryLabel::ShutOut) : e.text(StoryText::Tip);
        if (a == StoryAccess::Taken && e.kind != StoryKind::Mission) {
            StoryColor c;
            return status(e, c);
        }
        if (a == StoryAccess::Locked) {
            const bool early = e.kind == StoryKind::Option && m.access(v.player_, e.parent) == StoryAccess::Locked;
            if (!tips_old() && !early && !e.text(StoryText::Tip).empty() && e.number(StoryNumber::Requires) == 0) return e.text(StoryText::Tip);
            if (const StoryEntry* need = entry(e.number(StoryNumber::Requires)))
                if (m.access(v.player_, need->id) != StoryAccess::Taken) return label(StoryLabel::Needs) + ": " + need->text(StoryText::Name);
            if (const StoryEntry* level = e.kind == StoryKind::Option ? entry(e.parent) : nullptr)
                if (m.access(v.player_, level->id) == StoryAccess::Locked)
                    return label(StoryLabel::NeedsPoints) + ": " + std::to_string(level->number(StoryNumber::Points));
            return label(StoryLabel::Locked);
        }
        if (e.kind == StoryKind::Option && v.asked_ == e.id && m.asks(e.id) && !e.text(StoryText::ContactText).empty()) return e.text(StoryText::ContactText);
        if (const StoryEntry* rival = entry(rival_of(e))) return label(StoryLabel::Choice) + ": " + rival->text(StoryText::Name);
        return {};
    }

    std::int32_t rival_of(const StoryEntry& e) const {
        if (e.kind != StoryKind::Option) return e.number(StoryNumber::Rival);
        if (m.extra(e.parent, campaign::StoryExtra::MostPurchases, 1) != 1) return 0;
        for (std::int32_t o : m.entries(StoryKind::Option, e.parent))
            if (o != e.id) return o;
        return 0;
    }

    std::string act_label(const StoryEntry& e, bool& enabled) const {
        const StoryAccess a = m.access(v.player_, e.id);
        if (e.kind == StoryKind::Mission) {
            enabled = m.launchable(v.player_, e.id);
            return label(a == StoryAccess::Taken ? StoryLabel::Replay : StoryLabel::Launch);
        }
        if (e.kind == StoryKind::Report) {
            enabled = v.panel_ == StoryPanel::Report || m.launchable(v.player_, e.id);
            return label(v.panel_ == StoryPanel::Report ? StoryLabel::Continue : StoryLabel::Play);
        }
        enabled = a == StoryAccess::Open;
        if (enabled && v.asked_ == e.id) return label(StoryLabel::Confirm);
        return label(e.kind == StoryKind::Option ? StoryLabel::Take : e.kind == StoryKind::Troop ? StoryLabel::Hire : StoryLabel::Buy);
    }

    void button(Rect r, const std::string& s, StoryHot::Kind kind, std::int32_t id, bool enabled, const std::string& tip) const {
        add(r, kind, id, -1, enabled, tip);
        const float h = enabled ? heat(kind, id) : 0.0f;
        const bool ask = kind == StoryHot::Kind::Act && enabled && v.asked_ == id && id != 0;
        const StoryColor edge = !enabled ? kSteel : ask ? kWarn : kCyan;
        plate(r, 14 * u, enabled ? mix({22, 78, 140}, kBlue, 0.25f + 0.5f * h) : kPanelTop, enabled ? mix({8, 30, 66}, kBlue, 0.4f * h) : kPanelLow, edge, enabled ? 1.0f : 0.5f,
              enabled ? 0.25f + 0.45f * h : 0.0f);
        text_in(inset(r, 12 * u), upper(s), head, enabled ? kIce : kDim, true, 0.5f);
    }

    void section(float x, float& y, float w, const std::string& s) const {
        y += gap;
        text(x, y, upper(s), small, kCyan, true);
        y += line_of(small);
        rule(x, y, w, kCyan, 0.55f);
        y += gap * 0.6f;
    }

    void lines(float x, float& y, float w, const std::vector<StoryLine>& list, bool ticks) const {
        for (const StoryLine& l : list) {
            const float lh = line_of(body);
            float left = x + body * 1.25f, room = w - body * 1.25f;
            const float mark = body * 0.52f, mx = x + body * 0.15f, my = y + (lh - mark) * 0.5f;
            if (ticks && l.done) {
                stroke(mx, my + mark * 0.55f, mx + mark * 0.4f, my + mark, 2.2f * u + 0.6f, kGood, 1);
                stroke(mx + mark * 0.4f, my + mark, mx + mark * 1.1f, my, 2.2f * u + 0.6f, kGood, 1);
            } else if (ticks) {
                stroke(mx, my, mx + mark, my, 1.4f * u + 0.4f, kSteel, 1);
                stroke(mx + mark, my, mx + mark, my + mark, 1.4f * u + 0.4f, kSteel, 1);
                stroke(mx + mark, my + mark, mx, my + mark, 1.4f * u + 0.4f, kSteel, 1);
                stroke(mx, my + mark, mx, my, 1.4f * u + 0.4f, kSteel, 1);
            } else {
                fill({mx + mark * 0.25f, my + mark * 0.25f, mark * 0.5f, mark * 0.5f}, kCyan, 0.9f);
            }
            if (!l.image.empty() && v.pictures_) {
                const float side = lh * 1.2f;
                const PaintImage img = v.pictures_(StoryPicture::Image, l.image, int(side), int(side), v.clock_);
                if (img.ok()) {
                    image({left, y - lh * 0.1f, side, side}, img, false);
                    left += side + gap * 0.5f;
                    room -= side + gap * 0.5f;
                }
            }
            if (l.counted) {
                const std::string n = grouped(l.amount);
                const float nw = width(n, body, true);
                text(x + w - nw, y, n, body, kIce, true);
                room -= nw + gap;
            }
            y = std::max(y + lh, paragraph(left, y, room, l.text, body, ticks && l.done ? kIce : kText)) + 2 * u;
        }
    }

    void card(float x, float& y, float w, const std::string& heading, const std::string& name, const std::string& words, const std::string& pic) const {
        if (name.empty() && words.empty()) return;
        section(x, y, w, heading);
        const float side = std::max(84 * u, 52 * v.dp_), left = x + side + gap, room = w - side - gap;
        const float tall = std::max(side, line_of(head) + line_of(body) * float(wrap(words, body, false, room).size()));
        const Rect r{x, y, side, side};
        plate(r, 10 * u, {10, 24, 46}, kWell, kSteel, 0.75f);
        const PaintImage img = v.pictures_ && !pic.empty() ? v.pictures_(StoryPicture::Image, pic, int(side), int(side), v.clock_) : PaintImage{};
        if (img.ok()) image(inset(r, 3 * u), img, true, 1.0f, 10 * u);
        else emblem(r, name, kCyan);
        text(left, y, fit(name, head, true, room), head, kIce, true);
        paragraph(left, y + line_of(head), room, words, body, kText);
        y += tall;
    }

    void begin(int region, Rect r) const { v.regions_[std::size_t(region)] = r; }
    void finish(int region, float content) const {
        const float end = std::max(0.0f, std::ceil(content - v.regions_[std::size_t(region)].h));
        v.end_[std::size_t(region)] = end;
        const Rect r = v.regions_[std::size_t(region)];
        if (end <= 0) return;
        const float w = 5 * u, thumb = std::max(30 * u, r.h * r.h / (r.h + end)), y = r.y + (r.h - thumb) * clamp01(v.scroll_[std::size_t(region)] / end);
        fill({r.x + r.w - w, r.y, w, r.h}, kSteel, 0.25f);
        fill({r.x + r.w - w, y, w, thumb}, kCyan, 0.8f);
    }

    void frame(Rect r) const { plate(r, 20 * u, kPanelTop, kPanelLow, kSteel, 0.9f, 0.12f, 0.96f); }

    void row(Rect r, const StoryEntry& e) const {
        const bool on = v.shown_ == e.id;
        const float h = heat(StoryHot::Kind::Select, e.id);
        const StoryAccess a = m.access(v.player_, e.id);
        const bool dim = a == StoryAccess::Locked || a == StoryAccess::ShutOut;
        plate(r, 11 * u, on ? StoryColor{24, 74, 122} : mix(StoryColor{15, 33, 58}, kBlue, 0.25f * h), on ? StoryColor{11, 36, 70} : kPanelLow, on ? kCyan : mix(kSteel, kCyan, h),
              on ? 1.0f : 0.55f + 0.4f * h, on ? 0.4f : 0.2f * h);
        const float pad = 8 * u, side = r.h - 2 * pad;
        picture({r.x + pad * 1.4f, r.y + pad, side, side}, e, false, dim);
        const float left = r.x + side + pad * 1.4f + gap;
        StoryColor sc;
        std::string s = status(e, sc);
        const bool cost = s.empty() && (e.kind == StoryKind::Item || e.kind == StoryKind::Troop);
        const float sw = cost ? price_width(cost_of(e), small) : width(s, small, true);
        const float right = r.x + r.w - gap - sw;
        const std::string& name = e.text(StoryText::Name);
        const std::string& under = e.text(StoryText::Place);
        const float room = right - gap * 0.6f - left;
        const float ny = under.empty() ? centred(r, body) : r.y + (r.h - line_of(body) - line_of(small)) * 0.5f;
        const std::string cut = fit(name, body, true, room);
        text(left, ny, cut, body, dim ? kDim : kIce, true);
        text(left, ny + line_of(body), fit(under, small, false, room), small, kDim);
        if (cost) price(right, centred(r, small), cost_of(e), small, a == StoryAccess::TooExpensive ? kWarn : kText);
        else text(right, centred(r, small), s, small, sc, true);
        std::string tip = e.text(StoryText::Tip);
        if (tip.empty() && cut != name) tip = name;
        add(r, StoryHot::Kind::Select, e.id, 0, true, tip);
        mark_new(r, e);
    }

    void empty(Rect r) const { text_in(r, label(StoryLabel::Empty), body, kDim, false, 0.5f); }

    void list(Rect r, const std::vector<std::int32_t>& ids, float tall) const {
        frame(r);
        const Rect in = inset(r, gap);
        if (ids.empty()) return empty(in);
        begin(0, in);
        const Rect old = clip;
        clip = meet(old, in);
        const float step = tall + gap * 0.6f, wide = in.w - 12 * u;
        float y = in.y - std::round(v.scroll_[0]);
        const float from = y;
        for (std::size_t i = 0; i < ids.size(); ++i) {
            const StoryEntry& e = *entry(ids[i]);
            row({in.x, y, wide, tall}, e);
            const bool pair = i > 0 && e.number(StoryNumber::Rival) == ids[i - 1];
            if (pair) {
                const std::string s = upper(label(StoryLabel::Or));
                const float w = width(s, small, true) + 20 * u, h = small * 1.35f;
                const Rect b{in.x + wide * 0.5f - w * 0.5f, y - gap * 0.3f - h * 0.5f, w, h};
                plate(b, 6 * u, {70, 52, 24}, {36, 26, 12}, kWarn, 0.9f);
                text_in(b, s, small, kWarn, true, 0.5f);
            }
            y += step;
        }
        clip = old;
        finish(0, y - from - gap * 0.6f);
    }

    void cell(Rect r, const StoryEntry& e, bool wide) const {
        const bool on = v.shown_ == e.id;
        const float h = heat(StoryHot::Kind::Select, e.id);
        const StoryAccess a = m.access(v.player_, e.id);
        const bool dim = a == StoryAccess::Locked || a == StoryAccess::ShutOut, taken = a == StoryAccess::Taken;
        plate(r, 11 * u, on ? StoryColor{24, 74, 122} : taken ? StoryColor{18, 62, 72} : mix(StoryColor{15, 33, 58}, kBlue, 0.25f * h), on ? StoryColor{11, 36, 70} : kPanelLow,
              on ? kCyan : taken ? kGood : mix(kSteel, kCyan, h), on ? 1.0f : 0.55f + 0.4f * h, on ? 0.4f : 0.2f * h);
        StoryColor sc;
        std::string s = status(e, sc);
        if (wide && a == StoryAccess::Locked) s.clear();
        const std::string& name = e.text(StoryText::Name);
        const float pad = 9 * u;
        std::string tip = e.text(StoryText::Tip);
        if (wide) {
            const float side = std::min(r.h - 2 * pad, r.w * 0.34f), left = r.x + pad * 2 + side, room = r.x + r.w - pad - left;
            picture({r.x + pad, r.y + (r.h - side) * 0.5f, side, side}, e, false, dim);
            std::vector<std::string> words = wrap(name, body, true, room);
            float px = body;
            if (std::any_of(words.begin(), words.end(), [&](const std::string& l) { return name.find(l) == std::string::npos; })) {
                px = small * 0.9f;
                words = wrap(name, px, true, room);
            }
            const std::size_t fits = std::size_t(std::max(1.0f, std::floor((r.h - pad - (s.empty() ? 0 : line_of(small))) / line_of(px))));
            if (words.size() > fits) {
                for (std::size_t i = fits; i < words.size(); ++i) words[fits - 1] += " " + words[i];
                words.resize(fits);
                words.back() = fit(words.back(), px, true, room);
                if (tip.empty()) tip = name;
            }
            float y = r.y + (r.h - float(words.size()) * line_of(px) - (s.empty() ? 0 : line_of(small))) * 0.5f;
            for (const std::string& l : words) {
                if (tip.empty() && l.size() > 3 && l.compare(l.size() - 3, 3, "...") == 0) tip = name;
                text(left, y, l, px, dim ? kDim : kIce, true);
                y += line_of(px);
            }
            text(left, y, fit(s, small, true, room), small, sc, true);
        } else {
            const float foot = line_of(body) + line_of(small) + pad * 0.5f;
            picture({r.x + pad, r.y + pad, r.w - 2 * pad, r.h - 2 * pad - foot}, e, false, dim);
            const float room = r.w - 2.8f * pad, y = r.y + r.h - pad - foot + pad * 0.5f;
            const std::string cut = fit(name, body, true, room);
            if (tip.empty() && cut != name) tip = name;
            text(r.x + pad * 1.4f, y, cut, body, dim ? kDim : kIce, true);
            if (s.empty()) price(r.x + pad * 1.4f, y + line_of(body), cost_of(e), small, a == StoryAccess::TooExpensive ? kWarn : kText);
            else text(r.x + pad * 1.4f, y + line_of(body), s, small, sc, true);
        }
        add(r, StoryHot::Kind::Select, e.id, 0, true, tip);
        mark_new(r, e);
    }

    void grid(Rect r, const std::vector<std::int32_t>& ids) const {
        frame(r);
        const Rect in = inset(r, gap);
        if (ids.empty()) return empty(in);
        begin(0, in);
        const Rect old = clip;
        clip = meet(old, in);
        const float space = gap * 0.7f, room = in.w - 12 * u;
        const int across = std::max(1, int((room + space) / (std::max(215 * u, 132 * v.dp_) + space)));
        const float w = std::floor((room - space * float(across - 1)) / float(across)), h = std::floor(w * 0.72f + line_of(body) + line_of(small));
        const float from = in.y - std::round(v.scroll_[0]);
        for (std::size_t i = 0; i < ids.size(); ++i)
            cell({in.x + float(int(i) % across) * (w + space), from + float(int(i) / across) * (h + space), w, h}, *entry(ids[i]), false);
        clip = old;
        finish(0, float((int(ids.size()) + across - 1) / across) * (h + space) - space);
    }

    void tracks(Rect r) const {
        frame(r);
        const Rect in = inset(r, gap);
        const std::vector<std::int32_t> ids = m.visible_entries(v.player_, StoryKind::Track);
        if (ids.empty()) return empty(in);
        const float space = gap * 2.6f, w = std::floor((in.w - 12 * u - space * float(ids.size() - 1)) / float(ids.size()));
        const float top = line_of(head) + line_of(small) + gap * 1.2f;
        const Rect view{in.x, in.y + top, in.w, in.h - top};
        begin(0, view);
        float most = 0;
        for (std::size_t k = 0; k < ids.size(); ++k) {
            const StoryEntry& e = *entry(ids[k]);
            const std::vector<std::int32_t> levels = m.visible_entries(v.player_, StoryKind::Level, e.id);
            const float x = in.x + float(k) * (w + space);
            const int points = e.number(StoryNumber::Points);
            int need = 0;
            for (std::int32_t l : levels) need = std::max(need, entry(l)->number(StoryNumber::Points));
            const std::string count = std::to_string(points) + " / " + std::to_string(need);
            const float cw = width(count, head, true);
            text(x, in.y, fit(upper(e.text(StoryText::Name)), head, true, w - cw - gap), head, kIce, true);
            text(x + w - cw, in.y, count, head, kCyan, true);
            const Rect bar{x, in.y + line_of(head) + small * 0.35f, w, small * 0.62f};
            plate(bar, 4 * u, kWell, kWell, kSteel, 0.8f);
            const Rect full = inset(bar, 2.5f * u);
            const int last = std::clamp(m.extra(e.id, campaign::StoryExtra::LastPoints, points), 0, points);
            const auto share = [&](int p) { return full.w * (need > 0 ? clamp01(float(p) / float(need)) : 0.0f); };
            fill({full.x, full.y, share(last), full.h}, kCyan, 0.85f);
            if (last < points) fill({full.x + share(last), full.y, share(points) - share(last), full.h}, kWarn, 0.9f);
            const Rect old = clip;
            clip = meet(old, view);
            const float badge = std::max(46 * u, 30 * v.dp_), h = std::max(tap, 2 * line_of(body) + line_of(small) + 14 * u), step = h + gap;
            float y = view.y - std::round(v.scroll_[0]);
            const float from = y;
            for (std::size_t n = 0; n < levels.size(); ++n) {
                const StoryEntry& l = *entry(levels[n]);
                const bool reached = m.access(v.player_, l.id) != StoryAccess::Locked;
                const Rect b{x, y + (h - badge) * 0.5f, badge, badge};
                if (n + 1 < levels.size()) fill({x + badge * 0.5f - u, b.y + badge, 2 * u, step - badge}, reached ? kCyan : kSteel, 0.6f);
                plate(b, 9 * u, reached ? StoryColor{20, 84, 130} : kPanelTop, kWell, reached ? kCyan : kSteel, 0.9f, reached ? 0.3f : 0.0f);
                text_in(inset(b, 3 * u), std::to_string(l.number(StoryNumber::Points)), small, reached ? kIce : kDim, true, 0.5f);
                const std::vector<std::int32_t> options = m.visible_entries(v.player_, StoryKind::Option, l.id);
                const float left = x + badge + gap * 0.8f, room = x + w - left, cell_w = std::floor((room - gap * 0.7f) * 0.5f);
                for (std::size_t o = 0; o < options.size(); ++o) cell({left + float(o) * (cell_w + gap * 0.7f), y, cell_w, h}, *entry(options[o]), true);
                y += step;
            }
            clip = old;
            most = std::max(most, y - from - gap);
        }
        finish(0, most);
    }

    void levels(Rect r) const {
        const auto& names = m.difficulties();
        const float space = gap * 0.5f, w = (r.w - space * float(names.size() - 1)) / float(names.size());
        for (std::size_t i = 0; i < names.size(); ++i) {
            const Rect b{r.x + float(i) * (w + space), r.y, w, r.h};
            const bool on = v.difficulty_ == int(i);
            const float h = heat(StoryHot::Kind::Level, std::int32_t(i));
            plate(b, 9 * u, on ? StoryColor{24, 74, 122} : kPanelTop, kPanelLow, on ? kCyan : mix(kSteel, kCyan, h), on ? 1.0f : 0.6f + 0.4f * h, on ? 0.35f : 0.2f * h);
            const std::string cut = fit(names[i], small, true, w - 14 * u);
            text_in(inset(b, 7 * u), names[i], small, on ? kIce : kText, true, 0.5f);
            add(b, StoryHot::Kind::Level, std::int32_t(i), -1, true, cut != names[i] ? names[i] : label(StoryLabel::Difficulty) + ": " + names[i]);
        }
    }

    void detail(Rect r) const {
        frame(r);
        const Rect in = inset(r, gap * 1.3f);
        const StoryEntry* e = entry(v.shown_);
        if (!e) return empty(in);
        const bool pick = e->kind == StoryKind::Mission && !m.difficulties().empty() && m.launchable(v.player_, e->id);
        const float foot = tap + gap;
        const Rect view{in.x, in.y, in.w, in.h - foot};
        begin(1, view);
        const Rect old = clip;
        clip = meet(old, {view.x - gap * 0.6f, view.y, view.w + gap * 0.6f, view.h});
        const float from = view.y - std::round(v.scroll_[1]), w = view.w - 14 * u;
        float y = from;
        StoryColor sc;
        const std::string s = status(*e, sc);
        const bool cinema = !e->text(StoryText::Film).empty();
        const float pw = std::floor(cinema ? w * 0.52f : std::min(w * 0.38f, view.h * 0.62f)), ph = std::floor(cinema ? pw * 9.0f / 16.0f : pw);
        picture({in.x, y, pw, ph}, *e, true);
        const float left = in.x + pw + gap * 1.4f, room = in.x + w - left;
        float ty = paragraph(left, y, room, upper(e->text(StoryText::Name)), title, kIce, true);
        const std::string& place = e->text(StoryText::Place);
        if (!place.empty()) ty = paragraph(left, ty, room, place, body, kCyan);
        if (!s.empty()) {
            const float bw = width(s, small, true) + 24 * u, bh = small * 1.6f;
            const Rect b{left, ty + gap * 0.4f, bw, bh};
            plate(b, 6 * u, mix(kPanelLow, sc, 0.25f), mix(kPanelLow, sc, 0.1f), sc, 0.85f);
            text_in(b, s, small, sc, true, 0.5f);
            ty = b.y + bh;
        }
        if (e->number(StoryNumber::Seconds) > 0) {
            ty += gap * 0.4f;
            text(left, ty, label(StoryLabel::Time) + "  " + duration(e->number(StoryNumber::Seconds)), body, kText);
            ty += line_of(body);
        }
        const int level = e->number(StoryNumber::Difficulty);
        if (e->kind == StoryKind::Report && level >= 0 && std::size_t(level) < m.difficulties().size())
            ty = paragraph(left, ty, room, label(StoryLabel::Difficulty) + ": " + m.difficulties()[std::size_t(level)], body, kText);
        ty += gap * 0.7f;
        const std::string& words = e->text(StoryText::Text);
        const bool beside = room > 16 * body;
        if (beside) ty = paragraph(left, ty, room, words, body, kText);
        y = std::max(y + ph, ty);
        if (!beside) y = paragraph(in.x, y + gap, w, words, body, kText);
        const auto& goals = e->list(StoryList::Objectives);
        const auto& gains = e->list(StoryList::Rewards);
        const auto& stats = e->list(StoryList::Statistics);
        const bool halves = !goals.empty() && !gains.empty() && w > 34 * body;
        const float half = (w - gap * 2.5f) * 0.5f, top = y;
        if (!goals.empty()) {
            section(in.x, y, halves ? half : w, label(StoryLabel::Objectives));
            lines(in.x, y, halves ? half : w, goals, true);
        }
        if (!gains.empty()) {
            float ry = halves ? top : y;
            const float rx = halves ? in.x + half + gap * 2.5f : in.x;
            section(rx, ry, halves ? half : w, label(StoryLabel::Rewards));
            lines(rx, ry, halves ? half : w, gains, false);
            y = std::max(y, ry);
        }
        if (!stats.empty()) {
            section(in.x, y, w, label(StoryLabel::Statistics));
            lines(in.x, y, w, stats, false);
        }
        if (e->kind != StoryKind::Option && e->kind != StoryKind::Troop) card(in.x, y, w, label(StoryLabel::Contact), e->text(StoryText::Contact), e->text(StoryText::ContactText), e->text(StoryText::ContactImage));
        card(in.x, y, w, label(StoryLabel::Tech), e->text(StoryText::Tech), e->text(StoryText::TechText), e->text(StoryText::TechImage));
        clip = old;
        finish(1, y - from + gap * 0.5f);

        const float base = in.y + in.h - tap;
        bool enabled = false;
        const std::string act = act_label(*e, enabled);
        const bool cost = e->kind == StoryKind::Item || e->kind == StoryKind::Troop || (e->kind == StoryKind::Option && e->number(StoryNumber::Price) > 0);
        if (e->kind == StoryKind::Report && !enabled) return;
        const float bw = std::min(in.w * 0.62f, std::max(300 * u, width(upper(act), head, true) + 50 * u));
        const Rect b{in.x + in.w - bw, base, bw, tap};
        const std::string why = reason(*e);
        button(b, act, StoryHot::Kind::Act, e->id, enabled, enabled ? std::string() : why);
        const float wide = in.w - bw - gap;
        if (pick) return levels({in.x, base, wide, tap});
        const StoryAccess a = m.access(v.player_, e->id);
        const StoryColor tone = a == StoryAccess::Open ? kText : a == StoryAccess::Taken ? kGood : kWarn;
        if (cost && a != StoryAccess::Taken) {
            const float both = line_of(head) + (why.empty() ? 0 : line_of(small)), py = base + (tap - both) * 0.5f;
            price(in.x, py, cost_of(*e), head, a == StoryAccess::TooExpensive ? kWarn : kIce);
            text(in.x, py + line_of(head), fit(why, small, false, wide), small, tone);
        } else {
            const std::vector<std::string> l = wrap(why, small, false, wide);
            float ly = base + (tap - line_of(small) * float(std::min<std::size_t>(l.size(), 2))) * 0.5f;
            for (std::size_t i = 0; i < l.size() && i < 2; ++i, ly += line_of(small)) text(in.x, ly, l[i], small, tone);
        }
    }

    void own() const {
        const float pad = std::max(20 * u, 8 * v.dp_), W = float(v.w_), H = float(v.h_);
        const Rect bar{pad, pad, W - 2 * pad, tap + 8 * u};
        plate(bar, 18 * u, kPanelTop, kPanelLow, kCyan, 0.7f, 0.18f, 0.96f);
        const std::string name = title_text();
        const Rect close{bar.x + bar.w - tap - 18 * u, bar.y + 4 * u, tap, tap};
        const float cw = price_width(grouped(m.balance(v.player_)), head);
        const float tx = bar.x + 34 * u;
        stroke(bar.x + 17 * u, bar.y + bar.h * 0.3f, bar.x + 17 * u, bar.y + bar.h * 0.7f, 4 * u, kCyan, 1);
        text_in({tx, bar.y, close.x - tx - cw - 2 * gap, bar.h}, upper(name), title, kIce, true, 0);
        if (money()) price(close.x - gap - cw, centred(bar, head), grouped(m.balance(v.player_)), head, kIce);
        const float h = heat(StoryHot::Kind::Close, 0), arm = tap * 0.17f, cx = close.x + tap * 0.5f, cy = close.y + tap * 0.5f;
        plate(close, 10 * u, mix(kPanelTop, kBlue, 0.4f * h), kPanelLow, mix(kSteel, kCyan, h), 0.9f, 0.3f * h);
        const StoryColor cross = m.closable(v.panel_) ? kIce : kDim;
        stroke(cx - arm, cy - arm, cx + arm, cy + arm, 3 * u, cross, 1);
        stroke(cx + arm, cy - arm, cx - arm, cy + arm, 3 * u, cross, 1);
        add(close, StoryHot::Kind::Close, 0, -1, m.closable(v.panel_));

        const float top = bar.y + bar.h + gap;
        Rect area{pad, top, W - 2 * pad, H - pad - top};
        const float tall = std::max(tap, 78 * u);
        const auto split = [&](float share) {
            Rect left = area, right = area;
            left.w = std::floor((area.w - gap) * share);
            right.x = left.x + left.w + gap;
            right.w = area.x + area.w - right.x;
            return std::pair<Rect, Rect>(left, right);
        };
        switch (v.panel_) {
            case StoryPanel::Missions: {
                const auto [l, r] = split(0.34f);
                list(l, m.visible_entries(v.player_, StoryKind::Mission), std::max(tall, 88 * u));
                detail(r);
                break;
            }
            case StoryPanel::Store: {
                const std::vector<std::int32_t> tabs = m.visible_entries(v.player_, StoryKind::Category);
                if (!tabs.empty()) {
                    const float space = gap * 0.5f, w = std::min(320 * u, (area.w - space * float(tabs.size() - 1)) / float(tabs.size()));
                    for (std::size_t i = 0; i < tabs.size(); ++i) {
                        const Rect b{area.x + float(i) * (w + space), area.y, w, tap};
                        const std::string& s = entry(tabs[i])->text(StoryText::Name);
                        const bool on = v.category_ == tabs[i];
                        const float hh = heat(StoryHot::Kind::Select, tabs[i]);
                        plate(b, 11 * u, on ? StoryColor{24, 74, 122} : kPanelTop, kPanelLow, on ? kCyan : mix(kSteel, kCyan, hh), on ? 1.0f : 0.6f + 0.4f * hh, on ? 0.35f : 0.2f * hh);
                        text_in(inset(b, 12 * u), upper(s), body, on ? kIce : kText, true, 0.5f);
                        const std::string& tip = entry(tabs[i])->text(StoryText::Tip);
                        add(b, StoryHot::Kind::Select, tabs[i], -1, true, tip.empty() && width(upper(s), body, true) > b.w - 24 * u ? s : tip);
                        mark_new(b, *entry(tabs[i]));
                    }
                    area.y += tap + gap * 0.7f;
                    area.h -= tap + gap * 0.7f;
                }
                const auto [l, r] = split(0.4f);
                list(l, v.category_ ? m.visible_entries(v.player_, StoryKind::Item, v.category_) : std::vector<std::int32_t>{}, tall);
                detail(r);
                break;
            }
            case StoryPanel::Research: {
                const auto [l, r] = split(0.62f);
                tracks(l);
                detail(r);
                break;
            }
            case StoryPanel::Troops: {
                const auto [l, r] = split(0.55f);
                grid(l, m.visible_entries(v.player_, StoryKind::Troop));
                detail(r);
                break;
            }
            case StoryPanel::Archive: {
                const auto [l, r] = split(0.34f);
                list(l, v_archive(), tall);
                detail(r);
                break;
            }
            default: detail(area); break;
        }
    }

    bool money() const { return v.panel_ == StoryPanel::Store || v.panel_ == StoryPanel::Troops || v.panel_ == StoryPanel::Missions; }

    std::string title_text() const {
        const std::string& given = m.panel_title(v.panel_);
        return given.empty() ? v.labels_[std::size_t(v.panel_)] : given;
    }

    std::vector<std::int32_t> v_archive() const {
        std::vector<std::int32_t> ids = m.visible_entries(v.player_, StoryKind::Report);
        ids.erase(std::remove_if(ids.begin(), ids.end(), [&](std::int32_t id) { return entry(id)->number(StoryNumber::Archived) == 0; }), ids.end());
        return ids;
    }

    std::vector<std::int32_t> rows() const {
        switch (v.panel_) {
            case StoryPanel::Missions: return m.visible_entries(v.player_, StoryKind::Mission);
            case StoryPanel::Store: return v.category_ ? m.visible_entries(v.player_, StoryKind::Item, v.category_) : std::vector<std::int32_t>{};
            case StoryPanel::Troops: return m.visible_entries(v.player_, StoryKind::Troop);
            case StoryPanel::Archive: return v_archive();
            case StoryPanel::Report: return m.visible_entries(v.player_, StoryKind::Report);
            default: break;
        }
        std::vector<std::int32_t> out;
        for (std::int32_t k : m.visible_entries(v.player_, StoryKind::Track))
            for (std::int32_t l : m.visible_entries(v.player_, StoryKind::Level, k))
                for (std::int32_t o : m.visible_entries(v.player_, StoryKind::Option, l)) out.push_back(o);
        return out;
    }

    static std::string joined(const std::vector<StoryLine>& lines) {
        std::string out;
        for (const StoryLine& l : lines) out += (out.empty() ? "" : "\n") + l.text + (l.counted ? " " + grouped(l.amount) : std::string());
        return out;
    }

    void from_template(const StoryTemplate& t0) const {
        const float s = float(v.h_) / t0.ref_height;
        std::vector<ui::PaintProps> props;
        std::vector<ui::SolvedFrame> frames = ui::solve_layout(t0.root, {0, 0, float(v.w_) / s, t0.ref_height}, panel_solve_options(t0.glue, t0.options, s), &props);
        const StoryEntry* e = entry(v.shown_);
        const std::vector<std::int32_t> ids = rows(), tabs = m.visible_entries(v.player_, StoryKind::Category);
        int per_page = 0;
        for (const StoryBinding& b : t0.bindings)
            if (b.slot == StorySlot::Row) per_page = std::max(per_page, b.index + 1);
        v.template_first_ = std::clamp(v.template_first_, 0, std::max(0, int(ids.size()) - per_page));
        std::vector<PaintImage> images;
        std::vector<bool> gone(frames.size(), false);
        struct Look {
            bool on = false, off = false;
            StoryHot::Kind kind = StoryHot::Kind::Act;
            std::int32_t entry = 0;
        };
        std::map<std::string, Look> looks;
        bool enabled = false;
        const std::string act = e ? act_label(*e, enabled) : std::string();
        for (std::size_t i = 0; i < frames.size(); ++i) {
            ui::SolvedFrame& f = frames[i];
            const auto b = std::find_if(t0.bindings.begin(), t0.bindings.end(), [&](const StoryBinding& x) { return x.frame == f.name; });
            if (b == t0.bindings.end()) continue;
            const auto say = [&](const std::string& words) {
                f.text = words;
                props[i].has_text = true;
            };
            const auto show = [&](const StoryEntry& of, StoryText image, StoryText model, StoryText film) {
                images.push_back(fetch(of, image, model, film, {0, 0, f.rect.w * s, f.rect.h * s}));
                props[i].layer[0].texture = "@" + std::to_string(images.size() - 1);
                gone[i] = !images.back().ok();
            };
            const Rect r{f.rect.x * s, f.rect.y * s, f.rect.w * s, f.rect.h * s};
            const auto touchable = [&](StoryHot::Kind kind, std::int32_t id, bool on, bool usable, const std::string& tip) {
                const float gx = std::max(0.0f, kTapDp * v.dp_ - r.w) * 0.5f, gy = std::max(0.0f, kTapDp * v.dp_ - r.h) * 0.5f;
                add({r.x - gx, r.y - gy, r.w + 2 * gx, r.h + 2 * gy}, kind, id, -1, usable, tip, f.name);
                looks[f.name] = {on, !usable, kind, id};
            };
            const int at = b->slot == StorySlot::Category ? b->index : b->index + v.template_first_;
            const StoryEntry* one = at >= 0 && std::size_t(at) < ids.size() ? entry(ids[std::size_t(at)]) : nullptr;
            StoryColor c;
            switch (b->slot) {
                case StorySlot::Title: say(title_text()); break;
                case StorySlot::Balance: say(grouped(m.balance(v.player_))); break;
                case StorySlot::Close: touchable(StoryHot::Kind::Close, 0, false, m.closable(v.panel_), {}); break;
                case StorySlot::Category:
                    if (at >= 0 && std::size_t(at) < tabs.size()) touchable(StoryHot::Kind::Select, tabs[std::size_t(at)], tabs[std::size_t(at)] == v.category_, true, entry(tabs[std::size_t(at)])->text(StoryText::Tip));
                    else gone[i] = true;
                    break;
                case StorySlot::Row:
                    if (one) touchable(StoryHot::Kind::Select, one->id, one->id == v.shown_, true, one->text(StoryText::Tip));
                    else gone[i] = true;
                    break;
                case StorySlot::RowName: say(one ? one->text(StoryText::Name) : ""); break;
                case StorySlot::RowPrice: say(one ? cost_of(*one) : ""); break;
                case StorySlot::RowStatus: say(one ? status(*one, c) : ""); break;
                case StorySlot::RowPicture:
                    if (one) show(*one, StoryText::Image, StoryText::Count, StoryText::Count);
                    else gone[i] = true;
                    break;
                default:
                    if (!e) {
                        gone[i] = true;
                        break;
                    }
                    switch (b->slot) {
                        case StorySlot::Name: say(e->text(StoryText::Name)); break;
                        case StorySlot::Place: say(e->text(StoryText::Place)); break;
                        case StorySlot::Text: say(e->text(StoryText::Text)); break;
                        case StorySlot::Price: say(cost_of(*e)); break;
                        case StorySlot::Status: say(status(*e, c)); break;
                        case StorySlot::Contact: say(e->text(StoryText::Contact)); break;
                        case StorySlot::ContactText: say(e->text(StoryText::ContactText)); break;
                        case StorySlot::Tech: say(e->text(StoryText::Tech)); break;
                        case StorySlot::TechText: say(e->text(StoryText::TechText)); break;
                        case StorySlot::Objectives: say(joined(e->list(StoryList::Objectives))); break;
                        case StorySlot::Rewards: say(joined(e->list(StoryList::Rewards))); break;
                        case StorySlot::Statistics: say(joined(e->list(StoryList::Statistics))); break;
                        case StorySlot::ActText: say(act); break;
                        case StorySlot::Act: touchable(StoryHot::Kind::Act, e->id, false, enabled, enabled ? std::string() : reason(*e)); break;
                        case StorySlot::Picture: show(*e, StoryText::Image, StoryText::Model, StoryText::Film); break;
                        case StorySlot::ContactPicture: show(*e, StoryText::ContactImage, StoryText::Count, StoryText::Count); break;
                        case StorySlot::TechPicture: show(*e, StoryText::TechImage, StoryText::Count, StoryText::Count); break;
                        default: break;
                    }
            }
        }
        if (!t) return;
        ui::PaintEnv env;
        env.sx = env.sy = env.tex_scale = s;
        env.image = [&](const std::string& ref) {
            if (!ref.empty() && ref[0] == '@' && ref.size() > 1 && ref[1] >= '0' && ref[1] <= '9') {
                const std::size_t n = std::size_t(std::atoi(ref.c_str() + 1));
                return n < images.size() ? images[n] : PaintImage{};
            }
            return t0.image ? t0.image(ref) : PaintImage{};
        };
        env.skip = [&](const ui::SolvedFrame& f) { return bool(gone[std::size_t(&f - frames.data())]); };
        env.look = [&](const std::string& owner) {
            ui::FrameLook out;
            const auto it = looks.find(owner);
            if (it == looks.end()) return out;
            out.toggled = it->second.on ? 1.0f : 0.0f;
            out.disabled = it->second.off;
            out.hover = std::min(1.0f, 2.0f * heat(it->second.kind, it->second.entry));
            out.pressed = v.pressed_ok_ && v.pressed_.kind == it->second.kind && v.pressed_.entry == it->second.entry;
            return out;
        };
        env.label = t0.label ? t0.label : [&](const ui::SolvedFrame& f, const ui::PaintProps& p, int x0, int y0, int x1, int y1, const ui::FrameLook& look, float) {
            words({float(x0), float(y0), float(x1 - x0), float(y1 - y0)}, f.text, look.disabled ? kDim : p.has_color ? StoryColor{p.r, p.g, p.b} : kText);
        };
        ui::paint_layout(*t, frames, props, env);
    }

    void run() const {
        if (!drawing()) {
            v.hots_.clear();
            v.regions_ = {};
            v.end_ = {};
            v.moving_ = false;
        }
        const auto& tmpl = v.templates_[std::size_t(v.panel_)];
        if (tmpl) from_template(*tmpl);
        else own();
        tooltip(v.tip_, v.last_x_, v.last_y_, v.touch_);
    }
};

StoryPanelsView::StoryPanelsView() : labels_(story_labels()) {
    const char* old = std::getenv("OMC_STORY_REPAINT_OLD");
    canvas_.set_full(old && *old && *old != '0');
}

void StoryPanelsView::resize(int w, int h, float px_per_dp) {
    w = std::max(w, 320);
    h = std::max(h, 240);
    const float dp = px_per_dp > 0.0f ? px_per_dp : 1.0f;
    if (w == w_ && h == h_ && dp == dp_) return;
    w_ = w;
    h_ = h;
    dp_ = dp;
    canvas_.resize(w, h);
    canvas_.forget();
    dirty_ = true;
}

void StoryPanelsView::set_pictures(StoryPictures p) {
    pictures_ = std::move(p);
    dirty_ = true;
}

void StoryPanelsView::set_font(StoryFont f) {
    canvas_.set_font(std::move(f));
    dirty_ = true;
}

void StoryPanelsView::set_labels(StoryLabels labels) {
    labels_ = std::move(labels);
    dirty_ = true;
}

void StoryPanelsView::set_template(StoryPanel panel, std::shared_ptr<const StoryTemplate> t) {
    if (panel >= StoryPanel::Count) return;
    templates_[std::size_t(panel)] = std::move(t);
    dirty_ = true;
}

void StoryPanelsView::set_backdrop(bool own) {
    backdrop_ = own;
    dirty_ = true;
}

void StoryPanelsView::pick(const StoryPanels& m) {
    const std::int32_t was = shown_;
    if (panel_ == StoryPanel::Store) {
        const std::int32_t now = m.selected_category(player_);
        if (pending_category_.entry && (now != pending_category_.before || !m.visible(pending_category_.entry, player_))) pending_category_ = {};
        category_ = pending_category_.entry ? pending_category_.entry : now;
        const std::vector<std::int32_t> tabs = m.visible_entries(player_, StoryKind::Category);
        if (std::find(tabs.begin(), tabs.end(), category_) == tabs.end()) category_ = tabs.empty() ? 0 : tabs.front();
    }
    const std::int32_t now = m.selected(player_, panel_);
    if (pending_.entry && (now != pending_.before || !m.visible(pending_.entry, player_))) pending_ = {};
    shown_ = pending_.entry ? pending_.entry : now;
    const std::vector<std::int32_t> ids = Build(*this, m, nullptr).rows();
    if (std::find(ids.begin(), ids.end(), shown_) == ids.end()) shown_ = ids.empty() ? 0 : panel_ == StoryPanel::Report ? ids.back() : ids.front();
    if (shown_ != was) {
        asked_ = 0;
        scroll_[1] = glide_[1] = 0;
        dirty_ = true;
    }
    if (shown_ != difficulty_of_) {
        difficulty_of_ = shown_;
        const StoryEntry* e = m.find(shown_);
        difficulty_ = e ? e->number(StoryNumber::Difficulty) : 0;
    }
    difficulty_ = std::clamp(difficulty_, 0, std::max(0, int(m.difficulties().size()) - 1));
}

void StoryPanelsView::rebuild(const StoryPanels& m) {
    pick(m);
    Build(*this, m, nullptr).run();
    for (int i = 0; i < kRegions; ++i) {
        const float held = std::clamp(scroll_[std::size_t(i)], 0.0f, end_[std::size_t(i)]);
        if (held == scroll_[std::size_t(i)]) continue;
        scroll_[std::size_t(i)] = held;
        Build(*this, m, nullptr).run();
    }
    if (focus_ >= int(hots_.size())) focus_ = -1;
}

int StoryPanelsView::hit(float x, float y, bool touch) const {
    int best = -1;
    float near = 1e18f;
    for (std::size_t i = 0; i < hots_.size(); ++i) {
        const StoryHot& h = hots_[i];
        if (!holds(h.clip, x, y) || !holds(h.rect, x, y)) continue;
        const float dx = x - (h.rect.x + h.rect.w * 0.5f), dy = y - (h.rect.y + h.rect.h * 0.5f), d = touch ? dx * dx + dy * dy : 0.0f;
        if (d <= near) {
            near = d;
            best = int(i);
        }
    }
    return best;
}

int StoryPanelsView::region_at(float x, float y) const {
    for (int i = 0; i < kRegions; ++i)
        if (holds(regions_[std::size_t(i)], x, y)) return i;
    return -1;
}

void StoryPanelsView::send(StoryAction action, std::int32_t entry, std::int32_t value) {
    campaign::StoryInput in;
    in.player = player_;
    in.action = action;
    in.panel = panel_;
    in.entry = entry;
    in.value = value;
    out_.push_back(in);
}

std::vector<campaign::StoryInput> StoryPanelsView::take_inputs(std::int32_t tick) {
    std::vector<campaign::StoryInput> out;
    out.swap(out_);
    for (campaign::StoryInput& in : out) in.tick = tick;
    return out;
}

void StoryPanelsView::choose(const StoryPanels& m, std::int32_t entry) {
    const StoryEntry* e = m.find(entry);
    if (!e) return;
    if (e->kind == StoryKind::Category) {
        if (entry == category_) return;
        pending_category_ = {entry, m.selected_category(player_)};
        pending_ = {};
        scroll_[0] = glide_[0] = 0;
        template_first_ = 0;
    } else {
        if (entry == shown_ && (pending_.entry == entry || m.selected(player_, panel_) == entry)) return;
        pending_ = {entry, m.selected(player_, panel_)};
    }
    send(StoryAction::Select, entry, 0);
    dirty_ = true;
}

void StoryPanelsView::act(const StoryPanels& m) {
    const StoryEntry* e = m.find(shown_);
    if (!e) return;
    dirty_ = true;
    if (e->kind == StoryKind::Mission || e->kind == StoryKind::Report) {
        if (panel_ == StoryPanel::Report) return send(StoryAction::Close, 0, 0);
        if (m.launchable(player_, shown_)) send(StoryAction::Launch, shown_, e->kind == StoryKind::Mission ? difficulty_ : 0);
        return;
    }
    if (m.access(player_, shown_) != StoryAccess::Open) return;
    if (m.asks(shown_) && asked_ != shown_) {
        asked_ = shown_;
        return;
    }
    asked_ = 0;
    send(StoryAction::Buy, shown_, 0);
}

void StoryPanelsView::activate(const StoryPanels& m, const StoryHot& hot) {
    switch (hot.kind) {
        case StoryHot::Kind::Select: choose(m, hot.entry); break;
        case StoryHot::Kind::Level:
            difficulty_ = hot.entry;
            dirty_ = true;
            break;
        case StoryHot::Kind::Close:
            if (hot.enabled) send(StoryAction::Close, 0, 0);
            break;
        case StoryHot::Kind::Act:
            if (hot.enabled) act(m);
            break;
    }
}

void StoryPanelsView::reveal(std::int32_t entry) {
    for (const StoryHot& h : hots_) {
        if (h.kind != StoryHot::Kind::Select || h.entry != entry || h.region < 0) continue;
        const Rect r = regions_[std::size_t(h.region)];
        float& s = scroll_[std::size_t(h.region)];
        if (h.rect.y < r.y) s += h.rect.y - r.y;
        else if (h.rect.y + h.rect.h > r.y + r.h) s += h.rect.y + h.rect.h - r.y - r.h;
        glide_[std::size_t(h.region)] = 0;
        dirty_ = true;
    }
}

void StoryPanelsView::keys(const StoryPanels& m, const StoryViewInput& in) {
    if (in.escape) {
        if (asked_) asked_ = 0;
        else if (m.closable(panel_)) send(StoryAction::Close, 0, 0);
        dirty_ = true;
        return;
    }
    if ((in.tab || in.shift_tab) && !hots_.empty()) {
        const int n = int(hots_.size());
        focus_ = focus_ < 0 ? (in.shift_tab ? n - 1 : 0) : (focus_ + (in.shift_tab ? n - 1 : 1)) % n;
        if (hots_[std::size_t(focus_)].kind == StoryHot::Kind::Select) reveal(hots_[std::size_t(focus_)].entry);
        dirty_ = true;
    }
    if (in.page_up || in.page_down) {
        const int region = end_[1] > 0 ? 1 : 0;
        scroll_[std::size_t(region)] += (in.page_down ? 0.85f : -0.85f) * regions_[std::size_t(region)].h;
        dirty_ = true;
    }
    if (in.enter) {
        if (focus_ >= 0) {
            const StoryHot h = hots_[std::size_t(focus_)];
            activate(m, h);
        } else {
            act(m);
        }
    }
    const int dx = int(in.right) - int(in.left), dy = int(in.below) - int(in.up);
    if (!dx && !dy) return;
    focus_ = -1;
    if (panel_ == StoryPanel::Store && dx) {
        const std::vector<std::int32_t> tabs = m.visible_entries(player_, StoryKind::Category);
        const auto it = std::find(tabs.begin(), tabs.end(), category_);
        if (it == tabs.end()) return;
        const int at = std::clamp(int(it - tabs.begin()) + dx, 0, int(tabs.size()) - 1);
        choose(m, tabs[std::size_t(at)]);
        return;
    }
    if (templates_[std::size_t(panel_)]) {
        const std::vector<std::int32_t> ids = Build(*this, m, nullptr).rows();
        const auto it = std::find(ids.begin(), ids.end(), shown_);
        if (it == ids.end()) return;
        const int at = std::clamp(int(it - ids.begin()) + (dy ? dy : dx), 0, int(ids.size()) - 1);
        int page = 0;
        for (const StoryBinding& b : templates_[std::size_t(panel_)]->bindings)
            if (b.slot == StorySlot::Row) page = std::max(page, b.index + 1);
        template_first_ = std::clamp(template_first_, at - page + 1, at);
        choose(m, ids[std::size_t(at)]);
        return;
    }
    const StoryHot* from = nullptr;
    for (const StoryHot& h : hots_)
        if (h.kind == StoryHot::Kind::Select && h.entry == shown_) from = &h;
    if (!from) return;
    const StoryHot* best = nullptr;
    float least = 1e18f;
    for (const StoryHot& h : hots_) {
        if (h.kind != StoryHot::Kind::Select || h.region != 0 || &h == from) continue;
        const float ex = h.rect.x + h.rect.w * 0.5f - from->rect.x - from->rect.w * 0.5f, ey = h.rect.y + h.rect.h * 0.5f - from->rect.y - from->rect.h * 0.5f;
        const float along = dx ? ex * float(dx) : ey * float(dy), side = std::abs(dx ? ey : ex);
        if (along <= 1.0f || along + 3 * side >= least) continue;
        least = along + 3 * side;
        best = &h;
    }
    if (!best) return;
    const std::int32_t to = best->entry;
    reveal(to);
    choose(m, to);
}

void StoryPanelsView::update(const StoryPanels& m, int player, StoryPanel panel, const StoryViewInput& in) {
    if (w_ <= 0 || panel >= StoryPanel::Count) return;
    const double dt = std::clamp(in.clock_ms - clock_, 0.0, 100.0);
    clock_ = in.clock_ms;
    if (player != player_ || panel != panel_) {
        player_ = player;
        panel_ = panel;
        shown_ = category_ = asked_ = 0;
        pending_ = pending_category_ = {};
        scroll_ = glide_ = {};
        template_first_ = 0;
        focus_ = hover_ = -1;
        difficulty_of_ = 0;
        down_ = in.down;
        pressed_ok_ = drag_ = held_ = false;
        drag_region_ = -1;
        tip_.clear();
        dirty_ = true;
    }
    if (revision_ != m.revision()) {
        revision_ = m.revision();
        dirty_ = true;
    }
    if (dirty_) rebuild(m);

    const bool moved = in.x != last_x_ || in.y != last_y_;
    const float before_y = last_y_;
    if (moved || in.down != down_) still_ms_ = in.clock_ms;
    last_x_ = in.x;
    last_y_ = in.y;
    touch_ = in.touch;
    const int now = in.touch && !in.down && !down_ ? -1 : hit(in.x, in.y, in.touch);
    const int old_hover = hover_;
    hover_ = now;
    if (moved && now >= 0 && !in.touch) focus_ = -1;

    if (in.down && !down_) {
        press_x_ = in.x;
        press_y_ = in.y;
        press_ms_ = in.clock_ms;
        drag_ = held_ = false;
        drag_region_ = region_at(in.x, in.y);
        if (drag_region_ >= 0) glide_[std::size_t(drag_region_)] = 0;
        pressed_ok_ = now >= 0;
        if (pressed_ok_) pressed_ = hots_[std::size_t(now)];
        focus_ = -1;
        dirty_ = true;
    } else if (in.down) {
        const float far = std::max(std::abs(in.x - press_x_), std::abs(in.y - press_y_));
        if (!drag_ && far > 10.0f * dp_ && !held_) {
            if (drag_region_ >= 0 && end_[std::size_t(drag_region_)] > 0) drag_ = true;
            pressed_ok_ = pressed_ok_ && !drag_;
            dirty_ = true;
        }
        if (drag_) {
            const float step = before_y - in.y;
            scroll_[std::size_t(drag_region_)] += step;
            if (dt > 0) glide_[std::size_t(drag_region_)] = lerp(glide_[std::size_t(drag_region_)], step / float(dt), 0.5f);
            dirty_ = dirty_ || step != 0.0f;
        }
        if (in.touch && !drag_ && !held_ && pressed_ok_ && in.clock_ms - press_ms_ >= kHoldMs && !pressed_.tip.empty()) {
            held_ = true;
            dirty_ = true;
        }
    } else if (down_) {
        const bool click = pressed_ok_ && !drag_ && !held_ && now >= 0 && same(hots_[std::size_t(now)], pressed_);
        if (click) activate(m, StoryHot(hots_[std::size_t(now)]));
        else if (drag_ && !in.touch) glide_[std::size_t(drag_region_)] = 0;
        pressed_ok_ = drag_ = held_ = false;
        drag_region_ = -1;
        dirty_ = true;
    }
    down_ = in.down;

    if (!in.down)
        for (std::size_t i = 0; i < std::size_t(kRegions); ++i) {
            if (std::abs(glide_[i]) < 0.02f) {
                glide_[i] = 0;
                continue;
            }
            scroll_[i] += glide_[i] * float(dt);
            glide_[i] *= std::exp(-float(dt) / 220.0f);
            dirty_ = true;
        }
    if (in.wheel != 0.0f) {
        const int region = region_at(in.x, in.y);
        if (region >= 0) scroll_[std::size_t(region)] -= in.wheel * 90.0f * std::max(dp_, float(h_) / 900.0f);
        if (templates_[std::size_t(panel_)]) template_first_ -= in.wheel > 0 ? 1 : -1;
        dirty_ = true;
    }
    keys(m, in);

    std::string tip;
    if (held_) tip = pressed_.tip;
    else if (!in.touch && !in.down && hover_ >= 0 && std::size_t(hover_) < hots_.size() && in.clock_ms - still_ms_ >= kTipMs) tip = hots_[std::size_t(hover_)].tip;
    if (tip != tip_) {
        tip_ = tip;
        dirty_ = true;
    }
    if (hover_ != old_hover) dirty_ = true;
    if (dirty_) {
        rebuild(m);
        changed_ = true;
        dirty_ = false;
    }
    if (moving_) changed_ = true;
}

void StoryPanelsView::paint(const StoryPanels& m, std::vector<std::uint8_t>& rgba) {
    if (w_ <= 0) return;
    const std::size_t need = std::size_t(w_) * std::size_t(h_) * 4;
    if (rgba.size() != need) rgba.assign(need, 0);
    if (dirty_ || revision_ != m.revision()) {
        revision_ = m.revision();
        rebuild(m);
        dirty_ = false;
    }
    PaintTarget target;
    target.rgba = &rgba;
    target.w = std::uint32_t(w_);
    target.h = std::uint32_t(h_);
    target.clip_x0 = target.clip_y0 = 0;
    target.clip_x1 = w_;
    target.clip_y1 = h_;
    const bool direct = !backdrop_ || templates_[std::size_t(panel_)];
    if (direct && backdrop_) canvas_.ground(rgba);
    canvas_.begin(direct ? &rgba : nullptr);
    Build(*this, m, &target, true).run();
    canvas_.end(rgba);
    changed_ = false;
}

}
