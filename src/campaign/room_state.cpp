#include "omc/campaign/room_state.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace omc::campaign {

namespace {

constexpr double kDaySeconds = 86400.0;
constexpr std::size_t kRoomChatKept = 16;
constexpr int kRoomTicksPerSecond = 16;

double eased(double tick, std::int64_t start, std::int64_t ticks) {
    if (ticks <= 0) return 1.0;
    const double t = std::clamp((tick - double(start)) / double(ticks), 0.0, 1.0);
    return t * t * (3.0 - 2.0 * t);
}

}

double ActorLook::level(double tick) const { return from + (to - from) * eased(tick, fade_tick, fade_ticks); }

void ActorLook::fade(double level_now, std::int64_t tick, std::int64_t ticks) {
    from = level(double(tick));
    to = level_now;
    fade_tick = tick;
    fade_ticks = ticks;
}

void ActorLook::turn(LookTarget target, std::int64_t tick, std::int64_t ticks) {
    target.start_tick = tick;
    target.ticks = targets.empty() ? 0 : ticks;
    targets.push_back(target);
}

bool look_point(const ActorLook& look, double tick, const LookPlace& place, float out[3]) {
    bool have = false;
    for (const LookTarget& t : look.targets) {
        float at[3] = {float(t.x), float(t.y), float(t.z)};
        if (!place(t, at)) continue;
        const float part = have ? float(eased(tick, t.start_tick, t.ticks)) : 1.0f;
        for (int c = 0; c < 3; ++c) out[c] = have ? out[c] + (at[c] - out[c]) * part : at[c];
        have = true;
    }
    return have;
}

double day_seconds(const std::string& text) {
    int h = 0, m = 0, s = 0;
    std::sscanf(text.c_str(), "%d:%d:%d", &h, &m, &s);
    return std::clamp(double(h) * 3600.0 + double(m) * 60.0 + double(s), 0.0, kDaySeconds - 1.0);
}

double RoomDay::at(double now) const {
    if (paused || length <= 0.0) return seconds;
    const double passed = std::max(0.0, now - double(tick)) / double(kRoomTicksPerSecond);
    return std::fmod(seconds + passed / length * kDaySeconds, kDaySeconds);
}

void RoomDay::move(double to, std::int64_t now) {
    seconds = to;
    tick = now;
}

std::string RoomDay::text(double now) const {
    const int all = int(at(now));
    char out[16];
    std::snprintf(out, sizeof(out), "%02d:%02d:%02d", all / 3600 % 24, all / 60 % 60, all % 60);
    return out;
}

bool RoomState::empty() const {
    return looks.empty() && fog_enabled < 0 && !day.set && !day.paused && day.length == 0.0 && echo.empty() && !chat_seq &&
           cameras.empty() && smoothing.empty() && background.empty() && films.empty() && textures.empty();
}

double RoomCamera::part(double tick) const { return eased(tick, start_tick, ticks); }

void RoomState::use_camera(std::int32_t player, std::int64_t unit, const std::string& camera, std::int64_t tick, std::int64_t ticks) {
    cameras[player] = {unit, camera, tick, ticks, ++camera_seq};
}

bool RoomState::stop_film(std::int64_t unit, const std::string& slot) {
    const auto gone = std::remove_if(films.begin(), films.end(), [&](const UnitFilm& f) { return f.unit == unit && f.slot == slot; });
    const bool any = gone != films.end();
    films.erase(gone, films.end());
    return any;
}

void RoomState::stop_films(std::int64_t unit) {
    films.erase(std::remove_if(films.begin(), films.end(), [&](const UnitFilm& f) { return f.unit == unit; }), films.end());
}

void RoomState::choose_texture(std::int64_t unit, const std::string& slot, const std::string& file) {
    for (UnitTexture& t : textures)
        if (t.unit == unit && t.slot == slot) {
            t.file = file;
            return;
        }
    textures.push_back({unit, slot, file});
}

std::string RoomState::texture_of(std::int64_t unit, const std::string& slot) const {
    for (const UnitTexture& t : textures)
        if (t.unit == unit && t.slot == slot) return t.file;
    return {};
}

void RoomState::play_film(UnitFilm film) {
    stop_film(film.unit, film.slot);
    films.push_back(std::move(film));
}

void RoomState::say(std::uint32_t players, const std::string& text) {
    chat.push_back({++chat_seq, players, text});
    if (chat.size() > kRoomChatKept) chat.erase(chat.begin());
}

void RoomState::step(std::int64_t tick) {
    looks.erase(std::remove_if(looks.begin(), looks.end(),
                               [tick](const ActorLook& l) { return l.to <= 0.0 && tick >= l.fade_tick + l.fade_ticks; }),
                looks.end());
    for (ActorLook& l : looks) {
        std::size_t last = l.targets.size();
        while (last > 1 && tick < l.targets[last - 1].start_tick + l.targets[last - 1].ticks) --last;
        if (last > 1) l.targets.erase(l.targets.begin(), l.targets.begin() + std::ptrdiff_t(last - 1));
    }
}

