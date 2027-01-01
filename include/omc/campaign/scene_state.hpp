#pragma once

#include <cstddef>
#include <map>
#include <string>

namespace omc::sim {
class World;
}

namespace omc::campaign {

class MissionScript;

using SceneState = std::map<std::string, std::string>;

inline constexpr std::size_t kEveryUnit = std::size_t(-1);

std::map<std::size_t, std::string> scene_unit_names(const sim::World& world, std::size_t known);
SceneState scene_state(const MissionScript& script, const sim::World& world, int player, std::size_t known = kEveryUnit);

}
