#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <tuple>

#include "omc/campaign/menu_items.hpp"
#include "omc/campaign/per_player.hpp"
#include "omc/campaign/portrait_waits.hpp"

namespace omc::script {
class StateWriter;
class StateReader;
}

namespace omc::campaign {

struct CameraStep;

inline constexpr int kAreaAll = 0, kAreaChat = 1, kAreaError = 4, kAreaSubtitle = 5, kAreaCinematic = 6, kAreaDebug = 7, kAreaWarning = 8, kAreaCheat = 9;

struct MessageArea {
    std::int32_t area = kAreaAll;
    std::int64_t tick = 0;
    bool spoken() const { return area == kAreaSubtitle || area == kAreaCinematic; }
};

struct LineSeat {
    std::int32_t portrait = 0;
    bool seen = false;
};

struct SceneOverlay {
    std::string image;
    double from = 0.0, to = 0.0;
    std::int64_t start = 0, end = 0;

    double shown(double tick) const;
    void turn(double part, std::int64_t now, std::int64_t ticks);
    bool empty() const { return image.empty() && from == 0.0 && to == 0.0; }
};

struct TargetGlide {
    double from_x = 0.0, from_y = 0.0, to_x = 0.0, to_y = 0.0, slow = 0.0;
    double kept_x = 0.0, kept_y = 0.0;
    std::int64_t start = 0, ticks = 0;
    bool set = false, kept = false;

    void take(const CameraStep& step, double home_x, double home_y);
    void look(double x, double y, std::int64_t tick);
    double part(std::int64_t tick) const;
    double x(std::int64_t tick) const { return from_x + (to_x - from_x) * part(tick); }
    double y(std::int64_t tick) const { return from_y + (to_y - from_y) * part(tick); }
};

struct SceneMarks {
    std::int64_t console_back = 0;
    double cursor_rest = -1.0;
    std::string game_light, planet_light;
    TargetGlide target;
    std::set<std::tuple<std::int64_t, std::int32_t, std::string>> told;
    MenuItems items;
    PortraitWaits portrait_waits;

    bool empty() const { return console_back == 0 && cursor_rest < 0.0 && game_light.empty() && planet_light.empty() && !target.set && !target.kept && told.empty() && items.empty() && portrait_waits.empty(); }
    void save(script::StateWriter& w) const;
    void restore(script::StateReader& r);
};

struct ScreenMarks {
    std::map<std::int64_t, LineSeat> lines;
    std::map<std::int64_t, MessageArea> messages;
    std::map<std::int64_t, PlayerMask> objective_players;
    SceneOverlay overlay;
    SceneMarks scene;

    const MessageArea* message(std::int64_t alert) const;
    bool empty() const { return messages.empty() && objective_players.empty() && lines.empty() && overlay.empty() && scene.empty(); }
    void save(script::StateWriter& w) const;
    void restore(script::StateReader& r);
};

}
