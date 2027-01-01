#include "omc/campaign/scene_state.hpp"

#include <cstdio>

#include "omc/campaign/mission_script.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

namespace {

std::string number(double v) {
    char b[48];
    std::snprintf(b, sizeof b, "%.3f", v);
    return b;
}

void add_value(const script::Vm& vm, SceneState& o, const std::string& name, int type, std::size_t at) {
    const script::Program& program = vm.program();
    const script::TypeInfo& t = program.types[std::size_t(type)];
    if (t.kind == script::TypeKind::Array) {
        const int size = program.types[std::size_t(t.elem)].size;
        for (int k = 0; k < t.count; ++k) add_value(vm, o, name + "[" + std::to_string(k) + "]", t.elem, at + std::size_t(k * size));
        return;
    }
    if (t.kind == script::TypeKind::Struct) {
        for (const script::FieldInfo& f : program.structs[std::size_t(t.struct_id)].fields) add_value(vm, o, name + "." + f.name, f.type, at + std::size_t(f.offset));
        return;
    }
    const script::Value& v = vm.global_at(at);
    if (t.kind == script::TypeKind::String || t.kind == script::TypeKind::Text) {
        if (v.s && !v.s->empty()) o[name] = *v.s;
    } else if (v.i != 0) {
        o[name] = t.kind == script::TypeKind::Handle ? std::string("set") : std::to_string(v.i);
    }
}

}

std::map<std::size_t, std::string> scene_unit_names(const sim::World& world, std::size_t known) {
    std::map<std::size_t, std::string> names;
    std::map<std::string, int> made;
    for (std::size_t i = 0; i < world.units().size(); ++i) {
        const sim::Unit& u = world.units()[i];
        if (i < known) names[i] = std::to_string(i + 1);
        else if (u.alive) names[i] = "new " + u.catalog_id + " " + std::to_string(++made[u.catalog_id]);
    }
    return names;
}

SceneState scene_state(const MissionScript& m, const sim::World& world, int player, std::size_t known) {
    SceneState o;
    const std::map<std::size_t, std::string> names = scene_unit_names(world, known);
    const double now = double(m.runtime().vm().now());
    const auto& p = m.presentation();
    const RoomState& room = m.room_state();
    o["scene"] = std::to_string(p.cinematic);
    o["mode"] = std::to_string(p.ui_mode);
    o["bars"] = number(p.letterbox(now));
    o["fade"] = number(p.fade(now));
    const SceneOverlay& overlay = m.screen_marks().overlay;
    o["overlay"] = overlay.shown(now) > 0.0 ? overlay.image + " " + number(overlay.shown(now)) : std::string();
    o["world"] = std::to_string(p.world_visible);
    o["cursor"] = std::to_string(p.cursor_visible);
    o["light"] = m.story_lighting();
    const FogLook& fog = m.hub_view().fog;
    o["fog"] = std::to_string(room.fog_enabled) + " " + number(fog.density) + " " + number(fog.falloff) + " " + number(fog.start_height) + " " +
               std::to_string(fog.color.r) + "," + std::to_string(fog.color.g) + "," + std::to_string(fog.color.b);
    for (int c = 0; c < 16; ++c)
        if (const double v = m.channel_volume(player, c); v != 1.0) o["volume " + std::to_string(c)] = number(v);
    const auto& music = m.music();
    o["music"] = music.soundtrack + " " + std::to_string(music.cue) + (music.paused ? " paused" : "");
    o["lines"] = std::to_string(m.captions().size());
    o["speed"] = std::to_string(m.runtime().game_speed()) + (m.runtime().speed_locked() ? " locked" : "");
    for (const std::int64_t h : m.selection(player))
        if (const auto it = names.find(std::size_t(h - 1)); it != names.end()) o["selected"] += it->second + ", ";
    o["panel"] = std::to_string(console_shown(m, m.runtime().vm().now()));
    o["cursor rest"] = number(m.screen_marks().scene.cursor_rest);
    if (const auto look = m.hub_view().looks.find(player); look != m.hub_view().looks.end() && room.cameras.count(player)) o["room look"] = number(look->second.x) + " " + number(look->second.y);
    o["shakes"] = std::to_string(m.hub_view().shakes.size());
    o["camera lock"] = std::to_string(m.natives().camera_locked.size());
    if (const auto cam = room.cameras.find(player); cam != room.cameras.end()) o["room camera"] = std::to_string(cam->second.unit) + " " + cam->second.camera;
    for (const auto& [id, q] : m.portraits().portraits()) o["portrait " + std::to_string(id)] = q.model + " " + q.film.path + " " + q.animation + " " + std::to_string(q.visible);
    for (const UnitTexture& t : room.textures) o["texture " + std::to_string(t.unit) + " " + t.slot] = t.file;
    for (const UnitFilm& f : room.films) o["film " + std::to_string(f.unit) + " " + f.slot] = f.flags & kFilmLoops ? "loops" : "once";
    for (const ActorLook& l : room.looks) {
        std::string& all = o["looks"];
        all += std::to_string(l.unit) + ":" + l.name + ":" + number(l.level(now)) + " ";
    }
    for (const auto& [i, id] : names) {
        const sim::Unit& u = world.units()[i];
        const std::string name = "unit " + id;
        if (!u.alive) {
            o[name] = "gone";
            continue;
        }
        o[name] = u.catalog_id + (m.hidden(std::int64_t(i) + 1) ? " hidden" : "") + (u.script_paused ? " paused" : "");
        o["place " + id] = number(u.x.to_double()) + " " + number(u.y.to_double());
        o["turn " + id] = number(u.facing.to_double());
        o["owner " + id] = std::to_string(m.script_player(u.player));
    }
    for (const script::GlobalInfo& g : m.runtime().vm().program().globals)
        if (!g.is_const) add_value(m.runtime().vm(), o, "variable " + g.name, g.type, std::size_t(g.offset));
    return o;
}

}
