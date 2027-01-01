#include "omc/campaign/portraits.hpp"

#include <algorithm>
#include <limits>
#include <tuple>

#include "omc/campaign/conversation_player.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/state_io.hpp"

namespace omc::campaign {

namespace {

constexpr std::uint32_t kStateVersion = 6;

template <typename T>
bool assign(Portrait* p, T Portrait::*field, const T& value) {
    if (p) p->*field = value;
    return p != nullptr;
}

}

template <typename S>
static auto state_fields(S& o) {
    using T = std::remove_const_t<S>;
    if constexpr (std::is_same_v<T, DialogColor>) return std::tie(o.r, o.g, o.b, o.set);
    else if constexpr (std::is_same_v<T, DialogImage>) return std::tie(o.ref, o.shape, o.tiled);
    else if constexpr (std::is_same_v<T, DialogPlace>) return std::tie(o.anchor, o.x, o.y, o.beside, o.beside_anchor);
    else if constexpr (std::is_same_v<T, DialogSize>) return std::tie(o.w, o.h);
    else if constexpr (std::is_same_v<T, DialogFilm>) return std::tie(o.path, o.loop, o.playing, o.start_tick, o.played_ticks);
    else if constexpr (std::is_same_v<T, PortraitFollow>) return std::tie(o.speaker, o.talk_animation, o.any_speaker, o.take_model, o.hide_when_silent);
    else if constexpr (std::is_same_v<T, PortraitReport>) return std::tie(o.portrait, o.serial, o.failed);
    else if constexpr (std::is_same_v<T, PortraitEvent>) return std::tie(o.type, o.portrait, o.animation);
    else
        return std::tie(o.id, o.source, o.model, o.camera, o.film, o.size, o.place, o.full_screen, o.animation, o.idle, o.animation_loops,
                        o.animation_start, o.animation_end, o.border, o.background, o.waiting, o.background_color, o.tint, o.border_shown,
                        o.background_shown, o.transparency, o.channel, o.order, o.muted, o.visible, o.load, o.load_serial, o.following, o.talking,
                        o.follow, o.talk_start, o.film_length, o.film_reported);
}
static int state_most(DialogAnchor) { return int(DialogAnchor::BottomRight); }
static int state_most(DialogImageShape) { return int(DialogImageShape::Border); }
static int state_most(PortraitSource) { return int(PortraitSource::Film); }
static int state_most(PortraitLoad) { return int(PortraitLoad::Failed); }
static int state_most(PortraitEventType) { return int(PortraitEventType::FilmFinished); }

std::optional<PortraitTalk> talk_of(const ConversationPlayer& talk) {
    if (!talk.line_active()) return std::nullopt;
    const ConversationCue c = talk.line();
    return PortraitTalk{c.speaker, c.bound.portrait, c.animation, c.start_tick, c.sound, c.bound.has_unit ? std::int64_t(c.bound.unit) : -1};
}

std::vector<PortraitTalk> talks_of(const MissionScript& script) {
    std::vector<PortraitTalk> out;
    for (const MissionScript::Caption& c : script.captions()) out.push_back({c.speaker, c.portrait.model, c.portrait.animation, c.start_tick, c.sound});
    return out;
}

std::string encode_portrait_report(const PortraitReport& in) { return std::to_string(in.serial); }

bool decode_portrait_report(std::int32_t portrait, std::int32_t value, const std::string& text, PortraitReport& out) {
    if (text.empty() || text.size() > 10) return false;
    std::int64_t serial = 0;
    for (const char c : text) {
        if (c < '0' || c > '9') return false;
        serial = serial * 10 + (c - '0');
    }
    if (serial > std::numeric_limits<std::int32_t>::max()) return false;
    out = {portrait, std::int32_t(serial), value != 0};
    return true;
}

Portrait* Portraits::find(std::int32_t id) {
    const auto it = portraits_.find(id);
    return it == portraits_.end() ? nullptr : &it->second;
}

const Portrait* Portraits::portrait(std::int32_t id) const { return const_cast<Portraits*>(this)->find(id); }

void Portraits::reload(Portrait& p) {
    p.load = PortraitLoad::Waiting;
    p.load_serial = next_serial_++;
}

std::int32_t Portraits::add(Portrait p, DialogAnchor anchor, std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h) {
    if (next_id_ == std::numeric_limits<std::int32_t>::max()) return 0;
    p.id = last_ = next_id_++;
    p.place = {anchor, x, y, 0, anchor};
    p.size = {std::max(w, 0), std::max(h, 0)};
    reload(p);
    portraits_.emplace(p.id, std::move(p));
    return last_;
}

std::int32_t Portraits::create_model(const std::string& model, DialogAnchor anchor, std::int32_t x, std::int32_t y, std::int32_t w, std::int32_t h,
                                     std::int64_t tick) {
    Portrait p;
    p.model = model;
    p.animation_start = tick;
    return add(std::move(p), anchor, x, y, w, h);
}

std::int32_t Portraits::create_film(const std::string& path, bool loop, DialogAnchor anchor, std::int32_t x, std::int32_t y, std::int32_t w,
                                    std::int32_t h, std::int64_t tick) {
    const std::int32_t id = add(Portrait{}, anchor, x, y, w, h);
    if (id) set_film(id, path, loop, tick);
    return id;
}

bool Portraits::destroy(std::int32_t id) {
    if (!portraits_.erase(id)) return false;
    if (last_ == id) last_ = 0;
    return true;
}

void Portraits::destroy_all() {
    portraits_.clear();
    last_ = 0;
}

std::vector<const Portrait*> Portraits::draw_order() const {
    std::vector<const Portrait*> out;
    for (const auto& [id, p] : portraits_) out.push_back(&p);
    std::stable_sort(out.begin(), out.end(), [](const Portrait* a, const Portrait* b) { return std::tie(a->channel, a->order) < std::tie(b->channel, b->order); });
    return out;
}

void Portraits::start(Portrait& p, const std::string& animation, bool loop, std::int64_t tick) {
    p.animation = animation;
    p.animation_loops = loop;
    p.holds = false;
    p.clip.clear();
    p.animation_start = tick;
    if (p.paused_at >= 0) p.paused_at = tick;
    const std::int64_t n = loop || animation.empty() ? 0 : lengths_.animation_ticks(p.model, animation);
    p.animation_end = n > 0 ? tick + n : 0;
}

bool Portraits::set_model(std::int32_t id, const std::string& model, std::int64_t tick) {
    Portrait* p = find(id);
    if (!p) return false;
    if (p->source == PortraitSource::Model && p->model == model) return true;
    p->source = PortraitSource::Model;
    p->model = model;
    p->film = {};
    p->film_length = 0;
    if (p->turns) p->turned_at = tick;
    start(*p, p->animation, p->animation_loops, tick);
    reload(*p);
    return true;
}

bool Portraits::set_film(std::int32_t id, const std::string& path, bool loop, std::int64_t tick) {
    Portrait* p = find(id);
    if (!p) return false;
    p->source = PortraitSource::Film;
    p->film = {};
    p->film.path = path;
    p->film.loop = loop;
    p->film.playing = true;
    p->film.start_tick = tick;
    p->film_length = std::max<std::int64_t>(0, lengths_.film_ticks(path));
    p->film_reported = false;
    p->animation_end = 0;
    reload(*p);
    return true;
}

bool Portraits::play_film(std::int32_t id, bool on, std::int64_t tick) {
    Portrait* p = find(id);
    if (!p || p->source != PortraitSource::Film) return false;
    if (p->film.playing == on) return true;
    p->film.played_ticks = p->film.position(tick);
    p->film.start_tick = tick;
    p->film.playing = on;
    return true;
}

bool Portraits::rewind_film(std::int32_t id, std::int64_t tick) {
    Portrait* p = find(id);
    if (!p || p->source != PortraitSource::Film) return false;
    p->film.played_ticks = 0;
    p->film.start_tick = tick;
    p->film_reported = false;
    return true;
}

bool Portraits::set_camera(std::int32_t id, const std::string& camera) { return assign(find(id), &Portrait::camera, camera); }
bool Portraits::set_place(std::int32_t id, DialogAnchor anchor, std::int32_t x, std::int32_t y) {
    return assign(find(id), &Portrait::place, DialogPlace{anchor, x, y, 0, anchor});
}
bool Portraits::set_size(std::int32_t id, std::int32_t w, std::int32_t h) {
    return assign(find(id), &Portrait::size, DialogSize{std::max(w, 0), std::max(h, 0)});
}
bool Portraits::set_full_screen(std::int32_t id, bool on) { return assign(find(id), &Portrait::full_screen, on); }
bool Portraits::set_visible(std::int32_t id, PlayerMask players, bool on) {
    Portrait* p = find(id);
    if (!p) return false;
    players &= kAllPlayers;
    p->visible = on ? p->visible | players : p->visible & ~players;
    return true;
}
bool Portraits::set_turns(std::int32_t id, bool on) { return assign(find(id), &Portrait::turns, on); }
bool Portraits::turn(std::int32_t id, std::int64_t tick) { return assign(find(id), &Portrait::turned_at, tick); }
bool Portraits::appear(std::int32_t id, PlayerMask players, bool on, std::int64_t tick) {
    const Portrait* p = find(id);
    if (p && on && p->turns && !p->visible) turn(id, tick);
    return set_visible(id, players, on);
}
bool Portraits::set_border(std::int32_t id, const DialogImage& image) { return assign(find(id), &Portrait::border, image); }
bool Portraits::set_border_shown(std::int32_t id, bool on) { return assign(find(id), &Portrait::border_shown, on); }
bool Portraits::set_background(std::int32_t id, const DialogImage& image, const DialogColor& color) {
    return assign(find(id), &Portrait::background, image) && assign(find(id), &Portrait::background_color, color);
}
bool Portraits::set_background_shown(std::int32_t id, bool on) { return assign(find(id), &Portrait::background_shown, on); }
bool Portraits::set_waiting(std::int32_t id, const DialogImage& image) { return assign(find(id), &Portrait::waiting, image); }
bool Portraits::set_tint(std::int32_t id, const DialogColor& color) { return assign(find(id), &Portrait::tint, color); }
bool Portraits::set_transparency(std::int32_t id, std::int32_t percent) {
    return assign(find(id), &Portrait::transparency, std::clamp(percent, std::int32_t(0), std::int32_t(100)));
}
bool Portraits::set_channel(std::int32_t id, std::int32_t channel) { return assign(find(id), &Portrait::channel, channel); }
bool Portraits::set_order(std::int32_t id, std::int32_t order) { return assign(find(id), &Portrait::order, order); }
bool Portraits::set_muted(std::int32_t id, bool on) { return assign(find(id), &Portrait::muted, on); }

bool Portraits::set_offscreen(std::int32_t id, bool on) { return assign(find(id), &Portrait::offscreen, on); }

bool Portraits::set_paused(std::int32_t id, bool on, std::int64_t tick) {
    Portrait* p = find(id);
    if (!p) return false;
    play_film(id, !on, tick);
    if (on == (p->paused_at >= 0)) return true;
    if (!on) {
        const std::int64_t held = tick - p->paused_at;
        p->animation_start += held;
        p->base.start += held;
        if (p->animation_end > 0) p->animation_end += held;
    }
    p->paused_at = on ? tick : -1;
    return true;
}

bool Portraits::set_light(std::int32_t id, const std::string& light) { return assign(find(id), &Portrait::light, light); }

bool Portraits::play(std::int32_t id, const std::string& animation, bool loop, std::int64_t tick) {
    Portrait* p = find(id);
    if (!p || p->source != PortraitSource::Model) return false;
    p->base = {};
    p->closing.clear();
    start(*p, animation, loop, tick);
    return true;
}

bool Portraits::set_idle(std::int32_t id, const std::string& animation, std::int64_t tick) {
    Portrait* p = find(id);
    if (!p) return false;
    const bool resting = p->animation == p->idle;
    p->idle = animation;
    if (resting) start(*p, animation, true, tick);
    return true;
}

bool Portraits::follow(std::int32_t id, const PortraitFollow& how) {
    Portrait* p = find(id);
    if (!p) return false;
    p->following = true;
    p->follow = how;
    return true;
}

bool Portraits::unfollow(std::int32_t id, std::int64_t tick) {
    Portrait* p = find(id);
    if (!p) return false;
    if (p->talking) start(*p, p->idle, true, tick);
    p->following = p->talking = false;
    p->follow = {};
    return true;
}

void Portraits::hear(Portrait& p, const std::vector<PortraitTalk>& talks, std::int64_t tick) {
    if (!p.following) return;
    const auto line = std::find_if(talks.begin(), talks.end(), [&](const PortraitTalk& t) { return p.follow.any_speaker || t.speaker == p.follow.speaker; });
    if (line == talks.end()) {
        if (p.talking) start(p, p.idle, true, tick);
        p.talking = false;
        return;
    }
    if (p.talking && p.talk_start == line->start_tick) return;
    p.talking = true;
    p.talk_start = line->start_tick;
    if (p.follow.take_model && !line->model.empty()) set_model(p.id, line->model, tick);
    const std::string& animation = line->animation.empty() ? p.follow.talk_animation : line->animation;
    if (!animation.empty()) start(p, animation, true, tick);
}

void Portraits::advance(std::int64_t tick, const std::vector<PortraitTalk>& talks) {
    for (std::size_t due = reports_.size(); due > 0; --due) {
        const PortraitReport in = reports_.front();
        reports_.pop_front();
        Portrait* p = find(in.portrait);
        if (!p || p->load != PortraitLoad::Waiting || p->load_serial != in.serial) continue;
        p->load = in.failed ? PortraitLoad::Failed : PortraitLoad::Ready;
        events_.push_back({in.failed ? PortraitEventType::LoadFailed : PortraitEventType::Loaded, p->id, {}});
    }
    for (auto& [id, p] : portraits_) {
        if (instant_load_ && p.load == PortraitLoad::Waiting) {
            p.load = PortraitLoad::Ready;
            events_.push_back({PortraitEventType::Loaded, id, {}});
        }
        if (p.animation_end > 0 && p.paused_at < 0 && tick >= p.animation_end) {
            events_.push_back({PortraitEventType::AnimationFinished, id, p.animation});
            p.animation_end = 0;
            if (!p.base.animation.empty()) resume_base(p, tick);
            else if (!p.idle.empty()) start(p, p.idle, true, tick);
        }
        if (p.source == PortraitSource::Film && !p.film.loop && !p.film_reported && p.film_length > 0 && p.film.position(tick) >= p.film_length) {
            p.film_reported = true;
            events_.push_back({PortraitEventType::FilmFinished, id, {}});
        }
        hear(p, talks, tick);
    }
}

bool Portraits::next_event(PortraitEvent& out) {
    if (events_.empty()) return false;
    out = std::move(events_.front());
    events_.pop_front();
    return true;
}

void Portraits::write(script::StateWriter& w) const {
    w.u32(kStateVersion);
    w.i32(next_id_);
    w.i32(last_);
    w.i32(next_serial_);
    w.flag(instant_load_);
    w.count(portraits_.size());
    for (const auto& [id, p] : portraits_) StateIo::put(w, p);
    StateIo::put(w, std::vector<PortraitReport>(reports_.begin(), reports_.end()));
    StateIo::put(w, std::vector<PortraitEvent>(events_.begin(), events_.end()));
    w.count(portraits_.size());
    for (const auto& [id, p] : portraits_) w.flag(p.offscreen);
    for (const auto& [id, p] : portraits_) w.text(p.light);
    for (const auto& [id, p] : portraits_) w.i64(p.paused_at);
    for (const auto& [id, p] : portraits_) {
        w.flag(p.holds);
        for (const std::string* text : {&p.clip, &p.closing, &p.base.name, &p.base.animation}) w.text(*text);
        w.flag(p.base.holds);
        w.i64(p.base.start);
        w.flag(p.turns);
        w.i64(p.turned_at);
    }
}

bool Portraits::read(script::StateReader& r) {
    Portraits in(lengths_);
    const std::uint32_t version = r.u32();
    if (!version || version > kStateVersion) r.reject();
    in.next_id_ = r.i32();
    in.last_ = r.i32();
    in.next_serial_ = r.i32();
    in.instant_load_ = r.flag();
    for (std::size_t n = r.count(1), i = 0; i < n && r.ok(); ++i) {
        Portrait p;
        StateIo::get(r, p);
        const std::int32_t id = p.id;
        if (id <= 0 || id >= in.next_id_ || p.load_serial >= in.next_serial_ || !in.portraits_.emplace(id, std::move(p)).second) r.reject();
    }
    std::vector<PortraitReport> reports;
    std::vector<PortraitEvent> events;
    StateIo::get(r, reports);
    StateIo::get(r, events);
    if (version > 1) {
        if (r.count(1) != in.portraits_.size()) r.reject();
        for (auto& [id, p] : in.portraits_)
            if (r.ok()) p.offscreen = r.flag();
    }
    if (version > 2)
        for (auto& [id, p] : in.portraits_)
            if (r.ok()) p.light = r.text();
    if (version > 3)
        for (auto& [id, p] : in.portraits_)
            if (r.ok()) p.paused_at = r.i64();
    if (version > 4)
        for (auto& [id, p] : in.portraits_) {
            if (!r.ok()) break;
            p.holds = r.flag();
            for (std::string* text : {&p.clip, &p.closing, &p.base.name, &p.base.animation}) *text = r.text();
            p.base.holds = r.flag();
            p.base.start = r.i64();
        }
    if (version > 5)
        for (auto& [id, p] : in.portraits_)
            if (r.ok()) {
                p.turns = r.flag();
                p.turned_at = r.i64();
            }
    if (in.last_ && !in.portraits_.count(in.last_)) r.reject();
    if (!r.ok()) return false;
    portraits_ = std::move(in.portraits_);
    reports_.assign(reports.begin(), reports.end());
    events_.assign(events.begin(), events.end());
    next_id_ = in.next_id_;
    last_ = in.last_;
    next_serial_ = in.next_serial_;
    instant_load_ = in.instant_load_;
    return true;
}

std::vector<std::uint8_t> Portraits::save() const {
    script::StateWriter w;
    write(w);
    return w.finish(script::StateKind::Portraits, {});
}

bool Portraits::restore(const std::vector<std::uint8_t>& bytes, std::string& error) {
    script::StateReader r;
    if (!r.open(bytes, script::StateKind::Portraits, {}, error)) return false;
    if (read(r)) return true;
    error = "portrait state is damaged";
    return false;
}

}
