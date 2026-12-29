#include "omc/campaign/hub_rooms.hpp"

#include <algorithm>

#include "omc/script/state.hpp"

namespace omc::campaign {

namespace {

bool player_ok(std::int32_t p) { return p >= 0 && p < kHubPlayers; }

bool earlier(const HubInput& a, const HubInput& b) { return a.tick != b.tick ? a.tick < b.tick : a.player < b.player; }

template <class T>
std::vector<std::int32_t> ordered(std::vector<const T*> list) {
    std::sort(list.begin(), list.end(), [](const T* a, const T* b) { return a->order != b->order ? a->order < b->order : a->id < b->id; });
    std::vector<std::int32_t> out;
    out.reserve(list.size());
    for (const T* e : list) out.push_back(e->id);
    return out;
}

template <class E>
E get_enum(script::StateReader& r) {
    const std::uint8_t v = r.u8();
    if (v >= std::uint8_t(E::Count)) {
        r.reject();
        return E{};
    }
    return E(v);
}

template <class T, class V>
bool put(T* e, V T::*field, V value) {
    if (!e) return false;
    e->*field = std::move(value);
    return true;
}

}

std::int32_t HubRooms::create_room(const std::string& name) {
    HubRoom r;
    r.id = next_id_++;
    r.name = name;
    last_room_ = r.id;
    ++revision_;
    rooms_.emplace(r.id, std::move(r));
    return last_room_;
}

std::int32_t HubRooms::create_object(std::int32_t room, const std::string& label) {
    if (!this->room(room)) return 0;
    HubObject o;
    o.id = next_id_++;
    o.room = room;
    o.label = label;
    last_object_ = o.id;
    ++revision_;
    objects_.emplace(o.id, std::move(o));
    return last_object_;
}

bool HubRooms::destroy_room(std::int32_t id) {
    if (!room(id) || id == target_) return false;
    for (std::int32_t o : objects(id)) destroy_object(o);
    rooms_.erase(id);
    if (current_ == id) current_ = 0;
    if (last_room_ == id) last_room_ = 0;
    ++revision_;
    return true;
}

bool HubRooms::destroy_object(std::int32_t id) {
    if (!objects_.erase(id)) return false;
    if (last_object_ == id) last_object_ = 0;
    ++revision_;
    return true;
}

const HubRoom* HubRooms::room(std::int32_t id) const {
    const auto it = rooms_.find(id);
    return it == rooms_.end() ? nullptr : &it->second;
}

const HubObject* HubRooms::object(std::int32_t id) const {
    const auto it = objects_.find(id);
    return it == objects_.end() ? nullptr : &it->second;
}

HubRoom* HubRooms::edit_room(std::int32_t id) {
    ++revision_;
    const auto it = rooms_.find(id);
    return it == rooms_.end() ? nullptr : &it->second;
}

HubObject* HubRooms::edit(std::int32_t id) {
    ++revision_;
    const auto it = objects_.find(id);
    return it == objects_.end() ? nullptr : &it->second;
}

std::vector<std::int32_t> HubRooms::rooms() const {
    std::vector<const HubRoom*> list;
    for (const auto& r : rooms_) list.push_back(&r.second);
    return ordered(std::move(list));
}

std::vector<std::int32_t> HubRooms::objects(std::int32_t room) const {
    std::vector<const HubObject*> list;
    for (const auto& o : objects_)
        if (o.second.room == room) list.push_back(&o.second);
    return ordered(std::move(list));
}

bool HubRooms::set_room_name(std::int32_t id, const std::string& v) { return put(edit_room(id), &HubRoom::name, v); }
bool HubRooms::set_room_image(std::int32_t id, const std::string& v) { return put(edit_room(id), &HubRoom::image, v); }
bool HubRooms::set_room_tip(std::int32_t id, const std::string& v) { return put(edit_room(id), &HubRoom::tip, v); }
bool HubRooms::set_room_order(std::int32_t id, std::int32_t v) { return put(edit_room(id), &HubRoom::order, v); }
bool HubRooms::set_room_enabled(std::int32_t id, bool v) { return put(edit_room(id), &HubRoom::enabled, v); }
bool HubRooms::set_room_fresh(std::int32_t id, bool v) { return put(edit_room(id), &HubRoom::fresh, v); }
bool HubRooms::set_label(std::int32_t id, const std::string& v) { return put(edit(id), &HubObject::label, v); }
bool HubRooms::set_tip(std::int32_t id, const std::string& v) { return put(edit(id), &HubObject::tip, v); }
bool HubRooms::set_order(std::int32_t id, std::int32_t v) { return put(edit(id), &HubObject::order, v); }
bool HubRooms::set_unit(std::int32_t id, std::uint32_t v) { return put(edit(id), &HubObject::unit, v); }
bool HubRooms::set_shown(std::int32_t id, bool v) { return put(edit(id), &HubObject::shown, v); }
bool HubRooms::set_enabled(std::int32_t id, bool v) { return put(edit(id), &HubObject::enabled, v); }
bool HubRooms::set_fresh(std::int32_t id, bool v) { return put(edit(id), &HubObject::fresh, v); }

bool HubRooms::add_polygon(std::int32_t id, HubPolygon points) {
    HubObject* o = edit(id);
    if (!o || points.size() < 3) return false;
    o->polygons.push_back(std::move(points));
    return true;
}

bool HubRooms::clear_polygons(std::int32_t id) {
    HubObject* o = edit(id);
    if (!o) return false;
    o->polygons.clear();
    return true;
}

void HubRooms::set_menu_enabled(HubMenu entry, bool on) {
    if (entry >= HubMenu::Count) return;
    const std::uint32_t bit = 1u << unsigned(entry);
    menu_ = on ? (menu_ | bit) : (menu_ & ~bit);
    ++revision_;
}

bool HubRooms::menu_enabled(HubMenu entry) const { return entry < HubMenu::Count && ((menu_ >> unsigned(entry)) & 1u); }

void HubRooms::set_fade(std::int32_t out_ticks, std::int32_t in_ticks) {
    out_ticks_ = std::max(0, out_ticks);
    in_ticks_ = std::max(0, in_ticks);
    if (phase_ == HubPhase::FadeOut) left_ = std::min(left_, out_ticks_);
    if (phase_ == HubPhase::FadeIn) left_ = std::min(left_, in_ticks_);
    ++revision_;
}

bool HubRooms::change_room(std::int32_t id, int player) {
    if (!room(id) || !player_ok(player) || phase_ != HubPhase::Still || id == current_) return false;
    target_ = id;
    mover_ = player;
    phase_ = HubPhase::FadeOut;
    left_ = current_ ? out_ticks_ : 0;
    ++revision_;
    return true;
}

float HubRooms::darkness(float tick_part) const {
    const float part = tick_part < 0.0f ? 0.0f : tick_part > 1.0f ? 1.0f : tick_part;
    if (phase_ == HubPhase::Loading) return 1.0f;
    if (phase_ == HubPhase::FadeOut) return left_ <= 0 ? 1.0f : std::min(1.0f, (float(out_ticks_ - left_) + part) / float(out_ticks_));
    if (phase_ == HubPhase::FadeIn) return left_ <= 0 ? 0.0f : std::max(0.0f, (float(left_) - part) / float(in_ticks_));
    return current_ ? 0.0f : 1.0f;
}

std::int32_t HubRooms::open_layer(HubLayerKind kind, bool back) {
    if (kind >= HubLayerKind::Count) return 0;
    layers_.push_back({kind, next_id_++, back});
    ++revision_;
    return layers_.back().id;
}

bool HubRooms::close_layer(std::int32_t id) {
    const auto it = std::find_if(layers_.begin(), layers_.end(), [&](const HubLayer& l) { return l.id == id; });
    if (it == layers_.end()) return false;
    layers_.erase(it);
    ++revision_;
    return true;
}

bool HubRooms::menu_open() const {
    return phase_ == HubPhase::Still && std::none_of(layers_.begin(), layers_.end(), [](const HubLayer& l) { return l.kind == HubLayerKind::Film || l.kind == HubLayerKind::Conversation; });
}

bool HubRooms::back_open() const { return phase_ == HubPhase::Still && !layers_.empty() && layers_.back().back; }

bool HubRooms::room_open(std::int32_t id) const {
    const HubRoom* r = room(id);
    return r && r->shown && r->enabled && id != current_ && phase_ == HubPhase::Still && layers_.empty();
}

bool HubRooms::object_open(std::int32_t id) const {
    const HubObject* o = object(id);
    return o && o->shown && o->enabled && o->room == current_ && phase_ == HubPhase::Still && layers_.empty();
}

bool HubRooms::submit(const HubInput& input) {
    if (!player_ok(input.player) || input.action >= HubAction::Count) return false;
    queue_.insert(std::upper_bound(queue_.begin(), queue_.end(), input, earlier), input);
    log_.push_back(input);
    return true;
}

void HubRooms::step(std::int32_t tick) {
    if (ask_) {
        ask_ = false;
        if (loader_) loader_(target_);
        else arrive(tick);
    }
    std::size_t due = 0;
    while (due < queue_.size() && queue_[due].tick <= tick) ++due;
    const std::vector<HubInput> now(queue_.begin(), queue_.begin() + std::ptrdiff_t(due));
    queue_.erase(queue_.begin(), queue_.begin() + std::ptrdiff_t(due));
    for (HubInput in : now) {
        in.tick = tick;
        apply(in);
    }
    advance(tick);
}

void HubRooms::apply(const HubInput& in) {
    switch (in.action) {
        case HubAction::Enter:
            if (room_open(in.target)) change_room(in.target, in.player);
            break;
        case HubAction::Click:
            if (object_open(in.target)) emit(in.tick, in.player, HubEventKind::Clicked, in.target, current_);
            break;
        case HubAction::Back:
            if (back_open() && layers_.back().id == in.target) {
                const HubLayer top = layers_.back();
                close_layer(top.id);
                emit(in.tick, in.player, HubEventKind::Back, top.id, std::int32_t(top.kind));
            }
            break;
        case HubAction::Menu:
            if (menu_open() && in.target >= 0 && in.target < std::int32_t(HubMenu::Count) && menu_enabled(HubMenu(in.target)))
                emit(in.tick, in.player, HubEventKind::Menu, in.target, 0);
            break;
        case HubAction::Loaded:
            if (phase_ == HubPhase::Loading && in.target == target_) arrive(in.tick);
            break;
        default: break;
    }
}

void HubRooms::advance(std::int32_t tick) {
    if (phase_ == HubPhase::Still || phase_ == HubPhase::Loading) return;
    ++revision_;
    if (left_ > 0) --left_;
    if (left_ > 0) return;
    if (phase_ == HubPhase::FadeOut) black(tick);
    else phase_ = HubPhase::Still;
}

void HubRooms::black(std::int32_t tick) {
    if (current_) emit(tick, mover_, HubEventKind::Left, current_, target_);
    phase_ = HubPhase::Loading;
    ask_ = true;
}

void HubRooms::arrive(std::int32_t tick) {
    const std::int32_t from = current_;
    current_ = target_;
    target_ = 0;
    ask_ = false;
    phase_ = in_ticks_ > 0 ? HubPhase::FadeIn : HubPhase::Still;
    left_ = in_ticks_;
    ++revision_;
    emit(tick, mover_, HubEventKind::Entered, current_, from);
}

void HubRooms::emit(std::int32_t tick, std::int32_t player, HubEventKind kind, std::int32_t target, std::int32_t detail) {
    events_.push_back({serial_++, tick, player, kind, target, detail});
}

bool HubRooms::next_event(HubEvent& out) {
    if (events_.empty()) return false;
    out = events_.front();
    events_.pop_front();
    return true;
}

void HubRooms::save(script::StateWriter& w) const {
    w.i32(next_id_);
    w.count(rooms_.size());
    for (const auto& [id, r] : rooms_) {
        w.i32(id);
        w.text(r.name);
        w.text(r.image);
        w.text(r.tip);
        w.i32(r.order);
        w.flag(r.shown);
        w.flag(r.enabled);
        w.flag(r.fresh);
    }
    w.count(objects_.size());
    for (const auto& [id, o] : objects_) {
        w.i32(id);
        w.i32(o.room);
        w.text(o.label);
        w.text(o.tip);
        w.i32(o.order);
        w.u32(o.unit);
        w.flag(o.shown);
        w.flag(o.enabled);
        w.flag(o.fresh);
        w.count(o.polygons.size());
        for (const HubPolygon& p : o.polygons) {
            w.count(p.size());
            for (const auto& c : p) {
                w.i32(c.first);
                w.i32(c.second);
            }
        }
    }
    for (std::int32_t v : {last_room_, last_object_, out_ticks_, in_ticks_, current_, target_, mover_, left_}) w.i32(v);
    w.u32(menu_);
    w.u8(std::uint8_t(phase_));
    w.count(layers_.size());
    for (const HubLayer& l : layers_) {
        w.u8(std::uint8_t(l.kind));
        w.i32(l.id);
        w.flag(l.back);
    }
    w.count(queue_.size());
    for (const HubInput& in : queue_) {
        w.i32(in.tick);
        w.u8(std::uint8_t(in.player));
        w.u8(std::uint8_t(in.action));
        w.i32(in.target);
    }
    w.count(events_.size());
    for (const HubEvent& e : events_) {
        w.u32(e.serial);
        w.i32(e.tick);
        w.u8(std::uint8_t(e.player));
        w.u8(std::uint8_t(e.kind));
        w.i32(e.target);
        w.i32(e.detail);
    }
    w.u32(serial_);
}

bool HubRooms::restore(script::StateReader& r) {
    HubRooms next;
    next.next_id_ = r.i32();
    std::int32_t before = 0;
    const auto fresh_id = [&](std::int32_t id) {
        if (id <= before || id >= next.next_id_) r.reject();
        before = id;
        return id;
    };
    for (std::size_t n = r.count(23); n > 0 && r.ok(); --n) {
        HubRoom e;
        e.id = fresh_id(r.i32());
        e.name = r.text();
        e.image = r.text();
        e.tip = r.text();
        e.order = r.i32();
        e.shown = r.flag();
        e.enabled = r.flag();
        e.fresh = r.flag();
        next.rooms_.emplace(e.id, std::move(e));
    }
    before = 0;
    for (std::size_t n = r.count(31); n > 0 && r.ok(); --n) {
        HubObject o;
        o.id = fresh_id(r.i32());
        o.room = r.i32();
        o.label = r.text();
        o.tip = r.text();
        o.order = r.i32();
        o.unit = r.u32();
        o.shown = r.flag();
        o.enabled = r.flag();
        o.fresh = r.flag();
        for (std::size_t k = r.count(4); k > 0 && r.ok(); --k) {
            HubPolygon p;
            for (std::size_t c = r.count(8); c > 0 && r.ok(); --c) {
                const std::int32_t x = r.i32();
                p.emplace_back(x, r.i32());
            }
            if (p.size() < 3) r.reject();
            o.polygons.push_back(std::move(p));
        }
        next.objects_.emplace(o.id, std::move(o));
    }
    for (std::int32_t* v : {&next.last_room_, &next.last_object_, &next.out_ticks_, &next.in_ticks_, &next.current_, &next.target_, &next.mover_, &next.left_}) *v = r.i32();
    next.menu_ = r.u32();
    next.phase_ = get_enum<HubPhase>(r);
    for (std::size_t n = r.count(6); n > 0 && r.ok(); --n) {
        HubLayer l;
        l.kind = get_enum<HubLayerKind>(r);
        l.id = r.i32();
        l.back = r.flag();
        next.layers_.push_back(l);
    }
    for (std::size_t n = r.count(10); n > 0 && r.ok(); --n) {
        HubInput in;
        in.tick = r.i32();
        in.player = r.u8();
        in.action = get_enum<HubAction>(r);
        in.target = r.i32();
        if (!player_ok(in.player)) r.reject();
        next.queue_.push_back(in);
    }
    for (std::size_t n = r.count(18); n > 0 && r.ok(); --n) {
        HubEvent e;
        e.serial = r.u32();
        e.tick = r.i32();
        e.player = r.u8();
        e.kind = get_enum<HubEventKind>(r);
        e.target = r.i32();
        e.detail = r.i32();
        if (!player_ok(e.player)) r.reject();
        next.events_.push_back(e);
    }
    next.serial_ = r.u32();
    if (!r.ok() || !next.sound()) {
        r.reject();
        return false;
    }
    next.ask_ = next.phase_ == HubPhase::Loading;
    next.loader_ = std::move(loader_);
    next.log_ = std::move(log_);
    next.revision_ = revision_ + 1;
    *this = std::move(next);
    return true;
}

bool HubRooms::sound() const {
    for (const auto& o : objects_)
        if (!room(o.second.room) || rooms_.count(o.first)) return false;
    if (last_room_ && !room(last_room_)) return false;
    if (last_object_ && !object(last_object_)) return false;
    if (current_ && !room(current_)) return false;
    if (out_ticks_ < 0 || in_ticks_ < 0 || left_ < 0 || !player_ok(mover_)) return false;
    const bool moving = phase_ == HubPhase::FadeOut || phase_ == HubPhase::Loading;
    if (moving ? !room(target_) : target_ != 0) return false;
    if (phase_ == HubPhase::FadeOut && left_ > out_ticks_) return false;
    if (phase_ == HubPhase::FadeIn && (left_ > in_ticks_ || !current_)) return false;
    for (const HubLayer& l : layers_)
        if (l.id <= 0 || l.id >= next_id_) return false;
    return next_id_ > 0 && std::is_sorted(queue_.begin(), queue_.end(), earlier);
}

}
