#include "omc/app/room_floor.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>

#include "omc/app/control.hpp"

namespace omc::app {

namespace {

bool room_ground_old() {
    static const bool old = std::getenv("OMC_ROOM_FLOOR_GROUND_OLD") != nullptr;
    return old;
}

bool carries_floor(const MatchScene::PickPose& p) { return p.model && !p.model->floors.empty(); }

}

void RoomFloor::follow(const std::vector<MatchScene::PickPose>& drawn, const std::vector<sim::Unit>& units) {
    const auto shown = [&](std::size_t i) { return i < units.size() && units[i].alive && !units[i].hidden && !sim::World::not_drawn(units[i]); };
    std::vector<Set> sets;
    for (std::size_t i = 0; i < drawn.size(); ++i)
        if (carries_floor(drawn[i]) && (room_ground_old() || shown(i))) sets.push_back({drawn[i].model, drawn[i].world});
    if (std::equal(sets.begin(), sets.end(), sets_.begin(), sets_.end(),
                   [](const Set& a, const Set& b) { return a.model == b.model && (room_ground_old() || a.world.m == b.world.m); }))
        return;
    sets_ = std::move(sets);
    ground_.clear();
    for (const Set& p : sets_) {
        for (const formats::M3Floor& floor : p.model->floors) {
            render::Mat4 bind, rest;
            const std::size_t at = std::size_t(floor.bone) * 16;
            if (at + 16 > p.model->inverse_bind.size()) continue;
            std::copy_n(p.model->inverse_bind.begin() + std::ptrdiff_t(at), 16, bind.m.begin());
            if (!invert_mat4(bind, rest)) continue;
            const render::Mat4 to_world = p.world * rest;
            for (std::size_t f = 0; f + 2 < floor.faces.size(); f += 3) {
                Triangle t;
                for (std::size_t c = 0; c < 3; ++c) {
                    const float* v = &floor.points[std::size_t(floor.faces[f + c]) * 3];
                    for (std::size_t a = 0; a < 3; ++a)
                        t.p[c][a] = v[0] * to_world.m[a] + v[1] * to_world.m[4 + a] + v[2] * to_world.m[8 + a] + to_world.m[12 + a];
                }
                ground_.push_back(t);
            }
        }
    }
}

float RoomFloor::top_at(float x, float y) const {
    float top = 0.0f;
    for (const Triangle& t : ground_) {
        const auto& p = t.p;
        const float ux = p[1][0] - p[0][0], uy = p[1][1] - p[0][1], vx = p[2][0] - p[0][0], vy = p[2][1] - p[0][1];
        const float area = ux * vy - uy * vx;
        if (std::fabs(area) < 1e-9f) continue;
        const float dx = x - p[0][0], dy = y - p[0][1];
        const float u = (dx * vy - dy * vx) / area, v = (ux * dy - uy * dx) / area;
        if (u < 0.0f || v < 0.0f || u + v > 1.0f) continue;
        top = std::max(top, p[0][2] + u * (p[1][2] - p[0][2]) + v * (p[2][2] - p[0][2]));
    }
    return top;
}

float RoomFloor::height(const data::Catalog& cat, const sim::Unit& unit, const std::vector<sim::Unit>& units, const std::vector<MatchScene::PickPose>& drawn, float x,
                        float y, float ground) {
    static const bool old = std::getenv("OMC_STORY_FLOOR_OLD") != nullptr;
    if (old) return 0.0f;
    const auto [known, fresh] = on_floor_.try_emplace(unit.catalog_id, false);
    if (fresh) known->second = !cat.unit_flag(unit.catalog_id, "IgnoreTerrainZInit");
    if (!known->second) return 0.0f;
    if (!room_ground_old() && unit.id < drawn.size() && carries_floor(drawn[unit.id])) return 0.0f;
    follow(drawn, units);
    return room_ground_old() ? top_at(x, y) : std::max(0.0f, top_at(x, y) - ground);
}

}
