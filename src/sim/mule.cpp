#include "omc/sim/mule.hpp"

#include <cstdint>

#include "omc/sim/world.hpp"

namespace omc::sim {

std::uint32_t MuleSystem::calldown(World& world, int32_t player, Fixed x, Fixed y, std::uint32_t node,
                                   std::uint32_t depot, Fixed lifetime) {
    return calldown(world, player, x, y, node, depot, lifetime, MuleStats());
}

std::uint32_t MuleSystem::calldown(World& world, int32_t player, Fixed x, Fixed y, std::uint32_t node,
                                   std::uint32_t depot, Fixed lifetime, const MuleStats& st) {
    Unit m;
    m.player = player;
    m.x = x;
    m.y = y;
    m.hp = st.hp;
    m.hp_max = st.hp;
    m.speed = st.speed;
    m.radius = st.radius;
    m.carry_amount = st.carry_amount;
    m.carry_override = true;
    m.saturation_exempt = true;
    m.mine_time_mult = st.mine_time_mult;
    m.return_delay = st.return_delay;
    m.gather_target = node;
    m.home_depot = depot;
    m.alive = true;
    std::uint32_t id = world.add_unit(m);

    Order o;
    o.type = OrderType::Gather;
    world.issue(id, o);

    mules_.push_back(Mule{id, lifetime});
    return id;
}

void MuleSystem::advance(World& world, Fixed dt) {
    for (Mule& m : mules_) {
        if (!m.active) continue;
        m.remaining = m.remaining - dt;
        if (m.remaining.raw() <= 0) {
            m.active = false;
            if (m.id < world.units().size()) world.unit(m.id).alive = false;
        }
    }
}

}
