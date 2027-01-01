#pragma once

#include <cstdint>
#include <memory>
#include <vector>

#include "omc/render/anim.hpp"

namespace omc::render {

bool frame_pose_old();

float pose_reach(const formats::Model& model);
bool bone_reaches(const formats::Model& model, std::vector<float>& reach, std::vector<float>& scale);

class FramePoses {
public:
    void begin();
    int want(const formats::Model& model, std::uint32_t seq, float time_ms, int yaw_bone, float yaw_rad, const ClipLayers* global, const LookAims* look);
    void solve();
    const std::vector<Mat4>& at(int entry) const { return entries_[std::size_t(entry)]->world; }
    const std::vector<Mat4>& get(const formats::Model& model, std::uint32_t seq, float time_ms, int yaw_bone, float yaw_rad, const ClipLayers* global,
                                 const LookAims* look);
    std::size_t size() const { return used_; }
    std::size_t computed() const { return computed_; }

private:
    struct Entry {
        const formats::Model* model = nullptr;
        const void* bones = nullptr;
        std::size_t bone_count = 0;
        std::uint64_t identity = 0, hash = 0;
        std::uint32_t seq = 0, time = 0, yaw = 0;
        int yaw_bone = -1;
        bool has_global = false, has_look = false, ready = false;
        ClipLayers global;
        LookAims look;
        std::vector<Mat4> world;
    };
    struct Slot {
        std::uint64_t round = 0;
        int entry = -1;
    };
    static void compute(Entry& e);
    void grow();

    std::vector<std::unique_ptr<Entry>> entries_, last_;
    std::vector<Slot> table_, last_table_;
    std::vector<int> todo_;
    std::size_t used_ = 0, pending_ = 0, computed_ = 0;
    std::uint64_t round_ = 1;
};

}
