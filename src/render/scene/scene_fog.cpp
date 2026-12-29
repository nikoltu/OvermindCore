#include "scene_internal.hpp"

#include <algorithm>
#include <cmath>

#include "omc/core/frame_prof.hpp"
#include "omc/render/queue_lock.hpp"

namespace omc::render {

void FogTextures::flush(const GpuContext& gpu, FrameRing& frames, FrameSlots& slots, VkDescriptorSet tm_set, VkCommandBuffer cmd) {
    if (pending.empty()) return;
    const uint32_t iw = pending_w, ih = pending_h;
    const bool recreate = !image.img.get() || iw != w || ih != h;
    if (recreate) {
        gpu.wait_frames(frames);
        image = make_image(gpu.pd, gpu.dev, kTexColor,
                             VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                             VK_IMAGE_ASPECT_COLOR_BIT, iw, ih);
        w = iw;
        h = ih;
    }
    static const bool kStageOld = std::getenv("OMC_FOG_STAGE_OLD") != nullptr;
    FrameSlot& slot = slots.at[frames.slot()];
    if (kStageOld || !slot.fog_stage.at || slot.fog_stage_bytes != pending.size()) {
        slot.fog_stage = make_mapped_buffer(gpu.pd, gpu.dev, pending.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, pending.data());
        slot.fog_stage_bytes = pending.size();
    } else {
        std::memcpy(slot.fog_stage.at, pending.data(), pending.size());
    }
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.image = image.img.get();
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b.srcAccessMask = 0;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    VkBufferImageCopy rgn{};
    rgn.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    rgn.imageExtent = {iw, ih, 1};
    vkCmdCopyBufferToImage(cmd, slot.fog_stage.buf.get(), image.img.get(),
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rgn);
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    if (recreate && slots.bound()) {
        VkDescriptorImageInfo fgi{gpu.clamp.get(), image.view.get(),
                                  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet wr{};
        wr.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        wr.dstBinding = 2;
        wr.descriptorCount = 1;
        if (tm_set != VK_NULL_HANDLE) {
            VkWriteDescriptorSet tw{};
            tw.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            tw.dstSet = tm_set;
            tw.dstBinding = 2;
            tw.descriptorCount = 1;
            tw.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            tw.pImageInfo = &fgi;
            vkUpdateDescriptorSets(gpu.dev, 1, &tw, 0, nullptr);
        }
        wr.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        wr.pImageInfo = &fgi;
        slots.write_globals(gpu.dev, wr);
    }
    pending.clear();
}

void FogTextures::upload(const GpuContext& gpu, UploadQueue& uploads, FrameRing& frames, const FrameSlots& slots, VkDescriptorSet tm_set, uint32_t iw, uint32_t ih, const std::vector<uint8_t>& rgba) {
    const bool recreate = !image.img.get() || iw != w || ih != h;
    if (recreate) {
        gpu.wait_frames(frames);
        image = make_image(gpu.pd, gpu.dev, kTexColor, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                             VK_IMAGE_ASPECT_COLOR_BIT, iw, ih);
        w = iw;
        h = ih;
    }
    Buffer stg = make_mapped_buffer(gpu.pd, gpu.dev, rgba.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, const_cast<uint8_t*>(rgba.data()));
    gpu.one_time(uploads, [&](VkCommandBuffer cb) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.image = image.img.get();
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy rgn{};
        rgn.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        rgn.imageExtent = {iw, ih, 1};
        vkCmdCopyBufferToImage(cb, stg.buf.get(), image.img.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rgn);
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    });
    if (recreate && slots.bound()) {
        VkDescriptorImageInfo fgi{gpu.clamp.get(), image.view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet gw = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        gw.dstBinding = 2;
        gw.descriptorCount = 1;
        gw.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        gw.pImageInfo = &fgi;
        slots.write_globals(gpu.dev, gw);
        if (tm_set != VK_NULL_HANDLE) {
            gw.dstSet = tm_set;
            vkUpdateDescriptorSets(gpu.dev, 1, &gw, 0, nullptr);
        }
    }
}

void FogTextures::upload_creep(const GpuContext& gpu, UploadQueue& uploads, FrameRing& frames, const FrameSlots& slots, uint32_t iw, uint32_t ih, const std::vector<uint8_t>& r8) {
    const bool recreate = !creep.img.get() || iw != creep_w || ih != creep_h;
    if (recreate) {
        gpu.wait_frames(frames);
        uploads.retire(true);
        creep = make_image(gpu.pd, gpu.dev, kTexColor, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                               VK_IMAGE_ASPECT_COLOR_BIT, iw, ih);
        creep_w = iw;
        creep_h = ih;
    }
    std::vector<uint8_t> rgba(size_t(iw) * ih * 4, 0);
    for (size_t i = 0; i < r8.size() && i < size_t(iw) * ih; ++i) rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = rgba[i * 4 + 3] = r8[i];
    Buffer stg = make_mapped_buffer(gpu.pd, gpu.dev, rgba.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, rgba.data());
    gpu.one_time(uploads, [&](VkCommandBuffer cb) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.image = creep.img.get();
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy rgn{};
        rgn.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        rgn.imageExtent = {iw, ih, 1};
        vkCmdCopyBufferToImage(cb, stg.buf.get(), creep.img.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rgn);
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    }, &stg, rgba.size());
    if (recreate && slots.bound()) {
        VkDescriptorImageInfo ci{gpu.clamp.get(), creep.view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet cw = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        cw.dstBinding = 5;
        cw.descriptorCount = 1;
        cw.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        cw.pImageInfo = &ci;
        slots.write_globals(gpu.dev, cw);
    }
}

float FogTextures::alpha_at(float x, float y) const {
    if (!present || cpu_w == 0 || cpu_h == 0 || world_w <= 0.0f || world_h <= 0.0f ||
        last.size() < std::size_t(cpu_w) * cpu_h)
        return 0.0f;
    const float u = std::min(std::max(x / world_w, 0.0f), 1.0f) * float(cpu_w) - 0.5f;
    const float v = std::min(std::max(y / world_h, 0.0f), 1.0f) * float(cpu_h) - 0.5f;
    const int x0 = std::min(std::max(int(std::floor(u)), 0), int(cpu_w) - 1), x1 = std::min(x0 + 1, int(cpu_w) - 1);
    const int y0 = std::min(std::max(int(std::floor(v)), 0), int(cpu_h) - 1), y1 = std::min(y0 + 1, int(cpu_h) - 1);
    const float fx = std::min(std::max(u - float(x0), 0.0f), 1.0f), fy = std::min(std::max(v - float(y0), 0.0f), 1.0f);
    auto at = [&](int cx, int cy) { return float(last[std::size_t(cy) * cpu_w + std::size_t(cx)]) / 255.0f; };
    return (at(x0, y0) * (1.0f - fx) + at(x1, y0) * fx) * (1.0f - fy) + (at(x0, y1) * (1.0f - fx) + at(x1, y1) * fx) * fy;
}

void FogTextures::set(const GpuContext& gpu, UploadQueue& uploads, FrameRing& frames, const FrameSlots& slots, VkDescriptorSet tm_set, const FogField& fog) {
    OMC_PROF_SCOPE("set_fog");
    if (!fog.valid()) {
        if (present) upload(gpu, uploads, frames, slots, tm_set, 1, 1, {0, 0, 0, 0});
        present = false;
        last.clear();
        return;
    }
    world_w = fog.world_w;
    world_h = fog.world_h;
    present = true;
    if (fog.w == w && fog.h == h && fog.alpha == last) return;
    last = fog.alpha;
    cpu_w = fog.w;
    cpu_h = fog.h;
    pending.resize(std::size_t(fog.w) * fog.h * 4);
    const std::uint8_t* from = fog.alpha.data();
    std::uint8_t* to = pending.data();
    for (std::size_t i = 0, n = fog.alpha.size(); i < n; ++i) {
        const std::uint32_t four = std::uint32_t(from[i]) * 0x01010101u;
        std::memcpy(to + i * 4, &four, 4);
    }
    pending_w = fog.w;
    pending_h = fog.h;
}

float SceneRenderer::fog_alpha_at(float x, float y) const { return fog_in_scene() ? fog_.alpha_at(x, y) : 0.0f; }

void SceneRenderer::set_fog(const FogField& fog) { fog_.set(gpu_, uploads_, frames_, slots_, targets_.tm_set, fog); }

}
