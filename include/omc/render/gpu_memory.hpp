#pragma once

#include <vulkan/vulkan.h>

#include <atomic>
#include <cstdlib>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <utility>

#include "omc/render/vk_raii.hpp"

namespace omc::render {

inline std::atomic<long long>* gpu_alloc_bytes() {
    static std::atomic<long long> b[2] = {{0}, {0}};
    return b;
}

enum class GpuUse { Textures, Terrain, Targets, Shadow, Meshes, Staging, Other, Count };

inline std::atomic<long long>& gpu_use_bytes(GpuUse use) {
    static std::atomic<long long> b[std::size_t(GpuUse::Count)] = {};
    return b[std::size_t(use)];
}

inline GpuUse& gpu_use_now() {
    static thread_local GpuUse use = GpuUse::Count;
    return use;
}

struct GpuUseScope {
    explicit GpuUseScope(GpuUse use) : before(gpu_use_now()) { gpu_use_now() = use; }
    ~GpuUseScope() { gpu_use_now() = before; }
    GpuUseScope(const GpuUseScope&) = delete;
    GpuUseScope& operator=(const GpuUseScope&) = delete;
    GpuUse before;
};

inline GpuUse image_use(VkImageUsageFlags usage) {
    if (gpu_use_now() != GpuUse::Count) return gpu_use_now();
    return usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) ? GpuUse::Targets : GpuUse::Other;
}

inline GpuUse buffer_use(VkBufferUsageFlags usage) {
    if (usage & VK_BUFFER_USAGE_TRANSFER_SRC_BIT) return GpuUse::Staging;
    return usage & (VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT) ? GpuUse::Meshes : GpuUse::Other;
}

struct GpuRange {
    Unique<VkDeviceMemory> mem;
    VkDeviceSize offset = 0;
    void* at = nullptr;
};

class GpuMemory : public std::enable_shared_from_this<GpuMemory> {
public:
    enum Kind { Pictures = 0, Buffers = 1 };
    static constexpr VkDeviceSize kBlock = 16u << 20;

    explicit GpuMemory(VkDevice dev) : dev_(dev) {}

    static std::shared_ptr<GpuMemory> of(VkDevice dev) {
        static std::mutex lock;
        static auto* known = new std::map<VkDevice, std::weak_ptr<GpuMemory>>();
        const std::lock_guard<std::mutex> hold(lock);
        std::weak_ptr<GpuMemory>& slot = (*known)[dev];
        if (auto have = slot.lock()) return have;
        auto made = std::make_shared<GpuMemory>(dev);
        slot = made;
        return made;
    }

    VkResult take(uint32_t type, const VkMemoryRequirements& req, Kind kind, GpuUse use, GpuRange& out) {
        static const bool old = std::getenv("OMC_GPU_MEMORY_OLD") != nullptr;
        const std::lock_guard<std::mutex> hold(lock_);
        if (!old && req.size <= kBlock / 4) {
            std::list<Block>& blocks = blocks_[{type, kind}];
            for (auto it = blocks.begin(); it != blocks.end(); ++it)
                if (place(blocks, it, req, use, out)) return VK_SUCCESS;
            blocks.emplace_back();
            const VkResult r = open(blocks.back(), type, kBlock, kind);
            if (r == VK_SUCCESS && place(blocks, std::prev(blocks.end()), req, use, out)) return VK_SUCCESS;
            blocks.pop_back();
        }
        Block own;
        const VkResult r = open(own, type, req.size, kind);
        if (r != VK_SUCCESS) return r;
        out.offset = 0;
        out.at = own.at;
        out.mem = Unique<VkDeviceMemory>(own.mem, [dev = dev_, size = own.size, kind, use](VkDeviceMemory m) {
            close(dev, m, size, kind);
            gpu_use_bytes(use) -= (long long)size;
        });
        gpu_use_bytes(use) += (long long)own.size;
        return VK_SUCCESS;
    }

private:
    struct Block {
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkDeviceSize size = 0;
        void* at = nullptr;
        std::map<VkDeviceSize, VkDeviceSize> gaps;
    };
    using Blocks = std::list<Block>;

    VkResult open(Block& b, uint32_t type, VkDeviceSize size, Kind kind) const {
        VkMemoryAllocateInfo ai{};
        ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        ai.allocationSize = size;
        ai.memoryTypeIndex = type;
        VkResult r = vkAllocateMemory(dev_, &ai, nullptr, &b.mem);
        if (r != VK_SUCCESS) return r;
        if (kind == Buffers) {
            r = vkMapMemory(dev_, b.mem, 0, VK_WHOLE_SIZE, 0, &b.at);
            if (r != VK_SUCCESS) {
                vkFreeMemory(dev_, b.mem, nullptr);
                return r;
            }
        }
        b.size = size;
        b.gaps[0] = size;
        gpu_alloc_bytes()[kind] += (long long)size;
        return VK_SUCCESS;
    }

    static void close(VkDevice dev, VkDeviceMemory m, VkDeviceSize size, Kind kind) {
        vkFreeMemory(dev, m, nullptr);
        gpu_alloc_bytes()[kind] -= (long long)size;
    }

    bool place(Blocks& blocks, Blocks::iterator b, const VkMemoryRequirements& req, GpuUse use, GpuRange& out) {
        for (auto g = b->gaps.begin(); g != b->gaps.end(); ++g) {
            const VkDeviceSize from = g->first, to = g->first + g->second;
            const VkDeviceSize start = (from + req.alignment - 1) / req.alignment * req.alignment;
            if (start + req.size > to) continue;
            b->gaps.erase(g);
            if (start > from) b->gaps[from] = start - from;
            if (start + req.size < to) b->gaps[start + req.size] = to - start - req.size;
            const Kind kind = b->at ? Buffers : Pictures;
            out.offset = start;
            out.at = b->at ? static_cast<char*>(b->at) + start : nullptr;
            out.mem = Unique<VkDeviceMemory>(b->mem, [self = shared_from_this(), &blocks, b, start, size = req.size, kind, use](VkDeviceMemory) {
                gpu_use_bytes(use) -= (long long)size;
                self->give_back(blocks, b, start, size, kind);
            });
            gpu_use_bytes(use) += (long long)req.size;
            return true;
        }
        return false;
    }

    void give_back(Blocks& blocks, Blocks::iterator b, VkDeviceSize start, VkDeviceSize size, Kind kind) {
        const std::lock_guard<std::mutex> hold(lock_);
        auto next = b->gaps.lower_bound(start);
        if (next != b->gaps.end() && next->first == start + size) {
            size += next->second;
            next = b->gaps.erase(next);
        }
        if (next != b->gaps.begin()) {
            const auto before = std::prev(next);
            if (before->first + before->second == start) {
                start = before->first;
                size += before->second;
                b->gaps.erase(before);
            }
        }
        b->gaps[start] = size;
        if (size != b->size) return;
        close(dev_, b->mem, b->size, kind);
        blocks.erase(b);
    }

    VkDevice dev_ = VK_NULL_HANDLE;
    std::mutex lock_;
    std::map<std::pair<uint32_t, Kind>, Blocks> blocks_;
};

}
