#include "omc/app/dialog_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/sim/world.hpp"
#include "omc/ui/interact.hpp"

namespace omc::app {

using namespace campaign;
using ui::Rect;

namespace {

constexpr float kCanvasHeight = 1200.0f;
constexpr float kRow = 32.0f;
constexpr float kTitle = 48.0f;
constexpr float kPad = 8.0f;
constexpr float kThumb = 18.0f;
constexpr int kPopupRows = 8;
constexpr float kTooltipWidth = 420.0f;

float opacity(std::int32_t transparency) { return 1.0f - float(transparency) / 100.0f; }

Rect inset(const Rect& r, float by) { return {r.x + by, r.y + by, std::max(0.0f, r.w - 2 * by), std::max(0.0f, r.h - 2 * by)}; }

}

Rect DialogView::place(const DialogPlace& p, const DialogSize& s, const Rect& in, const Rect* by) const {
    return place_rect(by ? *by : in, by ? p.beside_anchor : p.anchor, p.anchor, float(p.x), float(p.y), float(s.w), float(s.h));
}

void DialogView::update(const DialogSystem& dialogs, std::uint32_t view_w, std::uint32_t view_h) {
    view_w_ = view_w;
    view_h_ = view_h;
    scale_ = std::max(1.0f, float(view_h)) / kCanvasHeight;
    canvas_ = {0.0f, 0.0f, float(view_w) / scale_, float(view_h) / scale_};
    dialog_order_.clear();
    dialog_rects_.clear();
    dialog_solid_.clear();
    item_rects_.clear();
    for (const Dialog* d : dialogs.draw_order(player_)) {
        dialog_order_.push_back(d->id);
        std::vector<const campaign::Dialog*> beside{d};
        for (const campaign::Dialog* at = d; beside.size() <= dialogs.dialogs().size();) {
            at = dialogs.dialog(at->place.of(player_).beside);
            if (!at) break;
            beside.push_back(at);
        }
        Rect by{};
        const Rect* held = nullptr;
        for (auto it = beside.rbegin(); it != beside.rend(); ++it) {
            by = (*it)->full_screen.of(player_) ? canvas_ : place((*it)->place.of(player_), (*it)->size.of(player_), canvas_, held);
            held = &by;
        }
        dialog_rects_[d->id] = by;
        dialog_solid_[d->id] = d->image_visible.of(player_);
    }
    std::vector<const DialogItem*> chain;
    for (const auto& [id, item] : dialogs.items()) {
        const auto home = dialog_rects_.find(item.dialog);
        if (home == dialog_rects_.end()) continue;
        chain.clear();
        for (const DialogItem* i = &item; i && !item_rects_.count(i->id); i = dialogs.item(i->place.of(player_).beside)) chain.push_back(i);
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            const DialogPlace& p = (*it)->place.of(player_);
            const auto by = item_rects_.find(p.beside);
            item_rects_[(*it)->id] = place(p, (*it)->size.of(player_), home->second, by == item_rects_.end() ? nullptr : &by->second);
        }
    }
    const auto gone = [&](std::int32_t id) { return !dialogs.shown(id, player_) || !dialogs.item(id)->enabled.of(player_); };
    if (press_ && gone(press_)) press_ = 0;
    if (open_ && gone(open_)) open_ = 0;
    if (focus_ && gone(focus_)) focus_ = 0;
    for (auto it = drag_.begin(); it != drag_.end();) it = gone(it->first) ? drag_.erase(it) : std::next(it);
    for (auto it = scroll_.begin(); it != scroll_.end();) it = dialogs.item(it->first) ? std::next(it) : scroll_.erase(it);
}

Rect DialogView::dialog_rect(std::int32_t dialog) const {
    const auto it = dialog_rects_.find(dialog);
    return it == dialog_rects_.end() ? Rect{} : px(it->second);
}

Rect DialogView::item_rect(std::int32_t item) const {
    const auto it = item_rects_.find(item);
    return it == item_rects_.end() ? Rect{} : px(it->second);
}

