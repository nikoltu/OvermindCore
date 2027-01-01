#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/render/look_env.hpp"
#include "omc/render/scene_renderer.hpp"

namespace omc::render {

struct LookDevice {
    VkPhysicalDevice pd;
    VkDevice dev;
    VkQueue queue;
    std::uint32_t family;
};

struct LookFrame {
    const std::vector<const SceneInstance*>& live;
    const Camera& cam;
    const std::vector<SceneRenderer::ParticleVertex>& pverts;
    const std::vector<SceneRenderer::ParticleGroup>& pgroups;
    const data::EnvLight* env;
};

std::vector<LookTrial> read_look_trials(const std::string& text);
bool look_trials_asked();
void draw_look_trials(const LookDevice& gpu, SceneRenderer& scene, const LookFrame& frame);

}
