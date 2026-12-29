#pragma once

#include <array>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "omc/script/state.hpp"

namespace omc::campaign {

inline bool native_switch(const char* name) {
    const char* e = std::getenv(name);
    return e && *e && *e != '0';
}

struct ScriptAlert {
    std::int64_t seq = 0;
    int player = 0;
    std::string alert;
    std::string message;
    bool has_point = false;
    double x = 0, y = 0;
    bool cleared = false;
};

struct UnitInfoText {
    std::string info, tip, subtip;
};

struct ChannelVolume {
    double from = 1.0, to = 1.0;
    std::int64_t start = 0, end = 0;
};

struct UnitWatch {
    bool idle = true;
    bool constructing = false;
    bool alive = true;
    int cast_ability = -1;
    bool cast_done = false;
};

struct AttackSeen {
    std::uint32_t target = 0;
    std::int64_t tick = 0;
};

struct CameraBounds {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool minimap = false;
};

struct RegionUnit {
    std::int64_t unit = 0;
    double x = 0, y = 0;
};

struct NativeState {
    std::map<std::int64_t, std::string> ping_tooltips;

    std::vector<ScriptAlert> alerts;
    std::int64_t alert_seq = 0;

    std::map<std::int64_t, UnitInfoText> info_text;
    std::array<int, 16> player_color{{-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1}};
    std::uint32_t color_seq = 0;
    std::map<std::int64_t, int> unit_color;
    std::map<std::int64_t, std::array<double, 3>> unit_scale;

    std::set<int> camera_locked;
    std::map<std::pair<int, int>, double> camera_values;
    std::map<std::pair<int, int>, ChannelVolume> channels;
    std::map<std::int64_t, double> sound_volume;
    std::set<std::int64_t> sounds_stopped;

    std::map<std::pair<std::string, std::string>, std::string> expression_tokens;

    std::set<std::int64_t> script_controlled;
    std::set<std::int64_t> suicide;
    bool ai_time_paused = false;

    bool watching = false;
    std::vector<UnitWatch> watch;
    std::map<std::uint32_t, AttackSeen> attacks;
    std::map<std::pair<std::uint32_t, std::string>, int> queued;
    std::map<std::pair<int, int>, std::int64_t> props;

    std::map<int, CameraBounds> camera_bounds;
    std::map<std::int64_t, RegionUnit> region_units;

    std::int64_t time_paused_at = -1;
    std::int64_t time_paused = 0;
    bool seed_locked = false;
    int speed_minimum = 0;

    std::set<std::pair<int, int>> muted_channels;

    bool has_more() const;
    void save(script::StateWriter& w) const;
    void save_more(script::StateWriter& w) const;
    bool restore(script::StateReader& r);
    void restore_more(script::StateReader& r);
};

}