Rect DialogView::px(const Rect& r) const { return {r.x * scale_, r.y * scale_, r.w * scale_, r.h * scale_}; }

bool DialogView::covers(float x, float y) const {
    if (press_ || open_) return true;
    const float cx = x / scale_, cy = y / scale_;
    for (const auto& [id, r] : dialog_rects_)
        if (dialog_solid_.at(id) && ui::rect_contains(r, cx, cy)) return true;
    return hover_ != 0;
}

void DialogView::send(DialogEventType type, std::int32_t item, std::int32_t value, const std::string& text) {
    if (host_.send) host_.send({type, player_, item, value, text});
}

DialogView::Popup DialogView::popup(const DialogItem& i) const {
    Popup p;
    const auto at = item_rects_.find(i.id);
    if (at == item_rects_.end()) return p;
    p.rows = std::min(kPopupRows, int(i.entries.of(player_).size()));
    p.rect = {at->second.x, at->second.y + at->second.h, at->second.w, float(p.rows) * kRow};
    if (p.rect.y + p.rect.h > canvas_.h && at->second.y - p.rect.h >= 0.0f) p.rect.y = at->second.y - p.rect.h;
    return p;
}

int DialogView::first_row(const DialogItem& i, int rows) const {
    const auto it = scroll_.find(i.id);
    const int most = std::max(0, int(i.entries.of(player_).size()) - rows);
    return std::clamp(it == scroll_.end() ? 0 : it->second, 0, most);
}

int DialogView::row_at(const DialogItem& i, float y, const Rect& r, int rows) const {
    const int row = int(std::floor((y - r.y) / kRow));
    if (row < 0 || row >= rows) return -1;
    const int at = first_row(i, rows) + row;
    return at < int(i.entries.of(player_).size()) ? at : -1;
}

sim::Fixed DialogView::value_at(const DialogItem& i, float x, float y) const {
    const Rect& r = item_rects_.at(i.id);
    const DialogRange& range = i.range.of(player_);
    const bool upright = r.h > r.w;
    const float span = std::max(1.0f, (upright ? r.h : r.w) - kThumb);
    const float part = std::clamp(upright ? (r.y + r.h - kThumb * 0.5f - y) / span : (x - r.x - kThumb * 0.5f) / span, 0.0f, 1.0f);
    const double raw = double(range.low.raw()) + double(part) * (double(range.high.raw()) - double(range.low.raw()));
    return DialogSystem::fit_value(range, sim::Fixed::from_raw(std::int32_t(std::llround(raw))));
}

void DialogView::leave_edit(const DialogSystem& dialogs, bool keep) {
    const DialogItem* i = dialogs.item(focus_);
    if (i && keep && typed_ != i->text.of(player_)) send(DialogEventType::TextChanged, focus_, 0, typed_);
    focus_ = 0;
    typed_.clear();
}

