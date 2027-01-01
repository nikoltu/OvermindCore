#include "omc/app/replay_fog.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

#include "omc/app/hud_render.hpp"
#include "omc/app/melee_game.hpp"
#include "omc/render/source_id.hpp"
#include "omc/rules/spawn.hpp"

namespace omc::app {

namespace {

bool remembered(const sim::World& w, const sim::Unit& u, int player) {
    if (!u.alive || u.player < 0 || u.player == player || FogVisibility(u.fog_visibility) == FogVisibility::Visible) return false;
    if (w.are_allied(u.player, player) || u.hidden || u.loaded || sim::World::not_drawn(u)) return false;
    return !(u.cloaked_effective() || u.burrowed) || w.revealed_to(player, u.id);
}

bool replay_fog_old() {
    static const bool old = std::getenv("OMC_REPLAY_FOG_OLD") != nullptr;
    return old;
}

}

RememberedBuilding RememberedBuilding::of(const sim::Unit& u) {
    return {u.catalog_id, u.player, u.x, u.y, u.facing, u.speed, u.minimap_radius, u.build_progress, u.attributes, u.constructing, u.flying};
}

bool RememberedBuilding::operator==(const RememberedBuilding& o) const {
    return catalog_id == o.catalog_id && player == o.player && x == o.x && y == o.y && facing == o.facing && speed == o.speed &&
           minimap_radius == o.minimap_radius && build_progress == o.build_progress && attributes == o.attributes &&
           constructing == o.constructing && flying == o.flying;
}

std::size_t ReplayFog::bytes() const {
    std::size_t n = creep ? creep->size() : 0;
    for (const auto& [id, b] : units) n += sizeof(id) + sizeof(b) + b.catalog_id.capacity() + 48;
    return n;
}

std::vector<std::int32_t> creep_vision_index(const sim::CreepGrid& creep, const sim::VisionGrid& vision) {
    const int w = creep.width(), h = creep.height();
    std::vector<std::int32_t> index(std::size_t(w) * std::size_t(h), -1);
    const sim::Fixed half = creep.cell_size() / sim::Fixed::from_int(2);
    for (int cy = 0; cy < h; ++cy)
        for (int cx = 0; cx < w; ++cx) {
            const sim::Fixed wx = creep.origin_x() + creep.cell_size() * sim::Fixed::from_int(cx) + half;
            const sim::Fixed wy = creep.origin_y() + creep.cell_size() * sim::Fixed::from_int(cy) + half;
            int vx = -1, vy = -1;
            vision.to_cell(wx, wy, vx, vy);
            if (vx < 0 || vy < 0 || vx >= vision.width() || vy >= vision.height() || vx > 0xFFFF || vy > 0x7FFF) continue;
            index[std::size_t(cy) * std::size_t(w) + std::size_t(cx)] = std::int32_t(vx | (vy << 16));
        }
    return index;
}

void ReplayFog::look(const sim::World& world, int player, const sim::VisionGrid& vision, const std::vector<std::int32_t>& creep_index) {
    const auto seen = [&vision](const auto& u) { return vision.state_at(u.x, u.y) == sim::Visibility::Visible; };
    const std::vector<sim::Unit>& all = world.units();
    for (auto it = units.begin(); it != units.end();) {
        const std::uint32_t id = it->first;
        const bool here = id < all.size() && remembered(world, all[id], player) && seen(all[id]);
        it = !here && seen(it->second) ? units.erase(it) : std::next(it);
    }
    for (const sim::Unit& u : all) {
        if (remembered(world, u, player) && seen(u)) units.insert_or_assign(u.id, RememberedBuilding::of(u));
    }
    const std::vector<std::uint8_t>& live = world.creep().grid().cells();
    if (live.empty() || creep_index.size() != live.size()) return;
    const bool fresh = !creep || creep->size() != live.size();
    std::shared_ptr<std::vector<std::uint8_t>> next;
    if (fresh) creep = next = std::make_shared<std::vector<std::uint8_t>>(live.size(), std::uint8_t(0));
    for (std::size_t i = 0; i < live.size(); ++i) {
        const std::int32_t at = creep_index[i];
        if (at < 0 || vision.state(at & 0xFFFF, at >> 16) != sim::Visibility::Visible) continue;
        const std::uint8_t v = live[i] ? 1 : 0;
        if ((*creep)[i] == v) continue;
        if (!next) creep = next = std::make_shared<std::vector<std::uint8_t>>(*creep);
        (*next)[i] = v;
    }
}

void MeleeGame::replay_look_at(int player) {
    if (replay_seek_old() || !fog_view_.ground_on || camera_.map_w <= 0.0f || camera_.map_h <= 0.0f) return;
    const std::size_t players = std::min<std::size_t>(16, layout_.players.size()), p = std::size_t(player);
    if (player < 0 || p >= players) return;
    if (replay_.seen.size() < players) replay_.seen.resize(players);
    const sim::Bounds bounds{sim::Fixed(), sim::Fixed(), sim::Fixed::from_double(camera_.map_w), sim::Fixed::from_double(camera_.map_h)};
    sim::VisionGrid& vision = replay_.seen[p];
    vision.compute(world_, player, sim::Fixed::from_int(10), sim::Fixed::from_int(1), bounds,
                   world_.placement().configured() ? &world_.placement() : nullptr);
    if (replay_fog_old()) return;
    if (replay_.fog.size() < players) replay_.fog.resize(players);
    const sim::CreepGrid& creep = world_.creep().grid();
    if (replay_.creep_index.size() != creep.cells().size()) replay_.creep_index = creep_vision_index(creep, vision);
    replay_.fog[p].look(world_, player, vision, replay_.creep_index);
}

void MeleeGame::show_replay_fog(int player) {
    if (replay_fog_old() || fog_view_.reveal || player < 0 || std::size_t(player) >= replay_.fog.size()) return;
    const ReplayFog& fog = replay_.fog[std::size_t(player)];
    fog_view_.seen.assign(world_.units().size(), 0);
    for (const auto& [id, u] : fog.units) {
        if (fog_view_.vision.state_at(u.x, u.y) == sim::Visibility::Visible) {
            if (id < fog_view_.seen.size()) fog_view_.seen[id] = 1;
            continue;
        }
        FogSnapshot s;
        s.catalog_id = u.catalog_id;
        s.player = u.player;
        s.x = float(u.x.to_double());
        s.y = float(u.y.to_double());
        s.minimap_radius = float(u.minimap_radius.to_double());
        s.constructing = u.constructing;
        s.build_progress = float(u.build_progress.to_double());
        if (model_can_wait(u.catalog_id, s.x, s.y)) s.late = std::make_shared<const RememberedBuilding>(u);
        else pose_replay_snapshot(id, u, s);
        fog_view_.snapshots[id] = std::move(s);
    }
    const sim::CreepGrid& live = world_.creep().grid();
    if (!fog.creep || fog.creep->size() != live.cells().size()) return;
    fog_view_.creep_seen.configure(live.width(), live.height(), live.cell_size(), live.origin_x(), live.origin_y());
    fog_view_.creep_seen.cells_mut() = *fog.creep;
    fog_view_.creep_vis_index = replay_.creep_index;
    fog_view_.creep_seen_dims = creep_seen_dims(live, fog_view_.vision);
    fog_view_.creep_seen_tick = -1;
    fog_view_.creep_seen_dirty = true;
}

void MeleeGame::pose_replay_snapshot(std::uint32_t id, const RememberedBuilding& u, FogSnapshot& s) {
    if (!models_ || !ui_store_ || !cat_) return;
    const formats::Model* m = u.constructing ? models_->ensure_build(*ui_store_, u.catalog_id) : nullptr;
    const bool rising = m != nullptr;
    if (!m)
        for (const auto& swap : upgrade_model_swaps(u.catalog_id))
            if (world_.has_upgrade(u.player, swap.first) && (m = models_->cmodel(*ui_store_, swap.second)) != nullptr) break;
    if (!m) m = models_->ensure(*ui_store_, u.catalog_id);
    const std::array<float, 3> scale = unit_draw_scale(cat_, u.catalog_id);
    const float z = display_height(u.catalog_id, u.flying) + (u.flying ? air_z_at(s.x, s.y) : ground_z_at(s.x, s.y));
    const bool placed = id < driver_.spawn_facing_set.size() && driver_.spawn_facing_set[id];
    const float yaw = placed ? driver_.spawn_facing[id] : float(cat_->unit_facing_radians(u.catalog_id));
    s.inst.model = m;
    s.inst.world = render::translation(s.x, s.y, z) * render::rotation_z(yaw + 1.5707963f) *
                   render::scaling(scale[0], scale[1], scale[2]);
    s.inst.team = team_colour_for(cat_, u.player, false);
    s.inst.source_id = render::source_id(render::SourceKind::Unit, id);
    s.inst.trail_id = 0;
    if (m) {
        const std::vector<std::string> birth{"Birth"}, stand{"Stand"};
        int seq = render::select_sequence(*m, rising ? birth : stand, id);
        if (seq < 0) seq = render::select_sequence(*m, rising ? stand : birth, id);
        s.inst.seq = seq;
        if (rising && seq >= 0)
            s.inst.time_ms = std::clamp(s.build_progress, 0.0f, 1.0f) * float(m->sequences[std::size_t(seq)].length_ms());
    }
    if (u.speed.raw() != 0 || u.flying || (u.constructing && cat_->unit_race_index(u.catalog_id) == 1)) return;
    sim::Unit body;
    body.id = id;
    body.catalog_id = u.catalog_id;
    body.player = u.player;
    body.x = u.x;
    body.y = u.y;
    body.facing = u.facing;
    body.speed = u.speed;
    body.attributes = u.attributes;
    if (const formats::Model* q = splat_quad_for(body)) {
        s.splat.model = q;
        s.splat.world = render::translation(s.x, s.y, 0.03f);
        s.splat.team = (u.attributes & sim::kAttrStructure) != 0 ? s.inst.team : decltype(s.splat.team){0.0f, 0.0f, 0.0f, -1.0f};
        s.splat.seq = -1;
        s.has_splat = true;
    }
}

}
