#include "frame_record.hpp"

#include <cmath>
#include <cstdlib>

#include "omc/render/look_env.hpp"

namespace omc::render {

void SceneRenderer::copy_depth(const FrameRecord& fr) {
    const VkCommandBuffer cmd = fr.cmd;
    VkImageMemoryBarrier zb[2]{};
    zb[0].sType = zb[1].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    zb[0].srcQueueFamilyIndex = zb[0].dstQueueFamilyIndex = zb[1].srcQueueFamilyIndex = zb[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    zb[0].subresourceRange = zb[1].subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    zb[0].image = targets_.depth.img.get();
    zb[0].oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    zb[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    zb[0].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    zb[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    zb[1].image = targets_.depth_copy.img.get();
    zb[1].oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    zb[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    zb[1].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    zb[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0,
                         nullptr, 2, zb);
    VkImageCopy zc{};
    zc.srcSubresource = zc.dstSubresource = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
    zc.extent = {targets_.width, targets_.height, 1};
    vkCmdCopyImage(cmd, targets_.depth.img.get(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, targets_.depth_copy.img.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &zc);
    zb[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    zb[0].newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    zb[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    zb[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    zb[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    zb[1].newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    zb[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    zb[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | late_tests(), 0, 0, nullptr, 0,
                         nullptr, 2, zb);
}

void SceneRenderer::plan_copies(FrameRecord& fr) {
    const std::vector<const SceneInstance*>& live = fr.live;
    bool displacer_drawn = false, writes_depth = false;
    for (const BlendedDraw& bd : fr.blended) {
        const formats::Model& m = *live[bd.inst]->model;
        const int mi = ensure_mesh(m, live[bd.inst]->mesh_version).draws[bd.draw].material;
        if (mi < 0 || std::size_t(mi) >= m.materials.size()) continue;
        displacer_drawn = displacer_drawn || m.materials[std::size_t(mi)].displace > 0.0f;
        writes_depth = writes_depth || (m.materials[std::size_t(mi)].flags & 0x100u) != 0;
    }
    fr.copies_after = record_switches().displace_copy_after && fr.need_copy && displacer_drawn;
    fr.first_copy = fr.need_copy && (record_switches().pass_cut_old || fr.refracts || !fr.copies_after);
    fr.one_cut = !record_switches().pass_cut_old && fr.copies_after && !fr.refracts && !fr.ssao_on && !writes_depth && !fr.soft_mesh.depth && fr.volumes.empty();
}

void SceneRenderer::record_ssao(const FrameRecord& fr) {
    const VkCommandBuffer cmd = fr.cmd;
    const Camera& cam = fr.cam;
    VkImageMemoryBarrier ab[2]{};
    ab[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    ab[0].image = targets_.color.img.get();
    ab[0].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    ab[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    ab[0].newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ab[0].srcQueueFamilyIndex = ab[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ab[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    ab[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    ab[1].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    ab[1].image = targets_.depth.img.get();
    ab[1].subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    ab[1].oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    ab[1].newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    ab[1].srcQueueFamilyIndex = ab[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ab[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    ab[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                         VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 2, ab);
    VkRenderPassBeginInfo arb{};
    arb.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    arb.renderPass = pipes_.ao_pass.get();
    arb.framebuffer = targets_.ao_fb.get();
    arb.renderArea = {{0, 0}, {targets_.width, targets_.height}};
    vkCmdBeginRenderPass(cmd, &arb, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport avp{0, 0, float(targets_.width), float(targets_.height), 0, 1};
    VkRect2D asc{{0, 0}, {targets_.width, targets_.height}};
    vkCmdSetViewport(cmd, 0, 1, &avp);
    vkCmdSetScissor(cmd, 0, 1, &asc);
    const float th = std::tan(cam.fovy * 0.5f);
    const float kAoSamplesEnv = look_number(OMC_LOOK_ENV("OMC_SSAO_SAMPLES"), 0.0f);
    const int ao_level_samples = tun_.live_quality ? render_quality().ssao_samples() : 0;
    const float ao_samples = kAoSamplesEnv > 0.0f ? kAoSamplesEnv : ao_level_samples > 0 ? float(ao_level_samples) : 16.0f;
    const bool per_pixel = ao_samples > 16.0f || OMC_LOOK_ENV("OMC_SSAO_NOISE_OLD");
    const float kAoRadiusScale = look_number(OMC_LOOK_ENV("OMC_SSAO_RADIUS"), 1.0f);
    const float kAoUnit = look_number(OMC_LOOK_ENV("OMC_SSAO_UNIT"), 1.0f);
    const float kAoLimiter = look_number(OMC_LOOK_ENV("OMC_SSAO_LIMITER"), 0.0f);
    const bool kAoDetail = OMC_LOOK_ENV("OMC_SSAO_NO_DETAIL") == nullptr;
    float apc[16] = {th * float(targets_.width) / float(targets_.height), th, cam.znear, cam.zfar,
                     tun_.ao_radius * 0.15f * kAoRadiusScale * kAoUnit, tun_.ao_power, tun_.ao_no_occlusion * kAoUnit, 0.0f,
                     0.0f, per_pixel ? -ao_samples : ao_samples, 0.01f * kAoUnit, kAoLimiter,
                     kAoDetail ? tun_.ao_detail_radius * 0.15f * kAoRadiusScale * kAoUnit : 0.0f, tun_.ao_detail_power,
                     tun_.ao_detail_no_occlusion * kAoUnit, 0.0f};
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.tm_pipe_layout.get(), 0, 1, &targets_.tm_set, 0, nullptr);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.ao_a.get());
    vkCmdPushConstants(cmd, pipes_.tm_pipe_layout.get(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(apc), apc);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    apc[8] = 1.0f;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.ao_b.get());
    vkCmdPushConstants(cmd, pipes_.tm_pipe_layout.get(), VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(apc), apc);
    vkCmdDraw(cmd, 3, 1, 0, 0);
    vkCmdEndRenderPass(cmd);
    VkImageMemoryBarrier db2 = ab[1];
    db2.oldLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    db2.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    db2.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    db2.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | late_tests(), 0, 0, nullptr, 0, nullptr, 1, &db2);
}

void SceneRenderer::copy_colour(const FrameRecord& fr) {
    const VkCommandBuffer cmd = fr.cmd;
    VkImageMemoryBarrier cbv{};
    cbv.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    cbv.image = targets_.copy.img.get();
    cbv.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    cbv.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    cbv.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    cbv.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    cbv.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &cbv);
    VkImageBlit bl{};
    bl.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    bl.srcOffsets[1] = {int32_t(targets_.width), int32_t(targets_.height), 1};
    bl.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    bl.dstOffsets[1] = {int32_t(targets_.copy_w), int32_t(targets_.copy_h), 1};
    vkCmdBlitImage(cmd, targets_.color.img.get(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, targets_.copy.img.get(),
                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_LINEAR);
    cbv.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    cbv.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    cbv.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    cbv.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &cbv);
}

void SceneRenderer::record_copies(FrameRecord& fr) {
    plan_copies(fr);
    const bool cut = (fr.need_copy || fr.ssao_on || fr.need_depth) && !fr.one_cut;
    if (cut) end_parts(fr);
    const VkCommandBuffer cmd = fr.cmd;
    if (cut) {
        vkCmdEndRenderPass(cmd);
        if (fr.need_depth) copy_depth(fr);
        if (!fr.volumes.empty()) record_volumes(fr);
        if (fr.ssao_on) record_ssao(fr);
        if (fr.first_copy) copy_colour(fr);
        VkImageMemoryBarrier hb{};
        hb.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        hb.image = targets_.color.img.get();
        hb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        hb.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        hb.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        hb.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        hb.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        VkPipelineStageFlags hb_from = VK_PIPELINE_STAGE_TRANSFER_BIT;
        if (!color_sync_old()) {
            hb_from |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
            hb.srcAccessMask |= VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            hb.dstAccessMask |= VK_ACCESS_COLOR_ATTACHMENT_READ_BIT;
        }
        vkCmdPipelineBarrier(cmd, hb_from, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, 0, nullptr, 0, nullptr, 1, &hb);
        VkRenderPassBeginInfo rb2{};
        rb2.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rb2.renderPass = fr.drop_depth && !fr.copies_after ? pipes_.lit_pass_b_drop.get() : pipes_.lit_pass_b.get();
        rb2.framebuffer = targets_.lit_fb.get();
        rb2.renderArea = {{0, 0}, {targets_.width, targets_.height}};
        rb2.clearValueCount = 0;
        vkCmdBeginRenderPass(cmd, &rb2, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport dvp{0, 0, float(targets_.width), float(targets_.height), 0, 1};
        VkRect2D dsc{{0, 0}, {targets_.width, targets_.height}};
        vkCmdSetViewport(cmd, 0, 1, &dvp);
        vkCmdSetScissor(cmd, 0, 1, &dsc);
    }
    now().timer.mark(cmd, "gpu.copy_ao");
}

void SceneRenderer::copy_for_displacers(FrameRecord& fr) {
    end_parts(fr);
    const VkCommandBuffer cmd = fr.cmd;
    vkCmdEndRenderPass(cmd);
    if (fr.one_cut && fr.need_depth) copy_depth(fr);
    VkImageMemoryBarrier rc[2]{};
    for (VkImageMemoryBarrier& r : rc) {
        r.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        r.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        r.srcQueueFamilyIndex = r.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        r.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    rc[0].image = targets_.color.img.get();
    if (fr.one_cut) rc[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    rc[0].newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    rc[0].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    rc[0].dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    rc[1].image = targets_.copy.img.get();
    rc[1].newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    rc[1].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    rc[1].dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0,
                         nullptr, 0, nullptr, 2, rc);
    VkImageBlit rbl{};
    rbl.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    rbl.srcOffsets[1] = {int32_t(targets_.width), int32_t(targets_.height), 1};
    rbl.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    rbl.dstOffsets[1] = {int32_t(targets_.copy_w), int32_t(targets_.copy_h), 1};
    vkCmdBlitImage(cmd, targets_.color.img.get(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, targets_.copy.img.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rbl,
                   VK_FILTER_LINEAR);
    rc[0].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    rc[0].newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    rc[0].srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    rc[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | (color_sync_old() ? 0u : VkAccessFlags(VK_ACCESS_COLOR_ATTACHMENT_READ_BIT));
    rc[1].oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    rc[1].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    rc[1].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    rc[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0,
                         nullptr, 0, nullptr, 2, rc);
    VkRenderPassBeginInfo rb3{};
    rb3.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rb3.renderPass = fr.drop_depth ? pipes_.lit_pass_b_drop.get() : pipes_.lit_pass_b.get();
    rb3.framebuffer = targets_.lit_fb.get();
    rb3.renderArea = {{0, 0}, {targets_.width, targets_.height}};
    vkCmdBeginRenderPass(cmd, &rb3, VK_SUBPASS_CONTENTS_INLINE);
    VkViewport rvp{0, 0, float(targets_.width), float(targets_.height), 0, 1};
    VkRect2D rsc{{0, 0}, {targets_.width, targets_.height}};
    vkCmdSetViewport(cmd, 0, 1, &rvp);
    vkCmdSetScissor(cmd, 0, 1, &rsc);
}

}
