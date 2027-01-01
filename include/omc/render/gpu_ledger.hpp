#pragma once

#include <vulkan/vulkan.h>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "omc/render/gpu_memory.hpp"

namespace omc::render {

struct GpuThing {
    GpuUse use = GpuUse::Other;
    bool picture = false;
    VkFormat format = VK_FORMAT_UNDEFINED;
    std::uint32_t usage = 0;
    std::uint32_t w = 0, h = 0, mips = 1, layers = 1;
    std::string how, name;
    std::uint64_t bytes = 0;
};

struct GpuTableRow {
    std::string kind;
    std::size_t count = 0;
    std::uint64_t bytes = 0;
};

struct GpuTable {
    std::vector<GpuTableRow> uses, pictures, buffers, largest, repeated;
    std::uint64_t bytes = 0, repeated_bytes = 0, top_level_bytes = 0;
};

const char* gpu_table_switch();
bool gpu_table_on();
void gpu_table_force(bool on);

struct GpuNote {
    std::shared_ptr<void> held;
};
GpuNote gpu_note(GpuThing thing);

struct GpuNameScope {
    explicit GpuNameScope(const std::string& name);
    ~GpuNameScope();
    GpuNameScope(const GpuNameScope&) = delete;
    GpuNameScope& operator=(const GpuNameScope&) = delete;
    const std::string* before;
};

struct GpuHowScope {
    explicit GpuHowScope(const char* how);
    ~GpuHowScope();
    GpuHowScope(const GpuHowScope&) = delete;
    GpuHowScope& operator=(const GpuHowScope&) = delete;
    const char* before;
};

GpuTable gpu_table();
std::string gpu_table_text(const GpuTable& table, std::uint64_t allocated);
void report_gpu_table(VkPhysicalDevice pd, std::uint64_t main_memory);

}
