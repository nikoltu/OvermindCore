#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "omc/campaign/mission_script.hpp"
#include "omc/core/nav_grid.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr int kTownSlots = 32;
constexpr sim::Fixed kTownReach = sim::Fixed::from_int(14);

bool harvest_old() {
    static const bool old = native_switch("OMC_AI_HARVEST_OLD");
    return old;
}

using Spot = std::pair<sim::Fixed, sim::Fixed>;

constexpr int kSides = 16, kSpotReach = 6, kLookReach = 20;
constexpr int kTurn[kSides] = {256, 237, 181, 98, 0, -98, -181, -237, -256, -237, -181, -98, 0, 98, 181, 237};

std::optional<Spot> open_side(const sim::NavGrid& nav, const Spot& town) {
    if (!nav.configured()) return std::nullopt;
    Spot middle;
    nav.cell_center(nav.width() / 2, nav.height() / 2, middle.first, middle.second);
    std::optional<Spot> best;
    int best_far = 0;
    std::int64_t best_off = 0;
    for (int side = 0; side < kSides; ++side) {
        const auto at = [&](int cells) {
            return Spot{town.first + sim::Fixed::from_ratio(kTurn[side] * cells, 256), town.second + sim::Fixed::from_ratio(kTurn[(side + 12) % kSides] * cells, 256)};
        };
        int far = 0, px = 0, py = 0;
        for (int cells = kSpotReach; cells <= kLookReach; ++cells) {
            const Spot p = at(cells);
            int cx = 0, cy = 0;
            nav.to_cell(p.first, p.second, cx, cy);
            if (!nav.in_bounds(cx, cy) || nav.is_blocked_cell(cx, cy)) break;
            if (far > 0 && (cx != px || cy != py) && !nav.can_traverse(px, py, cx, cy)) break;
            far = cells;
            px = cx;
            py = cy;
        }
        if (far == 0) continue;
        const Spot spot = at(kSpotReach);
        const std::int64_t dx = std::int64_t(spot.first.raw()) - middle.first.raw(), dy = std::int64_t(spot.second.raw()) - middle.second.raw();
        const std::int64_t off = dx * dx + dy * dy;
        if (best && (far < best_far || (far == best_far && off >= best_off))) continue;
        best = spot;
        best_far = far;
        best_off = off;
    }
    return best;
}

std::int64_t raw_dist2(const sim::Unit& u, sim::Fixed x, sim::Fixed y) {
    const std::int64_t dx = std::int64_t(u.x.raw()) - x.raw(), dy = std::int64_t(u.y.raw()) - y.raw();
    return dx * dx + dy * dy;
}

bool near_town(const sim::Unit& u, const std::pair<sim::Fixed, sim::Fixed>& town) {
    return raw_dist2(u, town.first, town.second) <= std::int64_t(kTownReach.raw()) * kTownReach.raw();
}

}

void MissionScript::bind_harvest() {
    if (harvest_old()) return;
    script::Vm& vm = rt_.vm();
    vm.bind_since(script::kRunVersion, "AIDeclareTown", [this](NativeCall& c) {
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(2));
        if (p && c.i(1) >= 0 && c.i(1) < kTownSlots)
            ai_settings_[int(c.i(0))].towns[int(c.i(1))] = {sim::Fixed::from_double(p->x), sim::Fixed::from_double(p->y)};
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AISetMainTown", [this](NativeCall& c) {
        if (c.i(1) >= 0 && c.i(1) < kTownSlots) ai_settings_[int(c.i(0))].main_town = int(c.i(1));
        return Value{};
    });
    if (!native_switch("OMC_GATHER_SPOT_OLD"))
        vm.bind_since(script::kRunVersion, "AIGetGatherLocation", [this](NativeCall& c) {
            const auto it = ai_settings_.find(int(c.i(0)));
            if (it == ai_settings_.end()) return Value{};
            const auto town = it->second.towns.find(c.i(1) < 0 ? it->second.main_town : int(c.i(1)));
            if (town == it->second.towns.end()) return Value{};
            const auto at = open_side(world_.nav(), town->second);
            if (!at) return Value{};
            return Value::of_handle(rt_.make_point(at->first.to_double(), at->second.to_double()));
        });
    if (!native_switch("OMC_REFILL_NEAR_TOWN_OLD"))
        vm.bind_since(script::kRunVersion, "AINearestTownBullyRebuild", [this](NativeCall& c) {
            ai_settings_[int(c.i(0))].near_town_refill = c.b(1);
            return Value{};
        });
    vm.bind_since(script::kRunVersion, "AIGetNextUnusedTownSlot", [this](NativeCall& c) {
        const auto it = ai_settings_.find(int(c.i(0)));
        int slot = 0;
        while (it != ai_settings_.end() && it->second.towns.count(slot)) ++slot;
        return Value::of_int(slot < kTownSlots ? slot : -1);
    });
    vm.bind_since(script::kRunVersion, "AIInitCampaignHarvest", [this](NativeCall& c) {
        ai_settings_[int(c.i(0))].harvests = true;
        return Value{};
    });
}

bool MissionScript::town_free(const sim::Unit& u) const {
    if (u.orders.empty()) return true;
    if (!u.is_worker || u.orders.size() != 1 || u.orders.front().type != sim::OrderType::Gather) return false;
    const auto it = ai_settings_.find(script_player(u.player));
    return it != ai_settings_.end() && it->second.harvests;
}

void MissionScript::step_harvest() {
    if (natives_.ai_time_paused || rt_.vm().now() % script::Vm::kTicksPerSecond != 0) return;
    for (const auto& [player, settings] : ai_settings_) {
        if (!settings.harvests || !campaign_ai(player)) continue;
        const int owner = world_player(player);
        for (const auto& entry : settings.towns) {
            const auto& town = entry.second;
            std::map<std::uint32_t, int> crews;
            std::vector<std::uint32_t> idle;
            bool hall = false;
            for (const sim::Unit& u : world_.units()) {
                if (!u.alive) continue;
                if (u.resource_left > 0 && !u.is_gas && u.resource_kind == 0 && u.player < 0 && !u.hidden && near_town(u, town)) crews.emplace(u.id, 0);
                if (u.player != owner) continue;
                hall = hall || ((u.attributes & sim::kAttrStructure) && u.drop_off_ground && !u.catalog_id.empty() && !u.constructing && !u.flying &&
                                near_town(u, town));
                if (u.is_worker && u.orders.empty() && !unit_fights(u) && town_can_use(player, u.id, true) && !town_calls_.count(unit_handle(u.id)) &&
                    near_town(u, town))
                    idle.push_back(u.id);
            }
            if (!hall || crews.empty() || idle.empty()) continue;
            for (const sim::Unit& u : world_.units())
                if (u.alive && u.is_worker && !u.orders.empty() && u.orders.front().type == sim::OrderType::Gather)
                    if (const auto it = crews.find(u.gather_target); it != crews.end()) ++it->second;
            for (const std::uint32_t id : idle) {
                sim::Unit& w = world_.unit(id);
                auto best = crews.begin();
                for (auto it = crews.begin(); it != crews.end(); ++it)
                    if (it->second < best->second ||
                        (it->second == best->second && raw_dist2(world_.units()[it->first], w.x, w.y) < raw_dist2(world_.units()[best->first], w.x, w.y)))
                        best = it;
                w.gather_target = best->first;
                w.gathers_gas = false;
                sim::Order o;
                o.type = sim::OrderType::Gather;
                if (world_.issue(id, o, false, true, true)) ++best->second;
            }
        }
    }
}

}
