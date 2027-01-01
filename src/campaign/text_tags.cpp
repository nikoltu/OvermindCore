#include "omc/campaign/text_tags.hpp"

#include <algorithm>
#include <limits>

#include "omc/campaign/state_io.hpp"
#include "omc/script/vm.hpp"

namespace omc::campaign {

namespace {

constexpr std::uint32_t kStateVersion = 1;
constexpr std::int64_t kSecond = script::Vm::kTicksPerSecond;

std::int32_t gone(std::int32_t rate, std::int64_t ticks) { return std::int32_t(std::int64_t(rate) * ticks / kSecond); }

void settle(TextTag& t, std::int64_t tick) {
    const std::int64_t n = std::max<std::int64_t>(0, t.clock(tick) - t.moving_since);
    t.moved.x = t.moved.x + sim::Fixed::from_raw(gone(t.velocity.x.raw(), n));
    t.moved.y = t.moved.y + sim::Fixed::from_raw(gone(t.velocity.y.raw(), n));
    t.moved.z = t.moved.z + sim::Fixed::from_raw(gone(t.velocity.z.raw(), n));
    t.screen_moved.x += gone(t.screen_velocity.x, n);
    t.screen_moved.y += gone(t.screen_velocity.y, n);
    t.moving_since = t.clock(tick);
}

}

template <typename S>
static auto state_fields(S& o) {
    using T = std::remove_const_t<S>;
    if constexpr (std::is_same_v<T, DialogColor>) return std::tie(o.r, o.g, o.b, o.set);
    else if constexpr (std::is_same_v<T, DialogImage>) return std::tie(o.ref, o.shape, o.tiled);
    else if constexpr (std::is_same_v<T, TagPoint>) return std::tie(o.x, o.y, o.z);
    else if constexpr (std::is_same_v<T, TagScreen>) return std::tie(o.x, o.y);
    else
        return std::tie(o.id, o.text, o.style, o.size, o.color, o.transparency, o.on_unit, o.unit, o.attach, o.point, o.height, o.offset, o.velocity,
                        o.screen_velocity, o.moving_since, o.moved, o.screen_moved, o.background, o.background_color, o.background_shown, o.visible,
                        o.created, o.end_tick, o.fade_ticks);
}
static int state_most(DialogImageShape) { return int(DialogImageShape::Border); }

void TextTag::drift(double tick, double& x, double& y, double& z) const {
    const double s = std::max(0.0, clock(tick) - double(moving_since)) / double(kSecond);
    x = moved.x.to_double() + velocity.x.to_double() * s;
    y = moved.y.to_double() + velocity.y.to_double() * s;
    z = moved.z.to_double() + velocity.z.to_double() * s;
}

void TextTag::screen_drift(double tick, double& x, double& y) const {
    const double s = std::max(0.0, clock(tick) - double(moving_since)) / double(kSecond);
    x = double(offset.x) + double(screen_moved.x) + double(screen_velocity.x) * s;
    y = double(offset.y) + double(screen_moved.y) + double(screen_velocity.y) * s;
}

float TextTag::alpha(double tick) const {
    tick = clock(tick);
    double a = 1.0 - double(transparency) / 100.0;
    if (end_tick > 0 && tick >= double(end_tick)) return 0.0f;
    if (end_tick > 0 && fade_ticks > 0) a *= std::clamp((double(end_tick) - tick) / double(fade_ticks), 0.0, 1.0);
    return float(a);
}

TextTag* TextTags::find(std::int32_t id) {
    const auto it = tags_.find(id);
    return it == tags_.end() ? nullptr : &it->second;
}

const TextTag* TextTags::tag(std::int32_t id) const { return const_cast<TextTags*>(this)->find(id); }

std::int32_t TextTags::add(TextTag tag, PlayerMask players, std::int64_t tick) {
    if (next_id_ == std::numeric_limits<std::int32_t>::max()) return 0;
    tag.id = last_ = next_id_++;
    tag.visible = players & kAllPlayers;
    tag.created = tag.moving_since = tick;
    tag.size = std::max(tag.size, std::int32_t(1));
    tags_.emplace(tag.id, std::move(tag));
    return last_;
}

std::int32_t TextTags::create_at(const std::string& text, std::int32_t size, const TagPoint& point, PlayerMask players, std::int64_t tick) {
    TextTag t;
    t.text = text;
    t.size = size;
    t.point = point;
    return add(std::move(t), players, tick);
}

std::int32_t TextTags::create_on(const std::string& text, std::int32_t size, std::uint32_t unit, sim::Fixed height, PlayerMask players,
                                 std::int64_t tick) {
    TextTag t;
    t.text = text;
    t.size = size;
    t.on_unit = true;
    t.unit = unit;
    t.height = height;
    return add(std::move(t), players, tick);
}

bool TextTags::destroy(std::int32_t tag) {
    if (!tags_.erase(tag)) return false;
    if (last_ == tag) last_ = 0;
    return true;
}

void TextTags::destroy_all() {
    tags_.clear();
    last_ = 0;
}

bool TextTags::set_text(std::int32_t tag, const std::string& text) {
    TextTag* t = find(tag);
    if (t) t->text = text;
    return t != nullptr;
}

bool TextTags::set_style(std::int32_t tag, const std::string& style) {
    TextTag* t = find(tag);
    if (t) t->style = style;
    return t != nullptr;
}

bool TextTags::set_size(std::int32_t tag, std::int32_t size) {
    TextTag* t = find(tag);
    if (t) t->size = std::max(size, std::int32_t(1));
    return t != nullptr;
}

bool TextTags::set_color(std::int32_t tag, const DialogColor& color) {
    TextTag* t = find(tag);
    if (t) t->color = color;
    return t != nullptr;
}

bool TextTags::set_transparency(std::int32_t tag, std::int32_t percent) {
    TextTag* t = find(tag);
    if (t) t->transparency = std::clamp(percent, std::int32_t(0), std::int32_t(100));
    return t != nullptr;
}

bool TextTags::attach_point(std::int32_t tag, const TagPoint& point) {
    TextTag* t = find(tag);
    if (!t) return false;
    t->on_unit = false;
    t->unit = 0;
    t->attach.clear();
    t->point = point;
    return true;
}

bool TextTags::attach_unit(std::int32_t tag, std::uint32_t unit, const std::string& attach) {
    TextTag* t = find(tag);
    if (!t) return false;
    t->on_unit = true;
    t->unit = unit;
    t->attach = attach;
    return true;
}

bool TextTags::set_height(std::int32_t tag, sim::Fixed height) {
    TextTag* t = find(tag);
    if (t) t->height = height;
    return t != nullptr;
}

bool TextTags::set_offset(std::int32_t tag, std::int32_t x, std::int32_t y) {
    TextTag* t = find(tag);
    if (t) t->offset = {x, y};
    return t != nullptr;
}

bool TextTags::set_velocity(std::int32_t tag, const TagPoint& per_second, std::int64_t tick) {
    TextTag* t = find(tag);
    if (!t) return false;
    settle(*t, tick);
    t->velocity = per_second;
    return true;
}

bool TextTags::set_screen_velocity(std::int32_t tag, std::int32_t x, std::int32_t y, std::int64_t tick) {
    TextTag* t = find(tag);
    if (!t) return false;
    settle(*t, tick);
    t->screen_velocity = {x, y};
    return true;
}

bool TextTags::set_background(std::int32_t tag, const DialogImage& image, const DialogColor& color) {
    TextTag* t = find(tag);
    if (!t) return false;
    t->background = image;
    t->background_color = color;
    t->background_shown = true;
    return true;
}

bool TextTags::set_background_shown(std::int32_t tag, bool on) {
    TextTag* t = find(tag);
    if (t) t->background_shown = on;
    return t != nullptr;
}

bool TextTags::set_visible(std::int32_t tag, PlayerMask players, bool on) {
    TextTag* t = find(tag);
    if (!t) return false;
    players &= kAllPlayers;
    t->visible = on ? t->visible | players : t->visible & ~players;
    return true;
}

bool TextTags::set_life(std::int32_t tag, std::int64_t ticks, std::int64_t tick) {
    TextTag* t = find(tag);
    if (t) t->end_tick = ticks > 0 ? t->clock(tick) + ticks : 0;
    return t != nullptr;
}

bool TextTags::set_fade(std::int32_t tag, std::int64_t ticks) {
    TextTag* t = find(tag);
    if (t) t->fade_ticks = std::max<std::int64_t>(0, ticks);
    return t != nullptr;
}

bool TextTags::set_border(std::int32_t tag, std::int32_t width, std::int32_t height) {
    TextTag* t = find(tag);
    if (!t) return false;
    t->border_set = true;
    t->border = {std::max(width, 0), std::max(height, 0)};
    return true;
}

bool TextTags::pause(std::int32_t tag, bool on, std::int64_t tick) {
    TextTag* t = find(tag);
    if (!t || t->paused == on) return t != nullptr;
    if (on) t->paused_at = tick;
    else {
        const std::int64_t rest = std::max<std::int64_t>(0, tick - t->paused_at);
        t->created += rest;
        t->moving_since += rest;
        if (t->end_tick > 0) t->end_tick += rest;
    }
    t->paused = on;
    return true;
}

bool TextTags::fade_out(std::int32_t tag, std::int64_t ticks, std::int64_t tick) {
    return set_life(tag, std::max<std::int64_t>(1, ticks), tick) && set_fade(tag, ticks);
}

void TextTags::unit_gone(std::uint32_t unit, bool keep, const TagPoint& where) {
    for (auto it = tags_.begin(); it != tags_.end();) {
        const std::int32_t id = it->first;
        const bool hit = it->second.on_unit && it->second.unit == unit;
        ++it;
        if (!hit) continue;
        if (keep) attach_point(id, where);
        else destroy(id);
    }
}

void TextTags::advance(std::int64_t tick) {
    for (auto it = tags_.begin(); it != tags_.end();) {
        const std::int32_t id = it->first;
        const bool over = it->second.end_tick > 0 && it->second.clock(tick) >= it->second.end_tick;
        ++it;
        if (over) destroy(id);
    }
}

void TextTags::write(script::StateWriter& w) const {
    [[maybe_unused]] const auto& [
        tags_, next_id_, last_] = *this;
    w.u32(kStateVersion);
    w.i32(next_id_);
    w.i32(last_);
    w.count(tags_.size());
    for (const auto& [id, t] : tags_) StateIo::put(w, t);
    std::map<std::int32_t, std::int64_t> paused;
    for (const auto& [id, t] : tags_)
        if (t.paused) paused.emplace(id, t.paused_at);
    const std::size_t borders = std::size_t(std::count_if(tags_.begin(), tags_.end(), [](const auto& t) { return t.second.border_set; }));
    if (paused.empty() && !borders) return;
    w.count(paused.size());
    for (const auto& [id, at] : paused) {
        w.i32(id);
        w.i64(at);
    }
    if (!borders) return;
    w.count(borders);
    for (const auto& [id, t] : tags_) {
        if (!t.border_set) continue;
        w.i32(id);
        w.i32(t.border.x);
        w.i32(t.border.y);
    }
}

bool TextTags::read(script::StateReader& r) {
    TextTags in;
    if (r.u32() != kStateVersion) r.reject();
    in.next_id_ = r.i32();
    in.last_ = r.i32();
    for (std::size_t n = r.count(1), i = 0; i < n && r.ok(); ++i) {
        TextTag t;
        StateIo::get(r, t);
        const std::int32_t id = t.id;
        if (id <= 0 || id >= in.next_id_ || !in.tags_.emplace(id, std::move(t)).second) r.reject();
    }
    for (std::size_t n = r.ok() && !r.at_end() ? r.count(1) : 0; n > 0 && r.ok(); --n) {
        TextTag* t = in.find(r.i32());
        if (!t || t->paused) {
            r.reject();
            break;
        }
        t->paused = true;
        t->paused_at = r.i64();
    }
    for (std::size_t n = r.ok() && !r.at_end() ? r.count(1) : 0; n > 0 && r.ok(); --n) {
        const std::int32_t id = r.i32(), wide = r.i32(), tall = r.i32();
        if (wide < 0 || tall < 0 || !in.set_border(id, wide, tall)) r.reject();
    }
    if (in.last_ && !in.tags_.count(in.last_)) r.reject();
    if (!r.ok()) return false;
    *this = std::move(in);
    return true;
}

std::vector<std::uint8_t> TextTags::save() const {
    script::StateWriter w;
    write(w);
    return w.finish(script::StateKind::TextTags, {});
}

bool TextTags::restore(const std::vector<std::uint8_t>& bytes, std::string& error) {
    script::StateReader r;
    if (!r.open(bytes, script::StateKind::TextTags, {}, error)) return false;
    if (read(r)) return true;
    error = "text tag state is damaged";
    return false;
}

}
