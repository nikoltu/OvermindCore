#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "omc/sim/world.hpp"

namespace omc::app {

struct CameraRig;
struct MatchContext;
struct OrderRules;

struct ScriptOrders {
    struct ScriptCommand {
        std::uint32_t unit = 0;
        const std::string& abil;
        const std::string& tag;
        int cmd = 0;
        std::uint32_t target = sim::kNoTarget;
        bool has_point = false;
        sim::Fixed x, y;
        bool queued = false;
        bool classes_old = false;
        bool rules_old = false;
    };
    struct ScriptBuild {
        std::uint32_t worker = 0;
        sim::Fixed x, y;
        std::string unit;
        std::string abil;
        double time = 0;
    };
    struct ScriptMergeWait {
        int tick = -1;
        std::uint32_t unit = sim::kNoTarget;
        std::string abil;
    };

    int depth = 0;
    std::vector<ScriptBuild> builds;
    std::set<std::pair<std::uint32_t, std::string>> toggled;
    std::map<std::pair<std::uint32_t, std::string>, int> toggle_ready;
    std::unordered_map<std::uint32_t, std::pair<int, int>> paid;
    ScriptMergeWait merge_wait;
    bool first_orders = false;
    bool player_roads = true;

    static bool toggled_on(const MatchContext& ctx, std::uint32_t id, const std::string& abil);
    bool toggle_cooling(const MatchContext& ctx, std::uint32_t id, const std::string& abil) const;
    float cooldown_shown(const MatchContext& ctx, const std::vector<std::uint32_t>& units, const std::string& abil, const std::string& command) const;
    void cool_toggle(const MatchContext& ctx, std::uint32_t id, const std::string& abil);
    std::optional<bool> toggle_cloak(const MatchContext& ctx, const OrderRules& rules, const ScriptCommand& order);
    std::optional<bool> toggle_behavior(const MatchContext& ctx, const OrderRules& rules, const ScriptCommand& order);
    static std::optional<bool> repair(const MatchContext& ctx, const ScriptCommand& order);
    static std::optional<bool> fill_hangar(const MatchContext& ctx, const ScriptCommand& order);
    static std::optional<bool> land(const MatchContext& ctx, const CameraRig& camera, const ScriptCommand& order);
    static std::optional<bool> train(const MatchContext& ctx, const OrderRules& rules, const ScriptCommand& order);
    static std::optional<bool> warp_in(const MatchContext& ctx, const ScriptCommand& order);
    static std::optional<bool> load(const MatchContext& ctx, const ScriptCommand& order);
    static std::optional<bool> cancel_queue(const MatchContext& ctx, const ScriptCommand& order);
    std::optional<bool> build(const MatchContext& ctx, const OrderRules& rules, const ScriptCommand& order);
    static std::optional<bool> harvest(const MatchContext& ctx, const ScriptCommand& order);
    static std::optional<bool> cast(const MatchContext& ctx, const ScriptCommand& order);

    bool build_fits(const MatchContext& ctx, const ScriptBuild& b) const;
    bool start_build(const MatchContext& ctx, const OrderRules& rules, const ScriptBuild& b);
    void release(std::uint32_t id);
    void run_builds(const MatchContext& ctx, const OrderRules& rules);
};

}
