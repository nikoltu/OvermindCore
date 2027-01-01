#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "omc/core/frame_prof.hpp"
#include "omc/render/quality.hpp"
#include "omc/render/shadow_fit.hpp"
#include "omc/render/soft_edge.hpp"
#include "pixel_tap.hpp"
#include "scene_internal.hpp"

namespace omc::render {

struct RecordSwitches {
    bool shadow_cull_old;
    bool fx_records_old;
    bool pass_cut_old;
    bool draw_cull_old;
    bool cloak_light_old;
    bool lit_plain_old;
    bool displace_depth_fix;
    bool displace_copy_after;
};

const RecordSwitches& record_switches();

struct RecordEnv {
    RecordEnv();
    bool alpha_mask_no_invert;
    const char* specm_trace;
    bool no_envio;
    const char* draw_trace;
    bool ground_casts;
    bool no_ground_doodad_shadow;
    const char* ao_uv;
    bool no_blended;
    bool no_unshaded;
    bool no_depth_prepass;
};

struct BlendedDraw {
    size_t inst;
    size_t draw;
    float dist2;
    bool lit_body = false;
    float body_mpc[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};

struct CutoutDraw {
    size_t inst;
    size_t draw;
    float mpc[4];
};

struct VolumeDraw {
    size_t inst;
    int material;
    float density;
    float from;
    std::vector<size_t> draws;
};

struct FrameRecord {
    FrameRecord(VkCommandBuffer c, const std::vector<const SceneInstance*>& l, const Camera& view, const std::vector<SceneRenderer::ParticleVertex>& pv,
                const std::vector<SceneRenderer::ParticleGroup>& pg, FrameSlot& slot)
        : cmd(c), live(l), cam(view), pverts(pv), pgroups(pg), frame(slot), draw_particles(!pv.empty() && !pg.empty()) {}

    VkPipeline lit_bound = VK_NULL_HANDLE;
    std::vector<CutoutDraw> cutouts;
    VkCommandBuffer cmd;
    VkCommandBuffer whole = VK_NULL_HANDLE;
    VkRenderPass pass = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> parts;
    std::vector<std::uint64_t> kept_at;
    bool keeping = false;
    const std::vector<const SceneInstance*>& live;
    const Camera& cam;
    const std::vector<SceneRenderer::ParticleVertex>& pverts;
    const std::vector<SceneRenderer::ParticleGroup>& pgroups;
    FrameSlot& frame;
    const RecordEnv env;
    FrameProfLap lap;

    Mat4 view_proj, light_vp;
    std::vector<Mat4> lamp_vp;
    ShadowBox box;
    Vec3 shadow_dir{0, 0, 0};
    bool rig_swap = false;
    ShadowQuality shadow_q = ShadowQuality::Full;
    GlobalsUBO globals{};

    std::uint32_t fx_count = 1, lists_at = 0, draw_rows = 0;
    bool ssao_on = false;
    bool need_copy = false, water_depth = false, displace_live = false, refracts = false;
    SoftEdgeNeed soft_mesh;
    bool draw_particles, soft_depth = false, need_depth = false, drop_depth = false;
    bool copies_after = false, first_copy = false, one_cut = false;

    std::vector<VkDescriptorSet> part_set;
    std::vector<std::uint8_t> group_shows;
    std::uint32_t draws_unseen = 0;
    std::vector<VolumeDraw> volumes;
    std::vector<std::size_t> splat_draws;
    std::vector<BlendedDraw> blended;
    std::unique_ptr<PixelTap> tap;
};

inline bool box_outside_clip(const Mat4& clip, const Vec3& mn, const Vec3& mx) {
    int out[6] = {0, 0, 0, 0, 0, 0};
    const float* m = clip.m.data();
    for (int c = 0; c < 8; ++c) {
        const Vec3 p{(c & 1) ? mx.x : mn.x, (c & 2) ? mx.y : mn.y, (c & 4) ? mx.z : mn.z};
        const float x = m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12], y = m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13];
        const float z = m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14], w = m[3] * p.x + m[7] * p.y + m[11] * p.z + m[15];
        const float slack = std::fabs(w) * 0.001f + 1e-3f;
        out[0] += x < -w - slack;
        out[1] += x > w + slack;
        out[2] += y < -w - slack;
        out[3] += y > w + slack;
        out[4] += z < -slack;
        out[5] += z > w + slack;
    }
    return std::any_of(out, out + 6, [](int n) { return n == 8; });
}

inline bool mesh_draw_outside(const SceneMesh& mesh, const Mat4& clip, std::size_t d) {
    if (mesh.draws.size() < 2 || d >= mesh.draw_box_static.size() || !mesh.draw_box_static[d]) return false;
    return box_outside_clip(clip, mesh.draw_box[d][0], mesh.draw_box[d][1]);
}

inline const std::array<Vec3, 2>* draw_box_now(const FrameScratch& scratch, const SceneMesh& mesh, std::size_t i, std::size_t d) {
    if (d < mesh.draw_box_static.size() && mesh.draw_box_static[d]) return &mesh.draw_box[d];
    const int at = i < scratch.pose_of.size() ? scratch.pose_of[i] : -1;
    return at >= 0 && d < scratch.pose_box[std::size_t(at)].size() ? &scratch.pose_box[std::size_t(at)][d] : nullptr;
}

inline bool mirrored(const Mat4& w) {
    return w.m[0] * (w.m[5] * w.m[10] - w.m[6] * w.m[9]) - w.m[4] * (w.m[1] * w.m[10] - w.m[2] * w.m[9]) + w.m[8] * (w.m[1] * w.m[6] - w.m[2] * w.m[5]) < 0.0f;
}

inline float eye_distance2(const Camera& cam, const Mat4& w) {
    const float dx = w.m[12] - cam.eye.x, dy = w.m[13] - cam.eye.y, dz = w.m[14] - cam.eye.z;
    return dx * dx + dy * dy + dz * dz;
}

inline float fx_slot(const FrameScratch& scratch, std::size_t i, std::size_t d) {
    const std::uint32_t fx = scratch.draw_fx_at[i] == UINT32_MAX ? scratch.fx_index[i] : scratch.draw_fx[scratch.draw_fx_at[i] + d];
    const std::uint32_t list = i < scratch.light_list_at.size() && scratch.light_list_at[i] != UINT32_MAX && fx < 65536u ? scratch.light_list[scratch.light_list_at[i] + d] : 0u;
    return float(list * 65536u + fx);
}

constexpr std::size_t kMostLightLists = 127, kDrawRowFloats = 8;

bool material_rows_stand(const formats::Model& m);
bool box_outside_light(const Mat4& lw, const std::array<Vec3, 2>& box);

inline void push_draw(VkCommandBuffer cmd, VkPipelineLayout layout, const float mat[4], std::uint32_t row) {
    struct {
        float mat[4];
        std::uint32_t row;
    } own;
    static_assert(sizeof(own) == 20);
    for (std::size_t k = 0; k < 4; ++k) own.mat[k] = mat[k];
    own.row = row;
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 80, sizeof(own), &own);
}

inline VkPipelineStageFlags late_tests() { return depth_sync_old() ? 0u : VkPipelineStageFlags(VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT); }

}
