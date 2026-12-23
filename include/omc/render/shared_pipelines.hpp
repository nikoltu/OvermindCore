#pragma once

#include <vulkan/vulkan.h>

#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "omc/render/vk_helpers.hpp"

namespace omc::render {

class SharedPipelines {
public:
    static std::shared_ptr<SharedPipelines> of(VkDevice dev) {
        static const bool old = std::getenv("OMC_PIPELINE_SHARE_OLD") != nullptr;
        if (old) return std::make_shared<SharedPipelines>(dev, false);
        static std::mutex lock;
        static std::map<VkDevice, std::weak_ptr<SharedPipelines>> known;
        const std::lock_guard<std::mutex> hold(lock);
        std::weak_ptr<SharedPipelines>& slot = known[dev];
        if (auto have = slot.lock()) return have;
        auto made = std::make_shared<SharedPipelines>(dev, true);
        slot = made;
        return made;
    }

    SharedPipelines(VkDevice dev, bool share) : dev_(dev), share_(share) {
        if (!share) return;
        const auto ci = vk_init<VkPipelineCacheCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO);
        VkPipelineCache raw = VK_NULL_HANDLE;
        check(vkCreatePipelineCache(dev, &ci, nullptr, &raw), "vkCreatePipelineCache");
        cache_ = Unique<VkPipelineCache>(raw, [dev](VkPipelineCache c) { vkDestroyPipelineCache(dev, c, nullptr); });
    }

    Unique<VkShaderModule> shader(const uint32_t* code, std::size_t bytes) {
        if (!share_) return make_shader(dev_, code, bytes);
        const std::lock_guard<std::mutex> hold(lock_);
        auto it = shaders_.find(code);
        if (it == shaders_.end()) it = shaders_.emplace(code, make_shader(dev_, code, bytes)).first;
        return Unique<VkShaderModule>(it->second.get(), nullptr);
    }

    Unique<VkPipeline> pipeline(const VkGraphicsPipelineCreateInfo& info, const char* what, VkFormat target = VK_FORMAT_UNDEFINED) {
        if (!share_) return make(info, what);
        std::string key = what;
        const auto add = [&key](const void* p, std::size_t n) { key.append(static_cast<const char*>(p), n); };
        add(&target, sizeof(target));
        for (uint32_t i = 0; i < info.stageCount; ++i) add(&info.pStages[i].module, sizeof(VkShaderModule));
        add(info.pRasterizationState, sizeof(*info.pRasterizationState));
        if (info.pDepthStencilState) add(info.pDepthStencilState, sizeof(*info.pDepthStencilState));
        if (info.pColorBlendState)
            add(info.pColorBlendState->pAttachments, sizeof(VkPipelineColorBlendAttachmentState) * info.pColorBlendState->attachmentCount);
        const std::lock_guard<std::mutex> hold(lock_);
        auto it = pipelines_.find(key);
        if (it == pipelines_.end()) it = pipelines_.emplace(key, make(info, what)).first;
        return Unique<VkPipeline>(it->second.get(), nullptr);
    }

    VkPipelineCache cache() const { return cache_.get(); }

private:
    Unique<VkPipeline> make(const VkGraphicsPipelineCreateInfo& info, const char* what) const {
        VkPipeline raw = VK_NULL_HANDLE;
        check(vkCreateGraphicsPipelines(dev_, cache_.get(), 1, &info, nullptr, &raw), what);
        return Unique<VkPipeline>(raw, [dev = dev_](VkPipeline p) { vkDestroyPipeline(dev, p, nullptr); });
    }

    VkDevice dev_ = VK_NULL_HANDLE;
    bool share_ = false;
    std::mutex lock_;
    Unique<VkPipelineCache> cache_;
    std::map<const uint32_t*, Unique<VkShaderModule>> shaders_;
    std::map<std::string, Unique<VkPipeline>> pipelines_;
};

}
