#include "omc/campaign/script_sounds.hpp"

#include <algorithm>
#include <limits>

#include "omc/campaign/state_io.hpp"

namespace omc::campaign {

namespace {

constexpr std::uint32_t kStateVersion = 1;
constexpr std::int64_t kLongest = std::int64_t(24 * 3600) * kSoundSecond;
constexpr std::int32_t kFull = sim::Fixed::kOne;
constexpr std::int32_t kMostVolume = 16 * kFull;
constexpr std::int32_t kLeastPitch = kFull / 64;
constexpr std::int32_t kMostPitch = 64 * kFull;

sim::Fixed fair(sim::Fixed v, std::int32_t least, std::int32_t most) { return sim::Fixed::from_raw(std::clamp(v.raw(), least, most)); }
std::int64_t fair_time(std::int64_t t) { return std::clamp<std::int64_t>(t, 0, kLongest); }

bool sane(const SoundLevel& l) {
    const auto in = [](sim::Fixed v) { return v.raw() >= 0 && v.raw() <= kMostVolume; };
    return in(l.from) && in(l.to) && l.done >= 0 && l.done <= l.total && l.total <= kLongest;
}

}

template <typename S>
static auto state_fields(S& o) {
    using T = std::remove_const_t<S>;
    if constexpr (std::is_same_v<T, SoundLevel>) return std::tie(o.from, o.to, o.done, o.total);
    else if constexpr (std::is_same_v<T, SoundChannel>) return std::tie(o.volume, o.muted, o.paused);
    else if constexpr (std::is_same_v<T, SoundEvent>) return std::tie(o.id, o.sound, o.stopped);
    else
        return std::tie(o.id, o.sound, o.variation, o.channel, o.players, o.length, o.position, o.moves, o.volume_changes, o.volume, o.pitch, o.loop,
                        o.stopping, o.fresh);
}

sim::Fixed SoundLevel::now() const {
    if (done >= total) return to;
    return sim::Fixed::from_raw(from.raw() + std::int32_t(std::int64_t(to.raw() - from.raw()) * done / total));
}

void SoundLevel::go(sim::Fixed next, std::int64_t over) {
    from = now();
    to = fair(next, 0, kMostVolume);
    done = 0;
    total = fair_time(over);
}

void SoundLevel::advance(std::int64_t dt) { done = std::min(total, done + dt); }

std::int32_t ScriptSounds::play(const SoundPlay& how) {
    const int count = source_.variations(how.sound);
    if (count <= 0 || how.variation >= count || next_id_ == std::numeric_limits<std::int32_t>::max()) return 0;
    ScriptSound s;
    s.id = next_id_++;
    s.sound = how.sound;
    s.variation = how.variation >= 0 ? how.variation : count > 1 ? std::int32_t(rng_.next() % std::uint64_t(count)) : 0;
    s.channel = source_.channel(how.sound);
    s.players = how.players & kAllPlayers;
    s.length = fair_time(source_.length(how.sound, s.variation));
    s.loop = s.length > 0 && source_.loops(how.sound);
    s.position = std::clamp<std::int64_t>(how.offset, 0, s.length);
    s.pitch = fair(how.pitch, kLeastPitch, kMostPitch);
    const sim::Fixed volume = fair(how.volume, 0, kMostVolume);
    s.volume.from = how.fade_in > 0 ? sim::Fixed() : volume;
    s.volume.to = volume;
    s.volume.total = fair_time(how.fade_in);
    last_ = s.id;
    return sounds_.emplace(s.id, std::move(s)).first->first;
}

bool ScriptSounds::stop(std::int32_t id, std::int64_t fade) {
    const auto it = sounds_.find(id);
    if (it == sounds_.end()) return false;
    ScriptSound& s = it->second;
    if (fade <= 0) {
        events_.push_back({id, s.sound, true});
        sounds_.erase(it);
        return true;
    }
    if (s.stopping && s.volume.left() <= fade) return true;
    s.volume.go(sim::Fixed(), fade);
    s.stopping = true;
    ++s.volume_changes;
    return true;
}

void ScriptSounds::stop_channel(const std::string& channel, std::int64_t fade) {
    for (auto it = sounds_.begin(); it != sounds_.end();) {
        const auto next = std::next(it);
        if (it->second.channel == channel) stop(it->first, fade);
        it = next;
    }
}

void ScriptSounds::stop_all(std::int64_t fade) {
    for (auto it = sounds_.begin(); it != sounds_.end();) {
        const auto next = std::next(it);
        stop(it->first, fade);
        it = next;
    }
}

bool ScriptSounds::set_volume(std::int32_t id, sim::Fixed volume, std::int64_t over) {
    const auto it = sounds_.find(id);
    if (it == sounds_.end() || it->second.stopping) return false;
    it->second.volume.go(volume, over);
    ++it->second.volume_changes;
    return true;
}

bool ScriptSounds::set_pitch(std::int32_t id, sim::Fixed pitch) {
    const auto it = sounds_.find(id);
    if (it == sounds_.end() || pitch.raw() <= 0) return false;
    it->second.pitch = fair(pitch, kLeastPitch, kMostPitch);
    return true;
}

bool ScriptSounds::set_position(std::int32_t id, std::int64_t position) {
    const auto it = sounds_.find(id);
    if (it == sounds_.end() || position < 0) return false;
    ScriptSound& s = it->second;
    s.position = s.loop ? position % s.length : std::min(position, s.length);
    ++s.moves;
    return true;
}

template <typename F>
void ScriptSounds::change(PlayerMask players, const std::string& channel, const F& f) {
    players &= kAllPlayers;
    if (players == 0) return;
    PerPlayer<SoundChannel>& all = channels_[channel];
    if (players == kAllPlayers) {
        f(all.base());
        for (auto& [player, own] : all.own()) f(own);
        return;
    }
    for (int p = 0; p < kPlayers; ++p) {
        if (!(players & player_bit(p))) continue;
        SoundChannel c = all.of(p);
        f(c);
        all.set(player_bit(p), c);
    }
}

void ScriptSounds::set_channel_volume(PlayerMask players, const std::string& channel, sim::Fixed volume, std::int64_t over) {
    change(players, channel, [&](SoundChannel& c) { c.volume.go(volume, over); });
}

void ScriptSounds::set_channel_muted(PlayerMask players, const std::string& channel, bool muted) {
    change(players, channel, [&](SoundChannel& c) { c.muted = muted; });
}

void ScriptSounds::set_channel_paused(PlayerMask players, const std::string& channel, bool paused) {
    change(players, channel, [&](SoundChannel& c) { c.paused = paused; });
}

void ScriptSounds::reset_channels(PlayerMask players) {
    for (const auto& [name, all] : channels_) change(players, name, [](SoundChannel& c) { c = SoundChannel{}; });
}

const ScriptSound* ScriptSounds::sound(std::int32_t id) const {
    const auto it = sounds_.find(id);
    return it == sounds_.end() ? nullptr : &it->second;
}

SoundChannel ScriptSounds::channel(int player, const std::string& name) const {
    const auto it = channels_.find(name);
    return it == channels_.end() ? SoundChannel{} : it->second.of(player);
}

bool ScriptSounds::held(const ScriptSound& s) const {
    const auto it = channels_.find(s.channel);
    if (it == channels_.end() || s.players == 0) return false;
    for (int p = 0; p < kPlayers; ++p)
        if ((s.players & player_bit(p)) && !it->second.of(p).paused) return false;
    return true;
}

std::int64_t ScriptSounds::length(const std::string& sound, int variation) {
    return variation >= 0 && variation < source_.variations(sound) ? fair_time(source_.length(sound, variation)) : 0;
}

void ScriptSounds::advance(std::int64_t real_time) {
    const std::int64_t dt = std::clamp<std::int64_t>(real_time, 0, 60 * kSoundSecond);
    for (auto& [name, all] : channels_) {
        all.base().volume.advance(dt);
        for (auto& [player, own] : all.own()) own.volume.advance(dt);
    }
    for (auto it = sounds_.begin(); it != sounds_.end();) {
        ScriptSound& s = it->second;
        if (s.fresh) {
            s.fresh = false;
            ++it;
            continue;
        }
        s.volume.advance(dt);
        if (!held(s)) s.position += dt * s.pitch.raw() / kFull;
        const bool stopped = s.stopping && s.volume.left() == 0;
        if (s.loop) s.position %= s.length;
        if (!stopped && (s.loop || s.position < s.length)) {
            ++it;
            continue;
        }
        events_.push_back({s.id, s.sound, stopped});
        it = sounds_.erase(it);
    }
}

bool ScriptSounds::next_event(SoundEvent& out) {
    if (events_.empty()) return false;
    out = std::move(events_.front());
    events_.pop_front();
    return true;
}

void ScriptSounds::write(script::StateWriter& w) const {
    w.u32(kStateVersion);
    w.i32(next_id_);
    w.i32(last_);
    w.u64(rng_.state());
    w.count(sounds_.size());
    for (const auto& [id, s] : sounds_) StateIo::put(w, s);
    StateIo::put(w, channels_);
    StateIo::put(w, std::vector<SoundEvent>(events_.begin(), events_.end()));
}

bool ScriptSounds::read(script::StateReader& r) {
    if (r.u32() != kStateVersion) r.reject();
    const std::int32_t next = r.i32(), last = r.i32();
    const std::uint64_t state = r.u64();
    std::vector<ScriptSound> sounds;
    Channels channels;
    std::vector<SoundEvent> events;
    StateIo::get(r, sounds);
    StateIo::get(r, channels);
    StateIo::get(r, events);
    std::map<std::int32_t, ScriptSound> all;
    for (ScriptSound& s : sounds) {
        if (s.id < 1 || s.id >= next || s.length < 0 || s.length > kLongest || s.position < 0 || s.position > s.length || (s.loop && s.length == 0) ||
            !sane(s.volume) || s.pitch.raw() < kLeastPitch || s.pitch.raw() > kMostPitch)
            r.reject();
        const std::int32_t id = s.id;
        if (!all.emplace(id, std::move(s)).second) r.reject();
    }
    for (const auto& [name, c] : channels) {
        if (!sane(c.base().volume)) r.reject();
        for (const auto& [player, own] : c.own())
            if (!sane(own.volume)) r.reject();
    }
    if (next < 1 || last < 0 || last >= next || state == 0) r.reject();
    if (!r.ok()) return false;
    next_id_ = next;
    last_ = last;
    rng_ = sim::Rng(state);
    sounds_ = std::move(all);
    channels_ = std::move(channels);
    events_.assign(events.begin(), events.end());
    return true;
}

std::vector<std::uint8_t> ScriptSounds::save() const {
    script::StateWriter w;
    write(w);
    return w.finish(script::StateKind::Sounds, {});
}

bool ScriptSounds::restore(const std::vector<std::uint8_t>& bytes, std::string& error) {
    script::StateReader r;
    if (!r.open(bytes, script::StateKind::Sounds, {}, error)) return false;
    if (read(r)) return true;
    error = "script sound state is damaged";
    return false;
}

}
