#pragma once

#include <vulkan/vulkan.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

namespace omc::render {

inline bool image_limit_old() {
    static const bool old = std::getenv("OMC_IMAGE_LIMIT_OLD") != nullptr;
    return old;
}

inline uint32_t image_limit(VkPhysicalDevice pd) {
    if (image_limit_old()) return 16384;
    VkPhysicalDeviceProperties p{};
    vkGetPhysicalDeviceProperties(pd, &p);
    return std::max<uint32_t>(p.limits.maxImageDimension2D, 1);
}

inline std::vector<std::uint8_t> shrink_rgba(const std::vector<std::uint8_t>& src, uint32_t& w, uint32_t& h, uint32_t layers, uint32_t sx, uint32_t sy) {
    std::vector<std::uint8_t> out;
    const uint32_t nw = (w + sx - 1) / sx, nh = (h + sy - 1) / sy;
    out.resize(std::size_t(nw) * nh * 4 * layers);
    for (uint32_t l = 0; l < layers; ++l) {
        const std::uint8_t* a = src.data() + std::size_t(l) * w * h * 4;
        std::uint8_t* b = out.data() + std::size_t(l) * nw * nh * 4;
        for (uint32_t y = 0; y < nh; ++y)
            for (uint32_t x = 0; x < nw; ++x)
                for (uint32_t c = 0; c < 4; ++c) {
                    uint32_t sum = 0;
                    for (uint32_t j = 0; j < sy; ++j)
                        for (uint32_t i = 0; i < sx; ++i)
                            sum += a[(std::size_t(std::min(y * sy + j, h - 1)) * w + std::min(x * sx + i, w - 1)) * 4 + c];
                    b[(std::size_t(y) * nw + x) * 4 + c] = std::uint8_t((sum + sx * sy / 2) / (sx * sy));
                }
    }
    w = nw;
    h = nh;
    return out;
}

inline std::vector<std::uint8_t> fit_rgba(const std::vector<std::uint8_t>& src, uint32_t& w, uint32_t& h, uint32_t layers, uint32_t limit) {
    std::vector<std::uint8_t> from;
    const std::vector<std::uint8_t>* in = &src;
    while (w > limit || h > limit) {
        const uint32_t sx = w > limit ? 2 : 1, sy = h > limit ? 2 : 1;
        from = shrink_rgba(*in, w, h, layers, sx, sy);
        in = &from;
    }
    return from;
}

}
