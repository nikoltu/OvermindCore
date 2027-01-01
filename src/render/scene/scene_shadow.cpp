#include "scene_internal.hpp"

#include "omc/render/queue_lock.hpp"

namespace omc::render {

void ShadowMap::create_image(const GpuContext& gpu, std::uint32_t dim) {
    const GpuUseScope use(GpuUse::Shadow);
    own = make_image(gpu.pd, gpu.dev, gpu.depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, dim, dim);
}

void ShadowMap::create_framebuffer(const GpuContext& gpu, VkRenderPass pass, std::uint32_t dim, const char* what) {
    const VkImageView view = image().view.get();
    VkFramebufferCreateInfo fbi{};
    fbi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fbi.renderPass = pass;
    fbi.attachmentCount = 1;
    fbi.pAttachments = &view;
    fbi.width = dim;
    fbi.height = dim;
    fbi.layers = 1;
    VkFramebuffer raw = VK_NULL_HANDLE;
    check(vkCreateFramebuffer(gpu.dev, &fbi, nullptr, &raw), what);
    fb = Unique<VkFramebuffer>(raw, [dev = gpu.dev](VkFramebuffer f) { vkDestroyFramebuffer(dev, f, nullptr); });
}

void ShadowMap::resize(const GpuContext& gpu, FrameSlots& slots, VkRenderPass pass, std::uint32_t dim, std::uint32_t binding) {
    create_image(gpu, dim);
    create_framebuffer(gpu, pass, dim, "vkCreateFramebuffer(shadow resize)");
    bind(gpu, slots, binding);
}

void ShadowMap::bind(const GpuContext& gpu, FrameSlots& slots, std::uint32_t binding) const {
    const VkDescriptorImageInfo ii{gpu.shadow.get(), own.view.get(), VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    w.dstBinding = binding;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &ii;
    slots.write_globals(gpu.dev, w);
}

void SceneRenderer::fit_lamp_map() {
    if (lamps_.own.view.get()) return;
    queue_drain(gpu_.dev, gpu_.queue);
    lamp_holds_ = {};
    lamps_.base_dim = std::min<std::uint32_t>(2048, shadow_.base_dim);
    lamps_.resize(gpu_, slots_, pipes_.shadow_pass.get(), lamps_.base_dim, 8);
}

void SceneRenderer::set_shadow_dim(uint32_t dim) {
    if (shadow_.lent || !pipes_.shadow_pass.get()) return;
    queue_drain(gpu_.dev, gpu_.queue);
    tun_.shadow_dim = dim;
    still_.standing = still_.laid = 0;
    shadow_.resize(gpu_, slots_, pipes_.shadow_pass.get(), dim);
    if (!lamps_.own.view.get()) shadow_.bind(gpu_, slots_, 8);
}

}