void RoomState::save(script::StateWriter& w) const {
    w.count(looks.size());
    for (const ActorLook& l : looks) {
        w.i64(l.unit);
        w.text(l.name);
        w.text(l.group);
        w.bits(l.weight);
        w.i64(l.fade_tick);
        w.i64(l.fade_ticks);
        w.i64(l.stop_ticks);
        w.bits(l.from);
        w.bits(l.to);
        w.count(l.targets.size());
        for (const LookTarget& t : l.targets) {
            w.u8(std::uint8_t(t.kind));
            w.i64(t.id);
            w.bits(t.x);
            w.bits(t.y);
            w.bits(t.z);
            w.i64(t.start_tick);
            w.i64(t.ticks);
        }
    }
    w.i32(fog_enabled);
    w.flag(day.set);
    w.flag(day.paused);
    w.bits(day.seconds);
    w.bits(day.length);
    w.i64(day.tick);
    w.text(echo);
    w.bits(echo_blend);
    w.i64(chat_seq);
    w.count(chat.size());
    for (const RoomChat& c : chat) {
        w.i64(c.seq);
        w.u32(c.players);
        w.text(c.text);
    }
    w.i64(camera_seq);
    w.count(cameras.size());
    for (const auto& [player, c] : cameras) {
        w.i32(player);
        w.i64(c.unit);
        w.text(c.camera);
        w.i64(c.start_tick);
        w.i64(c.ticks);
        w.i64(c.seq);
    }
    w.count(smoothing.size());
    for (const auto& [player, on] : smoothing) {
        w.i32(player);
        w.flag(on);
    }
    w.text(background);
    w.count(films.size());
    for (const UnitFilm& f : films) {
        w.i64(f.unit);
        w.text(f.slot);
        for (const std::int32_t v : {f.component, f.fps, f.flags, f.sound}) w.i32(v);
        w.text(f.attach);
        w.i64(f.start_tick);
    }
    w.count(textures.size());
    for (const UnitTexture& t : textures) {
        w.i64(t.unit);
        w.text(t.slot);
        w.text(t.file);
    }
}

bool RoomState::restore(script::StateReader& r) {
    RoomState s;
    for (std::size_t n = r.count(1); n > 0 && r.ok(); --n) {
        ActorLook& l = s.looks.emplace_back();
        l.unit = r.i64();
        l.name = r.text();
        l.group = r.text();
        l.weight = r.bits();
        l.fade_tick = r.i64();
        l.fade_ticks = r.i64();
        l.stop_ticks = r.i64();
        l.from = r.bits();
        l.to = r.bits();
        for (std::size_t k = r.count(1); k > 0 && r.ok(); --k) {
            LookTarget& t = l.targets.emplace_back();
            const std::uint8_t kind = r.u8();
            if (kind >= std::uint8_t(LookKind::Count)) r.reject();
            t.kind = LookKind(kind);
            t.id = r.i64();
            t.x = r.bits();
            t.y = r.bits();
            t.z = r.bits();
            t.start_tick = r.i64();
            t.ticks = r.i64();
        }
    }
    if (!r.at_end()) {
        s.fog_enabled = r.i32();
        s.day.set = r.flag();
        s.day.paused = r.flag();
        s.day.seconds = r.bits();
        s.day.length = r.bits();
        s.day.tick = r.i64();
        if (!(s.day.seconds >= 0.0 && s.day.seconds < kDaySeconds) || !(s.day.length >= 0.0)) r.reject();
    }
    if (!r.at_end()) {
        s.echo = r.text();
        s.echo_blend = r.bits();
        s.chat_seq = r.i64();
        for (std::size_t n = r.count(1); n > 0 && r.ok(); --n) {
            RoomChat& c = s.chat.emplace_back();
            c.seq = r.i64();
            c.players = r.u32();
            c.text = r.text();
        }
    }
    if (!r.at_end()) {
        s.camera_seq = r.i64();
        for (std::size_t n = r.count(1); n > 0 && r.ok(); --n) {
            RoomCamera& c = s.cameras[r.i32()];
            c.unit = r.i64();
            c.camera = r.text();
            c.start_tick = r.i64();
            c.ticks = r.i64();
            c.seq = r.i64();
        }
        for (std::size_t n = r.count(1); n > 0 && r.ok(); --n) {
            const std::int32_t player = r.i32();
            s.smoothing[player] = r.flag();
        }
        s.background = r.text();
    }
    if (!r.at_end())
        for (std::size_t n = r.count(1); n > 0 && r.ok(); --n) {
            UnitFilm& f = s.films.emplace_back();
            f.unit = r.i64();
            f.slot = r.text();
            for (std::int32_t* v : {&f.component, &f.fps, &f.flags, &f.sound}) *v = r.i32();
            f.attach = r.text();
            f.start_tick = r.i64();
        }
    if (!r.at_end())
        for (std::size_t n = r.count(1); n > 0 && r.ok(); --n) {
            UnitTexture& t = s.textures.emplace_back();
            t.unit = r.i64();
            t.slot = r.text();
            t.file = r.text();
        }
    if (!r.ok()) return false;
    *this = std::move(s);
    return true;
}

}
