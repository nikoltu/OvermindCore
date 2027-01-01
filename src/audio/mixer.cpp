#include "omc/audio/mixer.hpp"
#include "omc/platform/file.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <stdexcept>

namespace omc::audio {

namespace {

bool edges_old() {
    const char* v = std::getenv("OMC_AUDIO_EDGE_OLD");
    return v && *v && *v != '0';
}

bool voices_old() {
    const char* v = std::getenv("OMC_MIXER_VOICES_OLD");
    return v && *v && *v != '0';
}

constexpr std::uint64_t kTrailSeconds = 2;
constexpr double kUnheard = 1.0 / 131072.0;

bool silent_old() {
    const char* v = std::getenv("OMC_MIXER_SILENT_OLD");
    return v && *v && *v != '0';
}

double clean_gain(float g) { return std::isfinite(g) && g > 0.0f ? static_cast<double>(g) : 0.0; }

}

HouseSound& house_sound() {
    static HouseSound house;
    return house;
}

Mixer::Mixer(std::uint32_t out_rate, int out_channels)
    : out_rate_(out_rate), out_channels_(out_channels), edge_ms_(edges_old() ? 0 : kEdgeMs), keep_finished_(voices_old()), mix_unheard_(silent_old()) {
    if (out_rate_ == 0) throw std::runtime_error("audio::Mixer: out_rate must be non-zero");
    if (out_channels_ != 1 && out_channels_ != 2)
        throw std::runtime_error("audio::Mixer: out_channels must be 1 or 2");
}

void Mixer::set_out_rate(std::uint32_t rate) {
    echo_.set_rate(rate);
    if (rate == 0) throw std::runtime_error("audio::Mixer: out_rate must be non-zero");
    out_rate_ = rate;
}

Mixer::Slot* Mixer::find(int id) {
    const auto it = std::lower_bound(voices_.begin(), voices_.end(), id, [](const Slot& s, int want) { return s.id < want; });
    return it != voices_.end() && it->id == id ? &*it : nullptr;
}

std::size_t Mixer::free_finished() {
    if (keep_finished_) return 0;
    const auto gone = [](const Slot& s) { return !s.voice.active && !s.edge.releasing && (s.edge.ended || !s.voice.hold); };
    const auto end = std::remove_if(voices_.begin(), voices_.end(), gone);
    const std::size_t freed = std::size_t(voices_.end() - end);
    voices_.erase(end, voices_.end());
    return freed;
}

int Mixer::add_voice(const Voice& v) {
    free_finished();
    Slot s;
    s.id = next_id_++;
    s.voice = v;
    s.edge.gain = Ramp{static_cast<double>(v.gain), static_cast<double>(v.gain), 0, 0};
    voices_.push_back(std::move(s));
    return next_id_ - 1;
}

void Mixer::replace_voice(int id, const Voice& v) {
    Slot* s = find(id);
    if (!s) return;
    s->voice = v;
    for (Trail& t : trails_)
        if (t.id == id) t.open = false;
    Edge e;
    e.gain = Ramp{static_cast<double>(v.gain), static_cast<double>(v.gain), 0, 0};
    if (v.cursor > 0.0) {
        e.level = Ramp{0.0, 0.0, 0, 0};
        e.level.go(1.0, frames_of(edge_ms_));
    }
    s->edge = e;
}

void Mixer::set_voice_frames(int id, std::size_t frames) {
    if (Slot* s = find(id)) s->voice.frame_count = frames;
}

bool Mixer::is_quiet(int id) const {
    const Slot* s = find(id);
    return !s || (!s->voice.active && !s->edge.releasing);
}

std::optional<double> Mixer::voice_seconds(int id, std::uint64_t frame) const {
    const auto it = std::lower_bound(trails_.begin(), trails_.end(), id, [](const Trail& t, int want) { return t.id < want; });
    if (it == trails_.end() || it->id != id) {
        const Voice* v = voice(id);
        const std::uint32_t rate = v ? (v->file_rate ? v->file_rate : v->src_rate) : 0;
        if (rate) return v->cursor / double(rate);
        return v && v->feed ? std::optional<double>(0.0) : std::nullopt;
    }
    const Stretch* part = &it->parts.front();
    for (const Stretch& p : it->parts)
        if (p.out <= frame) part = &p;
    double cursor = part->cursor;
    if (frame > part->out) cursor += part->step * double(std::min(frame - part->out, part->frames));
    if (it->turn > 0.0) cursor = std::fmod(cursor, it->turn);
    return cursor / it->rate;
}

bool Mixer::was_heard(int id) const {
    const Slot* s = find(id);
    return s && s->edge.heard;
}

std::optional<double> Mixer::seconds_left(int id) const {
    const Voice* v = voice(id);
    if (!v || !v->samples || !v->src_rate || v->loop) return std::nullopt;
    return std::max(0.0, double(v->frame_count) - v->cursor) / (double(v->src_rate) * v->pitch);
}

void Mixer::trace(const Slot& slot, double cursor, double step, std::size_t at, std::size_t frames) {
    if (frames == 0) return;
    const Voice& v = slot.voice;
    auto it = std::lower_bound(trails_.begin(), trails_.end(), slot.id, [](const Trail& t, int want) { return t.id < want; });
    if (it == trails_.end() || it->id != slot.id) it = trails_.insert(it, Trail{slot.id, 0.0, 0.0, false, {}});
    const std::uint64_t out = mixed_ + at;
    it->rate = double(v.file_rate ? v.file_rate : v.src_rate);
    it->turn = v.loop ? double(v.frame_count) : 0.0;
    std::vector<Stretch>& parts = it->parts;
    if (it->open && !parts.empty() && parts.back().step == step && parts.back().out + parts.back().frames == out) parts.back().frames += frames;
    else parts.push_back(Stretch{out, frames, cursor, step});
    it->open = true;
}

void Mixer::drop_trails() {
    const std::uint64_t keep = std::uint64_t(out_rate_) * kTrailSeconds;
    const auto old = [&](const Stretch& p) { return p.out + p.frames + keep < mixed_; };
    trails_.erase(std::remove_if(trails_.begin(), trails_.end(),
                                 [&](Trail& t) {
                                     std::size_t gone = 0;
                                     while (gone + 1 < t.parts.size() && old(t.parts[gone])) ++gone;
                                     t.parts.erase(t.parts.begin(), t.parts.begin() + std::ptrdiff_t(gone));
                                     return old(t.parts.back()) && !find(t.id);
                                 }),
                  trails_.end());
}

void Mixer::keep(int id) {
    if (Slot* s = find(id)) s->voice.hold = true;
}

void Mixer::release(int id) {
    if (Slot* s = find(id)) s->voice.hold = false;
}

void Mixer::stop(int id, std::uint32_t fade_ms, bool equal_power) {
    Slot* s = find(id);
    if (!s) return;
    Edge& e = s->edge;
    const std::uint64_t frames = frames_of(std::max(fade_ms, edge_ms_));
    if (!s->voice.active) {
        if (e.releasing && e.level.left() > frames) e.level.go(0.0, frames, equal_power);
        return;
    }
    s->voice.active = false;
    e.releasing = e.heard && !e.stalled && frames > 0;
    e.level.go(0.0, e.releasing ? frames : 0, equal_power);
}

void Mixer::stop_all(int keep_bus, std::uint32_t fade_ms, bool equal_power) {
    for (const Slot& s : voices_)
        if (keep_bus < 0 || s.voice.bus != keep_bus) stop(s.id, fade_ms, equal_power);
}

bool Mixer::any_sounding() const {
    return std::any_of(voices_.begin(), voices_.end(), [](const Slot& s) { return s.voice.active || s.edge.releasing; });
}

void Mixer::start(int id, std::uint32_t fade_ms) {
    Slot* s = find(id);
    if (!s || s->voice.active) return;
    s->voice.active = true;
    Edge& e = s->edge;
    e.releasing = false;
    e.ended = false;
    e.level.go(1.0, s->voice.cursor > 0.0 ? frames_of(std::max(fade_ms, edge_ms_)) : 0);
}

void Mixer::set_voice_gain(int id, float gain, std::uint32_t fade_ms, bool equal_power) {
    Slot* s = find(id);
    if (!s) return;
    Edge& e = s->edge;
    const double next = clean_gain(gain);
    const std::uint64_t frames = frames_of(e.heard ? std::max(fade_ms, edge_ms_) : fade_ms);
    if (e.gain.to == next && e.gain.left() <= frames) return;
    s->voice.gain = static_cast<float>(next);
    e.gain.go(next, frames, equal_power);
}

int Mixer::bus(const std::string& name) {
    for (std::size_t i = 0; i < buses_.size(); ++i)
        if (buses_[i].name == name) return static_cast<int>(i);
    buses_.push_back(Bus{name, Ramp{}, Ramp{}, Ramp{}, false});
    return static_cast<int>(buses_.size()) - 1;
}

bool Mixer::sounding(int bus) const {
    for (const Slot& s : voices_)
        if (s.voice.bus == bus && s.edge.heard && (s.voice.active || s.edge.releasing)) return true;
    return false;
}

void Mixer::turn(Ramp& ramp, int bus, float gain, std::uint32_t fade_ms) {
    const double next = clean_gain(gain);
    const std::uint64_t frames = frames_of(sounding(bus) ? std::max(fade_ms, edge_ms_) : fade_ms);
    if (ramp.to == next && ramp.left() <= frames) return;
    ramp.go(next, frames);
}

void Mixer::set_bus_gain(int bus, float gain, std::uint32_t fade_ms) {
    if (bus >= 0 && bus < static_cast<int>(buses_.size())) turn(buses_[static_cast<std::size_t>(bus)].gain, bus, gain, fade_ms);
}

void Mixer::set_bus_level(int bus, float level, std::uint32_t fade_ms) {
    if (bus >= 0 && bus < static_cast<int>(buses_.size())) turn(buses_[static_cast<std::size_t>(bus)].level, bus, level, fade_ms);
}

void Mixer::set_bus_paused(int bus, bool paused) {
    if (bus < 0 || bus >= static_cast<int>(buses_.size())) return;
    Bus& b = buses_[static_cast<std::size_t>(bus)];
    if (b.paused == paused) return;
    b.paused = paused;
    b.open.go(paused ? 0.0 : 1.0, sounding(bus) ? frames_of(edge_ms_) : 0);
}

bool Mixer::bus_paused(int bus) const {
    return bus >= 0 && bus < static_cast<int>(buses_.size()) && buses_[static_cast<std::size_t>(bus)].paused;
}

void Mixer::set_voice_pitch(int id, double pitch) {
    Slot* s = find(id);
    if (s && std::isfinite(pitch) && pitch > 0.0) s->voice.pitch = pitch;
}

float Mixer::bus_gain(int bus) const {
    if (bus < 0 || bus >= static_cast<int>(buses_.size())) return 1.0f;
    return static_cast<float>(buses_[static_cast<std::size_t>(bus)].gain.to);
}

float Mixer::bus_loudness(int bus) const {
    if (bus < 0 || bus >= static_cast<int>(buses_.size())) return 1.0f;
    const Bus& b = buses_[static_cast<std::size_t>(bus)];
    return b.paused ? 0.0f : static_cast<float>(b.gain.at(0) * b.level.at(0));
}

float Mixer::loudness(int id) const {
    const Slot* s = find(id);
    if (!s) return 0.0f;
    const Ramp& own = s->edge.gain;
    return static_cast<float>(std::max(own.at(0), own.to)) * bus_loudness(s->voice.bus);
}

bool Mixer::is_active(int id) const {
    const Slot* s = find(id);
    return s && s->voice.active;
}

const Voice* Mixer::voice(int id) const {
    const Slot* s = find(id);
    return s ? &s->voice : nullptr;
}

namespace {

std::int16_t clamp_i16(double x) {
    double r = (x >= 0.0) ? std::floor(x + 0.5) : std::ceil(x - 0.5);
    if (r > 32767.0) r = 32767.0;
    if (r < -32768.0) r = -32768.0;
    return static_cast<std::int16_t>(r);
}

}

void Mixer::set_bus_dry(int bus, bool dry) {
    if (bus >= 0 && bus < static_cast<int>(buses_.size())) buses_[static_cast<std::size_t>(bus)].dry = dry;
}

void Mixer::finish(Slot& slot, std::size_t at, double step) {
    slot.voice.active = false;
    Edge& e = slot.edge;
    e.releasing = false;
    e.ended = true;
    e.end_at = at;
    e.end_mix = mixed_;
    e.rest = std::max(0.0, slot.voice.cursor - static_cast<double>(slot.voice.frame_count)) / step;
}

bool Mixer::ready(Slot& slot, std::size_t frames, std::size_t& first) {
    Voice& v = slot.voice;
    Edge& e = slot.edge;
    if (v.feed && !v.samples) {
        const PcmFeed::State state = v.feed->state.load();
        if (state == PcmFeed::State::Failed) {
            v.active = e.releasing = false;
            e.ended = true;
            stop(v.over, v.over_ms, true);
            return false;
        }
        if (state == PcmFeed::State::Waiting) return false;
        const PcmClip& clip = *v.feed->clip;
        if (clip.empty()) return false;
        v.samples = clip.samples.data();
        v.frame_count = clip.frames();
        v.channels = clip.channels;
        v.src_rate = v.file_rate = clip.rate ? clip.rate : 44100;
        if (v.feed->variant > 0 && v.feed->variant < v.variant_gain.size()) {
            v.gain = v.variant_gain[v.feed->variant];
            e.gain = Ramp{static_cast<double>(v.gain), static_cast<double>(v.gain), 0, 0};
        }
    }
    if (v.samples == nullptr || v.frame_count == 0 || v.channels < 1) return false;
    const double step = static_cast<double>(v.src_rate) / static_cast<double>(out_rate_) * v.pitch;
    if (v.feed) {
        const PcmFeed::State state = v.feed->state.load();
        const std::size_t have = v.feed->ready.load();
        if (state == PcmFeed::State::Whole) {
            v.frame_count = std::min(v.frame_count, have);
            v.feed.reset();
        } else {
            const double left = (static_cast<double>(have) - v.cursor) / step - 1.0;
            const std::uint64_t edge = frames_of(edge_ms_);
            const double needs = static_cast<double>(frames + edge);
            if (have < v.frame_count && left < needs) {
                if (e.stalled || !e.heard || left < static_cast<double>(edge) + 1.0) return false;
                e.stalled = true;
                e.level.go(0.0, edge);
                return true;
            }
        }
        if (e.stalled) {
            e.stalled = false;
            if (v.active) e.level.go(1.0, frames_of(edge_ms_));
        }
    } else if (e.stalled) {
        e.stalled = false;
        if (v.active) e.level.go(1.0, frames_of(edge_ms_));
    }
    if (v.after >= 0) {
        const Slot* before = find(v.after);
        if (before && before->voice.active) return false;
        if (before && before->edge.ended && before->edge.end_mix == mixed_) {
            first = std::min(before->edge.end_at, frames);
            v.cursor += before->edge.rest * step;
        }
        v.after = -1;
    }
    if (!e.heard) {
        if (const std::optional<double> left = v.over >= 0 && is_active(v.over) ? seconds_left(v.over) : std::nullopt) {
            const std::uint32_t most = static_cast<std::uint32_t>(std::min(*left * 1000.0, 86400000.0));
            v.over_ms = std::min(v.over_ms, most);
            v.fade_in_ms = std::min(v.fade_in_ms, most);
        }
        if (v.fade_in_ms > 0) {
            e.level = Ramp{0.0, 0.0, 0, 0};
            e.level.go(1.0, frames_of(v.fade_in_ms), true);
        }
        stop(v.over, v.over_ms, true);
        v.over = -1;
    }
    return true;
}

void Mixer::pass(Slot& slot, double step, std::size_t frames) {
    Voice& v = slot.voice;
    const double all = static_cast<double>(v.frame_count), began = v.cursor;
    std::size_t done = frames;
    if (!v.loop) {
        const double left = std::ceil(std::max(0.0, all - v.cursor) / step);
        if (left < static_cast<double>(frames)) done = static_cast<std::size_t>(left);
    }
    v.cursor += step * static_cast<double>(done);
    if (v.loop) v.cursor = std::fmod(v.cursor, all);
    trace(slot, began, step, 0, done);
    if (done < frames) finish(slot, done, step);
}

void Mixer::mix(std::int16_t* out, std::size_t out_frames) {
    const int oc = out_channels_;
    std::vector<double> acc(out_frames * static_cast<std::size_t>(oc), 0.0);

    const bool echoing = echo_.sounding();
    std::vector<double> sent(echoing ? acc.size() : 0, 0.0);

    for (Slot& slot : voices_) {
        Voice& v = slot.voice;
        Edge& e = slot.edge;
        if (!v.active && !e.releasing) continue;
        std::size_t first = 0;
        const Bus* bus = v.bus >= 0 && v.bus < static_cast<int>(buses_.size()) ? &buses_[static_cast<std::size_t>(v.bus)] : nullptr;
        if (bus && bus->paused && bus->open.settled()) {
            e.releasing = false;
            e.gain.advance(out_frames);
            continue;
        }
        if (!ready(slot, out_frames, first)) {
            e.releasing = false;
            e.gain.advance(out_frames);
            continue;
        }
        std::vector<double>& to = echoing && !(bus && bus->dry) ? sent : acc;
        const bool steady = e.level.settled() && e.gain.settled() && (!bus || (bus->gain.settled() && bus->level.settled() && bus->open.settled()));
        const auto gain_at = [&](std::size_t f) {
            const double own = e.level.at(f) * e.gain.at(f);
            return bus ? own * bus->gain.at(f) * bus->level.at(f) * bus->open.at(f) : own;
        };

        const double step = static_cast<double>(v.src_rate) / static_cast<double>(out_rate_) * v.pitch;
        double g = gain_at(0);
        if (out_frames > 0) e.heard = true;
        if (steady && g <= kUnheard && first == 0 && !e.stalled && !mix_unheard_) {
            pass(slot, step, out_frames);
            continue;
        }
        const double pan = v.pan < -1.0f ? -1.0 : (v.pan > 1.0f ? 1.0 : static_cast<double>(v.pan));
        const double theta = (pan + 1.0) * 0.78539816339744831;
        const double gl = std::cos(theta) * 1.4142135623730951, gr = std::sin(theta) * 1.4142135623730951;
        const std::size_t fc = v.frame_count;
        const int sc = v.channels;

        const double began = v.cursor;
        std::size_t done = 0;
        for (std::size_t f = first; f < out_frames; ++f) {
            if (v.cursor >= static_cast<double>(fc)) {
                if (v.loop) {
                    v.cursor = std::fmod(v.cursor, static_cast<double>(fc));
                } else {
                    finish(slot, f, step);
                    break;
                }
            }
            if (!steady) {
                if ((e.releasing || e.stalled) && f >= e.level.left()) break;
                if (bus && bus->paused && f >= bus->open.left()) break;
                g = gain_at(f);
            }

            const std::size_t i0 = static_cast<std::size_t>(v.cursor);
            const double frac = v.cursor - static_cast<double>(i0);
            std::size_t i1 = i0 + 1;
            if (i1 >= fc) i1 = v.loop ? 0 : i0;

            auto interp = [&](int c) -> double {
                const double a = static_cast<double>(v.samples[i0 * static_cast<std::size_t>(sc) + c]);
                const double b = static_cast<double>(v.samples[i1 * static_cast<std::size_t>(sc) + c]);
                return a + (b - a) * frac;
            };

            const std::size_t base = f * static_cast<std::size_t>(oc);
            if (sc == oc) {
                if (oc == 2) {
                    to[base] += interp(0) * g * gl;
                    to[base + 1] += interp(1) * g * gr;
                } else {
                    for (int c = 0; c < oc; ++c) to[base + static_cast<std::size_t>(c)] += interp(c) * g;
                }
            } else if (sc == 1 && oc == 2) {
                const double s = interp(0) * g;
                to[base] += s * gl;
                to[base + 1] += s * gr;
            } else if (sc == 2 && oc == 1) {
                to[base] += (interp(0) + interp(1)) * 0.5 * g;
            } else {
                const double s = interp(0) * g;
                for (int c = 0; c < oc; ++c) to[base + static_cast<std::size_t>(c)] += s;
            }

            v.cursor += step;
            ++done;
        }
        trace(slot, began, step, first, done);
        e.level.advance(out_frames);
        e.gain.advance(out_frames);
        if (e.level.settled()) e.releasing = false;
    }
    for (Bus& b : buses_) {
        b.gain.advance(out_frames);
        b.level.advance(out_frames);
        b.open.advance(out_frames);
    }

    if (echoing) {
        for (std::size_t i = 0; i < acc.size(); ++i) acc[i] += sent[i];
        echo_.add(sent, acc, out_frames, oc);
    }

    if (const double level = house_sound().level(); level != house_.to) house_.go(level, frames_of(kHouseMs));
    if (!house_.settled() || house_.to != 1.0)
        for (std::size_t i = 0; i < acc.size(); ++i) acc[i] *= house_.at(i / static_cast<std::size_t>(oc));
    house_.advance(out_frames);
    for (std::size_t i = 0; i < acc.size(); ++i) out[i] = clamp_i16(acc[i]);
    mixed_ += out_frames;
    drop_trails();
}

namespace {

void put_le16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
}

void put_le32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v));
    out.push_back(static_cast<std::uint8_t>(v >> 8));
    out.push_back(static_cast<std::uint8_t>(v >> 16));
    out.push_back(static_cast<std::uint8_t>(v >> 24));
}

