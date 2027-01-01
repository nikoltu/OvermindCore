#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <vector>

#include "omc/sim/damage_tap.hpp"
#include "omc/sim/world_state.hpp"

namespace omc::campaign {

class MissionScript;

class RunReport {
public:
    static std::shared_ptr<RunReport> open(sim::World& world);
    ~RunReport();

    void hit(const std::vector<sim::TapDamage>& damages);
    void died(const std::vector<sim::TapDeath>& deaths);
    void made(const std::vector<sim::TapCreated>& creations);
    void step(MissionScript& script);
    static void say(const std::string& rest);

private:
    using Counts = std::map<std::string, int>;
    struct Holder {
        int shots = 0, hits = 0, kills = 0;
        double damage = 0;
        bool gone = false;
    };
    struct Maker {
        Counts made, beside;
        int written = 0;
        bool gone = false;
    };
    struct Hurt {
        int samples = 0, without = 0, idle = 0, written = 0;
    };
    struct WaveSeen {
        int player = 0;
        Counts planned;
        std::vector<std::int64_t> units;
        std::int64_t sent_at = 0;
        bool sent = false, arrived = false, stuck = false;
        double x = 0, y = 0;
        std::int64_t still_since = -1;
    };
    using Loss = std::tuple<int, std::string, std::string, int>;

    explicit RunReport(sim::World& world, std::string path) : world_(world), path_(std::move(path)) {}
    void line(const std::string& fact, const std::string& rest);
    void begin(MissionScript& script);
    void watch_waves(MissionScript& script);
    void watch_standing(MissionScript& script, std::int64_t id, const std::vector<std::int64_t>& units, std::int64_t aim, bool goal, double gx, double gy);
    std::string why_still(MissionScript& script, const sim::Unit& u, double body, bool goal, double gx, double gy) const;
    std::string beside(MissionScript& script, const sim::Unit& u) const;
    void watch_births(MissionScript& script);
    void watch_hurt(MissionScript& script);
    void watch_arrivals(MissionScript& script);
    void watch_upgrades(MissionScript& script);
    void write_all(MissionScript& script);
    void write_near(MissionScript& script);
    void flush();
    std::uint32_t holder_of(std::uint32_t passenger) const;
    Counts kinds(const std::vector<std::int64_t>& units) const;
    double from_start(const sim::Unit& u) const;

    sim::World& world_;
    std::string path_, text_, mission_;
    std::int64_t now_ = 0;
    bool begun_ = false, ended_ = false, has_start_ = false;
    double start_x_ = 0, start_y_ = 0;
    std::size_t known_ = 0;
    std::map<std::uint32_t, Holder> holders_;
    std::map<std::uint32_t, Maker> makers_;
    std::set<std::uint32_t> with_maker_;
    std::map<std::string, Hurt> hurt_;
    std::map<std::uint32_t, std::int64_t> hurt_since_, fought_;
    std::vector<std::pair<std::uint32_t, std::uint32_t>> killers_;
    std::map<std::uint32_t, int> killer_players_;
    std::vector<std::uint8_t> alive_;
    std::map<Loss, std::pair<int, int>> losses_;
    std::set<std::pair<int, std::string>> arrived_;
    std::map<std::int64_t, WaveSeen> waves_;
    std::map<int, std::size_t> upgrades_;
};

}
