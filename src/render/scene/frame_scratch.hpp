#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "gpu_context.hpp"
#include "omc/render/frame_poses.hpp"
#include "omc/render/frame_ring.hpp"
#include "omc/render/gpu_prof.hpp"
#include "omc/render/mat4.hpp"

namespace omc::render {

struct BoneSlot {
    Buffer buf;
    std::size_t bones = 0;
    VkDescriptorSet set = VK_NULL_HANDLE;
    void drop() {
        buf = Buffer{};
        bones = 0;
    }
};

struct BoneJob {
    std::size_t inst = 0;
    int main = -1, plain = -1, reach = -1, prev = -1, prev2 = -1, next = -1;
    std::uint32_t weight = 0, weight2 = 0;
};

struct FrameSlot {
    VkDescriptorSet global_set = VK_NULL_HANDLE;
    Buffer globals, fx, fog_stage, particles;
    uint32_t fx_cap = 0;
    std::size_t fog_stage_bytes = 0;
    VkDeviceSize particles_size = 0;
    void* particles_at = nullptr;
    int cloak_tile = -1;
    Unique<VkDescriptorPool> bone_pool, part_pool;
    std::vector<Unique<VkDescriptorPool>> bone_pools_extra, part_pools_extra;
    std::vector<BoneSlot> bone_slots;
    BoneSlot still_bones;
    std::vector<Buffer> bonebufs;
    std::vector<VkDeviceSize> bone_cap;
    GpuPassTimer timer;

    void fit_fx(const GpuContext& gpu, std::uint32_t records);
    void fit_bones(const GpuContext& gpu, VkDescriptorSetLayout layout, BoneSlot& slot, std::size_t bones);
};

struct FrameSlots {
    Unique<VkDescriptorPool> global_pool;
    std::array<FrameSlot, kMostFramesInFlight> at;

    void create_sets(const GpuContext& gpu, std::size_t count, VkDescriptorSetLayout layout, VkImageView shadow_view, VkImageView fog_view);
    void create_pools(const GpuContext& gpu, std::size_t count);
    bool bound() const { return at[0].global_set != VK_NULL_HANDLE; }
    void write_globals(VkDevice dev, VkWriteDescriptorSet w) const;
};

struct FrameLight {
    Vec3 pos, col;
    float att_near = 0.0f, att_far = 0.0f;
    Vec3 spot_dir{0, 0, 0};
    float cos_outer = 0.0f, cone_scale = 0.0f;
    float spec_scale = 0.0f, spec_packed = 0.0f;
    bool casts = false;
};

struct ShadowLater {
    std::size_t inst, draw;
    std::array<float, 12> mask;
    bool cuts, still, facing;
    std::uint32_t first, count;
    VkBuffer list;
};

struct TrailSample { float t; Vec3 p; };

struct FrameScratch {
    FramePoses poses;
    std::vector<std::array<Vec3, 2>> inst_aabb;
    std::vector<std::uint8_t> rough_box;
    std::vector<std::size_t> box_list;
    Vec3 aabb_min{0, 0, 0}, aabb_max{0, 0, 0};
    std::vector<FrameLight> lights;
    std::size_t lights_seen = 0, lights_drawn = 0, lamps_casting = 0;
    std::uint32_t lit_drawn = 0, lit_culled = 0, lit_light = 0;
    std::uint32_t shadow_culled = 0;
    std::vector<BoneJob> bone_jobs;
    std::vector<int> bone_first;
    std::vector<VkDescriptorSet> bone_set;
    std::vector<std::uint8_t> seen, in_view, in_light, in_lamp;
    std::vector<ShadowLater> shadow_later;
    std::vector<std::uint8_t> shadow_solid;
    std::vector<float> fx_floats;
    std::vector<std::uint32_t> fx_index, draw_fx, draw_fx_at;
    std::unordered_map<std::uint64_t, std::vector<TrailSample>> trails;

    Vec3 trail_origin(std::uint64_t key, float now_s, float age_s, const Vec3& current) const;
    void trail_note(std::uint64_t key, float now_s, const Vec3& current);
};

}
