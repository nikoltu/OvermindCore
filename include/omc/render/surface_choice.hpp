#pragma once

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace omc::render {

inline VkExtent2D choose_extent(const VkSurfaceCapabilitiesKHR& caps, std::uint32_t want_w, std::uint32_t want_h) {
    if (caps.currentExtent.width != 0xFFFFFFFFu) return caps.currentExtent;
    return {std::clamp(want_w, caps.minImageExtent.width, caps.maxImageExtent.width),
            std::clamp(want_h, caps.minImageExtent.height, caps.maxImageExtent.height)};
}

inline std::uint32_t choose_image_count(const VkSurfaceCapabilitiesKHR& caps) {
    const std::uint32_t want = caps.minImageCount + 1;
    return caps.maxImageCount > 0 ? std::min(want, caps.maxImageCount) : want;
}

inline VkSurfaceTransformFlagBitsKHR choose_transform(const VkSurfaceCapabilitiesKHR& caps) {
    return (caps.supportedTransforms & VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR) ? VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR : caps.currentTransform;
}

inline bool encodes_gamma(VkFormat f) {
    return f == VK_FORMAT_R8G8B8A8_SRGB || f == VK_FORMAT_B8G8R8A8_SRGB || f == VK_FORMAT_A8B8G8R8_SRGB_PACK32 || f == VK_FORMAT_R8G8B8_SRGB ||
           f == VK_FORMAT_B8G8R8_SRGB;
}

inline VkSurfaceFormatKHR choose_surface_format(const std::vector<VkSurfaceFormatKHR>& offered, bool old = false) {
    for (const VkSurfaceFormatKHR& f : offered)
        if (f.format == VK_FORMAT_B8G8R8A8_UNORM && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) return f;
    if (old) return offered.front();
    if (offered.front().format == VK_FORMAT_UNDEFINED) return {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    for (const VkFormat want : {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_A8B8G8R8_UNORM_PACK32})
        for (const VkSurfaceFormatKHR& f : offered)
            if (f.format == want && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) return f;
    for (const VkSurfaceFormatKHR& f : offered)
        if (!encodes_gamma(f.format) && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) return f;
    return offered.front();
}

inline bool surface_failed(VkResult r) {
    return r == VK_ERROR_SURFACE_LOST_KHR || r == VK_ERROR_NATIVE_WINDOW_IN_USE_KHR || r == VK_ERROR_INITIALIZATION_FAILED;
}

inline constexpr int kSurfaceTries = 40;

inline VkCompositeAlphaFlagBitsKHR choose_composite_alpha(VkCompositeAlphaFlagsKHR supported, bool old = false) {
    if (!old)
        for (const VkCompositeAlphaFlagBitsKHR a : {VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR, VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR,
                                                    VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR, VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR})
            if (supported & a) return a;
    return VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
}

struct SurfaceFacts {
    VkSurfaceCapabilitiesKHR caps{};
    VkExtent2D extent{};
    VkSurfaceFormatKHR format{};
    VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    std::uint32_t stage_samplers = 0, allocations = 0;
    bool depth_linear = false;
};

inline std::string surface_line(const SurfaceFacts& f) {
    char b[320];
    std::snprintf(b, sizeof b,
                  "[render] surface: transform 0x%x (now 0x%x, can 0x%x), extent %ux%u, format %d space %d, alpha 0x%x of 0x%x, copy target %s, "
                  "maxPerStageDescriptorSamplers %u, maxMemoryAllocationCount %u, depth linear filter %s",
                  unsigned(choose_transform(f.caps)), unsigned(f.caps.currentTransform), unsigned(f.caps.supportedTransforms), f.extent.width,
                  f.extent.height, int(f.format.format), int(f.format.colorSpace), unsigned(f.alpha), unsigned(f.caps.supportedCompositeAlpha),
                  (f.caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) ? "yes" : "no", f.stage_samplers, f.allocations,
                  f.depth_linear ? "yes" : "no");
    return b;
}

}
