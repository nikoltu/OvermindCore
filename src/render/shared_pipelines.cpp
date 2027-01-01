#include "omc/render/shared_pipelines.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <system_error>

#include "omc/platform/file.hpp"
#include "omc/render/pipeline_store.hpp"

namespace omc::render {

namespace {

using Clock = std::chrono::steady_clock;

double ms_since(Clock::time_point t0) { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); }

struct Known {
    std::mutex lock;
    std::string path;
    std::string mark;
    bool proven = false;
    std::map<VkDevice, std::weak_ptr<SharedPipelines>> at;
};

Known& known() {
    static Known* k = new Known();
    return *k;
}

std::string pipeline_path() {
    static const bool old = std::getenv("OMC_PIPELINE_FILE_OLD") != nullptr;
    Known& k = known();
    const std::lock_guard<std::mutex> hold(k.lock);
    return old ? std::string() : k.path;
}

bool remove_file(const std::string& path) {
    std::error_code ec;
    std::filesystem::remove(platform::u8path(path), ec);
    return !ec;
}

bool last_start_died(const std::string& path) {
    const std::string mark = path + ".try";
    {
        Known& k = known();
        const std::lock_guard<std::mutex> hold(k.lock);
        if (k.mark == mark || !platform::file_exists(mark)) return false;
    }
    if (remove_file(path)) remove_file(mark);
    return true;
}

bool set_mark(const std::string& path) {
    Known& k = known();
    const std::lock_guard<std::mutex> hold(k.lock);
    if (k.proven || !k.mark.empty() || !platform::replace_file(path + ".try", {1})) return false;
    k.mark = path + ".try";
    return true;
}

void take_mark() {
    Known& k = known();
    const std::lock_guard<std::mutex> hold(k.lock);
    if (!k.mark.empty() && remove_file(k.mark)) k.mark.clear();
}

}

void set_pipeline_path(const std::string& path) {
    Known& k = known();
    const std::lock_guard<std::mutex> hold(k.lock);
    k.path = path;
}

void save_pipelines() {
    for (const std::shared_ptr<SharedPipelines>& s : SharedPipelines::all()) s->save_aside();
}

void pipelines_proven() {
    {
        Known& k = known();
        const std::lock_guard<std::mutex> hold(k.lock);
        k.proven = true;
    }
    take_mark();
}

std::string pipelines_line() {
    std::string out;
    for (const std::shared_ptr<SharedPipelines>& s : SharedPipelines::all()) out += (out.empty() ? "" : "; ") + s->line();
    return out.empty() ? "pipelines: not shared" : out;
}

std::shared_ptr<SharedPipelines> SharedPipelines::of(VkDevice dev, VkPhysicalDevice pd) {
    static const bool old = std::getenv("OMC_PIPELINE_SHARE_OLD") != nullptr;
    if (old) return std::make_shared<SharedPipelines>(dev, pd, false);
    static std::mutex making;
    const std::lock_guard<std::mutex> one(making);
    Known& k = known();
    {
        const std::lock_guard<std::mutex> hold(k.lock);
        if (auto have = k.at[dev].lock()) return have;
    }
    auto made = std::make_shared<SharedPipelines>(dev, pd, true);
    const std::lock_guard<std::mutex> hold(k.lock);
    k.at[dev] = made;
    return made;
}

std::vector<std::shared_ptr<SharedPipelines>> SharedPipelines::all() {
    std::vector<std::shared_ptr<SharedPipelines>> out;
    Known& k = known();
    const std::lock_guard<std::mutex> hold(k.lock);
    for (const auto& s : k.at)
        if (auto have = s.second.lock()) out.push_back(std::move(have));
    return out;
}

SharedPipelines::SharedPipelines(VkDevice dev, VkPhysicalDevice pd, bool share) : dev_(dev), share_(share) {
    if (!share) return;
    const Clock::time_point t0 = Clock::now();
    std::vector<std::uint8_t> data;
    if (pd != VK_NULL_HANDLE) path_ = pipeline_path();
    if (!path_.empty()) {
        VkPhysicalDeviceProperties props{};
        vkGetPhysicalDeviceProperties(pd, &props);
        driver_.vendor = props.vendorID;
        driver_.device = props.deviceID;
        driver_.version = props.driverVersion;
        std::copy(std::begin(props.pipelineCacheUUID), std::end(props.pipelineCacheUUID), driver_.uuid.begin());
        file_state_ = last_start_died(path_) ? PipelineFile::LastStartDied : read_pipeline_file(path_, driver_, data);
        if (!data.empty()) marked_ = set_mark(path_);
    }
    open_cache(data);
    loaded_bytes_ = kept_bytes_;
    open_ms_ = ms_since(t0);
}

