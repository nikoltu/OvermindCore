#include "frame_record.hpp"
#include "draw_boxes.hpp"
#include "mesh_materials.hpp"
#include "clip_blend.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "omc/render/anim.hpp"
#include "omc/render/quality.hpp"
#include "omc/render/volume_light.hpp"

namespace omc::render {

static constexpr std::size_t kMostVolumes = 16;

static float nearest_depth(const Camera& cam, const std::array<Vec3, 2>& box) {
    const Vec3 ahead = normalize(sub(cam.center, cam.eye));
    float near = 1e30f;
    for (int c = 0; c < 8; ++c) near = std::min(near, dot(sub(Vec3{box[c & 1].x, box[(c >> 1) & 1].y, box[c >> 2].z}, cam.eye), ahead));
    near -= 0.01f + 0.001f * std::fabs(near);
    return std::isfinite(near) && near > cam.znear ? near : 0.0f;
}

void SceneRenderer::find_volumes(FrameRecord& fr) {
    if (volume_light_old() || fr.cam.orthographic || fr.env.no_blended) return;
    double left_out = 0.0;
    for (std::size_t i = 0; i < fr.live.size(); ++i) {
        const SceneInstance& inst = *fr.live[i];
        const formats::Model& m = *inst.model;
        if (m.volume_materials.empty() || !scratch_.in_view[i] || inst.backdrop || inst.emit_end_ms >= 0.0f) continue;
        const SceneMesh& mesh = ensure_mesh(m, inst.mesh_version);
        const Mat4 clip = fr.view_proj * inst.world;
        std::vector<VolumeDraw> own;
        for (std::size_t d = 0; d < mesh.draws.size(); ++d) {
            const int mi = mesh.draws[d].material;
            if (mi < 0 || std::size_t(mi) >= m.materials.size() || !m.materials[std::size_t(mi)].volume || material_hidden(m, mi)) continue;
            if (!region_visible(m, inst.seq, inst.time_ms, d, glayers(inst))) continue;
            const std::array<Vec3, 2>* box = draw_box_now(scratch_, mesh, i, d);
            auto v = std::find_if(own.begin(), own.end(), [mi](const VolumeDraw& o) { return o.material == mi; });
            if (v == own.end()) v = own.insert(own.end(), VolumeDraw{i, mi, 0.0f, 1e30f, {}});
            v->from = std::min(v->from, box ? nearest_depth(fr.cam, turned_box(inst.world, *box)) : 0.0f);
            if (!box || !box_outside_clip(clip, (*box)[0], (*box)[1])) v->draws.push_back(d);
        }
        for (VolumeDraw& v : own) {
            const formats::M3Material& mat = m.materials[std::size_t(v.material)];
            v.density = mat.density;
            if (inst.seq >= 0)
                layer_field_now(inst, mat.density_interp, mat.density_flags, mat.density_id, 1, &mat.density, &v.density);
            if (v.draws.empty() || !(v.density > 0.0f)) continue;
            if (fr.volumes.size() < kMostVolumes) fr.volumes.push_back(std::move(v));
            else left_out += 1.0;
        }
    }
    frame_prof_count("volumes.drawn", double(fr.volumes.size()));
    frame_prof_count("volumes.left_out", left_out);
}

void SceneRenderer::push_volume(const FrameRecord& fr, std::size_t slot, std::size_t draw) {
    const VkCommandBuffer cmd = fr.cmd;
    const VolumeDraw& v = fr.volumes[slot];
    const SceneInstance& inst = *fr.live[v.inst];
    const SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
    float pc[32] = {};
    std::memcpy(pc, inst.world.m.data(), 64);
    pc[16] = std::clamp(inst.opacity, 0.0f, 1.0f);
    pc[17] = float(volume_sums_.divisor);
    pc[20] = v.density;
    pc[21] = v.from;
    pc[22] = float(slot & 1);
    pc[23] = mirrored(inst.world) != fr.cam.mirror_x ? 1.0f : 0.0f;
    material_anim_now(inst, mesh.draws[draw].material, pc + 24);
    pc[27] = diffuse_layer_packed(*inst.model, mesh.draws[draw].material, pc[27]);
    for (std::size_t k = 0; k < 3; ++k) pc[28 + k] = inst.tint[k];
    pc[31] = fx_slot(scratch_, v.inst, draw);
    const VkPipelineLayout layout = pipes_.volume_layout.get();
    vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128, pc);
    const VkDescriptorSet sets[3] = {mesh.draw_set[draw], scratch_.bone_set[v.inst], fr.frame.global_set};
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 3, sets, 0, nullptr);
    const VkDeviceSize off = 0;
    const VkBuffer vb = mesh.vbuf.buf.get();
    vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
    vkCmdBindIndexBuffer(cmd, mesh.ibuf.buf.get(), 0, VK_INDEX_TYPE_UINT32);
    if (fr.tap && fr.tap->volume_sum) tap_mesh(fr, PixelPass::Volume, PixelBlend::Alpha, v.inst, draw, pc);
    vkCmdDrawIndexed(cmd, mesh.draws[draw].index_count, 1, mesh.draws[draw].first_index, 0, 0);
}

