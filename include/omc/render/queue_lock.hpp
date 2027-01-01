#pragma once

#include <vulkan/vulkan.h>

#include <mutex>

namespace omc::render {

inline std::mutex& queue_mutex() {
    static std::mutex m;
    return m;
}

inline std::mutex& offscreen_mutex() {
    static std::mutex m;
    return m;
}

inline VkResult queue_submit(VkQueue queue, uint32_t count, const VkSubmitInfo* info, VkFence fence) {
    const std::lock_guard<std::mutex> hold(queue_mutex());
    return vkQueueSubmit(queue, count, info, fence);
}

inline VkResult queue_present(VkQueue queue, const VkPresentInfoKHR* info) {
    const std::lock_guard<std::mutex> hold(queue_mutex());
    return vkQueuePresentKHR(queue, info);
}

inline VkResult device_idle(VkDevice dev) {
    const std::lock_guard<std::mutex> hold(queue_mutex());
    return vkDeviceWaitIdle(dev);
}

inline VkResult queue_drain(VkDevice dev, VkQueue queue) {
    VkFenceCreateInfo fi{};
    fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence fence = VK_NULL_HANDLE;
    VkResult r = vkCreateFence(dev, &fi, nullptr, &fence);
    if (r != VK_SUCCESS) return r;
    r = queue_submit(queue, 0, nullptr, fence);
    if (r == VK_SUCCESS) r = vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX);
    vkDestroyFence(dev, fence, nullptr);
    return r;
}

}
