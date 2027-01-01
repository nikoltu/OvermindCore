#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

#include "omc/render/frame_ring.hpp"
#include "omc/render/upload_queue.hpp"
#include "omc/render/vk_helpers.hpp"
#include "omc/render/vk_raii.hpp"

namespace omc::render {

constexpr VkFormat kHdr = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat kVolumeSum = VK_FORMAT_R16G16B16A16_SFLOAT;
constexpr VkFormat kTexColor = VK_FORMAT_R8G8B8A8_UNORM;
constexpr VkFormat kTexColorSrgb = VK_FORMAT_R8G8B8A8_SRGB;

struct GpuContext {
    GpuContext(VkPhysicalDevice pd, VkDevice dev, VkQueue queue, std::uint32_t family, std::size_t upload_budget);

    VkPhysicalDevice pd;
    VkDevice dev;
    VkQueue queue;
    std::uint32_t family;
    std::size_t upload_budget;
    VkFormat depth_format;
    std::uint32_t image_limit;
    Unique<VkCommandPool> pool;
    VkSamplerCreateInfo linear_info{};
    Unique<VkSampler> linear;
    Unique<VkSampler> depth;
    Unique<VkSampler> shadow;
    Unique<VkSampler> clamp;
    bool depth_linear = true;

    void create_pool();
    void create_samplers();

    void one_time(UploadQueue& uploads, const std::function<void(VkCommandBuffer)>& rec, Buffer* keep = nullptr, std::size_t keep_bytes = 0, std::shared_ptr<const void> hold = nullptr) const;
    void limit_uploads(UploadQueue& uploads) const;
    void wait_frames(FrameRing& frames) const;
    VkDescriptorSet alloc_set(const Unique<VkDescriptorPool>& main, std::vector<Unique<VkDescriptorPool>>& extra, VkDescriptorSetLayout layout,
                              VkDescriptorType type, std::uint32_t per_set, std::uint32_t max_sets, const char* what) const;
};

}
