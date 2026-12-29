#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "omc/formats/m3.hpp"

namespace omc::render {

struct SurfacePicture {
    const formats::Model* model = nullptr;
    std::string layer;
    int channel = -1;
    std::uint32_t w = 0, h = 0;
    std::uint64_t serial = 0;
    std::shared_ptr<const std::vector<std::uint8_t>> rgba;
    bool ok() const { return w && h && rgba && rgba->size() >= std::size_t(w) * h * 4; }
};

inline std::vector<SurfacePicture>& scene_surface_pictures() {
    static thread_local std::vector<SurfacePicture> pictures;
    return pictures;
}

bool moving_layer(const formats::M3Layer& layer);
int picture_channel(const formats::M3Layer& layer);
const SurfacePicture* picture_for(const std::vector<SurfacePicture>& pictures, std::uint64_t model, const std::string& layer, int channel);
std::vector<std::uint8_t> fit_picture(const SurfacePicture& in, std::uint32_t w, std::uint32_t h);

}
