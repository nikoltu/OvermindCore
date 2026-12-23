#pragma once

#include <vulkan/vulkan.h>

#include <cstdlib>

namespace omc::render {

inline VkFormat pick_depth_format(VkPhysicalDevice pd) {
    if (std::getenv("OMC_DEPTH_FORMAT_OLD")) return VK_FORMAT_D32_SFLOAT;
    const VkFormatFeatureFlags need = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                      VK_FORMAT_FEATURE_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    for (const VkFormat f : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_X8_D24_UNORM_PACK32}) {
        VkFormatProperties p{};
        vkGetPhysicalDeviceFormatProperties(pd, f, &p);
        if ((p.optimalTilingFeatures & need) == need) return f;
    }
    return VK_FORMAT_D16_UNORM;
}

}
