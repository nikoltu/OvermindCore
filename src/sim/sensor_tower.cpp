#include "omc/sim/sensor_tower.hpp"

#include <cstdint>
#include <vector>

#include "omc/sim/world.hpp"

namespace omc::sim {

std::vector<Blip> SensorTowerSystem::blips(const World& world, std::int32_t viewer) const {
    std::vector<Blip> out;
    const std::uint32_t n = std::uint32_t(world.units().size());
    std::vector<std::uint8_t> seen(n, 0);
    for (const Tower& t : towers_) {
        if (t.owner != viewer) continue;
        const Fixed r2 = t.radius * t.radius;
        for (std::uint32_t i = 0; i < n; ++i) {
            if (seen[i]) continue;
            const Unit& u = world.units()[i];
            if (!u.alive || u.loaded || world.are_allied(u.player, viewer)) continue;
            if (u.player < 0) continue;
            if (u.cloaked_effective() || u.burrowed) continue;
            const Fixed dx = u.x - t.x, dy = u.y - t.y;
            if ((dx * dx + dy * dy).raw() > r2.raw()) continue;
            seen[i] = 1;
            out.push_back(Blip{u.x, u.y, i});
        }
    }
    return out;
}

}
