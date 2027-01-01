#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "omc/core/fixed.hpp"

namespace omc::sim {
class World;
}

namespace omc::campaign {

inline constexpr const char* kMinimapPing = "MinimapPing";

struct MissionPing {
    std::string model;
    std::vector<int> players;
    sim::Fixed x{}, y{};
    std::int64_t unit = 0;
    sim::Fixed scale = sim::Fixed::from_int(1);
    std::uint8_t r = 70, g = 220, b = 90;
    bool visible = true;
    std::int64_t end_tick = 0;

    bool seen_by(int script_player) const;
};

class MissionPings {
  public:
    std::int64_t create(std::vector<int> players, std::string model, sim::Fixed x, sim::Fixed y, std::int64_t now,
                        std::int64_t duration_ticks);
    void create_minimap(std::vector<int> players, sim::Fixed x, sim::Fixed y, std::int64_t now, std::int64_t duration_ticks, std::uint8_t r,
                        std::uint8_t g, std::uint8_t b);
    std::int64_t last_created() const { return last_; }
    bool destroy(std::int64_t id) { return items_.erase(id) != 0; }
    bool move(std::int64_t id, sim::Fixed x, sim::Fixed y);
    bool set_colour(std::int64_t id, std::uint8_t r, std::uint8_t g, std::uint8_t b);
    bool set_scale(std::int64_t id, sim::Fixed scale);
    bool set_visible(std::int64_t id, bool visible);
    bool follow(std::int64_t id, std::int64_t unit_handle, const sim::World& world);
    void step(const sim::World& world, std::int64_t now);

    const MissionPing* find(std::int64_t id) const;
    std::vector<MissionPing> shown(int script_player) const;
    const std::map<std::int64_t, MissionPing>& all() const { return items_; }

  private:
    friend class MissionScript;
    MissionPing* get(std::int64_t id);

    std::map<std::int64_t, MissionPing> items_;
    std::int64_t last_ = 0;
};

}
