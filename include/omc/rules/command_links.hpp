#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace omc::data {
class Catalog;
}
namespace omc::sim {
class World;
}

namespace omc::rules {

struct SuppressedCommand {
    std::string key;
    std::vector<std::string> needed_by;
};

bool suppressed_commands_old();

std::vector<SuppressedCommand> suppressed_commands(const data::Catalog& cat);

void open_needed_commands(sim::World& world, const std::vector<SuppressedCommand>& commands, std::int32_t player,
                          const std::set<std::string>& set_by_script);

}
