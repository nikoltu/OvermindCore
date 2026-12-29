#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>

#include "frame_scratch.hpp"
#include "gpu_context.hpp"
#include "omc/render/vk_helpers.hpp"
#include "omc/render/vk_raii.hpp"

namespace omc::render {

struct ShadowMap {
    Image own;
    std::shared_ptr<Image> lent;
    Unique<VkFramebuffer> fb;
    std::uint32_t base_dim = 2048;

    const Image& image() const { return lent ? *lent : own; }
    void create_image(const GpuContext& gpu, std::uint32_t dim);
    void create_framebuffer(const GpuContext& gpu, VkRenderPass pass, std::uint32_t dim, const char* what);
    void resize(const GpuContext& gpu, const FrameSlots& slots, VkRenderPass pass, std::uint32_t dim, std::uint32_t binding = 1);
    void bind(const GpuContext& gpu, const FrameSlots& slots, std::uint32_t binding) const;
};

}
