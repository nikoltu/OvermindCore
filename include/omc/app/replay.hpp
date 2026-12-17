#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/app/session_identity.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

enum class ActionKind : uint8_t {
    None = 0,
    Gather = 1,
    GeyserBuild = 2,
    AssignBuilder = 3,
    CancelEffect = 4,
    CancelMorph = 5,
    SiegeDefender = 6,
    Deferred = 7,
    RootWalk = 8,
    Burrow = 9,
    Depot = 10,
    MorphSelection = 11,
    Salvage = 12,
    Merge = 13,
    ToggleCloak = 14,
    ToggleWeapon = 15,
    ToggleCreep = 16,
    Research = 17,
    WarpTrain = 18,
    LoadAll = 19,
    AddonNow = 20,
    LandAddon = 21,
    RelocateAddon = 22,
    Autocast = 23,
    CastTarget = 24,
    CastPoint = 25,
    CastInstant = 26,
    Unload = 27,
    CancelTrainSlot = 28,
    CancelEggs = 29,
    CancelChannel = 30,
    CancelTrain = 31,
    CancelConstruction = 32,
    LiftOff = 33,
    Land = 34,
    AutocastSet = 35,
    GatherNode = 36,
    ArmHangar = 37,
    Morph = 38,
    Cast = 39,
};
inline constexpr uint8_t kActionKindLast = uint8_t(ActionKind::Cast);

struct ClientAction {
    ActionKind kind = ActionKind::None;
    std::vector<uint32_t> units{};
    std::string abil{};
    std::string arg{};
    uint32_t target = sim::kNoTarget;
    uint32_t lead = sim::kNoTarget;
    sim::Fixed x{};
    sim::Fixed y{};
    int32_t page = 0;
    uint8_t flags = 0;
};

struct TimedOrder {
    int tick = 0;
    uint32_t unit_id = 0;
    sim::Order order;
    bool queued = false;
    bool is_stop = false;
    bool is_command = false;
    sim::Command command;
    int32_t player = -1;
    bool is_action = false;
    ClientAction action;
};

enum class RecordKind : uint8_t { Order, Stop, Command };
inline RecordKind record_kind(const TimedOrder& t) {
    if (t.is_command) return RecordKind::Command;
    return t.is_stop ? RecordKind::Stop : RecordKind::Order;
}

void apply_timed_order(sim::World& w, const TimedOrder& t);
bool execute_timed_order(sim::World& w, const TimedOrder& t);

struct OrderLog {
    uint64_t seed = 1;
    std::string map_id;
    std::vector<int32_t> player_races;
    std::vector<int32_t> player_teams;
    std::vector<int32_t> player_controllers;
    bool any_start_pair = false;
    std::vector<sim::Unit> initial_units;
    std::vector<TimedOrder> orders;
    int total_ticks = 0;
    bool has_session = false;
    SessionIdentity session;

    int32_t team_of(std::size_t p) const { return p < player_teams.size() ? player_teams[p] : -1; }
    int32_t controller_of(std::size_t p) const { return p < player_controllers.size() ? player_controllers[p] : (p == 0 ? 0 : 1); }
    bool needs_v6_header() const {
        if (any_start_pair) return true;
        for (int32_t t : player_teams)
            if (t != -1) return true;
        for (std::size_t p = 0; p < player_controllers.size(); ++p)
            if (player_controllers[p] != (p == 0 ? 0 : 1)) return true;
        return false;
    }
    bool needs_v7_cost() const {
        for (const TimedOrder& t : orders)
            if (t.order.pay_due) return true;
        return false;
    }
};

struct ReplayTrace {
    std::vector<uint64_t> hashes;

    uint64_t final_hash() const { return hashes.empty() ? 0 : hashes.back(); }
    size_t size() const { return hashes.size(); }
    bool operator==(const ReplayTrace& o) const { return hashes == o.hashes; }
    bool operator!=(const ReplayTrace& o) const { return hashes != o.hashes; }
};

inline void record_order(OrderLog& log, const sim::World& w, uint32_t id,
                         const sim::Order& o, bool queued = false) {
    TimedOrder t;
    t.tick = w.tick();
    t.unit_id = id;
    t.order = o;
    t.queued = queued;
    log.orders.push_back(t);
}

class Recorder {
public:
    explicit Recorder(uint64_t seed = 1) : world_(seed) { log_.seed = seed; }

    uint32_t add_unit(sim::Unit u) {
        log_.initial_units.push_back(u);
        return world_.add_unit(u);
    }

    void issue(uint32_t id, const sim::Order& o, bool queued = false) {
        record_order(log_, world_, id, o, queued);
        world_.issue(id, o, queued);
    }

    void step() {
        world_.step();
        log_.total_ticks = world_.tick();
        trace_.hashes.push_back(world_.state_hash());
    }
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i) step();
    }

    const OrderLog& log() const { return log_; }
    const ReplayTrace& trace() const { return trace_; }
    sim::World& world() { return world_; }
    const sim::World& world() const { return world_; }
    int tick() const { return world_.tick(); }

private:
    sim::World world_;
    OrderLog log_;
    ReplayTrace trace_;
};

ReplayTrace replay(const OrderLog& log);

class LogRecorder : public sim::OrderSink {
public:
    explicit LogRecorder(OrderLog& log) : log_(log) {}
    void on_order(int tick, uint32_t id, const sim::Order& o, bool queued) override {
        TimedOrder t;
        t.tick = tick;
        t.unit_id = id;
        t.order = o;
        t.queued = queued;
        log_.orders.push_back(t);
    }
    void on_stop(int tick, uint32_t id) override {
        TimedOrder t;
        t.tick = tick;
        t.unit_id = id;
        t.is_stop = true;
        log_.orders.push_back(t);
    }
    void on_command(int tick, uint32_t id, const sim::Command& c) override {
        TimedOrder t;
        t.tick = tick;
        t.unit_id = id;
        t.is_command = true;
        t.command = c;
        log_.orders.push_back(t);
    }

private:
    OrderLog& log_;
};

inline constexpr char kOrderLogMagic[8] = {'S', 'C', '2', 'R', 'L', 'O', 'G', '\0'};
inline constexpr uint32_t kOrderLogVersionSession = 8;
inline constexpr uint32_t kOrderLogVersion = 7;
inline constexpr uint32_t kOrderLogVersionNoCost = 6;
inline constexpr uint32_t kOrderLogVersionTeamless = 5;

uint32_t order_log_write_version(const OrderLog& log);
void encode_timed_order(const TimedOrder& t, uint32_t version, std::vector<uint8_t>& out);
bool decode_timed_order(const uint8_t*& p, const uint8_t* end, uint32_t version, TimedOrder& out);
void write_order_log(const OrderLog& log, std::vector<uint8_t>& out);
bool read_order_log(const uint8_t* data, size_t len, OrderLog& out);
bool write_order_log_file(const OrderLog& log, const std::string& path);
bool read_order_log_file(const std::string& path, OrderLog& out);

}