void SceneRenderer::record_volumes(const FrameRecord& fr) {
    const VkCommandBuffer cmd = fr.cmd;
    const std::size_t images = (fr.volumes.size() + 1) / 2;
    const std::uint32_t cut = tun_.live_quality && !graphics_rows_old() ? std::uint32_t(render_quality().volume_divisor()) : 1;
    const std::uint32_t w = (targets_.width + cut - 1) / cut, h = (targets_.height + cut - 1) / cut;
    volume_sums_.divisor = cut;
    volume_sums_.fit(gpu_, frames_, pipes_, w, h, images);
    frame_prof_count("volumes.sum_bytes", double(images) * w * h * 8);
    const VkClearValue none{};
    const VkRect2D area{{0, 0}, {w, h}};
    const VkViewport view{0, 0, float(targets_.width) / float(cut), float(targets_.height) / float(cut), 0, 1};
    for (std::size_t k = 0; k < images; ++k) {
        VkRenderPassBeginInfo bi = vk_init<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
        bi.renderPass = pipes_.volume_pass.get();
        bi.framebuffer = volume_sums_.at[k].fb.get();
        bi.renderArea = area;
        bi.clearValueCount = 1;
        bi.pClearValues = &none;
        vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdSetViewport(cmd, 0, 1, &view);
        vkCmdSetScissor(cmd, 0, 1, &area);
        for (std::size_t slot = k * 2; slot < std::min(k * 2 + 2, fr.volumes.size()); ++slot) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.volume_sum[slot & 1].get());
            for (const std::size_t d : fr.volumes[slot].draws) push_volume(fr, slot, d);
        }
        vkCmdEndRenderPass(cmd);
    }
}

void SceneRenderer::draw_volume(const FrameRecord& fr, std::size_t inst, std::size_t draw) {
    for (std::size_t slot = 0; slot < fr.volumes.size(); ++slot) {
        const std::vector<std::size_t>& own = fr.volumes[slot].draws;
        if (fr.volumes[slot].inst != inst || std::find(own.begin(), own.end(), draw) == own.end()) continue;
        const bool cover = fr.cam.transparent_clear && !ScenePipelines::cover_old();
        vkCmdBindPipeline(fr.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, cover ? pipes_.volume_over_cover.get() : pipes_.volume_over.get());
        vkCmdBindDescriptorSets(fr.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.volume_layout.get(), 3, 1, &volume_sums_.at[slot / 2].set, 0, nullptr);
        if (fr.tap) fr.tap->volume_sum = volume_sums_.at[slot / 2].set;
        push_volume(fr, slot, draw);
        if (fr.tap) fr.tap->volume_sum = VK_NULL_HANDLE;
        return;
    }
}

}
