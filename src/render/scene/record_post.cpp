#include "frame_record.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include "omc/core/env_once.hpp"

namespace omc::render {

struct SceneRenderer::BloomStep {
    VkFramebuffer fb;
    VkDescriptorSet src;
    float pc[8];
};

void SceneRenderer::post_view_constants(const FrameRecord& fr, TonemapPC& tm) {
    const Camera& cam = fr.cam;
    float inv[16];
    if (fog_.present && !fog_in_scene() && !cam.transparent_clear && fog_.world_w > 0.0f && fog_.world_h > 0.0f &&
        invert4(fr.view_proj.m.data(), inv)) {
        for (int c = 0; c < 4; ++c) {
            inv[c * 4 + 0] /= fog_.world_w;
            inv[c * 4 + 1] /= fog_.world_h;
        }
        std::memcpy(tm.fog_from_ndc, inv, sizeof(inv));
        tm.fog_on = OMC_ENV_ONCE("OMC_FOW_VEILS_VOID") ? 2 : 1;
        tm.pad_[1] = int32_t(std::lround(cam.center.z * 256.0f)) + 1048576;
    }
    if (!tm.fog_on && cam.dof_amount > 0.0f && cam.dof_end > cam.dof_start && cam.dof_radius_px > 0.0f && !cam.orthographic) {
        tm.pad_[1] = 1;
        tm.fog_from_ndc[0] = cam.dof_focus;
        tm.fog_from_ndc[1] = cam.dof_start;
        tm.fog_from_ndc[2] = cam.dof_end;
        tm.fog_from_ndc[3] = cam.dof_amount;
        tm.fog_from_ndc[4] = cam.znear;
        tm.fog_from_ndc[5] = cam.zfar;
        tm.fog_from_ndc[6] = cam.dof_radius_px;
    }
}

void SceneRenderer::depth_for_reading(const FrameRecord& fr) {
    const VkCommandBuffer cmd = fr.cmd;
    VkImageMemoryBarrier db{};
    db.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    db.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    db.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    db.srcQueueFamilyIndex = db.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    db.image = targets_.depth.img.get();
    db.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    db.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    db.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &db);
}

TonemapPC SceneRenderer::tonemap_constants(const FrameRecord& fr) {
    const Camera& cam = fr.cam;
    float col_packed_levels = 1000.0f * 2048.0f + 1000.0f, col_packed_light = 0.0f;
    {
        const bool off = !tun_.col_levels || OMC_ENV_ONCE("OMC_COL_LEVELS_OFF") != nullptr;
        const float low = off ? 0.0f : std::clamp(tun_.col_input_low, 0.0f, 0.9f);
        const float high = off ? 1.0f : std::clamp(tun_.col_input_high, low + 0.05f, 1.0f);
        static const bool kFilmicSquared = std::getenv("OMC_COL_CONTRAST_SQUARED") != nullptr;
        const float cexp = (tun_.hdr_operator == 4 && !kFilmicSquared) ? tun_.col_contrast : tun_.col_contrast * tun_.col_contrast;
        const float p = off ? 1.0f : std::clamp(cexp * std::pow(std::max(tun_.col_input_gamma, 0.05f), -0.2f), 0.25f, 7.9f);
        const float gain = off ? 1.0f : std::clamp(tun_.col_brightness * std::pow((1.0f - low) / (high - low), p), 0.0f, 2.047f);
        col_packed_levels = float(std::lround(p * 1000.0f) * 2048 + std::lround(gain * 1000.0f));
        static const bool kLightTowardWhite = std::getenv("OMC_COL_LIGHTNESS_TOWARD_WHITE") != nullptr;
        col_packed_light = float(std::lround((std::clamp(tun_.col_lightness, -1.0f, 1.0f) + 1.0f) * 1000.0f) + (kLightTowardWhite ? 2048 : 0) + 4096 * std::lround(low * 1000.0f));
    }
    static const float kColFlags = (std::getenv("OMC_COL_LEVELS_SCALE") ? 64.0f : 0.0f) + (std::getenv("OMC_COL_LUT_NO_CAP") ? 128.0f : 0.0f) +
                                   (std::getenv("OMC_WHITE_SHIFT") ? 0.0f : 256.0f);
    TonemapPC tm{tun_.exposure, OMC_ENV_ONCE("OMC_TONEMAP_CURVE") ? std::atoi(OMC_ENV_ONCE("OMC_TONEMAP_CURVE")) : tun_.curve, cam.transparent_clear ? 1 : 0, tun_.white_point,
                 tun_.col_blend, col_packed_levels, std::clamp(tun_.col_hue, -31.0f, 31.0f) + kColFlags, tun_.col_saturation, col_packed_light,
                 tun_.bloom_threshold, tun_.bloom_gain, tun_.bloom_scale, (tun_.gamma_space && tun_.rig.present) ? tun_.hdr_operator : -1, 0, {0, 0}, {}};
    post_view_constants(fr, tm);
    return tm;
}

void SceneRenderer::draw_bloom_step(VkCommandBuffer cmd, const BloomStep& st) {
    VkRenderPassBeginInfo brb{};
    brb.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    brb.renderPass = pipes_.bloom_pass.get();
    brb.framebuffer = st.fb;
    brb.renderArea = {{0, 0}, {targets_.bloom_w, targets_.bloom_h}};
    vkCmdBeginRenderPass(cmd, &brb, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport bvp{0, 0, float(targets_.bloom_w), float(targets_.bloom_h), 0, 1};
    VkRect2D bsc{{0, 0}, {targets_.bloom_w, targets_.bloom_h}};
    vkCmdSetViewport(cmd, 0, 1, &bvp);
    vkCmdSetScissor(cmd, 0, 1, &bsc);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.bloom.get());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.tm_pipe_layout.get(), 0, 1, &st.src, 0, nullptr);
    vkCmdPushConstants(cmd, pipes_.tm_pipe_layout.get(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(st.pc), st.pc);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);
}

