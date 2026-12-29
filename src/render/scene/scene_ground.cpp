#include "scene_internal.hpp"

#include <algorithm>
#include <map>

#include "omc/formats/dds.hpp"
#include "omc/render/block_texture.hpp"
#include "omc/render/texture_decode.hpp"

namespace omc::render {

constexpr uint32_t kLayers = 8;

static Image upload_array(const GpuContext& gpu, UploadQueue& uploads, VkFormat fmt, uint32_t w, uint32_t h, const std::vector<uint8_t>& bytes, uint32_t layers, bool mipped) {
    uint32_t mips = 1;
    if (mipped)
        for (uint32_t d = std::max(w, h); d > 1; d >>= 1) ++mips;
    Image img = make_image_array(gpu.pd, gpu.dev, fmt,
                                 VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                     (mips > 1 ? VK_IMAGE_USAGE_TRANSFER_SRC_BIT : 0),
                                 w, h, layers, mips);
    Buffer stg = make_mapped_buffer(gpu.pd, gpu.dev, bytes.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                             const_cast<uint8_t*>(bytes.data()));
    gpu.one_time(uploads, [&](VkCommandBuffer cb) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.image = img.img.get();
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, layers};
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy rgn{};
        rgn.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, layers};
        rgn.imageExtent = {w, h, 1};
        vkCmdCopyBufferToImage(cb, stg.buf.get(), img.img.get(),
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rgn);
        int32_t mw = int32_t(w), mh = int32_t(h);
        for (uint32_t lv = 1; lv < mips; ++lv) {
            VkImageMemoryBarrier pb{};
            pb.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            pb.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            pb.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            pb.image = img.img.get();
            pb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, lv - 1, 1, 0, layers};
            pb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            pb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &pb);
            const int32_t nw = mw > 1 ? mw / 2 : 1, nh = mh > 1 ? mh / 2 : 1;
            VkImageBlit bl{};
            bl.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, lv - 1, 0, layers};
            bl.srcOffsets[1] = {mw, mh, 1};
            bl.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, lv, 0, layers};
            bl.dstOffsets[1] = {nw, nh, 1};
            vkCmdBlitImage(cb, img.img.get(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, img.img.get(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_LINEAR);
            pb.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            pb.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            pb.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            pb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &pb);
            mw = nw;
            mh = nh;
        }
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mips - 1, 1, 0, layers};
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &b);
    }, &stg, bytes.size());
    return img;
}

static Image upload_block_array(const GpuContext& gpu, UploadQueue& uploads, const BlockUpload& up, VkComponentMapping channels) {
    Image img = make_image_array(gpu.pd, gpu.dev, up.format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, up.w, up.h, up.layers, up.mips, channels);
    Buffer stg = make_mapped_buffer(gpu.pd, gpu.dev, up.bytes.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, up.bytes.data());
    const VkBuffer staging = stg.buf.get();
    gpu.one_time(uploads, [&](VkCommandBuffer cb) { record_block_upload(cb, img.img.get(), staging, up); }, &stg, up.bytes.size());
    return img;
}

static std::vector<uint8_t> ground_colours(const std::vector<const formats::Model::SplatLayerImage*>& from, uint32_t tw, uint32_t th) {
    std::vector<uint8_t> diff(size_t(tw) * th * 4 * kLayers);
    std::map<const formats::Model::SplatLayerImage*, std::vector<uint8_t>> unpacked;
    for (uint32_t L = 0; L < kLayers; ++L) {
        const auto* src = from[L];
        if (!src->file.empty() && !unpacked.count(src)) {
            formats::DdsInfo info;
            unpacked[src] = formats::dds_decode_rgba(src->file, info);
        }
        const std::vector<uint8_t>& pixels = src->file.empty() ? src->rgba : unpacked[src];
        uint8_t* dst = diff.data() + size_t(L) * tw * th * 4;
        for (uint32_t y = 0; y < th; ++y) {
            const uint32_t sy = uint32_t(uint64_t(y) * src->h / th);
            for (uint32_t x = 0; x < tw; ++x) {
                const uint32_t sx = uint32_t(uint64_t(x) * src->w / tw);
                std::memcpy(dst + (size_t(y) * tw + x) * 4, &pixels[(size_t(sy) * src->w + sx) * 4], 4);
            }
        }
    }
    return diff;
}

