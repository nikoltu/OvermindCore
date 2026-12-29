#pragma once

#include <cstdint>
#include <utility>
#include <vector>

#include "omc/sim/types.hpp"
#include "omc/sim/vision.hpp"

namespace omc::sim {
class World;
}

namespace omc::ai {

class HuntGather;

class HuntSweep {
public:
    void configure(const std::vector<std::pair<sim::Fixed, sim::Fixed>>& sites, const sim::Bounds* bounds);
    bool configured() const { return configured_; }
    void observe(const sim::World& w, int32_t player);
    void command(sim::World& w, const std::vector<std::uint32_t>& units, const std::vector<std::int32_t>& regions,
                 const HuntGather* gather = nullptr);
    bool covered_at(sim::Fixed x, sim::Fixed y) const;
    int rounds() const { return rounds_; }

private:
    struct Site {
        sim::Fixed x, y;
        bool done = false;
    };
    struct Squad {
        std::vector<std::uint32_t> units;
        bool has_goal = false;
        int site = -1;
        sim::Fixed x, y, reach;
        int deadline = 0;
    };

    void restart(const sim::World& w);
    void enlist(const std::vector<std::uint32_t>& units);
    void cover(sim::Fixed x, sim::Fixed y, sim::Fixed radius);
    bool goal_open(const Squad& s) const;
    bool pick_goal(const sim::World& w, std::size_t squad, const std::vector<std::int32_t>& regions, const HuntGather* gather,
                   bool& put_off);

    bool configured_ = false;
    std::vector<Site> sites_;
    sim::Bounds bounds_{};
    int w_ = 0, h_ = 0;
    std::vector<std::uint8_t> covered_;
    std::vector<Squad> squads_;
    int rounds_ = 0;
    int32_t player_ = -1;
};

bool issue_unless_same(sim::World& w, std::uint32_t id, const sim::Order& o);

}
