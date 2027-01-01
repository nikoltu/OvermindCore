#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>

#include "omc/formats/m3.hpp"

namespace omc::render {

enum class SoftEdge : std::uint8_t { None, Alpha, Colour };

inline bool mesh_soft_old() {
    static const bool old = std::getenv("OMC_MESH_SOFT_OLD") != nullptr;
    return old;
}

inline SoftEdge soft_edge_of(std::uint32_t blend_mode) {
    if (mesh_soft_old()) return SoftEdge::None;
    if (blend_mode == formats::kBlendAdd) return SoftEdge::Colour;
    return blend_mode == formats::kBlendAlphaBlend || blend_mode == formats::kBlendAlphaAdd ? SoftEdge::Alpha : SoftEdge::None;
}

inline float soft_edge_reach(const formats::M3Material& mat) {
    return mat.displace <= 0.0f && mat.depth_blend > 0.0f && soft_edge_of(mat.blend_mode) != SoftEdge::None ? mat.depth_blend : 0.0f;
}

inline float soft_edge_view_depth(float raw, float znear, float zfar) { return znear * zfar / (zfar - raw * (zfar - znear)); }

inline float soft_edge_factor(float reach, float behind, float here) {
    const float d = std::max(0.0f, behind - here);
    return reach > 0.0f && d < reach ? d / reach : 1.0f;
}

struct SoftEdgeNeed {
    bool depth = false;
    void add(const formats::M3Material& mat, bool drawn, bool backdrop) { depth = depth || (drawn && !backdrop && soft_edge_reach(mat) > 0.0f); }
};

}
