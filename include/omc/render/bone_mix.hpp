#pragma once

#include <array>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "omc/formats/m3.hpp"
#include "omc/render/mat4.hpp"

namespace omc::render {

inline constexpr float kModelFront = -1.5707963f;

struct BoneClip {
    int seq = -1;
    float time_ms = 0.0f;
    float weight = 1.0f;
    int layer = 0;
    bool base = true;
};

struct BoneOwn {
    int seq = -1;
    float time_ms = 0.0f;
    int yaw_bone = -1;
    float yaw_rad = 0.0f;
};

struct BoneTurn {
    int bone = -1;
    float yaw = 0.0f, pitch = 0.0f;
    float yaw_limit = 3.1415927f, pitch_limit = 1.5707963f;
    float front = kModelFront;
};

using BoneSet = std::vector<std::uint8_t>;
using BoneSets = std::unordered_map<int, BoneSet>;

class BoneMixer {
public:
    explicit BoneMixer(const formats::Model& model);

    std::vector<Mat4> world(const std::vector<BoneClip>& clips, const BoneSets& sets = {}, const std::vector<BoneTurn>& turns = {},
                            const BoneOwn& own = {});
    std::vector<Mat4> skin(const std::vector<Mat4>& world) const;

    BoneSet under(const std::vector<int>& roots) const;
    int bone(const std::string& name) const;
    const formats::Model& model() const { return model_; }

private:
    enum Channel { Place, Turn, Size, Seen, kChannels };
    using Tracks = std::vector<std::array<const formats::M3Track*, kChannels>>;
    struct Part {
        float v[kChannels][4];
    };
    const Tracks& tracks(std::uint32_t seq);
    const formats::M3AnimRef& ref(std::size_t bone, int channel) const;

    const formats::Model& model_;
    std::vector<int> order_;
    std::vector<int> parent_;
    std::unordered_map<std::uint32_t, Tracks> tracks_;
    bool visibility_ = true;
};

}
