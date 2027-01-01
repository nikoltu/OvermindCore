#include "omc/sim/state_bytes.hpp"

#include <utility>

#include "omc/sim/state_fields.hpp"

namespace omc::sim {

namespace {

constexpr std::uint32_t kStateMagic = 0x5753434Fu;
constexpr std::uint32_t kStateVersion = 2;

}

std::vector<std::uint8_t> StateBytes::write(const World& world) {
    if (world.in_step_) return {};
    StateOut<Fields> out;
    out.number(kStateMagic);
    out.number(kStateVersion);
    out.value(world);
    put_sum(out.bytes);
    return std::move(out.bytes);
}

bool StateBytes::read(World& world, const std::vector<std::uint8_t>& bytes) {
    if (world.in_step_ || !sum_good(bytes.data(), bytes.size())) return false;
    StateIn<Fields> in(bytes.data(), bytes.data() + bytes.size() - 8);
    if (in.number() != kStateMagic || in.number() != kStateVersion) return false;
    World next = world;
    next.scratch_ = MoveScratch{};
    next.nav_.level_h_ = nullptr;
    next.scan_ids_.clear();
    next.grid_live_ = false;
    in.value(next);
    if (!in.ended()) return false;
    world = std::move(next);
    return true;
}

}
