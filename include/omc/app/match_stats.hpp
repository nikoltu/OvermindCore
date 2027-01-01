#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "omc/session/replay.hpp"
#include "omc/sim/tick.hpp"

namespace omc::sim {
class World;
}

namespace omc::app {

enum class StatLine {
    Army,
    Minerals,
    Vespene,
    MineralRate,
    VespeneRate,
    UnspentMinerals,
    UnspentVespene,
    SupplyUsed,
    SupplyLimit,
    Workers,
    ActionRate,
    Count
};

enum class StatTotal {
    AverageUnspentMinerals,
    AverageUnspentVespene,
    SupplyCapped,
    WorkersTrained,
    HighestArmy,
    UnitsTrained,
    UnitsKilled,
    UnitsLost,
    StructuresBuilt,
    StructuresRazed,
    StructuresLost,
    MineralsCollected,
    VespeneCollected,
    MineralsLost,
    VespeneLost,
    Actions,
    ActionsPerMinute,
    Count
};

enum class StatKind : std::uint8_t { Unit, Structure, Upgrade };
enum class StatState : std::uint8_t { Open, Finished, Cancelled, Lost };

struct StatPoint {
    std::int32_t army = 0;
    std::int32_t mined = 0, gas = 0;
    std::int32_t bank_minerals = 0, bank_gas = 0;
    std::int32_t used = 0, limit = 0;
    std::int32_t workers = 0;
    std::int32_t actions = 0;
};

struct StatItem {
    std::int32_t start = 0;
    std::int32_t end = -1;
    std::int32_t used = 0, limit = 0;
    std::uint16_t name = 0;
    std::uint16_t count = 1;
    StatKind kind = StatKind::Unit;
    StatState state = StatState::Open;
};

struct StatTotals {
    std::int64_t mined = 0, gas = 0;
    std::int64_t lost_minerals = 0, lost_gas = 0;
    std::int64_t unspent_minerals = 0, unspent_gas = 0;
    std::int32_t beats = 0, capped = 0;
    std::int32_t active_ticks = 0;
    std::int32_t workers_trained = 0, units_trained = 0, units_killed = 0, units_lost = 0;
    std::int32_t built = 0, razed = 0, structures_lost = 0;
    std::int32_t army_peak = 0;
    std::int32_t actions = 0;
};

struct StatPlayer {
    bool seen = false;
    bool out = false;
    std::vector<StatPoint> points;
    std::vector<StatItem> items;
    std::int32_t items_dropped = 0;
    StatTotals totals;
};

struct StatLog {
    static constexpr int kBeatTicks = sim::kTicksPerSecond;
    static constexpr int kPointTicks = 5 * kBeatTicks;
    static constexpr std::size_t kMaxPoints = 2048;
    static constexpr std::size_t kMaxItems = 6000;
    static constexpr int kMaxPlayers = 16;

    int ticks = 0;
    int stride = kPointTicks;
    std::vector<StatPlayer> players;
    std::vector<std::string> names;

    bool empty() const { return ticks <= 0; }
    std::size_t points() const;
    int tick_at(std::size_t i) const { return int(i) * stride; }
    double value(int player, StatLine line, std::size_t i) const;
    double value_at(int player, StatLine line, double tick) const;
    double total(int player, StatTotal t) const;
    std::vector<int> shown_players() const;
    std::uint64_t digest() const;
};

struct StatInfo {
    const char* id;
    const char* label;
};
const StatInfo& stat_line_info(StatLine line);
std::string stat_number(double v);

class StatRecorder final : public sim::StatSink {
    friend struct MatchBytes;
public:
    void observe(const sim::World& w);
    void observe_orders(const sim::World& w, const std::vector<TimedOrder>& orders, std::size_t upto);
    const StatLog& log() const { return log_; }

    void on_income(std::int32_t player, std::int32_t minerals, std::int32_t gas) override;
    void on_kill(std::uint32_t victim, std::uint32_t killer) override;
    void on_salvage(std::uint32_t id) override;
    void on_train(Step step, std::uint32_t key, const sim::Unit& proto, std::int32_t count) override;
    void on_research(Step step, std::int32_t player, const std::string& id) override;

private:
    struct Shadow {
        std::int8_t player = -1;
        StatKind kind = StatKind::Unit;
        bool live = false, building = false, morphing = false, salvaged = false;
        std::uint16_t name = 0;
    };
    struct Event {
        Step step = Step::Start;
        std::int32_t player = -1;
        std::uint32_t key = 0;
        std::uint16_t name = 0;
        std::int32_t count = 1;
        StatKind kind = StatKind::Unit;
        bool worker = false;
    };
    struct Open {
        std::uint32_t key = 0;
        std::uint32_t item = 0;
        std::uint16_t name = 0;
    };
    struct ActionKey {
        std::int32_t player = -1;
        int kind = 0, type = 0;
        std::uint32_t target = 0;
        bool queued = false;
        std::string word;
        bool operator==(const ActionKey& o) const;
    };
    struct ActionGroup {
        ActionKey key;
        std::vector<std::uint32_t> units;
    };

    StatPlayer* slot(std::int32_t player);
    std::uint16_t name_of(const std::string& id);
    void open(const sim::World& w, std::int32_t player, std::uint32_t key, std::uint16_t name, StatKind kind, int count);
    void close(std::int32_t player, std::uint32_t key, std::uint16_t name, StatState state, bool newest);
    std::pair<std::int32_t, std::int32_t> supply(const sim::World& w, std::int32_t player);
    void admit(const sim::World& w, std::uint32_t id);
    void apply_events(const sim::World& w);
    void walk(const sim::World& w, bool beat);
    void note_death(const sim::World& w, const sim::Unit& u, const Shadow& s);
    void end_beat(const sim::World& w);
    void add_points();

    StatLog log_;
    std::map<std::string, std::uint16_t> name_index_;
    std::vector<Shadow> shadow_;
    std::vector<std::uint32_t> live_;
    std::vector<Event> events_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> kills_;
    std::array<std::vector<Open>, StatLog::kMaxPlayers> open_;
    std::array<StatPoint, StatLog::kMaxPlayers> now_{};
    std::array<sim::Fixed, StatLog::kMaxPlayers> used_{}, provided_{};
    std::array<int, StatLog::kMaxPlayers> supply_tick_{};
    std::array<std::pair<std::int32_t, std::int32_t>, StatLog::kMaxPlayers> supply_{};
    int tick_ = -1;
    bool primed_ = false;
    std::size_t order_cursor_ = 0;
    int action_tick_ = -1;
    std::vector<ActionGroup> action_groups_;
};

}
