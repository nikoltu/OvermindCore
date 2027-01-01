#pragma once

#include <array>
#include <string>
#include <cstdint>
#include <vector>

#include "omc/render/mat4.hpp"
#include "omc/render/scene.hpp"

namespace omc {
namespace casc {
class Storage;
}
namespace data {
struct EnvLight;
}
namespace formats {
struct Model;
}
}

namespace omc::app {

struct CutsceneActorPose {
    const formats::Model* model = nullptr;
    render::Mat4 world = render::Mat4::identity();
    float time_ms = 0.0f;
    double run_ms = -1.0;
    std::string anim;
    std::array<float, 3> tint = {1.0f, 1.0f, 1.0f};
    float opacity = 1.0f;
    std::array<float, 4> team = {0.0f, 0.0f, 0.0f, -1.0f};
    struct Overlay {
        std::string anim;
        float time_ms = 0.0f;
        float weight = 0.0f;
    };
    std::vector<Overlay> overlays;
};

std::vector<std::uint8_t> render_cutscene(casc::Storage& store, const std::vector<CutsceneActorPose>& actors, const render::Camera& cam,
                                          std::uint32_t w, std::uint32_t h, const data::EnvLight* env);

}
