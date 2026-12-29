#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

#include "omc/formats/m3.hpp"

namespace omc::render {

struct TrackSpot {
    std::uint32_t anim_id = 0, stc = UINT32_MAX, at = 0;
};

struct BoneTracks {
    std::array<const formats::M3Track*, 4> track{};
    std::array<std::uint32_t, 4> anim_id{};
    std::uint8_t ordered = 0;
};

struct ClipTracks {
    const void* stg = nullptr;
    const void* stc = nullptr;
    const void* picks = nullptr;
    std::size_t stg_count = 0, stc_count = 0, pick_count = 0;
    std::uint64_t stamp = 0;
    std::vector<TrackSpot> spots;
    std::vector<BoneTracks> bones;

    const formats::M3Track* find(const formats::Model& model, std::uint32_t anim_id) const;
};

struct BoneOrder {
    std::vector<int> order;
    std::vector<int> parent;
};

std::atomic<bool>& clip_tracks_old();

std::shared_ptr<const ClipTracks> clip_bone_tracks(const formats::Model& model, std::uint32_t seq);
std::shared_ptr<const BoneOrder> bone_order(const formats::Model& model);

const formats::M3Track* find_track_slow(const formats::Model& model, std::uint32_t seq, std::uint32_t anim_id);
const formats::M3Track* find_track_fast(const formats::Model& model, std::uint32_t seq, std::uint32_t anim_id);

std::size_t clip_tracks_kept();

}
