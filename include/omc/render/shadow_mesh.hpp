#pragma once

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "omc/render/quality.hpp"

namespace omc::render {

struct ShadowSwitches {
    bool old = false, on = false, phone = false;
};

inline bool shadow_lists_wanted(const ShadowSwitches& s, bool live_quality, const RenderQuality& q) {
    if (s.old) return false;
    return s.on || s.phone || (live_quality && (q.shadows != ShadowQuality::Full || q.shadow_dim < RenderQuality{}.shadow_dim));
}

const ShadowSwitches& shadow_switches();

constexpr std::size_t kShadowLevels = 2;

struct ShadowVertex {
    float pos[3];
    float weight[4];
    std::uint32_t bone[4];
};

struct ShadowRegion {
    std::uint32_t first = 0, count = 0;
    bool whole = false;
};

struct ShadowSource {
    std::vector<ShadowVertex> verts;
    std::vector<std::uint32_t> index;
    std::vector<ShadowRegion> regions;
    std::vector<std::uint32_t> names;
    std::size_t bytes() const {
        return verts.size() * sizeof(ShadowVertex) + (index.size() + names.size()) * sizeof(std::uint32_t) + regions.size() * sizeof(ShadowRegion);
    }
};

struct ShadowRange {
    std::uint32_t first = 0, count = 0;
    float error = 0.0f;
    bool full = true;
};

struct ShadowLists {
    std::vector<std::uint32_t> index;
    std::array<std::vector<ShadowRange>, kShadowLevels> level;
    std::size_t bytes() const { return index.size() * sizeof(std::uint32_t) + (level[0].size() + level[1].size()) * sizeof(ShadowRange); }
};

ShadowLists simplify_shadow(const ShadowSource& in, const std::atomic<bool>* stop = nullptr);

const ShadowRange* shadow_range(const ShadowLists& lists, std::size_t region, float texels_per_unit, float most_texels);

struct ShadowJob {
    ShadowJob() = default;
    ShadowJob(const ShadowJob&) = delete;
    ShadowJob& operator=(const ShadowJob&) = delete;
    ~ShadowJob();
    ShadowSource source;
    ShadowLists lists;
    std::size_t held = 0;
    std::atomic<bool> done{false};
};

constexpr std::size_t kShadowListCap = 16u << 20;
std::size_t shadow_list_cap();
std::size_t shadow_list_bytes();
bool shadow_list_room(std::size_t vertices, std::size_t indices);
std::shared_ptr<ShadowJob> ask_shadow_lists(ShadowSource&& source);

}
