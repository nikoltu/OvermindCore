#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "omc/script/state.hpp"

namespace omc::campaign {

enum class LookKind : std::uint8_t { Unit, Model, Place, Count };

struct LookTarget {
    LookKind kind = LookKind::Place;
    std::int64_t id = 0;
    double x = 0.0, y = 0.0, z = 0.0;
    std::int64_t start_tick = 0;
    std::int64_t ticks = 0;
};

struct ActorLook {
    std::int64_t unit = 0;
    std::string name;
    std::string group;
    double weight = 1.0;
    std::int64_t fade_tick = 0;
    std::int64_t fade_ticks = 0;
    std::int64_t stop_ticks = 0;
    double from = 0.0, to = 0.0;
    std::vector<LookTarget> targets;

    double level(double tick) const;
    void fade(double level, std::int64_t tick, std::int64_t ticks);
    void turn(LookTarget target, std::int64_t tick, std::int64_t ticks);
};

using LookPlace = std::function<bool(const LookTarget& target, float out[3])>;
bool look_point(const ActorLook& look, double tick, const LookPlace& place, float out[3]);

struct RoomDay {
    bool set = false;
    bool paused = false;
    double seconds = 0.0;
    double length = 0.0;
    std::int64_t tick = 0;

    double at(double now) const;
    void move(double to, std::int64_t now);
    std::string text(double now) const;
};
double day_seconds(const std::string& text);

struct RoomChat {
    std::int64_t seq = 0;
    std::uint32_t players = 0;
    std::string text;
};

struct RoomCamera {
    std::int64_t unit = 0;
    std::string camera;
    std::int64_t start_tick = 0;
    std::int64_t ticks = 0;
    std::int64_t seq = 0;

    double part(double tick) const;
};

inline constexpr std::int32_t kFilmLoops = 1, kFilmSynced = 2;

struct UnitFilm {
    std::int64_t unit = 0;
    std::string slot;
    std::int32_t component = 0, fps = 0, flags = 0, sound = 0;
    std::string attach;
    std::int64_t start_tick = 0;
};

struct UnitTexture {
    std::int64_t unit = 0;
    std::string slot, file;
};

struct RoomState {
    std::vector<ActorLook> looks;
    std::int32_t fog_enabled = -1;
    RoomDay day;
    std::string echo;
    double echo_blend = 0.0;
    std::int64_t chat_seq = 0;
    std::vector<RoomChat> chat;

    std::map<std::int32_t, RoomCamera> cameras;
    std::int64_t camera_seq = 0;
    std::map<std::int32_t, bool> smoothing;
    std::string background;
    std::vector<UnitFilm> films;
    std::vector<UnitTexture> textures;

    void use_camera(std::int32_t player, std::int64_t unit, const std::string& camera, std::int64_t tick, std::int64_t ticks);
    void play_film(UnitFilm film);
    bool stop_film(std::int64_t unit, const std::string& slot);
    void stop_films(std::int64_t unit);
    void choose_texture(std::int64_t unit, const std::string& slot, const std::string& file);
    std::string texture_of(std::int64_t unit, const std::string& slot) const;
    void say(std::uint32_t players, const std::string& text);

    bool empty() const;
    void step(std::int64_t tick);
    void save(script::StateWriter& w) const;
    bool restore(script::StateReader& r);
};

}