static std::vector<uint8_t> ground_weights(const formats::Model& m) {
    const size_t plane = size_t(m.splat_w) * m.splat_h;
    const size_t planes = m.splat_weights.size() / plane;
    std::vector<uint8_t> packed(plane * 4 * 3);
    for (size_t q = 0; q < 3; ++q)
        for (size_t c = 0; c < 4; ++c) {
            const uint8_t* src = m.splat_weights.data() + std::min(q * 4 + c, planes - 1) * plane;
            uint8_t* dst = packed.data() + q * plane * 4 + c;
            for (size_t t = 0; t < plane; ++t) dst[t * 4] = src[t];
        }
    return packed;
}

static std::vector<uint8_t> ground_normals(const formats::Model& m, uint32_t tw, uint32_t th) {
    std::vector<uint8_t> nrm(size_t(tw) * th * 4 * kLayers);
    for (uint32_t L = 0; L < kLayers; ++L) {
        uint8_t* dst = nrm.data() + size_t(L) * tw * th * 4;
        const formats::Model::SplatLayerImage* src = L < m.splat_normals.size() ? &m.splat_normals[L] : nullptr;
        formats::Model::SplatLayerImage unpacked;
        if (src && !src->file.empty()) {
            unpacked.rgba = unpack_ground_normal(src->file, unpacked.w, unpacked.h);
            src = &unpacked;
        }
        const bool ok = src && src->w && src->h && src->rgba.size() >= size_t(src->w) * src->h * 4;
        for (uint32_t y = 0; y < th; ++y)
            for (uint32_t x = 0; x < tw; ++x) {
                uint8_t* d = dst + (size_t(y) * tw + x) * 4;
                if (ok) {
                    const uint32_t sx = uint32_t(uint64_t(x) * src->w / tw), sy = uint32_t(uint64_t(y) * src->h / th);
                    std::memcpy(d, &src->rgba[(size_t(sy) * src->w + sx) * 4], 4);
                } else {
                    d[0] = 128; d[1] = 128; d[2] = 255; d[3] = 128;
                }
            }
    }
    return nrm;
}

void MeshCache::create_splat_pool(const GpuContext& gpu) {
    VkDescriptorPoolSize sp{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 12};
    VkDescriptorPoolCreateInfo spci{};
    spci.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    spci.maxSets = 4;
    spci.poolSizeCount = 1;
    spci.pPoolSizes = &sp;
    VkDescriptorPool rawPool = VK_NULL_HANDLE;
    check(vkCreateDescriptorPool(gpu.dev, &spci, nullptr, &rawPool), "vkCreateDescriptorPool(splat)");
    splat_pool = Unique<VkDescriptorPool>(rawPool, [dev = gpu.dev](VkDescriptorPool p) { vkDestroyDescriptorPool(dev, p, nullptr); });
}

