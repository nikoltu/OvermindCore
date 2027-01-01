#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

#include "omc/render/clip_tracks.hpp"
#include "shadow_map.hpp"

namespace omc::render {

struct StillHash {
    std::uint64_t at = 0x9e3779b97f4a7c15ull;
    void word(std::uint64_t v) {
        at = (at ^ v) * 0xff51afd7ed558ccdull;
        at ^= at >> 32;
    }
    void floats(const float* v, std::size_t n) {
        for (std::size_t i = 0; i < n; ++i) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, v + i, sizeof(bits));
            word(bits);
        }
    }
};

struct StillPlan {
    static constexpr std::uint32_t kShortWait = 2, kLongWait = 64;
    std::uint64_t kept = 0, last = 0;
    bool valid = false;
    std::uint32_t same = 0, served = 0, wait = kShortWait;

    enum class Step { Whole, Build, Serve };
    Step next(std::uint64_t key) {
        same = key == last ? same + 1 : 0;
        last = key;
        if (valid && key == kept) {
            ++served;
            return Step::Serve;
        }
        if (valid) {
            wait = served >= wait ? kShortWait : std::min(wait * 2, kLongWait);
            valid = false;
        }
        if (key == 0 || same < wait) return Step::Whole;
        kept = key;
        valid = true;
        served = 0;
        return Step::Build;
    }
    void forget() { valid = false; }
};

struct ShadowStill {
    ShadowMap map;
    std::uint32_t dim = 0;
    bool refused = false;
    Unique<VkDescriptorPool> pool;
    VkDescriptorSet set = VK_NULL_HANDLE;
    StillPlan plan;
    std::uint64_t standing = 0, laid = 0;
    VkRect2D moved{};
    std::vector<std::uint64_t> before, seen;
    std::unordered_map<const ClipTracks*, std::pair<std::shared_ptr<const ClipTracks>, bool>> clips;

    bool clip_stands(const formats::Model& m, std::uint32_t seq);
    bool stood(std::uint64_t caster);
    void fit(const GpuContext& gpu, FrameRing& frames, VkRenderPass pass, VkDescriptorSetLayout layout, std::uint32_t size);
    void drop(FrameRing& frames);
};

}
