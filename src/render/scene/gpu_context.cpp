#include "gpu_context.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <string>

#include "omc/render/depth_format.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/image_limit.hpp"
#include "omc/render/queue_lock.hpp"
#include "omc/render/texture_decode.hpp"

namespace omc::render {

GpuContext::GpuContext(VkPhysicalDevice pd_in, VkDevice dev_in, VkQueue queue_in, std::uint32_t family_in, std::size_t budget)
    : pd(pd_in), dev(dev_in), queue(queue_in), family(family_in), upload_budget(budget), depth_format(pick_depth_format(pd_in)),
      image_limit(render::image_limit(pd_in)) {}

void GpuContext::create_pool() {
    VkCommandPoolCreateInfo cpi{};
    cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpi.queueFamilyIndex = family;
    VkCommandPool rawCmdPool = VK_NULL_HANDLE;
    check(vkCreateCommandPool(dev, &cpi, nullptr, &rawCmdPool), "vkCreateCommandPool(scene)");
    pool = Unique<VkCommandPool>(rawCmdPool, [dev = dev](VkCommandPool p) { vkDestroyCommandPool(dev, p, nullptr); });
}

void GpuContext::create_samplers() {
    VkPhysicalDeviceFeatures feat{};
    vkGetPhysicalDeviceFeatures(pd, &feat);
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(pd, &props);
    linear_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    linear_info.magFilter = linear_info.minFilter = VK_FILTER_LINEAR;
    linear_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    linear_info.addressModeU = linear_info.addressModeV = linear_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    linear_info.maxLod = VK_LOD_CLAMP_NONE;
    linear_info.anisotropyEnable = feat.samplerAnisotropy ? VK_TRUE : VK_FALSE;
    linear_info.maxAnisotropy = feat.samplerAnisotropy ? (props.limits.maxSamplerAnisotropy < 16.0f ? props.limits.maxSamplerAnisotropy : 16.0f) : 1.0f;
    VkSampler rawSampler = VK_NULL_HANDLE;
    check(vkCreateSampler(dev, &linear_info, nullptr, &rawSampler), "vkCreateSampler");
    linear = Unique<VkSampler>(rawSampler, [dev = dev](VkSampler s) { vkDestroySampler(dev, s, nullptr); });

    VkSamplerCreateInfo ssmi{};

    ssmi.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    {
        VkFormatProperties sfp{};
        vkGetPhysicalDeviceFormatProperties(pd, depth_format, &sfp);
        const bool linear_ok = (sfp.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
        depth_linear = linear_ok || std::getenv("OMC_DEPTH_SAMPLER_OLD") != nullptr;
        ssmi.magFilter = ssmi.minFilter = (linear_ok && !std::getenv("OMC_SHADOW_NEAREST")) ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    }
    ssmi.compareEnable = VK_TRUE;
    ssmi.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    ssmi.addressModeU = ssmi.addressModeV = ssmi.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    ssmi.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    ssmi.maxLod = 1.0f;
    VkSampler rawShadowSampler = VK_NULL_HANDLE;
    check(vkCreateSampler(dev, &ssmi, nullptr, &rawShadowSampler), "vkCreateSampler(shadow)");
    shadow = Unique<VkSampler>(rawShadowSampler, [dev = dev](VkSampler s) { vkDestroySampler(dev, s, nullptr); });
    {
        VkSamplerCreateInfo dsmi = linear_info;
        dsmi.anisotropyEnable = VK_FALSE;
        dsmi.maxAnisotropy = 1.0f;
        if (!std::getenv("OMC_DEPTH_SAMPLER_OLD")) {
            dsmi.magFilter = dsmi.minFilter = VK_FILTER_NEAREST;
            dsmi.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        }
        VkSampler rawDepthSampler = VK_NULL_HANDLE;
        check(vkCreateSampler(dev, &dsmi, nullptr, &rawDepthSampler), "vkCreateSampler(depth)");
        depth = Unique<VkSampler>(rawDepthSampler, [dev = dev](VkSampler s) { vkDestroySampler(dev, s, nullptr); });
    }
    VkSamplerCreateInfo fsmi{};
    fsmi.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    fsmi.magFilter = fsmi.minFilter = VK_FILTER_LINEAR;
    fsmi.addressModeU = fsmi.addressModeV = fsmi.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    fsmi.maxLod = 1.0f;
    VkSampler rawFogSampler = VK_NULL_HANDLE;
    check(vkCreateSampler(dev, &fsmi, nullptr, &rawFogSampler), "vkCreateSampler(fog)");
    clamp = Unique<VkSampler>(rawFogSampler, [dev = dev](VkSampler s) { vkDestroySampler(dev, s, nullptr); });
}

void GpuContext::one_time(UploadQueue& uploads, const std::function<void(VkCommandBuffer)>& rec, Buffer* keep, std::size_t keep_bytes, std::shared_ptr<const void> hold) const {
    VkCommandBufferAllocateInfo ab{};
    ab.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ab.commandPool = pool.get();
    ab.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ab.commandBufferCount = 1;
    VkCommandBuffer cb;
    check(vkAllocateCommandBuffers(dev, &ab, &cb), "vkAllocateCommandBuffers(one_time)");
    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(cb, &bi), "vkBeginCommandBuffer(one_time)");
    rec(cb);
    check(vkEndCommandBuffer(cb), "vkEndCommandBuffer(one_time)");
    if ((keep || hold) && !UploadQueue::old()) {
        std::vector<Buffer> kept;
        if (keep) kept.push_back(std::move(*keep));
        uploads.submit(dev, queue, pool.get(), cb, std::move(kept), keep_bytes, std::move(hold));
        if (!upload_limit_old()) limit_uploads(uploads);
        return;
    }
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cb;
    check(queue_submit(queue, 1, &si, VK_NULL_HANDLE), "queue_submit(one_time)");
    check(queue_drain(dev, queue), "vkQueueWaitIdle(one_time)");
    vkFreeCommandBuffers(dev, pool.get(), 1, &cb);
}

void GpuContext::wait_frames(FrameRing& frames) const {
    if (frames.count() == 1) return;
    check(queue_drain(dev, queue), "vkWaitForFences(frames in flight)");
    frames.idle();
}

void GpuContext::limit_uploads(UploadQueue& uploads) const {
    if (upload_budget && uploads.bytes() >= upload_budget) {
        OMC_PROF_SCOPE("sr.upload_wait");
        uploads.retire(true);
    }
}

VkDescriptorSet GpuContext::alloc_set(const Unique<VkDescriptorPool>& main, std::vector<Unique<VkDescriptorPool>>& extra,
                                      VkDescriptorSetLayout layout, VkDescriptorType type, uint32_t per_set,
                                      uint32_t max_sets, const char* what) const {
    VkDescriptorSetAllocateInfo dsa{};
    dsa.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    dsa.descriptorSetCount = 1;
    dsa.pSetLayouts = &layout;
    VkDescriptorSet set = VK_NULL_HANDLE;
    auto try_pool = [&](VkDescriptorPool p) {
        dsa.descriptorPool = p;
        const VkResult r = vkAllocateDescriptorSets(dev, &dsa, &set);
        if (r == VK_SUCCESS) return true;
        if (r == VK_ERROR_OUT_OF_POOL_MEMORY || r == VK_ERROR_FRAGMENTED_POOL) return false;
        check(r, what);
        return false;
    };
    if (try_pool(main.get())) return set;
    for (auto& p : extra)
        if (try_pool(p.get())) return set;
    VkDescriptorPoolSize sz{type, per_set * max_sets};
    VkDescriptorPoolCreateInfo dpi{};
    dpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpi.maxSets = max_sets;
    dpi.poolSizeCount = 1;
    dpi.pPoolSizes = &sz;
    VkDescriptorPool raw = VK_NULL_HANDLE;
    check(vkCreateDescriptorPool(dev, &dpi, nullptr, &raw), "vkCreateDescriptorPool(overflow)");
    extra.emplace_back(raw, [dev = dev](VkDescriptorPool p) { vkDestroyDescriptorPool(dev, p, nullptr); });
    if (!try_pool(raw)) throw std::runtime_error(std::string("vkAllocateDescriptorSets(") + what + "): fresh pool refused");
    return set;
}

}
