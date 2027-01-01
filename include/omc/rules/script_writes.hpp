#pragma once

#include <cstdint>
#include <string>

namespace omc::data {
class Catalog;
}
namespace omc::sim {
class World;
struct Unit;
}

namespace omc::app {

bool script_write_acts(const data::Catalog& cat, const std::string& catalog, const std::string& entry, const std::string& path);
std::uint64_t unit_write_key(const sim::World& world, const sim::Unit& u, const std::string& field);
void write_player_field(sim::World& world, const data::Catalog& cat, std::int32_t player, const std::string& catalog,
                        const std::string& entry, const std::string& path, const std::string& value);

}