void DialogView::pointer(const DialogSystem& dialogs, const DialogPointer& in) {
    update(dialogs, view_w_, view_h_);
    mouse_x_ = in.x / scale_;
    mouse_y_ = in.y / scale_;
    const bool pressed = in.down && !down_, released = !in.down && down_;
    down_ = in.down;

    const DialogItem* opened = dialogs.item(open_);
    if (opened) {
        const Popup p = popup(*opened);
        const bool inside = ui::rect_contains(p.rect, mouse_x_, mouse_y_);
        if (inside && in.wheel) scroll_[open_] = std::clamp(first_row(*opened, p.rows) - in.wheel, 0, int(opened->entries.of(player_).size()));
        if (pressed) {
            const int row = inside ? row_at(*opened, mouse_y_, p.rect, p.rows) : -1;
            if (row >= 0 && row != opened->selected.of(player_)) send(DialogEventType::SelectionChanged, open_, row);
            open_ = 0;
        }
        return;
    }

    const DialogItem* hit = nullptr;
    bool blocked = false;
    for (auto d = dialog_order_.rbegin(); d != dialog_order_.rend() && !hit && !blocked; ++d) {
        for (auto it = dialogs.items().rbegin(); it != dialogs.items().rend() && !hit; ++it) {
            const DialogItem& i = it->second;
            if (i.dialog == *d && i.visible.of(player_) && i.mouse.of(player_) && ui::rect_contains(item_rects_.at(i.id), mouse_x_, mouse_y_)) hit = &i;
        }
        blocked = dialog_solid_.at(*d) && ui::rect_contains(dialog_rects_.at(*d), mouse_x_, mouse_y_);
    }
    const std::int32_t now = hit ? hit->id : 0;
    if (now != hover_) {
        if (hover_ && dialogs.item(hover_)) send(DialogEventType::MouseLeft, hover_);
        if (now) send(DialogEventType::MouseEntered, now);
        hover_ = now;
    }

    if (hit && hit->type == DialogItemType::List && in.wheel) {
        const int rows = int(item_rects_.at(now).h / kRow);
        scroll_[now] = std::clamp(first_row(*hit, rows) - in.wheel, 0, int(hit->entries.of(player_).size()));
    }
    if (pressed) {
        if (focus_ && focus_ != now) leave_edit(dialogs, true);
        press_ = hit && hit->enabled.of(player_) ? now : 0;
    }
    if (const DialogItem* held = dialogs.item(press_); held && held->type == DialogItemType::Slider) {
        if (in.down) {
            drag_[press_] = value_at(*held, mouse_x_, mouse_y_);
        } else if (const auto it = drag_.find(press_); it != drag_.end()) {
            if (it->second != held->value.of(player_)) send(DialogEventType::ValueChanged, press_, it->second.raw());
            drag_.erase(it);
        }
    }
    if (!released) return;
    const std::int32_t was = press_;
    press_ = 0;
    if (!was || was != now) return;
    switch (hit->type) {
        case DialogItemType::Slider: break;
        case DialogItemType::CheckBox: send(DialogEventType::Checked, now, hit->checked.of(player_) ? 0 : 1); break;
        case DialogItemType::PullDown:
            if (!hit->entries.of(player_).empty()) open_ = now;
            break;
        case DialogItemType::List: {
            const Rect& r = item_rects_.at(now);
            const int row = row_at(*hit, mouse_y_, r, int(r.h / kRow));
            if (row >= 0 && row != hit->selected.of(player_)) send(DialogEventType::SelectionChanged, now, row);
            break;
        }
        case DialogItemType::Edit:
            if (focus_ != now) {
                focus_ = now;
                typed_ = hit->text.of(player_);
            }
            break;
        default: send(DialogEventType::Clicked, now); break;
    }
}

bool DialogView::type_text(const DialogSystem& dialogs, const std::string& text) {
    const DialogItem* i = dialogs.item(focus_);
    if (!i) return false;
    if (typed_.size() + text.size() <= std::size_t(i->text_limit.of(player_))) typed_ += text;
    return true;
}

bool DialogView::key(const DialogSystem& dialogs, const std::string& name) {
    if (open_ && name == "Escape") {
        open_ = 0;
        return true;
    }
    if (!focus_) return false;
    if (name == "Backspace") {
        while (!typed_.empty() && (static_cast<unsigned char>(typed_.back()) & 0xc0) == 0x80) typed_.pop_back();
        if (!typed_.empty()) typed_.pop_back();
    } else if (name == "Enter") {
        leave_edit(dialogs, true);
    } else if (name == "Escape") {
        leave_edit(dialogs, false);
    }
    return true;
}

