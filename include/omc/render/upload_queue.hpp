#pragma once

#include <vulkan/vulkan.h>

#include <cstdlib>
#include <deque>
#include <memory>
#include <utility>
#include <vector>

#include "omc/render/queue_lock.hpp"
#include "omc/render/vk_helpers.hpp"

namespace omc::render {

class UploadQueue {
public:
    UploadQueue() = default;
    UploadQueue(const UploadQueue&) = delete;
    UploadQueue& operator=(const UploadQueue&) = delete;
    ~UploadQueue() {
        try {
            retire(true);
        } catch (...) {
        }
    }

    static bool old() {
        static const bool v = std::getenv("OMC_UPLOAD_WAIT_OLD") != nullptr;
        return v;
    }

    void submit(VkDevice dev, VkQueue queue, VkCommandPool pool, VkCommandBuffer cb, std::vector<Buffer> keep, std::size_t bytes, std::shared_ptr<const void> hold = nullptr) {
        Flight f;
        f.dev = dev;
        f.pool = pool;
        f.cb = cb;
        f.keep = std::move(keep);
        f.bytes = bytes;
        f.hold = std::move(hold);
        const auto fi = vk_init<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
        VkFence raw = VK_NULL_HANDLE;
        check(vkCreateFence(dev, &fi, nullptr, &raw), "vkCreateFence(upload)");
        f.fence = Unique<VkFence>(raw, [dev](VkFence x) { vkDestroyFence(dev, x, nullptr); });
        auto si = vk_init<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cb;
        check(queue_submit(queue, 1, &si, raw), "queue_submit(upload)");
        bytes_ += bytes;
        flights_.push_back(std::move(f));
    }

    void retire(bool wait) {
        while (!flights_.empty()) {
            Flight& f = flights_.front();
            const VkFence fence = f.fence.get();
            if (wait) check(vkWaitForFences(f.dev, 1, &fence, VK_TRUE, UINT64_MAX), "vkWaitForFences(upload)");
            else if (vkGetFenceStatus(f.dev, fence) != VK_SUCCESS) return;
            vkFreeCommandBuffers(f.dev, f.pool, 1, &f.cb);
            bytes_ -= f.bytes;
            flights_.pop_front();
        }
    }

    std::size_t bytes() const { return bytes_; }

private:
    struct Flight {
        VkDevice dev = VK_NULL_HANDLE;
        VkCommandPool pool = VK_NULL_HANDLE;
        VkCommandBuffer cb = VK_NULL_HANDLE;
        Unique<VkFence> fence;
        std::vector<Buffer> keep;
        std::shared_ptr<const void> hold;
        std::size_t bytes = 0;
    };
    std::deque<Flight> flights_;
    std::size_t bytes_ = 0;
};

}
