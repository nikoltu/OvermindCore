#include "pipeline_batch.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <exception>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>

namespace omc::render {

struct PipelineBatch::Job {
    Unique<VkPipeline>* into = nullptr;
    VkPipeline* handle = nullptr;
    std::string what, key, shaders;
    VkFormat target = VK_FORMAT_UNDEFINED;

    VkGraphicsPipelineCreateInfo info{};
    std::vector<VkPipelineShaderStageCreateInfo> stages;
    std::vector<VkSpecializationInfo> spec;
    std::vector<std::vector<VkSpecializationMapEntry>> spec_entries;
    std::vector<std::vector<std::uint8_t>> spec_data;
    VkPipelineVertexInputStateCreateInfo vin{};
    std::vector<VkVertexInputBindingDescription> bindings;
    std::vector<VkVertexInputAttributeDescription> attributes;
    VkPipelineInputAssemblyStateCreateInfo ia{};
    VkPipelineViewportStateCreateInfo vps{};
    std::vector<VkViewport> viewports;
    std::vector<VkRect2D> scissors;
    VkPipelineRasterizationStateCreateInfo rs{};
    VkPipelineMultisampleStateCreateInfo ms{};
    VkPipelineDepthStencilStateCreateInfo ds{};
    VkPipelineColorBlendStateCreateInfo cb{};
    std::vector<VkPipelineColorBlendAttachmentState> attachments;
    VkPipelineDynamicStateCreateInfo dyn{};
    std::vector<VkDynamicState> dynamic;

    explicit Job(const VkGraphicsPipelineCreateInfo& from) : info(from) {
        copy_stages(from);
        vin = *from.pVertexInputState;
        vin.pVertexBindingDescriptions = copy(bindings, vin.pVertexBindingDescriptions, vin.vertexBindingDescriptionCount);
        vin.pVertexAttributeDescriptions = copy(attributes, vin.pVertexAttributeDescriptions, vin.vertexAttributeDescriptionCount);
        info.pVertexInputState = &vin;
        ia = *from.pInputAssemblyState;
        info.pInputAssemblyState = &ia;
        vps = *from.pViewportState;
        vps.pViewports = copy(viewports, vps.pViewports, vps.viewportCount);
        vps.pScissors = copy(scissors, vps.pScissors, vps.scissorCount);
        info.pViewportState = &vps;
        rs = *from.pRasterizationState;
        info.pRasterizationState = &rs;
        ms = *from.pMultisampleState;
        info.pMultisampleState = &ms;
        if (from.pDepthStencilState) {
            ds = *from.pDepthStencilState;
            info.pDepthStencilState = &ds;
        }
        cb = *from.pColorBlendState;
        cb.pAttachments = copy(attachments, cb.pAttachments, cb.attachmentCount);
        info.pColorBlendState = &cb;
        if (from.pDynamicState) {
            dyn = *from.pDynamicState;
            dyn.pDynamicStates = copy(dynamic, dyn.pDynamicStates, dyn.dynamicStateCount);
            info.pDynamicState = &dyn;
        }
    }
    Job(const Job&) = delete;
    Job& operator=(const Job&) = delete;

    template <class T>
    static const T* copy(std::vector<T>& to, const T* from, std::size_t count) {
        if (!from || !count) return nullptr;
        to.assign(from, from + count);
        return to.data();
    }

    void copy_stages(const VkGraphicsPipelineCreateInfo& from) {
        stages.assign(from.pStages, from.pStages + from.stageCount);
        spec.resize(stages.size());
        spec_entries.resize(stages.size());
        spec_data.resize(stages.size());
        for (std::size_t i = 0; i < stages.size(); ++i) {
            shaders.append(reinterpret_cast<const char*>(&stages[i].module), sizeof(VkShaderModule));
            const VkSpecializationInfo* s = stages[i].pSpecializationInfo;
            if (!s) continue;
            spec[i] = *s;
            spec[i].pMapEntries = copy(spec_entries[i], s->pMapEntries, s->mapEntryCount);
            spec[i].pData = copy(spec_data[i], static_cast<const std::uint8_t*>(s->pData), s->dataSize);
            stages[i].pSpecializationInfo = &spec[i];
            shaders += std::to_string(s->mapEntryCount) + ":";
            shaders.append(spec_data[i].begin(), spec_data[i].end());
        }
        info.pStages = stages.data();
    }
};

namespace {

unsigned worker_count(std::size_t jobs) {
    static const bool old = std::getenv("OMC_PIPELINE_THREADS_OLD") != nullptr;
    if (old) return 1;
    const unsigned cores = std::max(1u, std::thread::hardware_concurrency());
    return unsigned(std::min<std::size_t>(std::min(4u, cores), jobs));
}

template <class F>
void share_out(std::size_t count, const F& work) {
    std::atomic<std::size_t> next{0};
    std::mutex lock;
    std::exception_ptr failed;
    const auto turn = [&] {
        try {
            for (std::size_t i = next.fetch_add(1); i < count; i = next.fetch_add(1)) work(i);
        } catch (...) {
            next.store(count);
            const std::lock_guard<std::mutex> hold(lock);
            if (!failed) failed = std::current_exception();
        }
    };
    std::vector<std::thread> crew;
    const unsigned workers = worker_count(count);
    crew.reserve(workers);
    try {
        for (unsigned i = 1; i < workers; ++i) crew.emplace_back(turn);
    } catch (const std::system_error&) {
    }
    turn();
    for (std::thread& t : crew) t.join();
    if (failed) std::rethrow_exception(failed);
}

}

PipelineBatch::PipelineBatch(SharedPipelines& shared) : shared_(shared) {}

PipelineBatch::~PipelineBatch() = default;

void PipelineBatch::add(Unique<VkPipeline>& into, const VkGraphicsPipelineCreateInfo& info, const std::string& what, VkFormat target, VkPipeline* handle) {
    auto job = std::make_unique<Job>(info);
    job->into = &into;
    job->handle = handle;
    job->what = what;
    job->target = target;
    job->key = SharedPipelines::key(job->info, what.c_str(), target);
    jobs_.push_back(std::move(job));
}

void PipelineBatch::make_ahead() {
    if (!shared_.shares()) return;
    std::vector<Job*> first, rest;
    std::set<std::string> keys, shaders;
    for (const std::unique_ptr<Job>& job : jobs_) {
        if (shared_.holds(job->key) || !keys.insert(job->key).second) continue;
        (shaders.insert(job->shaders).second ? first : rest).push_back(job.get());
    }
    if (worker_count(first.size() + rest.size()) < 2) return;
    const auto t0 = std::chrono::steady_clock::now();
    for (const std::vector<Job*>* part : {&first, &rest})
        share_out(part->size(), [&](std::size_t i) {
            const Job& job = *(*part)[i];
            shared_.keep(job.key, shared_.create_untimed(job.info, job.what.c_str()));
        });
    shared_.took(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
}

void PipelineBatch::run() {
    make_ahead();
    for (const std::unique_ptr<Job>& job : jobs_) {
        *job->into = shared_.pipeline(job->info, job->what.c_str(), job->target);
        if (job->handle) *job->handle = job->into->get();
    }
    jobs_.clear();
}

}