void DialogView::add_rows(UiPage& page, const Rect& r, const DialogItem& i, int first, int rows, float alpha) const {
    const std::vector<std::string>& entries = i.entries.of(player_);
    for (int k = 0; k < rows && first + k < int(entries.size()); ++k) {
        const Rect row{r.x, r.y + float(k) * kRow, r.w, std::min(kRow, r.y + r.h - (r.y + float(k) * kRow))};
        const bool over = ui::rect_contains(row, mouse_x_, mouse_y_);
        if (first + k == i.selected.of(player_)) page.fill(row, 70, 110, 170, alpha * 0.8f);
        else if (over && i.enabled.of(player_)) page.fill(row, 90, 100, 120, alpha * 0.5f);
        UiWords w;
        w.text = entries[std::size_t(first + k)];
        w.style = i.style.of(player_);
        w.color = i.color.of(player_);
        w.down = "Middle";
        w.wrap = false;
        w.off = !i.enabled.of(player_);
        page.words({row.x + kPad, row.y, row.w - 2 * kPad, row.h}, std::move(w), alpha);
    }
    if (rows > 0 && int(entries.size()) > rows) {
        const float n = float(entries.size());
        page.fill({r.x + r.w - 6.0f, r.y + r.h * float(first) / n, 4.0f, r.h * float(rows) / n}, 170, 180, 200, alpha * 0.8f);
    }
}

