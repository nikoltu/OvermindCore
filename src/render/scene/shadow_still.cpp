#include "shadow_still.hpp"

#include <algorithm>

namespace omc::render {

static bool track_stands(const formats::M3Track* t) {
    if (!t || t->comps == 0) return true;
    for (std::size_t k = t->comps; k < t->values.size(); ++k)
        if (t->values[k] != t->values[k - t->comps]) return false;
    return true;
}

bool ShadowStill::clip_stands(const formats::Model& m, std::uint32_t seq) {
    const std::shared_ptr<const ClipTracks> clip = clip_bone_tracks(m, seq);
    if (!clip) return true;
    const auto it = clips.find(clip.get());
    if (it != clips.end()) return it->second.second;
    bool stands = true;
    for (const BoneTracks& b : clip->bones)
        for (const formats::M3Track* t : b.track) stands = stands && track_stands(t);
    if (clips.size() >= 1024) clips.clear();
    clips.emplace(clip.get(), std::make_pair(clip, stands));
    return stands;
}

bool ShadowStill::stood(std::uint64_t caster) {
    seen.push_back(caster);
    return std::binary_search(before.begin(), before.end(), caster);
}

void ShadowStill::drop(FrameRing& frames) {
    if (dim == 0) return;
    frames.keep(std::move(map.fb));
    frames.keep(std::move(map.own));
    frames.keep(std::move(pool));
    set = VK_NULL_HANDLE;
    dim = 0;
    plan.forget();
}

void ShadowStill::fit(const GpuContext& gpu, FrameRing& frames, VkRenderPass pass, VkDescriptorSetLayout layout, std::uint32_t size) {
    if (dim == size) return;
    drop(frames);
    map.create_image(gpu, size);
    map.create_framebuffer(gpu, pass, size, "vkCreateFramebuffer(shadow still)");
    const VkDescriptorPoolSize each{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 11};
    VkDescriptorPoolCreateInfo pi = vk_init<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    pi.maxSets = 1;
    pi.poolSizeCount = 1;
    pi.pPoolSizes = &each;
    VkDescriptorPool raw = VK_NULL_HANDLE;
    check(vkCreateDescriptorPool(gpu.dev, &pi, nullptr, &raw), "vkCreateDescriptorPool(shadow still)");
    pool = Unique<VkDescriptorPool>(raw, [dev = gpu.dev](VkDescriptorPool p) { vkDestroyDescriptorPool(dev, p, nullptr); });
    VkDescriptorSetAllocateInfo ai = vk_init<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    ai.descriptorPool = raw;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &layout;
    check(vkAllocateDescriptorSets(gpu.dev, &ai, &set), "vkAllocateDescriptorSets(shadow still)");
    const VkDescriptorImageInfo ii{gpu.depth.get(), map.own.view.get(), VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    w.dstSet = set;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(gpu.dev, 1, &w, 0, nullptr);
    dim = size;
}

}