void SharedPipelines::open_cache(const std::vector<std::uint8_t>& data) {
    auto ci = vk_init<VkPipelineCacheCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO);
    ci.initialDataSize = data.size();
    ci.pInitialData = data.empty() ? nullptr : data.data();
    VkPipelineCache raw = VK_NULL_HANDLE;
    VkResult r = vkCreatePipelineCache(dev_, &ci, nullptr, &raw);
    if (r == VK_SUCCESS) {
        kept_bytes_ = data.size();
    } else if (!data.empty()) {
        file_state_ = PipelineFile::Refused;
        ci.initialDataSize = 0;
        ci.pInitialData = nullptr;
        r = vkCreatePipelineCache(dev_, &ci, nullptr, &raw);
    }
    check(r, "vkCreatePipelineCache");
    cache_ = Unique<VkPipelineCache>(raw, [dev = dev_](VkPipelineCache c) { vkDestroyPipelineCache(dev, c, nullptr); });
}

SharedPipelines::~SharedPipelines() {
    if (saver_.joinable()) saver_.join();
    save();
    if (marked_ && std::uncaught_exceptions() == 0) take_mark();
}

Unique<VkPipeline> SharedPipelines::create(const VkGraphicsPipelineCreateInfo& info, const char* what) {
    const Clock::time_point t0 = Clock::now();
    Unique<VkPipeline> made = create_untimed(info, what);
    took(ms_since(t0));
    return made;
}

Unique<VkPipeline> SharedPipelines::create_untimed(const VkGraphicsPipelineCreateInfo& info, const char* what) {
    VkPipeline raw = VK_NULL_HANDLE;
    check(vkCreateGraphicsPipelines(dev_, cache_.get(), 1, &info, nullptr, &raw), what);
    made_.fetch_add(1);
    return Unique<VkPipeline>(raw, [dev = dev_](VkPipeline p) { vkDestroyPipeline(dev, p, nullptr); });
}

void SharedPipelines::took(double ms) { made_us_.fetch_add(std::int64_t(ms * 1000.0)); }

std::string SharedPipelines::line() const {
    char text[160];
    std::snprintf(text, sizeof(text), "pipelines: %d created in %.0f ms, %s (%.1f MB, opened in %.0f ms)", made_.load(), double(made_us_.load()) / 1000.0,
                  pipeline_file_word(file_state_), double(loaded_bytes_) / 1048576.0, open_ms_);
    return text;
}

void SharedPipelines::save() {
    if (path_.empty() || !cache_.get()) return;
    const std::lock_guard<std::mutex> hold(save_lock_);
    try {
        std::vector<std::uint8_t> data;
        VkResult r = VK_INCOMPLETE;
        for (int attempt = 0; attempt < 4 && r == VK_INCOMPLETE; ++attempt) {
            std::size_t size = 0;
            if (vkGetPipelineCacheData(dev_, cache_.get(), &size, nullptr) != VK_SUCCESS) return;
            if (size <= std::max(kept_bytes_, kPipelineDataHead)) return;
            data.resize(size);
            r = vkGetPipelineCacheData(dev_, cache_.get(), &size, data.data());
            data.resize(std::min(size, data.size()));
        }
        if (r != VK_SUCCESS) return;
        if (write_pipeline_file(path_, driver_, data)) kept_bytes_ = data.size();
    } catch (const std::exception&) {
    }
}

void SharedPipelines::save_aside() {
    const std::lock_guard<std::mutex> hold(saver_lock_);
    if (path_.empty() || saving_.load()) return;
    if (saver_.joinable()) saver_.join();
    saving_.store(true);
    try {
        saver_ = std::thread([this] {
            save();
            saving_.store(false);
        });
    } catch (const std::system_error&) {
        saving_.store(false);
    }
}

}
