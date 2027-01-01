#include <algorithm>
#include <cstdlib>
#include <map>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/rules/spawn.hpp"
#include "omc/sim/fixed_math.hpp"
#include "omc/sim/nav.hpp"
#include "omc/sim/script_access.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

namespace {

using Spot = std::pair<sim::Fixed, sim::Fixed>;

constexpr std::int64_t kSecond = script::Vm::kTicksPerSecond;
constexpr std::int64_t kLongestWay = 6;
constexpr std::int64_t kLooks = 2 * kSecond;

bool env_on(const char* name) {
    const char* e = std::getenv(name);
    return e && *e && *e != '0';
}

bool straight_old() {
    static const bool old = env_on("OMC_WAVE_STRAIGHT_WAY_OLD");
    return old;
}

bool at_once_old() {
    static const bool old = env_on("OMC_WAVE_RAISE_AT_ONCE_OLD");
    return old;
}

sim::Fixed straight(const Spot& from, const Spot& to) {
    const sim::Fixed dx = to.first - from.first, dy = to.second - from.second;
    return sim::isqrt(dx * dx + dy * dy);
}

sim::Fixed walked(const sim::NavGrid& nav, const Spot& from, const Spot& to) {
    int sx = 0, sy = 0, gx = 0, gy = 0;
    nav.to_cell(from.first, from.second, sx, sy);
    nav.to_cell(to.first, to.second, gx, gy);
    std::vector<sim::NavCell> cells;
    sim::find_path(nav, sx, sy, gx, gy, cells, false, false, false, &to.first, &to.second, sim::Fixed(), 1, true);
    if (cells.empty()) return straight(from, to);
    sim::Fixed way;
    Spot at = from;
    for (const sim::NavCell& c : cells) {
        Spot next;
        nav.cell_center(c.x, c.y, next.first, next.second);
        way = way + straight(at, next);
        at = next;
    }
    return way + straight(at, to);
}

}

struct WaveTiming {
    struct Maker {
        std::int64_t busy = 0, last = 0, period = 0, next = 0;
        int ready = 0;
        std::int64_t done(std::int64_t time) const {
            if (period == 0) return busy + time;
            return (ready > 0 ? 0 : next) + time;
        }
        void take(std::int64_t end) {
            last = std::max(last, end);
            if (period == 0) busy = end;
            else if (ready > 0) --ready;
            else next += period;
        }
    };

    MissionScript& m;
    MissionScript::LiveWave w;
    sim::Fixed slowest;
    bool flies = true;
    Spot at;
    std::int64_t made = 0;
    std::map<std::uint32_t, Maker> makers;

    WaveTiming(MissionScript& script, const MissionScript::LiveWave& wave) : m(script), w(wave), at(wave.gather) {}

    void member(const sim::Unit& u) {
        if (u.speed.raw() > 0 && (slowest.raw() == 0 || u.speed < slowest)) slowest = u.speed;
        flies = flies && u.flying;
    }

    bool centre() {
        std::int64_t x = 0, y = 0, n = 0;
        for (const std::int64_t h : w.units) {
            const sim::Unit& u = m.world_.units()[std::size_t(h - 1)];
            if (!u.alive) continue;
            x += u.x.raw();
            y += u.y.raw();
            ++n;
        }
        if (n > 0) at = {sim::Fixed::from_raw(std::int32_t(x / n)), sim::Fixed::from_raw(std::int32_t(y / n))};
        return n > 0;
    }

    std::vector<Spot> legs() {
        std::vector<Spot> out = w.legs;
        if (!out.empty() && w.goal == std::uint8_t(MissionScript::WaveGoal::Patrol)) return out;
        m.renew_wave_goal(w);
        if (w.goal == std::uint8_t(MissionScript::WaveGoal::Point) || w.goal == std::uint8_t(MissionScript::WaveGoal::Group) || w.goal_unit != 0) out.push_back({w.tx, w.ty});
        return out;
    }

    std::int64_t ticks(bool by_way) {
        if (slowest.raw() <= 0) return 0;
        sim::Fixed way;
        Spot from = at;
        for (const Spot& to : legs()) {
            way = way + (by_way && !flies ? walked(m.world_.nav(), from, to) : straight(from, to));
            from = to;
        }
        return std::int64_t(way.raw()) * kSecond / slowest.raw();
    }

