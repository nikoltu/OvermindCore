#include "frame_record.hpp"

#include <cstdlib>
#include <cstring>
#include "omc/core/env_once.hpp"

namespace omc::render {

void SceneRenderer::upload_particles(FrameRecord& fr) {
    const VkDeviceSize part_bytes = sizeof(ParticleVertex) * fr.pverts.size();
    if (UploadQueue::old()) {
        fr.frame.particles = make_buffer(gpu_.pd, gpu_.dev, part_bytes, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, fr.pverts.data());
    } else {
        if (part_bytes > fr.frame.particles_size) {
            const VkDeviceSize room = std::max<VkDeviceSize>(part_bytes + part_bytes / 2, 65536);
            fr.frame.particles_size = 0;
            fr.frame.particles = make_buffer(gpu_.pd, gpu_.dev, room, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, nullptr);
            check(vkMapMemory(gpu_.dev, fr.frame.particles.mem.get(), 0, room, 0, &fr.frame.particles_at), "vkMapMemory(particles)");
            fr.frame.particles_size = room;
        }
        std::memcpy(fr.frame.particles_at, fr.pverts.data(), std::size_t(part_bytes));
    }
    vkResetDescriptorPool(gpu_.dev, fr.frame.part_pool.get(), 0);
    for (auto& p : fr.frame.part_pools_extra) vkResetDescriptorPool(gpu_.dev, p.get(), 0);
    fr.part_set.assign(fr.pgroups.size(), VK_NULL_HANDLE);
    for (size_t g = 0; g < fr.pgroups.size(); ++g) {
        fr.part_set[g] = gpu_.alloc_set(fr.frame.part_pool, fr.frame.part_pools_extra, pipes_.part_layout.get(),
                                VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 5, 256, "particle");
        int ti = fr.pgroups[g].tex;
        if (ti < 0 || ti >= int(textures_.pictures.size())) ti = textures_.white;
        int mi = fr.pgroups[g].mask_tex;
        if (mi < 0 || mi >= int(textures_.pictures.size())) mi = textures_.white;
        int m2 = fr.pgroups[g].mask2_tex;
        if (m2 < 0 || m2 >= int(textures_.pictures.size())) m2 = textures_.white;
        int et = fr.pgroups[g].emis_tex;
        if (et < 0 || et >= int(textures_.pictures.size())) et = textures_.emissive_none;
        VkDescriptorImageInfo dii[5] = {{gpu_.linear.get(), textures_.pictures[ti].view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                        {gpu_.linear.get(), textures_.pictures[mi].view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                        {gpu_.linear.get(), textures_.pictures[m2].view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                        {gpu_.depth.get(), targets_.depth_copy.view.get(), VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL},
                                        {gpu_.linear.get(), textures_.pictures[et].view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
        if (fr.pgroups[g].displace) dii[0] = {gpu_.clamp.get(), targets_.copy.view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w[5]{};
        for (uint32_t b = 0; b < 5; ++b) {
            w[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[b].dstSet = fr.part_set[g];
            w[b].dstBinding = b;
            w[b].descriptorCount = 1;
            w[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w[b].pImageInfo = &dii[b];
        }
        vkUpdateDescriptorSets(gpu_.dev, 5, w, 0, nullptr);
    }
}

static bool group_shows(const FrameRecord& fr, const SceneRenderer::ParticleGroup& pg) {
    static const bool kOld = std::getenv("OMC_PARTICLE_VIEW_OLD") != nullptr;
    const std::size_t end = std::size_t(pg.first) + pg.count;
    if (kOld || end > fr.pverts.size()) return true;
    if (!pg.count) return false;
    Vec3 mn{1e30f, 1e30f, 1e30f}, mx{-1e30f, -1e30f, -1e30f};
    for (std::size_t k = pg.first; k < end; ++k) {
        const float* p = fr.pverts[k].pos;
        if (!std::isfinite(p[0] + p[1] + p[2])) return true;
        mn = {std::min(mn.x, p[0]), std::min(mn.y, p[1]), std::min(mn.z, p[2])};
        mx = {std::max(mx.x, p[0]), std::max(mx.y, p[1]), std::max(mx.z, p[2])};
    }
    return !box_outside_clip(fr.view_proj, mn, mx);
}

void SceneRenderer::choose_copies(FrameRecord& fr) {
    if (fr.draw_particles)
        for (const ParticleGroup& pg : fr.pgroups) fr.group_shows.push_back(group_shows(fr, pg));
    frame_prof_count("particles.groups_unseen", double(std::count(fr.group_shows.begin(), fr.group_shows.end(), std::uint8_t(0))));
    static const bool kSoftParticles = std::getenv("OMC_NO_SOFT_PARTICLES") == nullptr;
    fr.soft_depth = fr.water_depth;
    if (fr.draw_particles && kSoftParticles)
        for (std::size_t g = 0; g < fr.pgroups.size(); ++g) fr.soft_depth = fr.soft_depth || (fr.group_shows[g] && fr.pgroups[g].depth_blend > 0.0f);
    find_volumes(fr);
    fr.need_depth = !fr.volumes.empty() || fr.soft_depth || fr.soft_mesh.depth || (record_switches().displace_depth_fix && fr.displace_live);
    if (fr.draw_particles)
        for (std::size_t g = 0; g < fr.pgroups.size(); ++g) fr.need_copy = fr.need_copy || (fr.group_shows[g] && fr.pgroups[g].displace);
    frame_prof_count("copies.depth", fr.need_depth ? 1.0 : 0.0);
    frame_prof_count("copies.colour_asked", fr.need_copy ? 1.0 : 0.0);
}

void SceneRenderer::draw_particle_groups(FrameRecord& fr) {
    const VkCommandBuffer cmd = fr.cmd;
    const Camera& cam = fr.cam;
    float pmvp[32] = {};
    pmvp[25] = cam.znear;
    pmvp[26] = cam.zfar;
    pmvp[16] = (tun_.gamma_space && tun_.rig.present) ? 1.0f : 0.0f;
    std::memcpy(pmvp, fr.view_proj.m.data(), 64);
    vkCmdPushConstants(cmd, pipes_.part_pipe_layout.get(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128, pmvp);
    VkDeviceSize poff = 0;
    VkBuffer pvb = fr.frame.particles.buf.get();
    vkCmdBindVertexBuffers(cmd, 0, 1, &pvb, &poff);
    uint32_t bound_blend = UINT32_MAX;
    for (size_t g = 0; g < fr.pgroups.size(); ++g) {
        if (!fr.group_shows[g]) continue;
        static const bool kGlowMask = std::getenv("OMC_NO_GLOW_MASK") == nullptr;
        const bool glow = kGlowMask && fr.pgroups[g].glow && !cam.transparent_clear;
        const uint32_t want_blend = fr.pgroups[g].blend | (glow ? 0x100u : 0u);
        if (want_blend != bound_blend) {
            bound_blend = want_blend;
            const uint32_t gb = fr.pgroups[g].blend;
            VkPipeline pipe = glow ? pipes_.part_glow.get() : pipes_.part.get();
            if (gb == formats::kBlendAdd) pipe = glow ? pipes_.part_glow_add.get() : pipes_.part_add.get();
            else if (gb == formats::kBlendAlphaBlend || gb == formats::kBlendOpaque)
                pipe = glow ? pipes_.part_glow_alpha_blend.get() : cam.transparent_clear && !ScenePipelines::cover_old() ? pipes_.part_alpha_blend_cover.get() : pipes_.part_alpha_blend.get();
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
            vkCmdPushConstants(cmd, pipes_.part_pipe_layout.get(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128, pmvp);
        }
        pmvp[17] = fr.pgroups[g].mask_tex >= 0 ? fr.pgroups[g].mask_code : 0.0f;
        pmvp[18] = fr.pgroups[g].mask_mul;
        pmvp[19] = fr.pgroups[g].mask_add;
        pmvp[20] = fr.pgroups[g].mask2_tex >= 0 ? fr.pgroups[g].mask2_code : 0.0f;
        pmvp[21] = fr.pgroups[g].mask2_mul;
        pmvp[22] = fr.pgroups[g].mask2_add;
        pmvp[23] = OMC_ENV_ONCE("OMC_PARTICLE_DIFFUSE_ALPHA") ? -1.0f : float(fr.pgroups[g].blend);
        static const bool kLitProduct = std::getenv("OMC_PARTICLE_MASK_ALONE") == nullptr;
        if (kLitProduct && !fr.pgroups[g].mask_alone && fr.pgroups[g].blend <= formats::kBlendAlphaBlend) pmvp[23] = -1.0f;
        if (fr.pgroups[g].blend == formats::kBlendAdd && OMC_ENV_ONCE("OMC_PARTICLE_ADD_ALPHA")) pmvp[23] = 2.25f;
        pmvp[24] = fr.soft_depth ? fr.pgroups[g].depth_blend : 0.0f;
        static const bool kBlendSaturates = std::getenv("OMC_PARTICLE_HDR_BLEND") == nullptr;
        pmvp[27] = (kBlendSaturates && !fr.pgroups[g].glow && fr.pgroups[g].blend <= formats::kBlendAlphaBlend) ? 1.0f : 0.0f;
        for (int k = 0; k < 4; ++k) pmvp[28 + k] = fr.pgroups[g].emis[k];
        if (fr.pgroups[g].displace) {
            pmvp[17] = 0.0f;
            pmvp[18] = fr.pgroups[g].mask_mul;
            pmvp[19] = float(targets_.width);
            pmvp[20] = fr.pgroups[g].mask2_tex >= 0 ? fr.pgroups[g].mask2_code : 0.0f;
            pmvp[21] = float(targets_.height);
            pmvp[22] = 0.0f;
            pmvp[23] = 4.0f;
            pmvp[24] = 0.0f;
            pmvp[27] = 0.0f;
            for (int k = 0; k < 4; ++k) pmvp[28 + k] = 0.0f;
        }
        vkCmdPushConstants(cmd, pipes_.part_pipe_layout.get(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128, pmvp);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.part_pipe_layout.get(), 0, 1, &fr.part_set[g], 0, nullptr);
        if (fr.tap) tap_particles(fr, g, pmvp);
        vkCmdDraw(cmd, fr.pgroups[g].count, 1, fr.pgroups[g].first, 0);
    }
}

void SceneRenderer::record_particles(FrameRecord& fr) {
    if (fr.draw_particles) draw_particle_groups(fr);
    end_parts(fr);
    vkCmdEndRenderPass(fr.cmd);
    now().timer.mark(fr.cmd, "gpu.particles");
}

}
