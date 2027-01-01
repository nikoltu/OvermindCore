#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

#include "frame_scratch.hpp"
#include "gpu_context.hpp"
#include "omc/render/frame_ring.hpp"
#include "omc/render/vk_helpers.hpp"
#include "omc/render/vk_raii.hpp"
#include "scene_pipelines.hpp"

namespace omc::render {

struct SceneTargets;

struct VolumeSums {
    std::uint32_t width = 0, height = 0, divisor = 1;
    struct Sum {
        Image image;
        Unique<VkFramebuffer> fb;
        Unique<VkDescriptorPool> pool;
        VkDescriptorSet set = VK_NULL_HANDLE;
    };
    std::vector<Sum> at;

    void fit(const GpuContext& gpu, FrameRing& frames, const ScenePipelines& pipes, std::uint32_t w, std::uint32_t h, std::size_t count);
};

struct RenderTargets {
    std::uint32_t width = 0, height = 0;
    VkFormat ldr_format = VK_FORMAT_UNDEFINED;
    std::uint64_t generation = 0;

    Image color, ldr, depth;
    Image copy, depth_copy;
    std::uint32_t copy_w = 0, copy_h = 0;
    Image bloom_a, bloom_b, bloom_c;
    std::uint32_t bloom_w = 0, bloom_h = 0;
    Unique<VkFramebuffer> lit_fb, tm_fb, ao_fb;
    Unique<VkFramebuffer> bloom_fb_a, bloom_fb_b, bloom_fb_c;

    Unique<VkDescriptorPool> tm_pool, bloom_pool;
    VkDescriptorSet tm_set = VK_NULL_HANDLE;
    VkDescriptorSet bloom_set[4] = {VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE};

    void create_tonemap_set(const GpuContext& gpu, VkDescriptorSetLayout layout, VkImageView fog);
    void create_bloom_sets(const GpuContext& gpu, VkDescriptorSetLayout layout);
    void create(const GpuContext& gpu, UploadQueue& uploads, const ScenePipelines& pipes, FrameSlots& slots, SceneTargets* shared);

private:
    void create_colour(const GpuContext& gpu, UploadQueue& uploads, FrameSlots& slots, const SceneTargets* from);
    void create_depth(const GpuContext& gpu, UploadQueue& uploads, FrameSlots& slots, const SceneTargets* from);
    void create_framebuffers(const GpuContext& gpu, const ScenePipelines& pipes);
    void create_bloom(const GpuContext& gpu, UploadQueue& uploads, const ScenePipelines& pipes, const SceneTargets* from);
    void write_sets(const GpuContext& gpu);
    void lend(SceneTargets& shared);
};

}
