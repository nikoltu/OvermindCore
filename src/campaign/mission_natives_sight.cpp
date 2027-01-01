#include <cmath>

#include "omc/campaign/mission_script.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr double kRegionStep = 4096.0;

float region_shift(double from, double to) { return float(std::floor((to - from) * kRegionStep + 0.5) / kRegionStep); }

}

void move_region(formats::MapRegion& region, double x, double y) {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    if (!region.bounds(x0, y0, x1, y1)) return;
    const float dx = region_shift((double(x0) + double(x1)) * 0.5, x), dy = region_shift((double(y0) + double(y1)) * 0.5, y);
    if (dx == 0.0f && dy == 0.0f) return;
    for (formats::RegionShape& s : region.shapes) {
        if (s.kind == formats::RegionShape::Kind::Circle) {
            s.cx += dx;
            s.cy += dy;
        } else {
            s.x0 += dx;
            s.x1 += dx;
            s.y0 += dy;
            s.y1 += dy;
        }
    }
}

void MissionScript::move_attached_regions() {
    for (auto it = natives_.region_units.begin(); it != natives_.region_units.end();) {
        RegionObj* r = rt_.vm().as<RegionObj>(it->first);
        const sim::Unit* u = unit(it->second.unit);
        if (!r || !u) {
            it = natives_.region_units.erase(it);
            continue;
        }
        if (u->alive) move_region(r->region, u->x.to_double() + it->second.x, u->y.to_double() + it->second.y);
        ++it;
    }
}

void MissionScript::bind_sight_natives() {
    bind_room("VisIsVisibleForPlayer", [this](NativeCall& c) {
        const std::int64_t player = c.i(0);
        const auto* p = rt_.vm().as<script::PointObj>(c.i(1));
        const int wp = player >= 0 && player < 16 ? world_player(int(player)) : -1;
        if (!p || wp < 0) return Value::of_bool(false);
        sim::Unit probe;
        probe.x = sim::Fixed::from_double(p->x);
        probe.y = sim::Fixed::from_double(p->y);
        return Value::of_bool(world_.visible_to(wp, probe));
    });
    bind_room("CameraSetBounds", [this](NativeCall& c) {
        const auto* g = rt_.vm().as<script::PlayerGroupObj>(c.i(0));
        const auto* r = rt_.vm().as<RegionObj>(c.i(1));
        if (!g || !r) return Value{};
        CameraBounds b;
        const bool some = !r->entire_map && r->region.bounds(b.x0, b.y0, b.x1, b.y1);
        if (!some && !r->entire_map) return Value{};
        b.minimap = c.b(2);
        for (int p : g->players) {
            if (some) natives_.camera_bounds[p] = b;
            else natives_.camera_bounds.erase(p);
        }
        return Value{};
    });
    bind_room("RegionAttachToUnit", [this](NativeCall& c) {
        const auto* r = rt_.vm().as<RegionObj>(c.i(0));
        const auto* offset = rt_.vm().as<script::PointObj>(c.i(2));
        if (!r || r->entire_map || !unit(c.i(1))) return Value{};
        RegionUnit& at = natives_.region_units[c.i(0)];
        at.unit = c.i(1);
        at.x = offset ? offset->x : 0.0;
        at.y = offset ? offset->y : 0.0;
        move_attached_regions();
        return Value{};
    });
}

}
