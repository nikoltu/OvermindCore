#include "omc/app/mission_overlay.hpp"

#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <mutex>
#include <string>

#include "omc/casc/storage.hpp"

namespace omc::app {

namespace {

std::string lower_path(std::string path) {
    for (char& c : path) c = c == '\\' ? '/' : char(std::tolower(static_cast<unsigned char>(c)));
    return path;
}

bool read_story_map(const casc::Storage& store, const std::string& map_path) {
    const std::string prefix = lower_path(map_path);
    try {
        store.read_by_name(prefix + "/MapInfo");
    } catch (const std::exception&) {
        return false;
    }
    try {
        store.read_by_name(prefix + "/t3HeightMap");
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

}

bool is_story_map(const casc::Storage& store, const std::string& map_path) {
    if (!is_mission_map_path(map_path)) return false;
    static const bool old = std::getenv("OMC_FIRST_PICTURE_AHEAD_OLD") != nullptr;
    if (old) return read_story_map(store, map_path);
    struct Last {
        std::uint64_t opened = 0, overlay = 0;
        std::string path;
        bool story = false;
    };
    static std::mutex lock;
    static Last last;
    const std::uint64_t opened = store.opened_id(), overlay = store.overlay_id();
    {
        const std::lock_guard<std::mutex> hold(lock);
        if (last.path == map_path && last.opened == opened && last.overlay == overlay) return last.story;
    }
    const bool story = read_story_map(store, map_path);
    const std::lock_guard<std::mutex> hold(lock);
    last = {opened, overlay, map_path, story};
    return story;
}

}
