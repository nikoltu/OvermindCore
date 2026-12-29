#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

#include "omc/render/frame_ring.hpp"
#include "omc/render/vk_helpers.hpp"

namespace omc::render {

class FrameStage {
public:
    struct Piece {
        std::uint8_t* at = nullptr;
        VkBuffer buf = VK_NULL_HANDLE;
        VkDeviceSize offset = 0;
    };

    FrameStage(VkPhysicalDevice pd, VkDevice dev) : pd_(pd), dev_(dev) {}

    void begin(std::size_t slot) {
        slot_ = slot;
        Set& s = sets_[slot];
        s.most = std::max(s.most, s.used);
        ++s.frames;
        const VkDeviceSize held = held_in(s);
        const bool split = s.parts.size() > 1, idle = s.frames >= (held > kLarge ? kShortWindow : kWindow);
        if (split || (idle && held > kSmall && held / 4 > s.most)) {
            s.parts.clear();
            s.want = s.most;
        }
        if (idle) s.frames = s.most = 0;
        s.used = s.at = 0;
    }

    Piece take(VkDeviceSize bytes) {
        Set& s = sets_[slot_];
        bytes = (bytes + kAlign - 1) / kAlign * kAlign;
        if (s.parts.empty() || s.at + bytes > s.parts.back().size) {
            const VkDeviceSize size = std::max({bytes, s.want, kSmall});
            s.want = 0;
            s.parts.push_back({make_mapped_buffer(pd_, dev_, size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, nullptr), size});
            s.at = 0;
        }
        const Part& p = s.parts.back();
        const Piece out{static_cast<std::uint8_t*>(p.buf.at) + s.at, p.buf.buf.get(), s.at};
        s.at += bytes;
        s.used += bytes;
        return out;
    }

    VkDeviceSize held() const {
        VkDeviceSize n = 0;
        for (const Set& s : sets_) n += held_in(s);
        return n;
    }

private:
    static constexpr VkDeviceSize kAlign = 256, kSmall = 65536, kLarge = 1u << 20;
    static constexpr std::uint32_t kWindow = 240, kShortWindow = 4;
    struct Part {
        Buffer buf;
        VkDeviceSize size = 0;
    };
    struct Set {
        std::vector<Part> parts;
        VkDeviceSize at = 0, used = 0, most = 0, want = 0;
        std::uint32_t frames = 0;
    };
    static VkDeviceSize held_in(const Set& s) {
        VkDeviceSize n = 0;
        for (const Part& p : s.parts) n += p.size;
        return n;
    }

    VkPhysicalDevice pd_;
    VkDevice dev_;
    std::size_t slot_ = 0;
    std::array<Set, kMostFramesInFlight> sets_;
};

}
