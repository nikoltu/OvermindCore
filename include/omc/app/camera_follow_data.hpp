#pragma once
#include <string>

#include <map>

#include "omc/data/environment.hpp"
#include "omc/render/camera_follow.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {

std::string melee_camera_profile(const data::Catalog& cat);

std::string game_camera_profile(const data::Catalog& cat);

inline float melee_shadow_clip(const data::Catalog& cat) {
    const std::string profile = game_camera_profile(cat);
    if (profile.empty()) return 0.0f;
    const std::map<std::string, double> params = data::camera_params(cat, profile);
    const auto it = params.find("ShadowClip");
    return it == params.end() ? 0.0f : float(it->second);
}

render::CameraFollowParams camera_follow_params(const data::Catalog& cat, const std::string& profile);

}
