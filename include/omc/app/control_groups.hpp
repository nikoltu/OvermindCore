#pragma once

#include <array>
#include <cstdint>
#include <vector>

namespace omc::sim {
class World;
}

namespace omc::app {

class ControlGroups {
public:
    static constexpr int kSlotCount = 10;

    void set(int slot, const std::vector<uint32_t>& selection);

    void append(int slot, const std::vector<uint32_t>& selection);

    std::vector<uint32_t> recall(int slot) const;

    void prune(const sim::World& w);

    void replace(uint32_t from, uint32_t to);

    void drop(uint32_t id);

private:
    static bool valid(int slot) { return slot >= 0 && slot < kSlotCount; }

    std::array<std::vector<uint32_t>, kSlotCount> slots_;
};

}