    void raise(const std::map<std::string, int>& need) {
        for (const auto& [type, n] : need) {
            if (n <= 0) continue;
            std::vector<WaveMaker> found = m.wave_makers(m.world_player(w.player), type);
            if (found.empty()) continue;
            if (const auto own = w.need.find(type); own != w.need.end() && own->second > 0) try {
                member(app::make_unit(*m.cat_, type, m.world_player(w.player)));
            } catch (const std::exception&) {
                continue;
            }
            load(found, n);
        }
    }

    void load(const std::vector<WaveMaker>& found, int n) {
        for (const WaveMaker& p : found)
            if (!makers.count(p.id)) makers.emplace(p.id, queued(p.id));
        while (n > 0) {
            const WaveMaker* best = nullptr;
            std::int64_t done = 0;
            for (const WaveMaker& p : found) {
                const std::int64_t at_end = makers.at(p.id).done(sim::Fixed::from_double(p.time).raw());
                if (!best || at_end < done) best = &p, done = at_end;
            }
            makers.at(best->id).take(done);
            n -= best->batch;
        }
    }

    Maker queued(std::uint32_t id) const {
        const sim::Unit& hall = m.world_.units()[id];
        Maker out;
        if (hall.spawner_proto >= 0) {
            out.period = std::max<std::int64_t>(1, hall.spawner_period.raw());
            out.next = hall.spawner_timer.raw();
            for (const sim::Unit& u : m.world_.units()) out.ready += u.alive && u.spawn_parent == id;
            return out;
        }
        out.busy = sim::ScriptAccess::queue_left(m.world_, id);
        return out;
    }

    void finish() {
        if (makers.empty()) return;
        std::int64_t time = 0;
        Spot from = w.gather;
        for (const auto& [id, maker] : makers) {
            if (maker.last == 0) continue;
            const sim::Unit& hall = m.world_.units()[id];
            if (time == 0 || straight({hall.x, hall.y}, w.gather) > straight(from, w.gather)) from = {hall.x, hall.y};
            time = std::max(time, maker.last);
        }
        sim::Fixed walk;
        if (w.gathers) walk = flies || straight_old() ? straight(from, w.gather) : walked(m.world_.nav(), from, w.gather);
        else if (!centre()) {
            w.gathers = true;
            w.gather = at = from;
        }
        made = time * kSecond / sim::Fixed::from_int(1).raw() + (slowest.raw() > 0 ? std::int64_t(walk.raw()) * kSecond / slowest.raw() : 0) + kLooks;
    }

    void of_units() {
        for (const std::int64_t h : w.units) member(m.world_.units()[std::size_t(h - 1)]);
        if (!w.gathers) centre();
    }
};

bool MissionScript::wave_leaves_now(const LiveWave& w) {
    const std::int64_t left = w.deadline - rt_.vm().now();
    if (!w.gathers && w.units.empty()) return left <= 0;
    WaveTiming t(*this, w);
    t.of_units();
    if (straight_old()) return left <= t.ticks(false);
    if (left % kSecond != 0 || left > kLongestWay * t.ticks(false)) return false;
    return left <= t.ticks(true);
}

bool MissionScript::wave_raises(const LiveWave& w) {
    if (at_once_old() || !cat_ || w.gather_early || w.goal == std::uint8_t(WaveGoal::Patrol)) return true;
    const std::int64_t left = w.deadline - rt_.vm().now();
    if (left <= 0) return true;
    const app::PlayerCatalogScope view(natives_.player_catalogs, cat_, world_, world_player(w.player));
    WaveTiming t(*this, w);
    t.of_units();
    std::map<std::string, int> first = w.need;
    for (const LiveWave& o : live_waves_)
        if (!o.sent && o.player == w.player && o.id != w.id && o.deadline <= w.deadline)
            for (const auto& [type, n] : o.need) first[type] += n;
    t.raise(first);
    t.finish();
    if (left > t.made + kLongestWay * t.ticks(false)) return false;
    return left <= t.made + t.ticks(!straight_old());
}

}
