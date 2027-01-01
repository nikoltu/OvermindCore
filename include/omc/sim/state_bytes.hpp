#pragma once

#include <cstdint>
#include <vector>

namespace omc::sim {

class World;

struct StateBytes {
    static std::vector<std::uint8_t> write(const World& world);
    static bool read(World& world, const std::vector<std::uint8_t>& bytes);

    struct Fields;
};

}
