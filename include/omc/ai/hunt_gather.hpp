#pragma once

#include <cstdint>
#include <vector>

#include "omc/ai/strength.hpp"
#include "omc/sim/types.hpp"

namespace omc::sim {
class World;
}

namespace omc::ai {

class HuntGather {
public:
    enum class Stage : std::uint8_t { Open, Gather, Attack, Queued, PutOff };

    void observe(const sim::World& w, int32_t player);
    std::vector<std::uint32_t> command(sim::World& w, const std::vector<std::uint32_t>& army, const std::vector<std::int32_t>& regions);
    bool barred(sim::Fixed x, sim::Fixed y) const;
    bool held(std::uint32_t id) const;
    std::size_t defenders() const { return known_.size(); }
    bool busy() const { return !held_.empty(); }
    std::size_t places() const { return places_.size(); }
    Stage stage(std::size_t place) const { return places_[place].stage; }

private:
    struct Defender {
        std::uint32_t id = sim::kNoTarget;
        sim::Fixed x, y, reach;
        int seen = 0;
        Fighter body;
    };
    struct Place {
        std::vector<std::uint32_t> members;
        std::vector<Fighter> foes;
        std::vector<std::uint32_t> troops;
        Stage stage = Stage::Open;
        bool placed = false, last_try = false;
        sim::Fixed x, y;
        int until = 0;
    };
    struct Group {
        std::vector<std::uint32_t> units;
        std::int64_t distance = 0;
    };
    struct Turn;

    const Defender* defender(std::uint32_t id) const;
    void rebuild();
    bool safe(const Place& p, sim::Fixed x, sim::Fixed y, sim::Fixed margin) const;

    std::vector<Defender> known_;
    std::vector<Place> places_;
    std::vector<std::uint32_t> held_;
    int last_tick_ = -1000000;
};

}