void DialogView::add_item(UiPage& page, const DialogItem& i, float alpha) const {
    const Rect& r = item_rects_.at(i.id);
    if (r.w <= 0.0f || r.h <= 0.0f || alpha <= 0.0f) return;
    const bool on = i.enabled.of(player_), over = on && hover_ == i.id && !open_, grey = i.desaturated.of(player_);
    const DialogImage& own = i.image.of(player_);
    const DialogColor& tint = i.color.of(player_);
    const DialogColor plain;
    const DialogImage none;
    UiWords w;
    w.text = i.text.of(player_);
    w.style = i.style.of(player_);
    w.color = tint;
    w.off = !on;
    const auto pick = [](const DialogImage& a, const DialogImage& b) -> const DialogImage& { return a.ref.empty() ? b : a; };
    switch (i.type) {
        case DialogItemType::Label: page.words(r, std::move(w), alpha); break;
        case DialogItemType::Image: {
            const DialogImage& shown = over ? pick(i.hover_image.of(player_), own) : own;
            if (!shown.ref.empty()) page.image(r, shown, alpha, tint, grey);
            else if (tint.set) page.fill(r, tint.r, tint.g, tint.b, alpha);
            page.words(r, std::move(w), alpha);
            break;
        }
        case DialogItemType::Button: {
            const DialogImage& rest = pick(own, look_.button);
            const DialogImage& hot = pick(i.hover_image.of(player_), own.ref.empty() ? look_.button_hover : own);
            page.box(r, over ? pick(hot, rest) : rest, on ? alpha : alpha * 0.6f, own.ref.empty() ? plain : tint, grey, press_ == i.id ? 30 : over ? 80 : 50);
            w.across = "Center";
            w.down = "Middle";
            if (w.style.empty()) w.style = look_.button_style;
            if (!own.ref.empty()) w.color = plain;
            page.words(inset(r, kPad * 0.5f), std::move(w), alpha);
            break;
        }
        case DialogItemType::CheckBox: {
            const Rect box{r.x, r.y, std::min(r.w, r.h), r.h};
            const bool set = i.checked.of(player_);
            const DialogImage& art = pick(over ? i.hover_image.of(player_) : none, pick(own, look_.check_off));
            page.box(box, art, on ? alpha : alpha * 0.6f, plain, grey, over ? 60 : 30);
            if (set && !look_.check_on.ref.empty()) page.image(box, look_.check_on, alpha, plain, grey);
            else if (set) page.fill(inset(box, box.w * 0.25f), 120, 210, 140, alpha);
            w.down = "Middle";
            page.words({box.x + box.w + kPad, r.y, std::max(0.0f, r.w - box.w - kPad), r.h}, std::move(w), alpha);
            break;
        }
        case DialogItemType::Slider:
        case DialogItemType::Progress: {
            const bool slider = i.type == DialogItemType::Slider, upright = slider && r.h > r.w;
            const DialogRange& range = i.range.of(player_);
            const auto drag = drag_.find(i.id);
            const sim::Fixed v = drag == drag_.end() ? i.value.of(player_) : drag->second;
            const double span = double(range.high.raw()) - double(range.low.raw());
            const float part = span > 0.0 ? std::clamp(float((double(v.raw()) - double(range.low.raw())) / span), 0.0f, 1.0f) : 0.0f;
            if (!slider) {
                page.box(r, pick(own, look_.progress_back), alpha, plain, grey, 24);
                const Rect in = inset(r, 3.0f), fill{in.x, in.y, in.w * part, in.h};
                if (fill.w > 0.0f && !look_.progress_fill.ref.empty()) page.image(fill, look_.progress_fill, alpha, tint, grey);
                else if (fill.w > 0.0f) page.fill(fill, tint.set ? tint.r : 80, tint.set ? tint.g : 160, tint.set ? tint.b : 220, alpha);
                w.across = "Center";
                w.down = "Middle";
                w.color = plain;
                page.words(r, std::move(w), alpha);
                break;
            }
            const Rect track = upright ? Rect{r.x + r.w * 0.5f - 4.0f, r.y, 8.0f, r.h} : Rect{r.x, r.y + r.h * 0.5f - 4.0f, r.w, 8.0f};
            page.box(track, pick(own, look_.slider_track), on ? alpha : alpha * 0.6f, tint, grey, 30);
            const Rect thumb = upright ? Rect{r.x, r.y + (r.h - kThumb) * (1.0f - part), r.w, kThumb} : Rect{r.x + (r.w - kThumb) * part, r.y, kThumb, r.h};
            page.box(thumb, look_.slider_thumb, on ? alpha : alpha * 0.6f, plain, grey, press_ == i.id ? 150 : over ? 130 : 100);
            break;
        }
        case DialogItemType::List: {
            page.box(r, pick(own, look_.list), alpha, plain, grey, 20);
            const int rows = int(r.h / kRow);
            add_rows(page, r, i, first_row(i, rows), rows, alpha);
            break;
        }
        case DialogItemType::PullDown: {
            page.box(r, pick(own, look_.pull_down), on ? alpha : alpha * 0.6f, plain, grey, over ? 60 : 36);
            const std::int32_t at = i.selected.of(player_);
            if (at >= 0) w.text = i.entries.of(player_)[std::size_t(at)];
            w.down = "Middle";
            w.wrap = false;
            page.words({r.x + kPad, r.y, std::max(0.0f, r.w - r.h - kPad), r.h}, std::move(w), alpha);
            const float cx = r.x + r.w - r.h * 0.5f, cy = r.y + r.h * 0.5f;
            for (int k = 0; k < 4; ++k) page.fill({cx - 8.0f + 2.0f * float(k), cy - 4.0f + 2.0f * float(k), 16.0f - 4.0f * float(k), 2.0f}, 200, 210, 225, alpha);
            break;
        }
        case DialogItemType::Edit: {
            page.box(r, pick(own, look_.edit), alpha, plain, grey, focus_ == i.id ? 36 : 16);
            if (focus_ == i.id) w.text = typed_ + "|";
            w.down = "Middle";
            w.wrap = false;
            w.tail = focus_ == i.id;
            page.words({r.x + kPad, r.y, std::max(0.0f, r.w - 2 * kPad), r.h}, std::move(w), alpha);
            break;
        }
        case DialogItemType::Film: {
            const DialogFilm& film = i.film.of(player_);
            if (!film.path.empty() && film_images_.count(i.id)) page.image(r, {"film:" + std::to_string(i.id), DialogImageShape::Stretch, false}, alpha, tint, false);
            else if (!own.ref.empty()) page.image(r, own, alpha, tint, grey);
            break;
        }
    }
}

