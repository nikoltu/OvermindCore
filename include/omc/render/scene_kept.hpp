#pragma once

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "omc/render/scene.hpp"

namespace omc::render {

bool scene_kept_old();

RenderResult render_scene_kept(const std::string& key, const std::vector<SceneInstance>& instances, uint32_t width, uint32_t height,
                               const Camera& cam, const casc::Storage* storage, const data::EnvLight* env);

void release_kept_scenes();
void release_portrait_scenes();

std::size_t kept_scene_count();

inline bool menu_targets_old() {
    static const bool old = std::getenv("OMC_MENU_TARGETS_OLD") != nullptr;
    return old;
}

inline std::string& kept_scene_tag() {
    static std::string tag;
    return tag;
}

inline bool scene_ahead_old() {
    static const bool old = std::getenv("OMC_BACKDROP_AHEAD_OLD") != nullptr;
    return old;
}

inline bool& scene_ahead() {
    static bool on = false;
    return on;
}

struct SceneAheadStats {
    std::uint64_t submitted = 0, hits = 0, misses = 0, failed = 0;
    std::int64_t pending_bytes = 0;
};

void drop_scene_ahead();

inline SceneAheadStats& scene_ahead_stats() {
    static SceneAheadStats s;
    return s;
}

std::uint64_t scene_signature(const std::vector<const SceneInstance*>& live, const std::vector<const SceneInstance*>* light_only, const Camera& cam,
                              uint32_t width, uint32_t height, const data::EnvLight* env);

}
