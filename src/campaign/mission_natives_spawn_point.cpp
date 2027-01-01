#include <algorithm>
#include <string>
#include <vector>

#include "omc/campaign/mission_natives_state.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr int kSpawnPointTries = 64;
constexpr std::uint64_t kSpawnPointSteps = 4096;

}

void MissionScript::bind_spawn_point_native() {
    const script::Program& program = rt_.vm().program();
    const auto known = program.native_index.find("AIRandomSpawnPoint");
    if (known == program.native_index.end()) return;
    int place = -1;
    std::vector<int> reach;
    const std::vector<int>& params = program.natives[std::size_t(known->second)].params;
    for (int k = 0; k < int(params.size()); ++k) {
        const script::TypeInfo& t = program.type(params[std::size_t(k)]);
        if (place < 0 && t.kind == script::TypeKind::Handle && (t.name == "point" || t.name == "region")) place = k;
        if (t.kind == script::TypeKind::Fixed) reach.push_back(k);
    }
    bind_room("AIRandomSpawnPoint", [this, place, reach](NativeCall& c) {
        if (place < 0) return Value{};
        const auto* region = rt_.vm().as<RegionObj>(c.i(place));
        const auto* around = rt_.vm().as<script::PointObj>(c.i(place));
        double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        const double far = reach.empty() ? 0.0 : std::max(c.f(reach.back()), 0.0);
        const double near = reach.size() > 1 ? std::clamp(c.f(reach.front()), 0.0, far) : 0.0;
        float rx0 = 0, ry0 = 0, rx1 = 0, ry1 = 0;
        if (region && !region->entire_map && region->region.bounds(rx0, ry0, rx1, ry1)) {
            x0 = rx0, y0 = ry0, x1 = rx1, y1 = ry1;
        } else if (region && region->entire_map) {
            x1 = world_.nav().width(), y1 = world_.nav().height();
        } else if (around) {
            x0 = around->x - far, y0 = around->y - far, x1 = around->x + far, y1 = around->y + far;
        } else {
            return Value{};
        }
        const auto fits = [&](double x, double y) {
            if (region && !region->entire_map && !region->region.contains(float(x), float(y))) return false;
            if (around) {
                const double d2 = (x - around->x) * (x - around->x) + (y - around->y) * (y - around->y);
                if (d2 > far * far || d2 < near * near) return false;
            }
            if (!world_.nav().configured()) return true;
            int cx = 0, cy = 0;
            world_.nav().to_cell(sim::Fixed::from_double(x), sim::Fixed::from_double(y), cx, cy);
            return world_.nav().in_bounds(cx, cy) && !world_.nav().is_blocked_cell(cx, cy);
        };
        for (int k = 0; k < kSpawnPointTries; ++k) {
            const double fx = double(rt_.random_next() % kSpawnPointSteps) / double(kSpawnPointSteps);
            const double fy = double(rt_.random_next() % kSpawnPointSteps) / double(kSpawnPointSteps);
            const double x = x0 + (x1 - x0) * fx, y = y0 + (y1 - y0) * fy;
            if (fits(x, y)) return Value::of_handle(rt_.make_point(x, y));
        }
        return Value::of_handle(rt_.make_point(0.5 * (x0 + x1), 0.5 * (y0 + y1)));
    });
}

}