void DialogView::add_tooltip(UiPage& page, const DialogItem& i) const {
    UiWords w;
    w.text = i.tooltip.of(player_);
    if (w.text.empty()) return;
    w.style = look_.tooltip_style;
    const std::size_t rows = 1 + std::size_t(std::count(w.text.begin(), w.text.end(), '\n')) + w.text.size() / 34;
    Rect r{mouse_x_ + 20.0f, mouse_y_ + 20.0f, std::min(kTooltipWidth, float(w.text.size()) * 14.0f + 4 * kPad), float(rows) * 28.0f + 2 * kPad};
    r.x = std::max(0.0f, std::min(r.x, canvas_.w - r.w));
    if (r.y + r.h > canvas_.h) r.y = std::max(0.0f, mouse_y_ - r.h - 8.0f);
    page.box(r, look_.tooltip, 1.0f, {}, false, 14);
    page.words(inset(r, kPad), std::move(w), 1.0f);
}

ui::PaintImage DialogView::image(const std::string& ref) {
    if (ref.rfind("film:", 0) == 0) {
        const auto it = film_images_.find(std::int32_t(std::atoi(ref.c_str() + 5)));
        return it == film_images_.end() ? ui::PaintImage{} : it->second;
    }
    const bool grey = ref.rfind("grey:", 0) == 0;
    ui::PaintImage img = host_.image ? host_.image(grey ? ref.substr(5) : ref) : ui::PaintImage{};
    if (!grey || !img.ok()) return img;
    std::vector<std::uint8_t>& own = grey_[ref];
    if (own.size() != img.rgba->size()) {
        own = *img.rgba;
        for (std::size_t i = 0; i + 3 < own.size(); i += 4)
            own[i] = own[i + 1] = own[i + 2] = std::uint8_t((own[i] * 77 + own[i + 1] * 150 + own[i + 2] * 29) >> 8);
    }
    img.rgba = &own;
    return img;
}

void DialogView::draw(const DialogSystem& dialogs, double tick, std::vector<std::uint8_t>& rgba, std::uint32_t view_w, std::uint32_t view_h) {
    update(dialogs, view_w, view_h);
    if (rgba.size() < std::size_t(view_w) * view_h * 4) return;
    film_images_.clear();
    const std::int64_t whole = std::int64_t(std::floor(tick));
    if (host_.film)
        for (const auto& [id, i] : dialogs.items()) {
            const DialogFilm& f = i.film.of(player_);
            if (i.type != DialogItemType::Film || f.path.empty() || !dialogs.shown(id, player_)) continue;
            const double at = double(f.position(whole)) + (f.playing ? tick - double(whole) : 0.0);
            const ui::PaintImage img = host_.film(id, f, at * (host_.seconds_per_tick > 0.0 ? host_.seconds_per_tick : 1.0 / double(sim::World::kTicksPerSecond)));
            if (img.ok()) film_images_[id] = img;
        }
    UiPage page;
    for (const std::int32_t id : dialog_order_) {
        const Dialog& d = *dialogs.dialog(id);
        const Rect& r = dialog_rects_.at(id);
        const float alpha = opacity(d.transparency.of(player_));
        if (d.image_visible.of(player_)) page.box(r, d.image.of(player_).ref.empty() ? look_.dialog : d.image.of(player_), alpha, d.color.of(player_), false, 22);
        UiWords title;
        title.text = d.title.of(player_);
        title.style = look_.title_style;
        title.across = "Center";
        title.down = "Middle";
        page.words({r.x, r.y, r.w, kTitle}, std::move(title), alpha);
        for (const auto& [item_id, i] : dialogs.items())
            if (i.dialog == id && i.visible.of(player_)) add_item(page, i, alpha * opacity(i.transparency.of(player_)));
    }
    if (const DialogItem* i = dialogs.item(open_)) {
        const Popup p = popup(*i);
        page.box(p.rect, look_.list, 1.0f, {}, false, 20);
        add_rows(page, p.rect, *i, first_row(*i, p.rows), p.rows, 1.0f);
    } else if (const DialogItem* i = dialogs.item(hover_); i && !press_ && dialogs.shown(hover_, player_)) {
        add_tooltip(page, *i);
    }
    UiPageHost to;
    to.image = [this](const std::string& ref) { return image(ref); };
    to.font = host_.font;
    to.styles = host_.styles;
    to.text_style = look_.text_style;
    page.paint(to, scale_, rgba, view_w, view_h);
}

}
