#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>

#include "omc/render/scene_renderer.hpp"

namespace omc::render {

class UploadSlices {
public:
    static constexpr std::size_t kFrameBytes = std::size_t(8) << 20;
    static constexpr double kFrameMs = 4.0;

    void begin();
    bool shown(SceneRenderer& to, const formats::Model& m, std::uint64_t version, const casc::Storage* storage, const std::string& texture_root);
    void serve_awaited(SceneRenderer& to, const casc::Storage* storage, const std::string& texture_root);

private:
    struct Step {
        std::weak_ptr<const std::uint64_t> alive;
        bool decoded = false;
        int missed = 0;
        std::uint64_t seen = 0;
        TakenPictures taken;
    };
    bool spent() const;
    std::unordered_map<std::uint64_t, Step> steps_;
    std::uint64_t frame_ = 0;
    std::size_t left_ = 0;
    bool any_ = false;
    std::chrono::steady_clock::time_point since_;
};

}
