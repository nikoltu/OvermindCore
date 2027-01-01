#include "omc/app/script_sound_player.hpp"

#include <algorithm>
#include <cmath>

namespace omc::app {

using campaign::kSoundSecond;
using campaign::ScriptSound;

namespace {

constexpr double kDrift = 0.5;
constexpr float kSilent = 0.001f, kHeardStep = 0.02f;
constexpr std::uint32_t kReachMs = 100;
constexpr std::int64_t kTail = kSoundSecond / 4;

std::uint32_t ms(std::int64_t t) { return std::uint32_t(std::min<std::int64_t>((t + 999) / 1000, 86400000)); }

double cursor_of(const ScriptSound& s, const audio::PcmClip& c) { return double(s.position) / double(kSoundSecond) * double(c.rate); }

}

const audio::PcmClip* ScriptSoundPlayer::Track::clip() const {
    if (!from.feed) return from.clip.get();
    const audio::PcmFeed::State state = from.feed->state.load();
    return state == audio::PcmFeed::State::Waiting || state == audio::PcmFeed::State::Failed ? nullptr : from.feed->clip.get();
}

bool ScriptSoundPlayer::Track::failed() const {
    if (from.feed) return from.feed->state.load() == audio::PcmFeed::State::Failed;
    return from.empty() || from.clip->rate == 0;
}

float ScriptSoundPlayer::loudness(const campaign::ScriptSounds& sounds, const ScriptSound& s, const Track& t) const {
    const campaign::SoundNoise* n = sounds.noise(s.id);
    if (!n) return t.own_gain;
    return n->silent() ? 0.0f : t.own_gain * (host_.reach ? host_.reach(s, *n) : 1.0f);
}

bool ScriptSoundPlayer::pinned(const campaign::ScriptSounds& sounds, const ScriptSound& s) const {
    return s.waited || s.channel == "Dialogue" || sounds.channel(player_, s.channel).paused;
}

void ScriptSoundPlayer::begin(audio::Mixer& mixer, const ScriptSound& s, Track& t, bool only_free) const {
    const audio::PcmClip* clip = t.clip();
    if (!clip && t.first > 0) return;
    t.moves = s.moves;
    t.volume_changes = s.volume_changes;
    t.pitch = s.pitch.to_double();
    audio::Voice v;
    if (t.from.feed) {
        v.owner = t.from.feed->clip;
        v.feed = t.from.feed;
    } else {
        v.owner = t.from.clip;
        v.samples = clip->samples.data();
        v.frame_count = clip->frames();
        v.src_rate = v.file_rate = clip->rate;
        v.channels = clip->channels;
    }
    const bool late = t.from.feed && s.position >= t.first && double(s.position - t.first) <= kDrift * double(kSoundSecond);
    if (clip) v.cursor = double(late ? t.first : s.position) / double(kSoundSecond) * double(clip->rate);
    v.loop = s.loop;
    v.hold = true;
    v.pitch = t.pitch;
    v.gain = t.gain * float(s.volume.now().to_double());
    if (!s.channel.empty()) v.bus = mixer.bus(s.channel);
    if (clip && v.cursor >= double(clip->frames())) {
        t.over = !s.loop;
        if (t.over) return;
        v.cursor = 0.0;
    }
    const float level = t.gain * float(s.volume.to.to_double()) * mixer.bus_loudness(v.bus);
    if (host_.admit && !host_.admit(mixer, s.sound, level, t.pinned, only_free)) {
        t.over = !s.loop;
        t.dropped = s.loop;
        return;
    }
    t.dropped = false;
    t.voice = mixer.add_voice(v);
    if (host_.enter) host_.enter(t.voice, s.sound, t.pinned);
    mixer.replace_voice(t.voice, v);
    if (s.volume.left() > 0) mixer.set_voice_gain(t.voice, t.gain * float(s.volume.to.to_double()), ms(s.volume.left()));
    if (!running_) mixer.stop(t.voice);
}

void ScriptSoundPlayer::end(audio::Mixer& mixer, Track& t) const {
    mixer.stop(t.voice);
    mixer.release(t.voice);
    t.voice = -1;
}

void ScriptSoundPlayer::update(const campaign::ScriptSounds& sounds, bool running) {
    if (!host_.mixer || !host_.clip) return;
    std::map<std::int32_t, Track> fresh;
    for (const auto& [id, s] : sounds.sounds()) {
        if (!(s.players & campaign::player_bit(player_)) || tracks_.count(id)) continue;
        Track t;
        t.from = host_.clip(s.sound, s.variation);
        t.over = t.failed();
        t.first = s.position;
        t.pinned = pinned(sounds, s);
        t.own_gain = t.gain = host_.gain ? host_.gain(s.sound, s.variation) : 1.0f;
        fresh.emplace(id, std::move(t));
    }
    host_.mixer([&](audio::Mixer& m) {
        for (const auto& [name, all] : sounds.channels()) {
            const campaign::SoundChannel now = all.of(player_);
            const int bus = m.bus(name);
            const auto [it, added] = channels_.try_emplace(name);
            Channel& c = it->second;
            const bool same = !added && c.volume.from == now.volume.from && c.volume.to == now.volume.to && c.volume.total == now.volume.total &&
                              c.volume.done <= now.volume.done && c.muted == now.muted;
            if (!same) {
                if (added || c.muted != now.muted || now.volume.left() == 0) m.set_bus_level(bus, now.muted ? 0.0f : float(now.volume.now().to_double()));
                if (!now.muted && now.volume.left() > 0) m.set_bus_level(bus, float(now.volume.to.to_double()), ms(now.volume.left()));
            }
            m.set_bus_paused(bus, now.paused);
            c = {now.volume, now.muted, now.paused};
        }
        for (auto it = channels_.begin(); it != channels_.end();) {
            if (sounds.channels().count(it->first)) {
                ++it;
                continue;
            }
            m.set_bus_level(m.bus(it->first), 1.0f);
            m.set_bus_paused(m.bus(it->first), false);
            it = channels_.erase(it);
        }
        for (auto it = tracks_.begin(); it != tracks_.end();) {
            Track& t = it->second;
            const ScriptSound* s = sounds.sound(it->first);
            if (s && (s->players & campaign::player_bit(player_))) {
                ++it;
                continue;
            }
            if (t.voice >= 0) {
                if (t.runs_out) m.release(t.voice);
                else end(m, t);
            }
            it = tracks_.erase(it);
        }
        if (running != running_) {
            running_ = running;
            for (auto& [id, t] : tracks_) {
                if (t.voice < 0 || t.over) continue;
                if (!running) m.stop(t.voice);
                else m.start(t.voice);
                if (running && host_.enter) host_.enter(t.voice, sounds.sound(id)->sound, t.pinned);
            }
        }
        for (auto& [id, t] : tracks_) {
            const ScriptSound& s = *sounds.sound(id);
            const bool moved = t.moves != s.moves;
            if (const bool now = pinned(sounds, s); now != t.pinned) {
                t.pinned = now;
                if (host_.pin && t.voice >= 0) host_.pin(t.voice, now);
            }
            if (sounds.noise(id) && !t.failed()) {
                const float now = loudness(sounds, s, t);
                if (now < kSilent) {
                    if (t.voice >= 0) end(m, t);
                    t.dropped = true;
                    continue;
                }
                const bool turn = std::fabs(now - t.gain) > kHeardStep * std::max(t.gain, kSilent);
                if (turn) t.gain = now;
                if (turn && t.voice >= 0) m.set_voice_gain(t.voice, t.gain * float(s.volume.to.to_double()), kReachMs);
            }
            if (t.over && !moved) continue;
            if (t.failed()) {
                t.over = true;
                continue;
            }
            const audio::PcmClip* clip = t.clip();
            if (t.dropped) {
                begin(m, s, t, !t.pinned);
                continue;
            }
            if (t.voice >= 0 && !moved) {
                const audio::Voice* v = m.voice(t.voice);
                if (!v || (running_ && !v->active)) {
                    t.dropped = s.loop && host_.admit && v;
                    t.over = !t.dropped;
                    if (v) m.release(t.voice);
                    t.voice = -1;
                    continue;
                }
                const double all = double(v->frame_count), away = clip ? std::fabs(v->cursor - cursor_of(s, *clip)) : 0.0;
                if (!clip || !v->samples || (s.loop ? std::min(away, std::fabs(all - away)) : away) <= kDrift * double(clip->rate)) {
                    if (t.volume_changes != s.volume_changes) m.set_voice_gain(t.voice, t.gain * float(s.volume.to.to_double()), ms(s.volume.left()));
                    if (t.pitch != s.pitch.to_double()) m.set_voice_pitch(t.voice, s.pitch.to_double());
                    t.volume_changes = s.volume_changes;
                    t.pitch = s.pitch.to_double();
                    continue;
                }
            }
            if (moved) t.first = s.position;
            if (t.voice >= 0) end(m, t);
            t.over = false;
            begin(m, s, t);
        }
        for (auto& [id, t] : fresh) {
            if (!t.over && sounds.noise(id)) t.gain = loudness(sounds, *sounds.sound(id), t);
            if (t.gain < kSilent && sounds.noise(id)) t.dropped = true;
            else if (!t.over) begin(m, *sounds.sound(id), t);
            tracks_.emplace(id, std::move(t));
        }
    });
    for (auto& [id, t] : tracks_) {
        const ScriptSound& s = *sounds.sound(id);
        t.runs_out = !s.loop && !s.stopping && s.length - s.position <= std::max<std::int64_t>(kTail, kTail * s.pitch.raw() / sim::Fixed::kOne);
    }
}

void ScriptSoundPlayer::silence() {
    if (host_.mixer && (!tracks_.empty() || !channels_.empty()))
        host_.mixer([&](audio::Mixer& m) {
            for (auto& [id, t] : tracks_)
                if (t.voice >= 0) end(m, t);
            for (const auto& [name, c] : channels_) {
                m.set_bus_level(m.bus(name), 1.0f);
                m.set_bus_paused(m.bus(name), false);
            }
        });
    tracks_.clear();
    channels_.clear();
}

int ScriptSoundPlayer::voice(std::int32_t id) const {
    const auto it = tracks_.find(id);
    return it == tracks_.end() ? -1 : it->second.voice;
}

}