void MeshCache::write_splat_set(const GpuContext& gpu, const ScenePipelines& pipes, TerrainSplat& ts) {
    if (!free_splat_sets.empty()) {
        ts.set = free_splat_sets.back();
        free_splat_sets.pop_back();
    } else {
        ts.set = gpu.alloc_set(splat_pool, splat_pools_extra, pipes.splat_layout.get(), VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3, 4, "splat");
    }
    VkDescriptorImageInfo dii[3] = {
        {pipes.splat_sampler(gpu), ts.diffuse_arr.view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {gpu.linear.get(), ts.weight_arr.view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {pipes.splat_sampler(gpu), ts.normal_arr.view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    VkWriteDescriptorSet w[3];
    for (int s = 0; s < 3; ++s) {
        w[s] = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        w[s].dstSet = ts.set;
        w[s].dstBinding = uint32_t(s);
        w[s].descriptorCount = 1;
        w[s].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[s].pImageInfo = &dii[s];
    }
    vkUpdateDescriptorSets(gpu.dev, 3, w, 0, nullptr);
}

TerrainSplat* MeshCache::ensure_splat(const GpuContext& gpu, UploadQueue& uploads, const ScenePipelines& pipes, const TextureCache& textures, const formats::Model& m) {
    if (!m.has_splat_payload() || !pipes.splat.get()) return nullptr;
    const std::uint64_t key = SceneRenderer::model_key(m);
    auto it = splats.find(key);
    if (it != splats.end()) return &it->second;

    uint32_t tw = 0, th = 0;
    int first_ok = -1;
    for (size_t i = 0; i < m.splat_layers.size(); ++i) {
        const auto& L = m.splat_layers[i];
        if (L.whole()) {
            if (first_ok < 0) first_ok = int(i);
            tw = std::max(tw, L.w);
            th = std::max(th, L.h);
        }
    }
    if (first_ok < 0) return nullptr;
    const bool capped = tw > 1024 || th > 1024;
    if (tw > 1024) tw = 1024;
    if (th > 1024) th = 1024;
    const bool low_ground = textures.top_off && std::max(tw, th) >= 512;

    std::vector<const formats::Model::SplatLayerImage*> from(kLayers, &m.splat_layers[size_t(first_ok)]);
    for (uint32_t L = 0; L < kLayers && L < m.splat_layers.size(); ++L)
        if (m.splat_layers[L].whole()) from[L] = &m.splat_layers[L];
    BlockUpload blocks;
    if (block_textures_on() && !capped) {
        std::vector<const std::vector<uint8_t>*> files;
        for (const auto* src : from) files.push_back(&src->file);
        blocks = block_array_upload(files, tw, th, low_ground ? 1 : 0, true);
    }
    std::vector<uint8_t> diff;
    if (blocks.format == VK_FORMAT_UNDEFINED) diff = ground_colours(from, tw, th);

    const GpuUseScope use(GpuUse::Terrain);
    TerrainSplat ts;
    ts.extent[0] = m.splat_extent_x;
    ts.extent[1] = m.splat_extent_y;
    ts.alive = m.identity.watch();
    uint32_t aw = tw, ah = th;
    if (low_ground && blocks.format == VK_FORMAT_UNDEFINED) diff = shrink_rgba(diff, aw, ah, kLayers, aw > 1 ? 2 : 1, ah > 1 ? 2 : 1);
    if (blocks.format != VK_FORMAT_UNDEFINED) {
        ts.diffuse_arr = upload_block_array(gpu, uploads, blocks, {});
    } else {
        ts.diffuse_arr = upload_array(gpu, uploads, kTexColorSrgb, aw, ah, diff, kLayers, true);
    }
    std::vector<uint8_t> packed = ground_weights(m);
    uint32_t ww = m.splat_w, wh = m.splat_h;
    if (ww > gpu.image_limit || wh > gpu.image_limit) packed = fit_rgba(packed, ww, wh, 3, gpu.image_limit);
    ts.weight_arr = upload_array(gpu, uploads, VK_FORMAT_R8G8B8A8_UNORM, ww, wh, packed, 3, false);
    BlockUpload bumps;
    if (block_textures_on() && !capped && m.splat_normal_kind) {
        std::vector<uint8_t> flat;
        std::vector<const std::vector<uint8_t>*> files;
        for (const auto& s : m.splat_normals)
            if (flat.empty() && !s.file.empty()) flat = flat_normal_blocks(usable_blocks(s.file, true));
        for (uint32_t L = 0; L < kLayers; ++L) files.push_back(L < m.splat_normals.size() && !m.splat_normals[L].file.empty() ? &m.splat_normals[L].file : &flat);
        bumps = block_array_upload(files, tw, th, low_ground ? 1 : 0, false);
    }
    if (bumps.format != VK_FORMAT_UNDEFINED) {
        ts.normal_arr = upload_block_array(gpu, uploads, bumps, normal_view(NormalChannels(m.splat_normal_kind)));
    } else {
        std::vector<uint8_t> nrm = ground_normals(m, tw, th);
        uint32_t nw = tw, nh = th;
        if (low_ground) nrm = shrink_rgba(nrm, nw, nh, kLayers, nw > 1 ? 2 : 1, nh > 1 ? 2 : 1);
        ts.normal_arr = upload_array(gpu, uploads, kTexColor, nw, nh, nrm, kLayers, true);
    }
    write_splat_set(gpu, pipes, ts);
    return &splats.emplace(key, std::move(ts)).first->second;
}

void MeshCache::bind_splat_samplers(const GpuContext& gpu, const ScenePipelines& pipes) const {
    for (const auto& kv : splats) {
        const TerrainSplat& ts = kv.second;
        VkDescriptorImageInfo ii[2] = {{pipes.splat_sampler(gpu), ts.diffuse_arr.view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
                                       {pipes.splat_sampler(gpu), ts.normal_arr.view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
        VkWriteDescriptorSet w[2];
        for (int s = 0; s < 2; ++s) {
            w[s] = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
            w[s].dstSet = ts.set;
            w[s].dstBinding = s == 0 ? 0u : 2u;
            w[s].descriptorCount = 1;
            w[s].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w[s].pImageInfo = &ii[s];
        }
        vkUpdateDescriptorSets(gpu.dev, 2, w, 0, nullptr);
    }
}

}
