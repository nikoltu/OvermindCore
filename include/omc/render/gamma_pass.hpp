#pragma once

#include <vulkan/vulkan.h>

#include "omc/render/frame_ring.hpp"
#include "omc/render/shared_pipelines.hpp"
#include "omc/render/vk_helpers.hpp"

namespace omc::render {

class GammaPass {
public:
    GammaPass(VkPhysicalDevice pd, VkDevice dev, VkFormat format, VkRenderPass pass, FrameRing& frames);
    GammaPass(const GammaPass&) = delete;
    GammaPass& operator=(const GammaPass&) = delete;

    void copy(VkCommandBuffer cmd, VkImage picture, uint32_t width, uint32_t height);
    void draw(VkCommandBuffer cmd, float power) const;

private:
    struct Copy {
        Image image;
        Unique<VkDescriptorPool> pool;
        VkDescriptorSet set = VK_NULL_HANDLE;
        uint32_t w = 0, h = 0;
    };
    void size(uint32_t width, uint32_t height);

    VkPhysicalDevice pd_;
    VkDevice dev_;
    VkFormat format_;
    FrameRing& frames_;
    Unique<VkDescriptorSetLayout> set_layout_;
    Unique<VkPipelineLayout> layout_;
    Unique<VkSampler> sampler_;
    Unique<VkShaderModule> vs_, fs_;
    Unique<VkPipeline> pipe_;
    Copy copy_;
};

}
