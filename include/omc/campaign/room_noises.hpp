#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "omc/campaign/actor_births.hpp"
#include "omc/core/fixed.hpp"

namespace omc::campaign {

class ScriptSounds;

struct BornThing {
    std::int64_t host = 0;
    std::string type;
    sim::Fixed x, y;
    double facing = 0.0;
    bool placed = true;
};

struct BirthRoom {
    const data::Catalog* catalog = nullptr;
    ScriptSounds* sounds = nullptr;
    bool room = false;
    bool again = false;
};

using BirthLog = std::vector<std::pair<std::string, std::string>>;

void bear_actors(const BirthRoom& in, ActorRefs& refs, const BornThing& born, BirthLog& log);
void bear_one(const BirthRoom& in, ActorRefs& refs, const BornThing& born, BirthLog& log);

}
