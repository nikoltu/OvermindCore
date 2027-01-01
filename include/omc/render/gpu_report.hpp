#pragma once

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

#include "omc/render/gpu_memory.hpp"

namespace omc::render {

#if defined(__ANDROID__)
inline constexpr bool kMobileBuild = true;
#else
inline constexpr bool kMobileBuild = false;
#endif

inline std::uint64_t device_local_mb(VkPhysicalDevice pd) {
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    VkDeviceSize most = 0;
    for (uint32_t i = 0; i < mp.memoryHeapCount; ++i)
        if (mp.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) most = std::max(most, mp.memoryHeaps[i].size);
    return most >> 20;
}

inline constexpr std::uint64_t kNoTextureBudget = ~std::uint64_t(0);
inline constexpr std::uint64_t kFullWorldTexturesMb = 1536;

struct TextureBudgetRow {
    std::uint64_t heap_below_mb, budget_mb;
};

inline constexpr TextureBudgetRow kMobileTextureBudgets[] = {{3072, 512}, {8192, 1024}};

constexpr std::uint64_t texture_budget_for_heap(std::uint64_t heap_mb, bool mobile) {
    if (!mobile) return kNoTextureBudget;
    for (const TextureBudgetRow& r : kMobileTextureBudgets)
        if (heap_mb < r.heap_below_mb) return r.budget_mb;
    return kNoTextureBudget;
}

struct TextureChoice {
    std::uint64_t heap_mb = 0, budget_mb = kNoTextureBudget;
    bool top_level = true;
    const char* reason = "heap table";
};

inline TextureChoice choose_texture_budget(std::uint64_t heap_mb, bool mobile) {
    TextureChoice c;
    c.heap_mb = heap_mb;
    if (std::getenv("OMC_TEXTURE_BUDGET_OLD")) {
        c.reason = "OMC_TEXTURE_BUDGET_OLD";
        return c;
    }
    const char* limit = std::getenv("OMC_TEXTURE_BUDGET_MB");
    if (limit || std::getenv("OMC_TEXTURE_HEAP_TABLE_OLD")) {
        c.reason = limit ? "OMC_TEXTURE_BUDGET_MB" : "OMC_TEXTURE_HEAP_TABLE_OLD";
        const std::uint64_t heap_limit = limit ? std::uint64_t(std::max(0L, std::atol(limit))) : mobile ? 6144 : 0;
        c.top_level = heap_limit == 0 || heap_mb >= heap_limit;
        return c;
    }
    c.budget_mb = texture_budget_for_heap(heap_mb, mobile);
    c.top_level = c.budget_mb >= kFullWorldTexturesMb;
    return c;
}

inline std::string texture_choice_line(const TextureChoice& c) {
    char budget[32] = "none", buf[200];
    if (c.budget_mb != kNoTextureBudget) std::snprintf(budget, sizeof budget, "%llu MB", (unsigned long long)c.budget_mb);
    std::snprintf(buf, sizeof buf, "[gpumem] device heap %llu MB, world texture budget %s, world textures %s (%s)", (unsigned long long)c.heap_mb, budget,
                  c.top_level ? "full" : "without top level", c.reason);
    return buf;
}

inline const TextureChoice& texture_choice(VkPhysicalDevice pd) {
    static const TextureChoice choice = [pd] {
        const TextureChoice c = choose_texture_budget(device_local_mb(pd), kMobileBuild);
        std::fprintf(stderr, "%s\n", texture_choice_line(c).c_str());
        return c;
    }();
    return choice;
}

constexpr std::uint64_t picture_limit_for_heap(std::uint64_t heap_mb, bool mobile) {
    const std::uint64_t budget = texture_budget_for_heap(heap_mb, mobile);
    return budget != kNoTextureBudget ? budget : mobile ? kFullWorldTexturesMb : heap_mb / 2;
}

inline std::uint64_t picture_limit_mb(VkPhysicalDevice pd) {
    static const std::uint64_t limit = [pd]() -> std::uint64_t {
        if (std::getenv("OMC_PICTURE_LIMIT_OLD")) return 0;
        if (const char* e = std::getenv("OMC_PICTURE_LIMIT_MB")) return std::uint64_t(std::max(0L, std::atol(e)));
        return picture_limit_for_heap(device_local_mb(pd), kMobileBuild);
    }();
    return limit;
}

inline std::string gpu_memory_line() {
    static const char* const names[] = {"textures", "terrain", "targets", "shadow", "meshes", "staging", "other"};
    std::string s;
    char buf[64];
    double sum = 0.0;
    for (std::size_t i = 0; i < std::size_t(GpuUse::Count); ++i) {
        const double mb = double(gpu_use_bytes(GpuUse(i))) / 1048576.0;
        sum += mb;
        std::snprintf(buf, sizeof buf, "%s %.1f ", names[i], mb);
        s += buf;
    }
    std::snprintf(buf, sizeof buf, "sum %.1f allocated %.1f MB", sum, double(gpu_alloc_bytes()[0] + gpu_alloc_bytes()[1]) / 1048576.0);
    return s + buf;
}

inline void report_gpu_memory(VkPhysicalDevice pd, long renderers) {
    static const bool on = std::getenv("OMC_GPU_MEMORY_REPORT") != nullptr;
    if (!on) return;
    static std::chrono::steady_clock::time_point last{};
    static std::array<long long, std::size_t(GpuUse::Count)> shown{};
    const auto now = std::chrono::steady_clock::now();
    if (last.time_since_epoch().count() != 0 && now - last < std::chrono::seconds(2)) return;
    bool moved = last.time_since_epoch().count() == 0;
    for (std::size_t i = 0; i < shown.size(); ++i) moved = moved || std::llabs(gpu_use_bytes(GpuUse(i)) - shown[i]) >= (1 << 20);
    if (!moved) return;
    last = now;
    for (std::size_t i = 0; i < shown.size(); ++i) shown[i] = gpu_use_bytes(GpuUse(i));
    std::fprintf(stderr, "[gpumem] %s, renderers %ld, device heap %llu MB, world textures %s\n", gpu_memory_line().c_str(), renderers, (unsigned long long)device_local_mb(pd),
                 texture_choice(pd).top_level ? "full" : "without top level");
}

}
