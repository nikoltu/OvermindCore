#include "frame_record.hpp"

#include <cmath>
#include <cstdlib>
#include "omc/core/env_once.hpp"
#include "omc/render/pixel_ids.hpp"

namespace omc::render {

RecordEnv::RecordEnv()
    : alpha_mask_no_invert(OMC_ENV_ONCE("OMC_ALPHA_MASK_NO_INVERT") != nullptr),
      specm_trace(OMC_ENV_ONCE("OMC_SPECM_TRACE")),
      no_envio(OMC_ENV_ONCE("OMC_NO_ENVIO") != nullptr),
      draw_trace(OMC_ENV_ONCE("OMC_DRAW_TRACE")),
      ground_casts(OMC_ENV_ONCE("OMC_GROUND_CASTS") != nullptr),
      no_ground_doodad_shadow(OMC_ENV_ONCE("OMC_NO_GROUND_DOODAD_SHADOW") != nullptr),
      ao_uv(OMC_ENV_ONCE("OMC_AO_UV")),
      no_blended(OMC_ENV_ONCE("OMC_NO_BLENDED") != nullptr),
      no_unshaded(OMC_ENV_ONCE("OMC_NO_UNSHADED") != nullptr),
      no_depth_prepass(OMC_ENV_ONCE("OMC_NO_DEPTH_PREPASS") != nullptr) {}

const RecordSwitches& record_switches() {
    static const RecordSwitches s{std::getenv("OMC_SHADOW_CULL_OLD") != nullptr,
                                  std::getenv("OMC_FX_RECORDS_OLD") != nullptr,
                                  std::getenv("OMC_PASS_CUT_OLD") != nullptr,
                                  std::getenv("OMC_DRAW_CULL_OLD") != nullptr,
                                  std::getenv("OMC_CLOAK_LIGHT_OLD") != nullptr,
                                  std::getenv("OMC_LIT_PLAIN_OLD") != nullptr,
                                  std::getenv("OMC_DISPLACE_DEPTH_FIX_OLD") == nullptr,
                                  std::getenv("OMC_DISPLACE_COPY_AFTER_OLD") == nullptr};
    return s;
}

bool invert4(const float* m, float* out) {
    double a[16], inv[16];
    for (int i = 0; i < 16; ++i) a[i] = double(m[i]);
    inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
    inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
    inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
    inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
    inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
    inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
    inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
    inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
    inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
    inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
    inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
    inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
    inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
    inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
    inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
    inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];
    const double det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
    if (std::fabs(det) < 1e-30) return false;
    for (int i = 0; i < 16; ++i) out[i] = float(inv[i] / det);
    return true;
}

void SceneRenderer::record_start(FrameRecord& fr) {
    const VkCommandBuffer cmd = fr.cmd;
    now().timer.begin(cmd);
    if (tun_.shared_targets) {
        VkMemoryBarrier mb = vk_init<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
        mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    }
    if (frames_.count() > 1) {
        const VkPipelineStageFlags stages = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                                            VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                                            VK_PIPELINE_STAGE_TRANSFER_BIT;
        VkMemoryBarrier mb = vk_init<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
        mb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                           VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT |
                           VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, stages, stages, 0, 1, &mb, 0, nullptr, 0, nullptr);
    }
    fog_.flush(gpu_, frames_, slots_, targets_.tm_set, cmd);
    now().timer.mark(cmd, "gpu.upload");
}

void SceneRenderer::record(VkCommandBuffer cmd, const std::vector<const SceneInstance*>& live,
                           const Camera& cam, const std::vector<ParticleVertex>& pverts,
                           const std::vector<ParticleGroup>& pgroups) {
    OMC_PROF_SCOPE("SceneRenderer::record");
    for (const SceneInstance* si : live)
        if (si->fx.kind == FxKind::Cloak && si->fx_model && si->fx_material >= 0 && (si->fx.cloak_m[3] > 0.5f || si->fx.cloak_env[3] > 0.5f)) {
            textures_.bind_cloak_tile(gpu_, now(), resolve_texture(*si->fx_model, si->fx_material, "AlphaMask", textures_.white));
            break;
        }
    if (tun_.live_quality) sync_live_quality();
    FrameRecord fr(cmd, live, cam, pverts, pgroups, now());
    if (pixel_shot()) fr.tap = std::make_unique<PixelTap>();
    textures_.bind_cloak_tile(gpu_, now(), textures_.cloak_tile);
    record_start(fr);
    record_globals(fr);
    fr.lap = FrameProfLap();
    { OMC_PROF_SCOPE("rec.cull"); cull_instances(fr); }
    { OMC_PROF_SCOPE("rec.fx_rows"); fill_fx_records(fr); }
    record_bones(fr);
    { OMC_PROF_SCOPE("rec.light_lists"); fill_light_lists(fr); }
    { OMC_PROF_SCOPE("rec.upload"); upload_records(fr); }
    fr.lap.lap("rec.fx_records");
    if (fr.draw_particles) upload_particles(fr);
    choose_copies(fr);
    record_shadow(fr);
    record_lamp_shadows(fr);
    fr.lap.lap("rec.bones_and_shadow");
    record_opaque(fr);
    record_ground(fr);
    draw_cutouts(fr);
    record_copies(fr);
    record_blended(fr);
    record_particles(fr);
    TonemapPC tm = tonemap_constants(fr);
    depth_for_reading(fr);
    record_bloom(fr, tm);
    record_tonemap(fr, tm);
    if (fr.tap) record_pixel_ids(fr, *pixel_shot());
    fr.lap.lap("rec.blended_and_post");
    scratch_.poses.begin();
}

}
