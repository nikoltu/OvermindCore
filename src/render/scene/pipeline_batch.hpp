#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "omc/render/shared_pipelines.hpp"
#include "omc/render/vk_raii.hpp"

namespace omc::render {

class PipelineBatch {
public:
    explicit PipelineBatch(SharedPipelines& shared);
    ~PipelineBatch();
    PipelineBatch(const PipelineBatch&) = delete;
    PipelineBatch& operator=(const PipelineBatch&) = delete;

    void add(Unique<VkPipeline>& into, const VkGraphicsPipelineCreateInfo& info, const std::string& what, VkFormat target = VK_FORMAT_UNDEFINED,
             VkPipeline* handle = nullptr);
    void run();

private:
    struct Job;
    void make_ahead();

    SharedPipelines& shared_;
    std::vector<std::unique_ptr<Job>> jobs_;
};

}