void SceneRenderer::record_bloom(const FrameRecord& fr, TonemapPC& tm) {
    const VkCommandBuffer cmd = fr.cmd;
    const Camera& cam = fr.cam;
    static const bool kBloomRings = std::getenv("OMC_BLOOM_RINGS") != nullptr;
    if (tun_.bloom_gain > 0.0f && tun_.gamma_space && tun_.rig.present && !cam.transparent_clear && !kBloomRings) {
        static const float kSigma = std::getenv("OMC_BLOOM_SIGMA") ? float(std::atof(std::getenv("OMC_BLOOM_SIGMA"))) : 4.0f;
        const float sigma = std::max(0.5f, kSigma * std::max(tun_.bloom_scale, 0.25f));
        const float radius = std::min(32.0f, std::ceil(sigma * 3.0f));
        static const float kPrescale = std::getenv("OMC_BLOOM_PRESCALE") ? float(std::atof(std::getenv("OMC_BLOOM_PRESCALE"))) : 1.0f;
        static const float kMost = std::getenv("OMC_BLOOM_MOST") ? float(std::atof(std::getenv("OMC_BLOOM_MOST"))) : std::getenv("OMC_BLOOM_MOST_OLD") ? 0.0f : 1.0f;
        static const bool kTailOld = std::getenv("OMC_BLOOM_TAIL_OLD") != nullptr;
        static const float kTailWeight = std::getenv("OMC_BLOOM_TAIL_WEIGHT") ? float(std::atof(std::getenv("OMC_BLOOM_TAIL_WEIGHT"))) : 0.40f;
        static const float kTailSigma = std::getenv("OMC_BLOOM_TAIL_SIGMA") ? float(std::atof(std::getenv("OMC_BLOOM_TAIL_SIGMA"))) : 6.0f;
        const bool tail = !kTailOld && kTailWeight > 0.0f;
        const float tail_sigma = std::max(0.5f, kTailSigma);
        const float tail_radius = std::min(48.0f, std::ceil(tail_sigma * 3.0f));
        const BloomStep steps_old[3] = {
            {targets_.bloom_fb_a.get(), targets_.bloom_set[0], {0.0f, tun_.bloom_threshold, 1.0f / float(targets_.width), 1.0f / float(targets_.height), 0.0f, 0.0f, kPrescale, kMost}},
            {targets_.bloom_fb_b.get(), targets_.bloom_set[1], {1.0f, 0.0f, 1.0f / float(targets_.bloom_w), 0.0f, sigma, radius, 0.0f, 0.0f}},
            {targets_.bloom_fb_a.get(), targets_.bloom_set[2], {1.0f, 0.0f, 0.0f, 1.0f / float(targets_.bloom_h), sigma, radius, 0.0f, 0.0f}},
        };
        const BloomStep steps_tail[4] = {
            steps_old[0],
            steps_old[1],
            {targets_.bloom_fb_c.get(), targets_.bloom_set[1], {1.0f, 0.0f, 1.0f / float(targets_.bloom_w), 0.0f, tail_sigma, tail_radius, 0.0f, 0.0f}},
            {targets_.bloom_fb_a.get(), targets_.bloom_set[3], {2.0f, kTailWeight, 0.0f, 1.0f / float(targets_.bloom_h), sigma, radius, tail_sigma, tail_radius}},
        };
        const BloomStep* steps_begin = tail ? steps_tail : steps_old;
        const BloomStep* steps_end = tail ? steps_tail + 4 : steps_old + 3;
        for (const BloomStep* sp = steps_begin; sp != steps_end; ++sp) {
            draw_bloom_step(cmd, *sp);
        }
        tm.pad_[0] = 1;
    }
    now().timer.mark(cmd, "gpu.bloom");
}

void SceneRenderer::record_tonemap(const FrameRecord& fr, const TonemapPC& tm) {
    const VkCommandBuffer cmd = fr.cmd;
    VkRenderPassBeginInfo tmrbi{};
    tmrbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    tmrbi.renderPass = pipes_.tm_pass.get();
    tmrbi.framebuffer = targets_.tm_fb.get();
    tmrbi.renderArea = {{0, 0}, {targets_.width, targets_.height}};
    tmrbi.clearValueCount = 0;
    tmrbi.pClearValues = nullptr;
    vkCmdBeginRenderPass(cmd, &tmrbi, VK_SUBPASS_CONTENTS_INLINE);
    {
        VkViewport dvp{0, 0, float(targets_.width), float(targets_.height), 0, 1};
        VkRect2D dsc{{0, 0}, {targets_.width, targets_.height}};
        vkCmdSetViewport(cmd, 0, 1, &dvp);
        vkCmdSetScissor(cmd, 0, 1, &dsc);
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.tonemap.get());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.tm_pipe_layout.get(), 0, 1, &targets_.tm_set, 0, nullptr);
    vkCmdPushConstants(cmd, pipes_.tm_pipe_layout.get(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(TonemapPC), &tm);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);
    now().timer.mark(cmd, "gpu.post_fog");
}

}
