#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "gpu_context.hpp"

namespace omc::render {

struct KeptPart {
    std::size_t draw;
    bool blended;
    float mpc[4];
};

struct KeptThing {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    std::vector<KeptPart> later;
    std::uint64_t used = 0;
    std::uint32_t light = 0;
    std::uint32_t row = 0, rows = 0;
};

struct KeptDraws {
    static constexpr std::size_t kFewest = 8, kMostNew = 64;
    static constexpr std::uint64_t kRoundsAway = 120;

    Unique<VkCommandPool> pool, part_pool;
    std::unordered_map<std::uint64_t, KeptThing> things;
    std::unordered_set<std::uint64_t> asked, asked_before;
    std::vector<VkCommandBuffer> parts, spare;
    std::unordered_map<std::uint32_t, std::vector<std::uint32_t>> free_rows;
    std::uint32_t rows_top = 0;
    std::size_t parts_used = 0;
    std::uint64_t round = 0, touched = 0;

    void begin(const GpuContext& gpu, std::uint64_t sets_touched);
    VkCommandBuffer take(const GpuContext& gpu);
    std::uint32_t take_rows(std::uint32_t count);
    VkCommandBuffer next_part(const GpuContext& gpu);
};

}
