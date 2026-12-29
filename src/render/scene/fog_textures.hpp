#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <vector>

#include "frame_scratch.hpp"
#include "gpu_context.hpp"
#include "omc/render/vk_helpers.hpp"

namespace omc::render {

struct FogField;

struct FogTextures {
    Image image;
    std::uint32_t w = 0, h = 0;
    std::vector<std::uint8_t> last;
    std::uint32_t cpu_w = 0, cpu_h = 0;
    std::vector<std::uint8_t> pending;
    std::uint32_t pending_w = 0, pending_h = 0;
    float world_w = 0.0f, world_h = 0.0f;
    bool present = false;

    Image creep;
    std::uint32_t creep_w = 0, creep_h = 0;
    std::vector<std::uint8_t> creep_last;

    void flush(const GpuContext& gpu, FrameRing& frames, FrameSlots& slots, VkDescriptorSet tm_set, VkCommandBuffer cmd);
    void upload(const GpuContext& gpu, UploadQueue& uploads, FrameRing& frames, const FrameSlots& slots, VkDescriptorSet tm_set, std::uint32_t iw, std::uint32_t ih,
                const std::vector<std::uint8_t>& rgba);
    void upload_creep(const GpuContext& gpu, UploadQueue& uploads, FrameRing& frames, const FrameSlots& slots, std::uint32_t iw, std::uint32_t ih, const std::vector<std::uint8_t>& r8);
    void set(const GpuContext& gpu, UploadQueue& uploads, FrameRing& frames, const FrameSlots& slots, VkDescriptorSet tm_set, const FogField& fog);
    float alpha_at(float x, float y) const;
};

}
