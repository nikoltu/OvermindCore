#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "omc/core/frame_prof.hpp"
#include "omc/render/quality.hpp"
#include "omc/render/shadow_fit.hpp"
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

struct FrameRecord {
    FrameRecord(VkCommandBuffer c, const std::vector<const SceneInstance*>& l, const Camera& view, const std::vector<SceneRenderer::ParticleVertex>& pv,
                const std::vector<SceneRenderer::ParticleGroup>& pg, FrameSlot& slot)
        : cmd(c), live(l), cam(view), pverts(pv), pgroups(pg), frame(slot), draw_particles(!pv.empty() && !pg.empty()) {}

    VkPipeline lit_bound = VK_NULL_HANDLE;
    std::vector<CutoutDraw> cutouts;
    VkCommandBuffer cmd;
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

    std::uint32_t fx_count = 1;
    bool ssao_on = false;
    bool need_copy = false, water_depth = false, displace_live = false, refracts = false;
    bool draw_particles, soft_depth = false, need_depth = false, drop_depth = false;
    bool copies_after = false, first_copy = false, one_cut = false;

    std::vector<VkDescriptorSet> part_set;
    std::vector<std::size_t> splat_draws;
    std::vector<BlendedDraw> blended;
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

bool box_outside_light(const Mat4& lw, const std::array<Vec3, 2>& box);

inline VkPipelineStageFlags late_tests() { return depth_sync_old() ? 0u : VkPipelineStageFlags(VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT); }

}
