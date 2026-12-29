#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "omc/app/match_stats.hpp"
#include "omc/app/order_rules.hpp"
#include "omc/session/replay.hpp"
#include "omc/app/replay_fog.hpp"
#include "omc/app/replay_states.hpp"
#include "omc/sim/vision.hpp"

namespace omc::app {

struct MatchContext;

struct ReplaySession {
    struct FastReplay;

    OrderLog log;
    std::unique_ptr<LogRecorder> recorder;
    StatRecorder statistics;
    int settings_speed = -1;
    bool speed_from_script = false;

    OrderLog source;
    std::size_t cursor = 0;
    std::size_t speeds = 0;
    int total = 0;
    bool exact_now = false;
    bool finished = false;
    bool diverged = false;
    std::shared_ptr<FastReplay> fast;

    ReplayStates states;
    int seat = -1;
    int view = -1;
    int seek_target = -1;
    int seek_from = 0;
    int reload = -1;
    std::size_t base_units = 0;
    std::vector<sim::VisionGrid> seen;
    std::vector<ReplayFog> fog;
    std::vector<std::int32_t> creep_index;

    void start_log(const MatchContext& ctx);
    void begin(const OrderLog& played);
    bool exact_at(int tick) const { return source.exact_from >= 0 && tick >= source.exact_from; }
    const SpeedChange* next_speed(int tick);
    const TimedOrder* next_order(int tick, ReplayPhase phase);
    void continue_from_source(int tick);
    void apply_plain(const MatchContext& ctx, const OrderRules::HumanBuildConfig& build, const TimedOrder& t) const;

    static bool apply_note(const MatchContext& ctx, const OrderRules::HumanBuildConfig& build, const TimedOrder& t);
    static bool proto_at_level(const MatchContext& ctx, sim::Unit& proto);
    static void rebuild_proto(const MatchContext& ctx, const OrderRules::HumanBuildConfig& build, std::int32_t player,
                              sim::Unit& proto);
    static void name_cast(const MatchContext& ctx, TimedOrder& t);
    static void tier_morph(const MatchContext& ctx, std::uint32_t id, const std::string& unit_type);
};

}
