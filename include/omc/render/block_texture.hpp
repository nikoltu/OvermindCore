#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <cstdlib>
#include <vector>

#include "omc/formats/dds.hpp"
#include "omc/render/texture_decode.hpp"

namespace omc::render {

inline VkFormat block_format(formats::BlockForm form, bool srgb) {
    switch (form) {
        case formats::BlockForm::Bc1: return srgb ? VK_FORMAT_BC1_RGBA_SRGB_BLOCK : VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
        case formats::BlockForm::Bc2: return srgb ? VK_FORMAT_BC2_SRGB_BLOCK : VK_FORMAT_BC2_UNORM_BLOCK;
        case formats::BlockForm::Bc3: return srgb ? VK_FORMAT_BC3_SRGB_BLOCK : VK_FORMAT_BC3_UNORM_BLOCK;
        case formats::BlockForm::Bc4: return srgb ? VK_FORMAT_UNDEFINED : VK_FORMAT_BC4_UNORM_BLOCK;
        case formats::BlockForm::Bc5: return srgb ? VK_FORMAT_UNDEFINED : VK_FORMAT_BC5_UNORM_BLOCK;
        default: return VK_FORMAT_UNDEFINED;
    }
}

inline bool blocks_sampled(VkPhysicalDevice pd) {
    constexpr VkFormatFeatureFlags need = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    for (VkFormat f : {VK_FORMAT_BC1_RGBA_SRGB_BLOCK, VK_FORMAT_BC1_RGBA_UNORM_BLOCK, VK_FORMAT_BC2_SRGB_BLOCK, VK_FORMAT_BC2_UNORM_BLOCK, VK_FORMAT_BC3_SRGB_BLOCK,
                       VK_FORMAT_BC3_UNORM_BLOCK, VK_FORMAT_BC4_UNORM_BLOCK, VK_FORMAT_BC5_UNORM_BLOCK}) {
        VkFormatProperties p{};
        vkGetPhysicalDeviceFormatProperties(pd, f, &p);
        if ((p.optimalTilingFeatures & need) != need) return false;
    }
    return true;
}

inline void enable_block_textures(VkPhysicalDevice pd, const VkPhysicalDeviceFeatures& have, VkPhysicalDeviceFeatures& want) {
    static const bool old = std::getenv("OMC_BLOCK_TEXTURES_OLD") != nullptr;
    const bool on = !old && have.textureCompressionBC && blocks_sampled(pd);
    want.textureCompressionBC = on ? VK_TRUE : VK_FALSE;
    block_textures_on() = on;
}

inline VkComponentMapping normal_view(NormalChannels c) {
    switch (c) {
        case NormalChannels::AlphaGreen: return {VK_COMPONENT_SWIZZLE_A, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_R};
        case NormalChannels::GreyAlpha: return {VK_COMPONENT_SWIZZLE_A, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_A};
        case NormalChannels::RedGreen: return {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ONE};
        default: return {};
    }
}

struct BlockUpload {
    VkFormat format = VK_FORMAT_UNDEFINED;
    std::uint32_t w = 0, h = 0, mips = 0, layers = 1;
    std::vector<std::uint8_t> bytes;
    std::vector<VkBufferImageCopy> regions;
};

BlockUpload block_upload(const std::vector<std::uint8_t>& file, const formats::BlockPicture& blocks, std::uint32_t first, bool srgb);
BlockUpload block_array_upload(const std::vector<const std::vector<std::uint8_t>*>& files, std::uint32_t w, std::uint32_t h, std::uint32_t first, bool srgb);
std::vector<std::uint8_t> flat_normal_blocks(const formats::BlockPicture& like);
void record_block_upload(VkCommandBuffer cb, VkImage image, VkBuffer staging, const BlockUpload& up);

}
