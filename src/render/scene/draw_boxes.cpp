#include "draw_boxes.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace omc::render {

static constexpr std::array<Vec3, 2> kNoBox{Vec3{1e30f, 1e30f, 1e30f}, Vec3{-1e30f, -1e30f, -1e30f}};

static void take(std::array<Vec3, 2>& box, const Vec3& p) {
    for (int a = 0; a < 3; ++a) {
        axis(box[0], a) = std::min(axis(box[0], a), axis(p, a));
        axis(box[1], a) = std::max(axis(box[1], a), axis(p, a));
    }
}

std::vector<BoneBox> bone_boxes(const std::vector<Draw>& draws, const std::vector<std::uint32_t>& tri, const std::vector<Vertex>& verts) {
    std::vector<BoneBox> out;
    if (draw_pose_box_old() || draws.size() < kPosedBoxDraws) return out;
    for (std::size_t d = 0; d < draws.size(); ++d) {
        std::map<int, std::array<Vec3, 2>> own;
        const std::size_t end = std::min(std::size_t(draws[d].first_index) + draws[d].index_count, tri.size());
        for (std::size_t k = draws[d].first_index; k < end; ++k) {
            if (tri[k] >= verts.size()) return {};
            const Vertex& v = verts[tri[k]];
            const Vec3 p{v.pos[0], v.pos[1], v.pos[2]};
            if (!(v.weight[0] + v.weight[1] + v.weight[2] + v.weight[3] > 0.001f)) {
                take(own.emplace(-1, kNoBox).first->second, p);
                continue;
            }
            for (std::size_t b = 0; b < 4; ++b)
                if (v.weight[b] > 0.0f) take(own.emplace(int(v.bone[b]), kNoBox).first->second, p);
        }
        for (const auto& [bone, box] : own) out.push_back({std::uint32_t(d), bone, box});
    }
    return out;
}

std::array<Vec3, 2> turned_box(const Mat4& m, const std::array<Vec3, 2>& box) {
    std::array<Vec3, 2> out;
    for (std::size_t a = 0; a < 3; ++a) {
        float mid = m.m[12 + a], half = 0.0f;
        for (int c = 0; c < 3; ++c) {
            const float along = m.m[std::size_t(c) * 4 + a];
            mid += along * (axis(box[0], c) + axis(box[1], c)) * 0.5f;
            half += std::fabs(along) * (axis(box[1], c) - axis(box[0], c)) * 0.5f;
        }
        const float room = half + (std::fabs(mid) + half) * 1e-5f + 1e-4f;
        axis(out[0], int(a)) = mid - room;
        axis(out[1], int(a)) = mid + room;
    }
    return out;
}

void pose_boxes(const std::vector<BoneBox>& parts, std::size_t draws, const std::vector<Mat4>& skin, std::vector<std::array<Vec3, 2>>& out) {
    out.assign(draws, kNoBox);
    for (const BoneBox& p : parts) {
        const std::array<Vec3, 2> box = p.bone < 0 ? p.box : std::size_t(p.bone) < skin.size() ? turned_box(skin[std::size_t(p.bone)], p.box) : std::array<Vec3, 2>{Vec3{-1e30f, -1e30f, -1e30f}, Vec3{1e30f, 1e30f, 1e30f}};
        take(out[p.draw], box[0]);
        take(out[p.draw], box[1]);
    }
}

}
