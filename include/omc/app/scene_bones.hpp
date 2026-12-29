#pragma once

#include <map>
#include <string>
#include <vector>

#include "omc/campaign/scene_animation.hpp"
#include "omc/render/bone_mix.hpp"

namespace omc::app {

std::vector<campaign::SceneClip> scene_clips(const formats::Model& model, const std::string& group);

struct SceneBonePose {
    std::vector<render::Mat4> world;
    std::vector<render::Mat4> skin;
    bool empty() const { return world.empty(); }
};

class SceneBones {
public:
    explicit SceneBones(const formats::Model& model);

    bool set_layer(const std::string& layer, const std::vector<std::string>& roots);
    bool set_part(const std::string& part, const std::string& bone, float yaw_limit, float pitch_limit, float front = render::kModelFront);

    SceneBonePose pose(const std::vector<campaign::ScenePose>& poses, const std::vector<campaign::SceneLookPose>& looks, double tick_part,
                       const render::BoneOwn& own = {});

private:
    render::BoneMixer mixer_;
    std::map<std::string, int> sequences_;
    std::map<std::string, render::BoneSet> layers_;
    std::map<std::string, render::BoneTurn> parts_;
};

}
