#pragma once

#include <array>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "omc/campaign/actor_births.hpp"
#include "omc/campaign/computer_forms.hpp"
#include "omc/campaign/unit_thinking.hpp"
#include "omc/rules/player_catalog.hpp"
#include "omc/script/state.hpp"
#include "omc/sim/world_state.hpp"

namespace omc::script {
class Vm;
}

namespace omc::campaign {

bool relative_point_old(const script::Vm& vm);

inline bool native_switch(const char* name) {
    const char* e = std::getenv(name);
    return e && *e && *e != '0';
}

bool unload_command_old();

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
    bool aloft = false;
    std::uint8_t unloading = 0;
};

struct SaidStage {
    std::int64_t unit = 0;
    std::string ability;
    int stage = 0;
};

struct StepCasts {
    std::vector<sim::TapCast> casts;
    std::vector<sim::TapStage> stages;
    std::vector<SaidStage> said;
};

struct StageWatch {
    int waiting = -1;
    int running = -1;
    bool walked = false;
    bool channel = false;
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

std::string catalog_value_key(const std::string& family, const std::string& entry, const std::string& path, std::int64_t player);

struct NoiseWord {
    std::int64_t host = 0;
    std::string actor, message;
};

struct NativeState {
    std::string mission;
    std::map<std::int64_t, std::string> ping_tooltips;

    std::vector<ScriptAlert> alerts;
    std::int64_t alert_seq = 0;
    std::int64_t effects_cleared = 0;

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
    std::map<std::string, std::int64_t> award_counts;

    std::set<std::pair<int, int>> muted_channels;
    std::map<std::uint32_t, StageWatch> stages;

    bool targeting = false;
    std::map<std::uint32_t, std::uint32_t> targets;
    std::map<std::uint32_t, std::string> forms;
    std::map<std::uint32_t, std::uint32_t> warps;
    ComputerForms computer_forms;
    UnitThinking thinking;
    app::PlayerCatalogs player_catalogs;
    ActorRefs refs;
    std::vector<NoiseWord> noise_words;

    bool has_more() const;
    void save(script::StateWriter& w) const;
    void save_more(script::StateWriter& w) const;
    bool restore(script::StateReader& r);
    void restore_more(script::StateReader& r);
};

}
