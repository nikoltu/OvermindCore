#pragma once

#include <array>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "mesh_cache.hpp"

namespace omc::render {

constexpr std::size_t kPosedBoxDraws = 8;

inline bool draw_pose_box_old() {
    static const bool old = std::getenv("OMC_DRAW_POSE_BOX_OLD") != nullptr;
    return old;
}

std::vector<BoneBox> bone_boxes(const std::vector<Draw>& draws, const std::vector<std::uint32_t>& tri, const std::vector<Vertex>& verts);
void pose_boxes(const std::vector<BoneBox>& parts, std::size_t draws, const std::vector<Mat4>& skin, std::vector<std::array<Vec3, 2>>& out);
std::array<Vec3, 2> turned_box(const Mat4& m, const std::array<Vec3, 2>& box);

}
