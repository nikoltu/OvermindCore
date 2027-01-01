#pragma once

#include <vulkan/vulkan.h>

#include <atomic>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "omc/render/pipeline_file.hpp"
#include "omc/render/vk_helpers.hpp"

namespace omc::render {

class SharedPipelines {
public:
    static std::shared_ptr<SharedPipelines> of(VkDevice dev, VkPhysicalDevice pd = VK_NULL_HANDLE);
    static std::vector<std::shared_ptr<SharedPipelines>> all();

    SharedPipelines(VkDevice dev, VkPhysicalDevice pd, bool share);
    ~SharedPipelines();
    SharedPipelines(const SharedPipelines&) = delete;
    SharedPipelines& operator=(const SharedPipelines&) = delete;

    Unique<VkShaderModule> shader(const uint32_t* code, std::size_t bytes) {
        if (!share_) return make_shader(dev_, code, bytes);
        const std::lock_guard<std::mutex> hold(lock_);
        auto it = shaders_.find(code);
        if (it == shaders_.end()) it = shaders_.emplace(code, make_shader(dev_, code, bytes)).first;
        return Unique<VkShaderModule>(it->second.get(), nullptr);
    }

    static std::string key(const VkGraphicsPipelineCreateInfo& info, const char* what, VkFormat target) {
        std::string key = what;
        const auto add = [&key](const void* p, std::size_t n) { key.append(static_cast<const char*>(p), n); };
        add(&target, sizeof(target));
        for (uint32_t i = 0; i < info.stageCount; ++i) add(&info.pStages[i].module, sizeof(VkShaderModule));
        add(info.pRasterizationState, sizeof(*info.pRasterizationState));
        if (info.pDepthStencilState) add(info.pDepthStencilState, sizeof(*info.pDepthStencilState));
        if (info.pColorBlendState)
            add(info.pColorBlendState->pAttachments, sizeof(VkPipelineColorBlendAttachmentState) * info.pColorBlendState->attachmentCount);
        return key;
    }

    Unique<VkPipeline> pipeline(const VkGraphicsPipelineCreateInfo& info, const char* what, VkFormat target = VK_FORMAT_UNDEFINED) {
        if (!share_) return create(info, what);
        const std::string name = key(info, what, target);
        const std::lock_guard<std::mutex> hold(lock_);
        auto it = pipelines_.find(name);
        if (it == pipelines_.end()) it = pipelines_.emplace(name, create(info, what)).first;
        return Unique<VkPipeline>(it->second.get(), nullptr);
    }

    bool shares() const { return share_; }
    bool holds(const std::string& name) {
        const std::lock_guard<std::mutex> hold(lock_);
        return pipelines_.count(name) != 0;
    }
    void keep(const std::string& name, Unique<VkPipeline> made) {
        const std::lock_guard<std::mutex> hold(lock_);
        pipelines_.emplace(name, std::move(made));
    }
    Unique<VkPipeline> create(const VkGraphicsPipelineCreateInfo& info, const char* what);
    Unique<VkPipeline> create_untimed(const VkGraphicsPipelineCreateInfo& info, const char* what);

    VkPipelineCache cache() const { return cache_.get(); }
    PipelineFile file_state() const { return file_state_; }
    void took(double ms);
    std::string line() const;
    void save();
    void save_aside();

private:
    void open_cache(const std::vector<std::uint8_t>& data);

    VkDevice dev_ = VK_NULL_HANDLE;
    bool share_ = false;
    std::mutex lock_;
    std::string path_;
    bool marked_ = false;
    PipelineDriver driver_;
    PipelineFile file_state_ = PipelineFile::Off;
    std::mutex save_lock_;
    std::size_t kept_bytes_ = 0;
    std::size_t loaded_bytes_ = 0;
    std::atomic<int> made_{0};
    std::atomic<std::int64_t> made_us_{0};
    double open_ms_ = 0.0;
    std::mutex saver_lock_;
    std::atomic<bool> saving_{false};
    std::thread saver_;
    Unique<VkPipelineCache> cache_;
    std::map<const uint32_t*, Unique<VkShaderModule>> shaders_;
    std::map<std::string, Unique<VkPipeline>> pipelines_;
};

}
