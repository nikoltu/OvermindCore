#pragma once

#include <cstdint>
#include <string>

namespace omc::data {
class Catalog;
}
namespace omc::sim {
class World;
}

namespace omc::app {

std::int32_t addon_kind(const data::Catalog& cat, const std::string& unit_id);
void join_created_addon(const data::Catalog& cat, sim::World& world, std::uint32_t created);

}
