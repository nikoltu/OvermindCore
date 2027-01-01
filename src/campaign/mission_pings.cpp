#include "omc/campaign/mission_pings.hpp"
#include "omc/sim/types.hpp"
#include "omc/sim/world.hpp"

#include <algorithm>
#include <utility>

namespace omc::campaign {

namespace {

void place_on_unit(MissionPing& p, const sim::World& world) {
    if (p.unit <= 0 || std::size_t(p.unit - 1) >= world.units().size()) return;
    const sim::Unit& u = world.units()[std::size_t(p.unit - 1)];
    if (!u.alive) return;
    p.x = u.x;
    p.y = u.y;
}

}

bool MissionPing::seen_by(int script_player) const {
    return visible && (players.empty() || std::find(players.begin(), players.end(), script_player) != players.end());
}

std::int64_t MissionPings::create(std::vector<int> players, std::string model, sim::Fixed x, sim::Fixed y, std::int64_t now,
                                  std::int64_t duration_ticks) {
    MissionPing p;
    p.players = std::move(players);
    p.model = std::move(model);
    p.x = x;
    p.y = y;
    p.end_tick = duration_ticks > 0 ? now + duration_ticks : 0;
    items_.emplace(++last_, std::move(p));
    return last_;
}

void MissionPings::create_minimap(std::vector<int> players, sim::Fixed x, sim::Fixed y, std::int64_t now, std::int64_t duration_ticks,
                                  std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    if (players.empty() || duration_ticks <= 0) return;
    MissionPing p;
    p.players = std::move(players);
    p.model = kMinimapPing;
    p.x = x;
    p.y = y;
    p.r = r;
    p.g = g;
    p.b = b;
    p.end_tick = now + duration_ticks;
    items_.emplace(items_.empty() || items_.begin()->first > 0 ? -1 : items_.begin()->first - 1, std::move(p));
}

MissionPing* MissionPings::get(std::int64_t id) {
    const auto it = items_.find(id);
    return it == items_.end() ? nullptr : &it->second;
}

const MissionPing* MissionPings::find(std::int64_t id) const {
    const auto it = items_.find(id);
    return it == items_.end() ? nullptr : &it->second;
}

bool MissionPings::move(std::int64_t id, sim::Fixed x, sim::Fixed y) {
    MissionPing* p = get(id);
    if (!p) return false;
    p->unit = 0;
    p->x = x;
    p->y = y;
    return true;
}

bool MissionPings::set_colour(std::int64_t id, std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    MissionPing* p = get(id);
    if (!p) return false;
    p->r = r;
    p->g = g;
    p->b = b;
    return true;
}

bool MissionPings::set_scale(std::int64_t id, sim::Fixed scale) {
    MissionPing* p = get(id);
    if (!p || scale.raw() <= 0) return false;
    p->scale = scale;
    return true;
}

bool MissionPings::set_visible(std::int64_t id, bool visible) {
    MissionPing* p = get(id);
    if (!p) return false;
    p->visible = visible;
    return true;
}

bool MissionPings::follow(std::int64_t id, std::int64_t unit_handle, const sim::World& world) {
    MissionPing* p = get(id);
    if (!p) return false;
    p->unit = unit_handle;
    place_on_unit(*p, world);
    return true;
}

void MissionPings::step(const sim::World& world, std::int64_t now) {
    for (auto it = items_.begin(); it != items_.end();) {
        if (it->second.end_tick > 0 && it->second.end_tick <= now) {
            it = items_.erase(it);
            continue;
        }
        place_on_unit(it->second, world);
        ++it;
    }
}

std::vector<MissionPing> MissionPings::shown(int script_player) const {
    std::vector<MissionPing> out;
    for (const auto& [id, p] : items_)
        if (p.seen_by(script_player)) out.push_back(p);
    return out;
}

}