void put_tag(std::vector<std::uint8_t>& out, const char tag[4]) {
    out.insert(out.end(), tag, tag + 4);
}

bool tag_is(const std::vector<std::uint8_t>& d, std::size_t off, const char tag[4]) {
    return d[off] == static_cast<std::uint8_t>(tag[0]) && d[off + 1] == static_cast<std::uint8_t>(tag[1]) &&
           d[off + 2] == static_cast<std::uint8_t>(tag[2]) && d[off + 3] == static_cast<std::uint8_t>(tag[3]);
}

}

void write_wav(const std::string& path, const std::vector<std::int16_t>& pcm,
               std::uint32_t rate, int channels) {
    if (channels != 1 && channels != 2)
        throw std::runtime_error("audio::write_wav: channels must be 1 or 2");
    if (pcm.size() % static_cast<std::size_t>(channels) != 0)
        throw std::runtime_error("audio::write_wav: sample count not a whole number of frames");

    const std::uint32_t data_bytes = static_cast<std::uint32_t>(pcm.size() * sizeof(std::int16_t));
    const std::uint16_t block_align = static_cast<std::uint16_t>(channels * 2);
    const std::uint32_t byte_rate = rate * block_align;

    std::vector<std::uint8_t> buf;
    buf.reserve(44 + data_bytes);
    put_tag(buf, "RIFF");
    put_le32(buf, 36 + data_bytes);
    put_tag(buf, "WAVE");
    put_tag(buf, "fmt ");
    put_le32(buf, 16);
    put_le16(buf, 1);
    put_le16(buf, static_cast<std::uint16_t>(channels));
    put_le32(buf, rate);
    put_le32(buf, byte_rate);
    put_le16(buf, block_align);
    put_le16(buf, 16);
    put_tag(buf, "data");
    put_le32(buf, data_bytes);
    for (std::int16_t s : pcm) put_le16(buf, static_cast<std::uint16_t>(s));

    std::ofstream f(omc::platform::u8path(path), std::ios::binary);
    if (!f) throw std::runtime_error("audio::write_wav: cannot open " + path);
    f.write(reinterpret_cast<const char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    if (!f) throw std::runtime_error("audio::write_wav: write failed for " + path);
}

WavData read_wav(const std::string& path) {
    std::ifstream f(omc::platform::u8path(path), std::ios::binary);
    if (!f) throw std::runtime_error("audio::read_wav: cannot open " + path);
    std::vector<std::uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (d.size() < 12 || !tag_is(d, 0, "RIFF") || !tag_is(d, 8, "WAVE"))
        throw std::runtime_error("audio::read_wav: not a RIFF/WAVE file: " + path);
    WavData out;
    if (!decode_wav(d, out))
        throw std::runtime_error("audio::read_wav: unsupported format (16-bit PCM or IMA ADPCM only): " + path);
    return out;
}

static const std::int16_t kImaStep[89] = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,    25,    28,
    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,    88,    97,    107,   118,
    130,   143,   157,   173,   190,   209,   230,   253,   279,   307,   337,   371,   408,   449,   494,
    544,   598,   658,   724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
    2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,
    9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
static const int kImaIndex[16] = {-1, -1, -1, -1, 2, 4, 6, 8, -1, -1, -1, -1, 2, 4, 6, 8};

bool decode_wav(const std::vector<std::uint8_t>& d, WavData& out) {
    out = WavData{};
    auto le16 = [&](std::size_t o) { return std::uint16_t(d[o] | (d[o + 1] << 8)); };
    auto le32 = [&](std::size_t o) {
        return std::uint32_t(d[o]) | (std::uint32_t(d[o + 1]) << 8) | (std::uint32_t(d[o + 2]) << 16) |
               (std::uint32_t(d[o + 3]) << 24);
    };
    auto tag = [&](std::size_t o, const char* t) {
        return o + 4 <= d.size() && d[o] == std::uint8_t(t[0]) && d[o + 1] == std::uint8_t(t[1]) &&
               d[o + 2] == std::uint8_t(t[2]) && d[o + 3] == std::uint8_t(t[3]);
    };
    if (d.size() < 12 || !tag(0, "RIFF") || !tag(8, "WAVE")) return false;
    std::uint16_t fmt_tag = 0, bits = 0, block_align = 0, spb = 0;
    std::uint32_t fact = 0;
    bool have_fmt = false, have_fact = false;
    std::size_t data_at = 0, data_len = 0;
    std::size_t p = 12;
    while (p + 8 <= d.size()) {
        const std::uint32_t csize = le32(p + 4);
        const std::size_t body = p + 8;
        if (body + csize > d.size()) break;
        if (tag(p, "fmt ") && csize >= 16) {
            fmt_tag = le16(body);
            out.channels = int(le16(body + 2));
            out.rate = le32(body + 4);
            block_align = le16(body + 12);
            bits = le16(body + 14);
            if (csize >= 20) spb = le16(body + 18);
            have_fmt = true;
        } else if (tag(p, "fact") && csize >= 4) {
            fact = le32(body);
            have_fact = true;
        } else if (tag(p, "data")) {
            data_at = body;
            data_len = csize;
        }
        p = body + csize + (csize & 1u);
    }
    if (!have_fmt || data_at == 0 || out.channels < 1) {
        out = WavData{};
        return false;
    }
    const int ch = out.channels;
    if (fmt_tag == 1 && bits == 16) {
        const std::size_t n = data_len / 2;
        out.samples.resize(n);
        for (std::size_t i = 0; i < n; ++i) out.samples[i] = std::int16_t(le16(data_at + i * 2));
        return true;
    }
    if (fmt_tag == 0x11 && bits == 4 && block_align >= std::uint16_t(4 * ch)) {
        const std::size_t hdr = std::size_t(4 * ch);
        const std::size_t per_block = spb ? spb : 1 + (std::size_t(block_align) - hdr) * 2 / std::size_t(ch);
        const std::size_t blocks = data_len / block_align;
        out.samples.reserve(blocks * per_block * std::size_t(ch));
        std::vector<int> pred(static_cast<std::size_t>(ch)), index(static_cast<std::size_t>(ch));
        std::vector<std::vector<std::int16_t>> chan(static_cast<std::size_t>(ch));
        for (std::size_t b = 0; b < blocks; ++b) {
            const std::size_t base = data_at + b * block_align;
            for (int c = 0; c < ch; ++c) {
                pred[std::size_t(c)] = std::int16_t(le16(base + std::size_t(4 * c)));
                int ix = d[base + std::size_t(4 * c) + 2];
                index[std::size_t(c)] = ix > 88 ? 88 : ix;
                chan[std::size_t(c)].assign(1, std::int16_t(pred[std::size_t(c)]));
            }
            const std::size_t nibbles = (per_block - 1) * std::size_t(ch);
            for (std::size_t k = 0; k < nibbles; ++k) {
                const std::size_t byte = base + hdr + (k >> 1);
                if (byte >= base + block_align) break;
                const int code = (k & 1) ? (d[byte] >> 4) & 0x0F : d[byte] & 0x0F;
                const std::size_t c = ch == 1 ? 0 : (k / 8) % std::size_t(ch);
                const int step = kImaStep[index[c]];
                int diff = step >> 3;
                if (code & 4) diff += step;
                if (code & 2) diff += step >> 1;
                if (code & 1) diff += step >> 2;
                int v = (code & 8) ? pred[c] - diff : pred[c] + diff;
                v = v < -32768 ? -32768 : (v > 32767 ? 32767 : v);
                pred[c] = v;
                int ni = index[c] + kImaIndex[code];
                index[c] = ni < 0 ? 0 : (ni > 88 ? 88 : ni);
                chan[c].push_back(std::int16_t(v));
            }
            std::size_t frames = chan[0].size();
            for (const auto& cv : chan) frames = cv.size() < frames ? cv.size() : frames;
            for (std::size_t f = 0; f < frames; ++f)
                for (int c = 0; c < ch; ++c) out.samples.push_back(chan[std::size_t(c)][f]);
        }
        if (have_fact && std::size_t(fact) * std::size_t(ch) < out.samples.size())
            out.samples.resize(std::size_t(fact) * std::size_t(ch));
        return true;
    }
    out = WavData{};
    return false;
}

}
