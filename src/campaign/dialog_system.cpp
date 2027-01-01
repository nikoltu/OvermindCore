#include "omc/campaign/dialog_system.hpp"

#include <algorithm>
#include <limits>
#include <tuple>
#include <type_traits>

#include "omc/campaign/state_io.hpp"

namespace omc::campaign {

namespace {

constexpr std::uint32_t kOldestVersion = 2, kStateVersion = 4;
constexpr std::size_t kMostText = 65535;

template <typename T, typename F>
void edit(PerPlayer<T>& field, PlayerMask players, F&& change) {
    players &= kAllPlayers;
    if (players == kAllPlayers) {
        change(field.base());
        for (auto& [player, own] : field.own()) change(own);
        return;
    }
    for (int p = 0; p < kPlayers; ++p) {
        if (!(players & player_bit(p))) continue;
        T own = field.of(p);
        change(own);
        field.set(player_bit(p), own);
    }
}

template <typename Thing, typename T>
bool assign(Thing* thing, PerPlayer<T> Thing::*field, PlayerMask players, const T& value) {
    if (!thing) return false;
    (thing->*field).set(players, value);
    return true;
}

std::int32_t percent_of(std::int32_t v) { return std::clamp(v, std::int32_t(0), std::int32_t(100)); }

DialogSize size_of(std::int32_t w, std::int32_t h) { return {std::max(w, 0), std::max(h, 0)}; }

std::string cut_text(const std::string& s, std::size_t limit) {
    if (s.size() <= limit) return s;
    while (limit > 0 && (static_cast<unsigned char>(s[limit]) & 0xc0) == 0x80) --limit;
    return s.substr(0, limit);
}

}

DialogItemType dialog_item_type(std::int64_t v) {
    switch (v) {
    case 2: return DialogItemType::Image;
    case 3: return DialogItemType::Button;
    case 4: return DialogItemType::CheckBox;
    case 5: return DialogItemType::List;
    case 6: return DialogItemType::PullDown;
    case 7: return DialogItemType::Progress;
    case 8: return DialogItemType::Slider;
    case 9: return DialogItemType::Edit;
    case 13: return DialogItemType::Film;
    default: return DialogItemType::Label;
    }
}

std::string encode_dialog_input(const DialogInput& in) {
    std::string out;
    out += char('a' + int(in.type));
    out += char('a' + in.player);
    return out + in.text;
}

bool decode_dialog_input(std::int32_t item, std::int32_t value, const std::string& text, DialogInput& out) {
    if (text.size() < 2) return false;
    const int type = text[0] - 'a', player = text[1] - 'a';
    if (type < 0 || type >= kDialogEventTypes || player < 0 || player >= kPlayers) return false;
    out = {DialogEventType(type), player, item, value, text.substr(2)};
    return true;
}

Dialog* DialogSystem::find_dialog(std::int32_t id) {
    const auto it = dialogs_.find(id);
    return it == dialogs_.end() ? nullptr : &it->second;
}

DialogItem* DialogSystem::find_item(std::int32_t id) {
    const auto it = items_.find(id);
    return it == items_.end() ? nullptr : &it->second;
}

DialogItem* DialogSystem::find_item(std::int32_t id, DialogItemType a, DialogItemType b) {
    DialogItem* i = find_item(id);
    return i && (i->type == a || i->type == b) ? i : nullptr;
}

const Dialog* DialogSystem::dialog(std::int32_t id) const { return const_cast<DialogSystem*>(this)->find_dialog(id); }
const DialogItem* DialogSystem::item(std::int32_t id) const { return const_cast<DialogSystem*>(this)->find_item(id); }

std::int32_t DialogSystem::create_dialog(std::int32_t w, std::int32_t h, DialogAnchor anchor, std::int32_t x, std::int32_t y) {
    if (next_id_ == std::numeric_limits<std::int32_t>::max()) return 0;
    Dialog d;
    d.id = next_id_++;
    d.size = size_of(w, h);
    d.place = DialogPlace{anchor, x, y, 0, anchor};
    last_dialog_ = d.id;
    dialogs_.emplace(d.id, std::move(d));
    return last_dialog_;
}

std::int32_t DialogSystem::create_item(std::int32_t dialog, DialogItemType type, const std::string& look) {
    if (!find_dialog(dialog) || next_id_ == std::numeric_limits<std::int32_t>::max()) return 0;
    DialogItem i;
    i.id = next_id_++;
    i.dialog = dialog;
    i.type = type;
    i.look = look;
    i.mouse = type != DialogItemType::Label && type != DialogItemType::Image && type != DialogItemType::Progress && type != DialogItemType::Film;
    last_item_ = i.id;
    items_.emplace(i.id, std::move(i));
    return last_item_;
}

std::int32_t DialogSystem::create_part(std::int32_t item, DialogItemType type, const std::string& part) {
    const DialogItem* whole = find_item(item);
    const std::int32_t id = whole ? create_item(whole->dialog, type) : 0;
    if (DialogItem* made = find_item(id)) {
        made->part_of = item;
        made->part = part;
    }
    return id;
}

bool DialogSystem::destroy_item(std::int32_t item) {
    if (!items_.erase(item)) return false;
    std::vector<std::int32_t> parts;
    for (const auto& [id, other] : items_)
        if (other.part_of == item) parts.push_back(id);
    for (const std::int32_t id : parts) destroy_item(id);
    for (auto& [id, other] : items_)
        edit(other.place, kAllPlayers, [item](DialogPlace& p) {
            if (p.beside == item) p.beside = 0;
        });
    if (last_item_ == item) last_item_ = 0;
    return true;
}

bool DialogSystem::destroy_dialog(std::int32_t dialog) {
    if (!dialogs_.erase(dialog)) return false;
    for (auto& [id, other] : dialogs_)
        edit(other.place, kAllPlayers, [dialog](DialogPlace& p) {
            if (p.beside == dialog) p.beside = 0;
        });
    for (auto it = items_.begin(); it != items_.end();) {
        if (it->second.dialog != dialog) {
            ++it;
            continue;
        }
        if (last_item_ == it->first) last_item_ = 0;
        it = items_.erase(it);
    }
    if (last_dialog_ == dialog) last_dialog_ = 0;
    return true;
}

void DialogSystem::destroy_all() {
    dialogs_.clear();
    items_.clear();
    last_dialog_ = last_item_ = 0;
}

std::vector<const Dialog*> DialogSystem::draw_order(int player) const {
    std::vector<const Dialog*> out;
    for (const auto& [id, d] : dialogs_)
        if (d.visible.of(player)) out.push_back(&d);
    std::stable_sort(out.begin(), out.end(), [](const Dialog* a, const Dialog* b) {
        return std::tie(a->channel, a->order) < std::tie(b->channel, b->order);
    });
    return out;
}

bool DialogSystem::set_dialog_size(std::int32_t d, PlayerMask p, std::int32_t w, std::int32_t h) {
    return assign(find_dialog(d), &Dialog::size, p, size_of(w, h));
}
bool DialogSystem::set_dialog_place(std::int32_t d, PlayerMask p, DialogAnchor anchor, std::int32_t x, std::int32_t y) {
    return assign(find_dialog(d), &Dialog::place, p, DialogPlace{anchor, x, y, 0, anchor});
}
bool DialogSystem::set_dialog_visible(std::int32_t d, PlayerMask p, bool on) { return assign(find_dialog(d), &Dialog::visible, p, on); }
bool DialogSystem::set_dialog_image(std::int32_t d, PlayerMask p, const DialogImage& image) {
    return assign(find_dialog(d), &Dialog::image, p, image);
}
bool DialogSystem::set_dialog_image_visible(std::int32_t d, PlayerMask p, bool on) {
    return assign(find_dialog(d), &Dialog::image_visible, p, on);
}
bool DialogSystem::set_dialog_transparency(std::int32_t d, PlayerMask p, std::int32_t percent) {
    return assign(find_dialog(d), &Dialog::transparency, p, percent_of(percent));
}
bool DialogSystem::set_dialog_title(std::int32_t d, PlayerMask p, const std::string& title) {
    return assign(find_dialog(d), &Dialog::title, p, title);
}
bool DialogSystem::set_dialog_full_screen(std::int32_t d, PlayerMask p, bool on) {
    return assign(find_dialog(d), &Dialog::full_screen, p, on);
}
bool DialogSystem::set_dialog_channel(std::int32_t d, std::int32_t channel) {
    Dialog* to = find_dialog(d);
    if (to) to->channel = channel;
    return to != nullptr;
}
bool DialogSystem::set_dialog_order(std::int32_t d, std::int32_t order) {
    Dialog* to = find_dialog(d);
    if (to) to->order = order;
    return to != nullptr;
}

bool DialogSystem::set_size(std::int32_t i, PlayerMask p, std::int32_t w, std::int32_t h) {
    set_full(i, p, false);
    return assign(find_item(i), &DialogItem::size, p, size_of(w, h));
}
bool DialogSystem::set_full(std::int32_t i, PlayerMask p, bool on) { return assign(find_item(i), &DialogItem::full, p, on); }
bool DialogSystem::set_place(std::int32_t i, PlayerMask p, DialogAnchor anchor, std::int32_t x, std::int32_t y) {
    set_full(i, p, false);
    return assign(find_item(i), &DialogItem::place, p, DialogPlace{anchor, x, y, 0, anchor});
}

bool DialogSystem::reaches(std::int32_t from, std::int32_t to, int player) const {
    for (std::size_t steps = 0; from && steps <= items_.size(); ++steps) {
        if (from == to) return true;
        const DialogItem* i = item(from);
        from = i ? i->place.of(player).beside : 0;
    }
    return from != 0;
}

bool DialogSystem::set_dialog_place_beside(std::int32_t d, PlayerMask p, DialogAnchor anchor, std::int32_t other,
                                           DialogAnchor other_anchor, std::int32_t x, std::int32_t y) {
    Dialog* to = find_dialog(d);
    if (!to || !dialog(other)) return false;
    for (int player = 0; player < kPlayers; ++player) {
        if (!(p & player_bit(player))) continue;
        std::int32_t at = other;
        for (std::size_t steps = 0; at && steps <= dialogs_.size(); ++steps) {
            if (at == d) return false;
            const Dialog* next = dialog(at);
            at = next ? next->place.of(player).beside : 0;
        }
    }
    to->place.set(p, DialogPlace{anchor, x, y, other, other_anchor});
    return true;
}

bool DialogSystem::set_place_beside(std::int32_t i, PlayerMask p, DialogAnchor anchor, std::int32_t other, DialogAnchor other_anchor,
                                    std::int32_t x, std::int32_t y) {
    DialogItem* to = find_item(i);
    const DialogItem* by = item(other);
    if (!to || !by || to->dialog != by->dialog) return false;
    for (int player = 0; player < kPlayers; ++player)
        if ((p & player_bit(player)) && reaches(other, i, player)) return false;
    set_full(i, p, false);
    to->place.set(p, DialogPlace{anchor, x, y, other, other_anchor});
    return true;
}

bool DialogSystem::set_text(std::int32_t i, PlayerMask p, const std::string& text) { return assign(find_item(i), &DialogItem::text, p, text); }
bool DialogSystem::set_style(std::int32_t i, PlayerMask p, const std::string& style) {
    return assign(find_item(i), &DialogItem::style, p, style);
}
bool DialogSystem::set_tooltip(std::int32_t i, PlayerMask p, const std::string& text) {
    return assign(find_item(i), &DialogItem::tooltip, p, text);
}
bool DialogSystem::set_color(std::int32_t i, PlayerMask p, const DialogColor& color) {
    return assign(find_item(i), &DialogItem::color, p, color);
}
bool DialogSystem::set_image(std::int32_t i, PlayerMask p, const DialogImage& image) {
    return assign(find_item(i), &DialogItem::image, p, image);
}
bool DialogSystem::set_hover_image(std::int32_t i, PlayerMask p, const DialogImage& image) {
    return assign(find_item(i), &DialogItem::hover_image, p, image);
}
bool DialogSystem::set_transparency(std::int32_t i, PlayerMask p, std::int32_t percent) {
    assign(find_item(i), &DialogItem::fade, p, DialogFade{});
    return assign(find_item(i), &DialogItem::transparency, p, percent_of(percent));
}
std::int32_t DialogItem::transparency_at(int player, std::int64_t tick) const {
    const DialogFade& f = fade.of(player);
    const std::int32_t to = transparency.of(player);
    if (tick >= f.end_tick) return to;
    if (tick <= f.start_tick) return f.from;
    return f.from + std::int32_t((to - f.from) * (tick - f.start_tick) / (f.end_tick - f.start_tick));
}
bool DialogSystem::fade_transparency(std::int32_t i, PlayerMask p, std::int32_t percent, std::int64_t tick, std::int64_t ticks) {
    DialogItem* item = find_item(i);
    if (!item || ticks <= 0) return set_transparency(i, p, percent);
    const auto from_now = [&](int player) { return DialogFade{item->transparency_at(player, tick), tick, tick + ticks}; };
    if ((p & kAllPlayers) == kAllPlayers && item->transparency.own().empty() && item->fade.own().empty()) item->fade.set(p, from_now(0));
    else
        for (int player = 0; player < kPlayers; ++player)
            if (p & player_bit(player)) item->fade.set(player_bit(player), from_now(player));
    item->transparency.set(p, percent_of(percent));
    return true;
}
bool DialogSystem::set_enabled(std::int32_t i, PlayerMask p, bool on) { return assign(find_item(i), &DialogItem::enabled, p, on); }
bool DialogSystem::set_visible(std::int32_t i, PlayerMask p, bool on) {
    if (DialogItem* item = find_item(i)) item->visible_set = true;
    return assign(find_item(i), &DialogItem::visible, p, on);
}
bool DialogSystem::set_desaturated(std::int32_t i, PlayerMask p, bool on) { return assign(find_item(i), &DialogItem::desaturated, p, on); }
bool DialogSystem::set_checked(std::int32_t i, PlayerMask p, bool on) {
    return assign(find_item(i, DialogItemType::CheckBox, DialogItemType::Button), &DialogItem::checked, p, on);
}

sim::Fixed DialogSystem::fit_value(const DialogRange& r, sim::Fixed value) {
    const std::int64_t low = r.low.raw(), high = std::max(r.high.raw(), r.low.raw()), step = r.step.raw();
    std::int64_t v = std::clamp<std::int64_t>(value.raw(), low, high);
    if (step > 0) v = std::min(high, low + (v - low + step / 2) / step * step);
    return sim::Fixed::from_raw(std::int32_t(v));
}

bool DialogSystem::set_range(std::int32_t i, PlayerMask p, sim::Fixed low, sim::Fixed high, sim::Fixed step) {
    DialogItem* to = find_item(i, DialogItemType::Slider, DialogItemType::Progress);
    if (!to || high < low) return false;
    to->range.set(p, DialogRange{low, high, step});
    for (int player = 0; player < kPlayers; ++player)
        if (const sim::Fixed fit = fit_value(to->range.of(player), to->value.of(player)); fit != to->value.of(player))
            to->value.set(player_bit(player), fit);
    return true;
}

bool DialogSystem::set_value(std::int32_t i, PlayerMask p, sim::Fixed value) {
    DialogItem* to = find_item(i, DialogItemType::Slider, DialogItemType::Progress);
    if (!to) return false;
    if (to->range.own().empty()) {
        to->value.set(p, fit_value(to->range.base(), value));
        return true;
    }
    for (int player = 0; player < kPlayers; ++player)
        if (p & player_bit(player)) to->value.set(player_bit(player), fit_value(to->range.of(player), value));
    return true;
}

bool DialogSystem::set_text_limit(std::int32_t i, PlayerMask p, std::int32_t bytes) {
    return assign(find_item(i, DialogItemType::Edit, DialogItemType::Edit), &DialogItem::text_limit, p,
                  std::clamp(bytes, std::int32_t(0), std::int32_t(kMostText)));
}

bool DialogSystem::add_entry(std::int32_t i, PlayerMask p, const std::string& text) {
    DialogItem* to = find_item(i, DialogItemType::List, DialogItemType::PullDown);
    if (!to) return false;
    edit(to->entries, p, [&text](std::vector<std::string>& v) { v.push_back(text); });
    return true;
}

bool DialogSystem::remove_entry(std::int32_t i, PlayerMask p, std::int32_t at) {
    DialogItem* to = find_item(i, DialogItemType::List, DialogItemType::PullDown);
    if (!to || at < 0) return false;
    bool any = false;
    for (int player = 0; player < kPlayers; ++player) {
        if (!(p & player_bit(player)) || std::size_t(at) >= to->entries.of(player).size()) continue;
        any = true;
        const std::int32_t now = to->selected.of(player);
        if (now == at) to->selected.set(player_bit(player), -1);
        else if (now > at) to->selected.set(player_bit(player), now - 1);
    }
    edit(to->entries, p, [at](std::vector<std::string>& v) {
        if (std::size_t(at) < v.size()) v.erase(v.begin() + at);
    });
    return any;
}

bool DialogSystem::select(std::int32_t i, PlayerMask p, std::int32_t at) {
    DialogItem* to = find_item(i, DialogItemType::List, DialogItemType::PullDown);
    if (!to || at < -1) return false;
    for (int player = 0; player < kPlayers; ++player)
        if ((p & player_bit(player)) && at >= std::int32_t(to->entries.of(player).size())) return false;
    to->selected.set(p, at);
    return true;
}

bool DialogSystem::set_film(std::int32_t i, PlayerMask p, const std::string& path, bool loop) {
    DialogFilm film;
    film.path = path;
    film.loop = loop;
    return assign(find_item(i, DialogItemType::Film, DialogItemType::Film), &DialogItem::film, p, film);
}

bool DialogSystem::play_film(std::int32_t i, PlayerMask p, bool on, std::int64_t tick) {
    DialogItem* to = find_item(i, DialogItemType::Film, DialogItemType::Film);
    if (!to) return false;
    edit(to->film, p, [&](DialogFilm& f) {
        if (f.playing == on) return;
        f.played_ticks = f.position(tick);
        f.start_tick = tick;
        f.playing = on;
    });
    return true;
}

bool DialogSystem::rewind_film(std::int32_t i, PlayerMask p, std::int64_t tick) {
    DialogItem* to = find_item(i, DialogItemType::Film, DialogItemType::Film);
    if (!to) return false;
    edit(to->film, p, [&](DialogFilm& f) {
        f.played_ticks = 0;
        f.start_tick = tick;
    });
    return true;
}

bool DialogSystem::shown(std::int32_t id, int player) const {
    const DialogItem* i = item(id);
    const Dialog* d = i ? dialog(i->dialog) : nullptr;
    if (!d || !d->visible.of(player) || !i->visible.of(player)) return false;
    return !i->part_of || shown(i->part_of, player);
}

void DialogSystem::submit(const DialogInput& in) { queue_.push_back(in); }

bool DialogSystem::next_event(DialogEvent& out) {
    while (due_ > 0 && !queue_.empty()) {
        --due_;
        const DialogInput in = std::move(queue_.front());
        queue_.pop_front();
        if (apply(in, out)) return true;
    }
    due_ = 0;
    return false;
}

bool DialogSystem::apply(const DialogInput& in, DialogEvent& out) {
    const PlayerMask who = player_bit(in.player);
    DialogItem* i = find_item(in.item);
    if (!who || !i) return false;
    out = {in.type, in.player, i->dialog, i->id, 0, std::string()};
    if (in.type == DialogEventType::MouseLeft) return true;
    if (!shown(in.item, in.player)) return false;
    if (in.type == DialogEventType::MouseEntered) return true;
    if (!i->enabled.of(in.player) || !i->mouse.of(in.player)) return false;
    switch (in.type) {
        case DialogEventType::Clicked:
            return i->type == DialogItemType::Button || i->type == DialogItemType::Label || i->type == DialogItemType::Image ||
                   i->type == DialogItemType::Film || i->type == DialogItemType::Progress;
        case DialogEventType::Checked: {
            const bool on = in.value != 0;
            if (i->type != DialogItemType::CheckBox || i->checked.of(in.player) == on) return false;
            i->checked.set(who, on);
            out.value = on ? 1 : 0;
            return true;
        }
        case DialogEventType::SelectionChanged:
            if (i->type != DialogItemType::List && i->type != DialogItemType::PullDown) return false;
            if (in.value < 0 || std::size_t(in.value) >= i->entries.of(in.player).size() || i->selected.of(in.player) == in.value) return false;
            i->selected.set(who, in.value);
            out.value = in.value;
            return true;
        case DialogEventType::ValueChanged: {
            if (i->type != DialogItemType::Slider) return false;
            const sim::Fixed v = fit_value(i->range.of(in.player), sim::Fixed::from_raw(in.value));
            if (v == i->value.of(in.player)) return false;
            i->value.set(who, v);
            out.value = v.raw();
            return true;
        }
        case DialogEventType::TextChanged: {
            if (i->type != DialogItemType::Edit) return false;
            const std::string text = cut_text(in.text, std::size_t(i->text_limit.of(in.player)));
            if (text == i->text.of(in.player)) return false;
            i->text.set(who, text);
            out.text = text;
            return true;
        }
        default: return false;
    }
}

constexpr std::uint32_t kPartsVersion = 3, kFullVersion = 4;

struct WholeItem : DialogItem {};
struct PartItem : DialogItem {};

template <typename S>
static auto state_fields(S& o) {
    using T = std::remove_const_t<S>;
    if constexpr (std::is_same_v<T, DialogColor>) return std::tie(o.r, o.g, o.b, o.set);
    else if constexpr (std::is_same_v<T, DialogImage>) return std::tie(o.ref, o.shape, o.tiled);
    else if constexpr (std::is_same_v<T, DialogPlace>) return std::tie(o.anchor, o.x, o.y, o.beside, o.beside_anchor);
    else if constexpr (std::is_same_v<T, DialogSize>) return std::tie(o.w, o.h);
    else if constexpr (std::is_same_v<T, DialogRange>) return std::tie(o.low, o.high, o.step);
    else if constexpr (std::is_same_v<T, DialogFilm>) return std::tie(o.path, o.loop, o.playing, o.start_tick, o.played_ticks);
    else if constexpr (std::is_same_v<T, DialogFade>) return std::tie(o.from, o.start_tick, o.end_tick);
    else if constexpr (std::is_same_v<T, DialogInput>) return std::tie(o.type, o.player, o.item, o.value, o.text);
    else if constexpr (std::is_same_v<T, Dialog>)
        return std::tie(o.id, o.size, o.place, o.visible, o.image, o.image_visible, o.transparency, o.color, o.title, o.full_screen, o.channel,
                        o.order);
    else if constexpr (std::is_same_v<T, WholeItem>)
        return std::tie(o.id, o.dialog, o.type, o.size, o.place, o.text, o.style, o.tooltip, o.color, o.image, o.hover_image, o.transparency,
                        o.enabled, o.visible, o.desaturated, o.mouse, o.checked, o.selected, o.entries, o.range, o.value, o.text_limit, o.film,
                        o.fade);
    else if constexpr (std::is_same_v<T, PartItem>)
        return std::tie(o.id, o.dialog, o.type, o.size, o.place, o.text, o.style, o.tooltip, o.color, o.image, o.hover_image, o.transparency,
                        o.enabled, o.visible, o.desaturated, o.mouse, o.checked, o.selected, o.entries, o.range, o.value, o.text_limit, o.film,
                        o.fade, o.look, o.part, o.part_of, o.visible_set);
    else
        return std::tie(o.id, o.dialog, o.type, o.size, o.place, o.text, o.style, o.tooltip, o.color, o.image, o.hover_image, o.transparency,
                        o.enabled, o.visible, o.desaturated, o.mouse, o.checked, o.selected, o.entries, o.range, o.value, o.text_limit, o.film,
                        o.fade, o.look, o.part, o.part_of, o.visible_set, o.full);
}

static int state_most(DialogAnchor) { return int(DialogAnchor::BottomRight); }
static int state_most(DialogItemType) { return int(DialogItemType::Film); }
static int state_most(DialogImageShape) { return int(DialogImageShape::Across); }
static int state_most(DialogEventType) { return kDialogEventTypes - 1; }

void DialogSystem::write(script::StateWriter& w) const {
    [[maybe_unused]] const auto& [
        dialogs_, items_, queue_, due_, next_id_, last_dialog_, last_item_] = *this;
    w.u32(kStateVersion);
    w.i32(next_id_);
    w.i32(last_dialog_);
    w.i32(last_item_);
    w.count(dialogs_.size());
    for (const auto& [id, d] : dialogs_) StateIo::put(w, d);
    w.count(items_.size());
    for (const auto& [id, i] : items_) StateIo::put(w, i);
    w.count(queue_.size());
    for (const DialogInput& in : queue_) StateIo::put(w, in);
    w.count(due_);
}

bool DialogSystem::consistent() const {
    const auto known = [this](std::int32_t id) { return id > 0 && id < next_id_; };
    for (const auto& [id, d] : dialogs_)
        if (!known(id)) return false;
    for (const auto& [id, i] : items_) {
        if (!known(id) || dialogs_.count(id) || !dialogs_.count(i.dialog)) return false;
        if (i.part_of && (i.part_of >= id || !items_.count(i.part_of) || items_.at(i.part_of).dialog != i.dialog)) return false;
        for (int p = 0; p < kPlayers; ++p) {
            const std::int32_t by = i.place.of(p).beside;
            if (by && (!items_.count(by) || items_.at(by).dialog != i.dialog || reaches(by, id, p))) return false;
            const std::int32_t at = i.selected.of(p);
            if (at < -1 || (at >= 0 && std::size_t(at) >= i.entries.of(p).size())) return false;
        }
    }
    return (!last_dialog_ || dialogs_.count(last_dialog_)) && (!last_item_ || items_.count(last_item_)) && due_ <= queue_.size();
}

bool DialogSystem::read(script::StateReader& r) {
    DialogSystem in;
    const std::uint32_t version = r.u32();
    if (version < kOldestVersion || version > kStateVersion) r.reject();
    in.next_id_ = r.i32();
    in.last_dialog_ = r.i32();
    in.last_item_ = r.i32();
    for (std::size_t n = r.count(1), i = 0; i < n && r.ok(); ++i) {
        Dialog d;
        StateIo::get(r, d);
        const std::int32_t id = d.id;
        if (!in.dialogs_.emplace(id, std::move(d)).second) r.reject();
    }
    for (std::size_t n = r.count(1), i = 0; i < n && r.ok(); ++i) {
        DialogItem item;
        if (version < kPartsVersion) {
            WholeItem whole;
            StateIo::get(r, whole);
            item = std::move(whole);
        } else if (version < kFullVersion) {
            PartItem part;
            StateIo::get(r, part);
            item = std::move(part);
        } else {
            StateIo::get(r, item);
        }
        const std::int32_t id = item.id;
        if (!in.items_.emplace(id, std::move(item)).second) r.reject();
    }
    for (std::size_t n = r.count(1), i = 0; i < n && r.ok(); ++i) {
        in.queue_.emplace_back();
        StateIo::get(r, in.queue_.back());
    }
    in.due_ = r.u32();
    if (!r.ok() || !in.consistent()) {
        r.reject();
        return false;
    }
    *this = std::move(in);
    return true;
}

std::vector<std::uint8_t> DialogSystem::save() const {
    script::StateWriter w;
    write(w);
    return w.finish(script::StateKind::Dialogs, {});
}

bool DialogSystem::restore(const std::vector<std::uint8_t>& bytes, std::string& error) {
    script::StateReader r;
    if (!r.open(bytes, script::StateKind::Dialogs, {}, error)) return false;
    DialogSystem in;
    if (!in.read(r) || !r.at_end()) {
        error = "dialog state is damaged";
        return false;
    }
    *this = std::move(in);
    return true;
}

}
