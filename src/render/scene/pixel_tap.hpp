#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace omc::render {

enum class PixelPass : std::uint8_t { Solid, Depth, Over, OverEqual, Ground, Particle, Volume, ClearDepth };
constexpr std::size_t kPixelPasses = std::size_t(PixelPass::ClearDepth);

enum class PixelBlend : std::uint32_t { None = 0, Alpha = 1, Add = 2, AlphaAdd = 3, Mod = 4, Mod2x = 5 };

struct PixelDraw {
    PixelPass pass = PixelPass::Solid;
    std::uint32_t instance = 0;
    std::array<VkDescriptorSet, 4> sets{};
    std::array<float, 32> push{};
    VkBuffer vertices = VK_NULL_HANDLE, indices = VK_NULL_HANDLE;
    std::uint32_t count = 0, first = 0;
};

struct PixelTap {
    std::vector<PixelDraw> draws;
    std::vector<std::string> rows;
    std::map<std::pair<std::size_t, int>, std::uint32_t> numbers;
    VkDescriptorSet volume_sum = VK_NULL_HANDLE;
};

}
