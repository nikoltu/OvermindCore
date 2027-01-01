#include "omc/campaign/mission_script.hpp"

#include <algorithm>
#include <cstdlib>
#include <sstream>

#include "omc/formats/film_name.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

bool MissionScript::tell_film(std::int64_t handle, const std::string& msg) {
    if (msg.rfind("Texture", 0) != 0 || !room_rules_ || native_switch("OMC_UNIT_FILMS_OLD")) return false;
    if (handle < 0 ? !portraits_->portrait(std::int32_t(-handle)) : !unit(handle)) return false;
    const bool screens = !native_switch("OMC_SURFACE_FILMS_OLD");
    std::istringstream words(msg);
    std::string verb;
    words >> verb;
    if (screens && verb == "TextureVideoStopAll") {
        room_.stop_films(handle);
        return true;
    }
    if (screens && verb == "TextureSelectById") {
        std::string id;
        words >> id;
        if (id.size() > 1 && id.front() == '{' && id.back() == '}') id = id.substr(1, id.size() - 2);
        const TextureDef def = textures_ ? textures_->find(id) : TextureDef{};
        if (!formats::film_file(def.file)) {
            std::vector<UnitTexture>& chosen = room_.textures;
            chosen.erase(std::remove_if(chosen.begin(), chosen.end(), [&](const UnitTexture& t) { return t.unit == handle && (id.empty() || t.slot == def.slot); }),
                         chosen.end());
            return false;
        }
        rt_.log("unit_texture", std::to_string(handle) + " " + def.slot + " " + def.file);
        room_.choose_texture(handle, def.slot, def.file);
        return true;
    }
    const bool play = verb == "TextureVideoPlay";
    if (!play && verb != "TextureVideoStop") return false;
    const std::size_t from = msg.find(' ') + 1;
    std::string slot = msg.substr(from, msg.rfind(' ') - from);
    std::vector<std::string> parts;
    for (std::string part; words >> part;) parts.push_back(part);
    const bool written = screens && play && parts.size() >= 3;
    if (screens && !parts.empty()) slot = parts.front();
    rt_.log(play ? "unit_film" : "unit_film_stop", std::to_string(handle) + " " + slot);
    if (!play) {
        room_.stop_film(handle, slot);
        return true;
    }
    UnitFilm film;
    film.unit = handle;
    film.slot = slot;
    film.start_tick = rt_.vm().now();
    if (written) {
        film.fps = std::int32_t(std::atoi(parts[1].c_str()));
        for (std::size_t k = 2; k < parts.size(); ++k) film.flags |= parts[k] == "Looping" ? kFilmLoops : parts[k] == "Synced" ? kFilmSynced : 0;
    } else if (const auto it = hub_.videos.find(slot); it != hub_.videos.end()) {
        film.component = it->second.component;
        film.fps = it->second.fps;
        film.flags = it->second.flags;
        film.sound = it->second.sound;
        film.attach = it->second.attach;
    }
    room_.play_film(std::move(film));
    return true;
}

void MissionScript::bind_room_natives() {
    script::Vm& vm = rt_.vm();
    auto bind = [&](const char* name, script::NativeFn fn) {
        if (vm.bound(name)) vm.bind_since(script::kRunVersion, name, std::move(fn));
    };
    bind("GameSetBackground", [this](NativeCall& c) {
        if (!room_rules_ || c.argc < 2) return Value{};
        rt_.log("background", c.s(1));
        room_.set_background(c.i(0), c.s(1), c.argc > 2 ? c.f(2) : 100.0, rt_.vm().now());
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "TextureGetSlotName", [this](NativeCall& c) { return Value::of_string(textures_ ? textures_->find(c.s(0)).slot : std::string()); });
    vm.bind_since(script::kRunVersion, "TextureGetSlotComponent", [this](NativeCall& c) { return Value::of_int(textures_ ? textures_->find(c.s(0)).component : 0); });
    bind("CameraSetVerticalFieldOfView", [this](NativeCall& c) {
        if (room_rules_ && c.argc > 1 && !native_switch("OMC_ROOM_FOV_OLD")) room_.fov_upright[std::int32_t(c.i(0))] = c.b(1);
        return Value{};
    });
    bind("CameraUseHeightSmoothing", [this](NativeCall& c) {
        if (room_rules_ && c.argc > 1 && !native_switch("OMC_ROOM_SMOOTHING_OLD")) room_.smoothing[std::int32_t(c.i(0))] = c.b(1);
        return Value{};
    });
}

}
