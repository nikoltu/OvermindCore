#include "scene_internal.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <set>

#include "omc/casc/storage.hpp"
#include "omc/core/env_once.hpp"
#include "omc/formats/dds.hpp"
#include "omc/render/block_texture.hpp"
#include "omc/render/gpu_ledger.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/queue_lock.hpp"
#include "omc/render/surface_pictures.hpp"
#include "omc/render/terrain_tex.hpp"
#include "omc/render/texture_decode.hpp"

namespace omc::render {

void TextureCache::create_defaults(const GpuContext& gpu, UploadQueue& uploads, FrameSlots& slots) {
    white = upload(gpu, uploads, 1, 1, {255, 255, 255, 255});
    {
        const VkDescriptorImageInfo ii{gpu.linear.get(), pictures[std::size_t(white)].view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        w.dstBinding = 7;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &ii;
        slots.write_globals(gpu.dev, w);
        cloak_tile = white;
        for (FrameSlot& slot : slots.at) slot.cloak_tile = white;
    }
    normal_flat = upload(gpu, uploads, 1, 1, {128, 128, 255, 255});
    emissive_none = upload(gpu, uploads, 1, 1, {0, 0, 0, 255});
    specular_none = upload(gpu, uploads, 1, 1, {0, 0, 0, 255});
    clear = upload(gpu, uploads, 1, 1, {0, 0, 0, 0});
}

int TextureCache::upload(const GpuContext& gpu, UploadQueue& uploads, uint32_t w, uint32_t h, const std::vector<uint8_t>& rgba, bool srgb) {
    if (w == 0 || h == 0 || (image_limit_old() && (w > 16384 || h > 16384)) || rgba.size() < size_t(w) * h * 4)
        throw std::runtime_error("upload_texture: rgba bytes do not cover w*h*4");
    if (w > gpu.image_limit || h > gpu.image_limit) {
        const std::vector<uint8_t> small = fit_rgba(rgba, w, h, 1, gpu.image_limit);
        return upload(gpu, uploads, w, h, small, srgb);
    }
    uint32_t mips = 1;
    for (uint32_t d = (w > h ? w : h); d > 1; d >>= 1) ++mips;
    const GpuUseScope use(GpuUse::Textures);
    Image img = make_image(gpu.pd, gpu.dev, srgb ? kTexColorSrgb : kTexColor,
                           VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, w, h, mips);
    Buffer stg = make_mapped_buffer(gpu.pd, gpu.dev, rgba.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                             const_cast<uint8_t*>(rgba.data()));
    const auto fill = [&](VkCommandBuffer cb) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.image = img.img.get();
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, mips, 0, 1};
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &b);
        VkBufferImageCopy rgn{};
        rgn.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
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
            pb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, lv - 1, 1, 0, 1};
            pb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            pb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &pb);
            const int32_t nw = mw > 1 ? mw / 2 : 1, nh = mh > 1 ? mh / 2 : 1;
            VkImageBlit bl{};
            bl.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, lv - 1, 0, 1};
            bl.srcOffsets[1] = {mw, mh, 1};
            bl.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, lv, 0, 1};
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
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, mips - 1, 1, 0, 1};
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &b);
    };
    return keep(gpu, uploads, std::move(img), std::move(stg), rgba.size(), std::size_t(w) * h * 4 * 4 / 3, fill);
}

static bool one_channel_view(const GpuContext& gpu, const DecodedTexture& d, int channel, bool occlusion, bool srgb, VkComponentMapping& view) {
    static const bool kOld = std::getenv("OMC_ONE_CHANNEL_BLOCKS_OLD") != nullptr;
    if (kOld || !block_textures_on() || d.file.empty() || d.channels != NormalChannels::Stored || d.w > gpu.image_limit || d.h > gpu.image_limit) return false;
    if (block_format(d.blocks.form, srgb) == VK_FORMAT_UNDEFINED || (srgb && (channel == 3 || occlusion))) return false;
    static const VkComponentSwizzle from[] = {VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A};
    const VkComponentSwizzle c = from[channel];
    view = {c, c, c, occlusion ? c : VK_COMPONENT_SWIZZLE_A};
    return true;
}

int TextureCache::upload_decoded(const GpuContext& gpu, UploadQueue& uploads, const DecodedTexture& d, bool srgb, const VkComponentMapping* view) {
    const GpuHowScope how(d.file.empty() ? "stored without blocks" : "blocks unpacked");
    if (d.file.empty()) return upload(gpu, uploads, d.w, d.h, d.rgba, srgb);
    BlockUpload up;
    if (block_textures_on() && d.w <= gpu.image_limit && d.h <= gpu.image_limit) up = block_upload(d.file, d.blocks, d.first, srgb);
    if (up.format == VK_FORMAT_UNDEFINED) return upload(gpu, uploads, d.w, d.h, unpack_decoded(d), srgb);
    const GpuHowScope kept(nullptr);
    const GpuUseScope use(GpuUse::Textures);
    Image img = make_image(gpu.pd, gpu.dev, up.format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, up.w, up.h, up.mips,
                           view ? *view : normal_view(d.channels));
    Buffer stg = make_mapped_buffer(gpu.pd, gpu.dev, up.bytes.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, up.bytes.data());
    const VkImage image = img.img.get();
    const VkBuffer from = stg.buf.get();
    return keep(gpu, uploads, std::move(img), std::move(stg), up.bytes.size(), up.bytes.size(), [&](VkCommandBuffer cb) { record_block_upload(cb, image, from, up); });
}

int TextureCache::keep(const GpuContext& gpu, UploadQueue& uploads, Image&& img, Buffer&& stg, std::size_t staged, std::size_t bytes, const std::function<void(VkCommandBuffer)>& fill) {
    static const bool kUnbatched = std::getenv("OMC_UPLOAD_UNBATCHED") != nullptr;
    const bool batched = batch_depth > 0 && !kUnbatched;
    auto submit = [&](const std::function<void(VkCommandBuffer)>& rec) {
        if (!batched) { gpu.one_time(uploads, rec, &stg, staged); return; }
        if (batch_cb == VK_NULL_HANDLE) {
            VkCommandBufferAllocateInfo ab{};
            ab.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
            ab.commandPool = gpu.pool.get();
            ab.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            ab.commandBufferCount = 1;
            check(vkAllocateCommandBuffers(gpu.dev, &ab, &batch_cb), "vkAllocateCommandBuffers(upload batch)");
            VkCommandBufferBeginInfo bi{};
            bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
            bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            check(vkBeginCommandBuffer(batch_cb, &bi), "vkBeginCommandBuffer(upload batch)");
        }
        rec(batch_cb);
    };
    submit(fill);
    frame_prof_note("pictures.uploaded", 1.0);
    frame_prof_note("pictures.bytes", double(staged));
    int idx = int(pictures.size());
    if (free_slots.empty()) {
        pictures.push_back(std::move(img));
        sizes.push_back(bytes);
    } else {
        idx = free_slots.back();
        free_slots.pop_back();
        pictures[std::size_t(idx)] = std::move(img);
        sizes[std::size_t(idx)] = bytes;
    }
    total_bytes += bytes;
    if (batched) {
        batch_keep.push_back(std::move(stg));
        batch_keep_bytes += staged;
        if (gpu.upload_budget && batch_keep_bytes >= gpu.upload_budget) flush_batch(gpu, uploads);
    }
    return idx;
}

void TextureCache::flush_batch(const GpuContext& gpu, UploadQueue& uploads) {
    if (batch_cb == VK_NULL_HANDLE) return;
    check(vkEndCommandBuffer(batch_cb), "vkEndCommandBuffer(upload batch)");
    if (!UploadQueue::old()) {
        uploads.submit(gpu.dev, gpu.queue, gpu.pool.get(), std::exchange(batch_cb, VkCommandBuffer(VK_NULL_HANDLE)), std::exchange(batch_keep, {}), std::exchange(batch_keep_bytes, 0));
        gpu.limit_uploads(uploads);
        frame_prof_count("upload.batches", 1.0);
        return;
    }
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &batch_cb;
    {
        OMC_PROF_SCOPE("sr.upload_wait");
        check(queue_submit(gpu.queue, 1, &si, VK_NULL_HANDLE), "queue_submit(upload batch)");
        check(queue_drain(gpu.dev, gpu.queue), "vkQueueWaitIdle(upload batch)");
    }
    vkFreeCommandBuffers(gpu.dev, gpu.pool.get(), 1, &batch_cb);
    batch_cb = VK_NULL_HANDLE;
    batch_keep.clear();
    batch_keep_bytes = 0;
    frame_prof_count("upload.batches", 1.0);
}

void TextureCache::end_batch(const GpuContext& gpu, UploadQueue& uploads) {
    if (batch_depth > 0) --batch_depth;
    if (batch_depth == 0) {
        batch_taken.clear();
        batch_shared_keys.clear();
    }
    if (batch_depth > 0) return;
    flush_batch(gpu, uploads);
}

std::shared_ptr<DecodedTexture> TextureCache::take_decoded(const std::string& key) {
    if (auto it = batch_taken.find(key); it != batch_taken.end()) return it->second;
    TextureDecodePool* pool = TextureDecodePool::existing();
    if (!pool) return nullptr;
    auto t = pool->take(key);
    if (!t) return nullptr;
    auto d = std::make_shared<DecodedTexture>(std::move(*t));
    keep_decoded(key, d);
    return d;
}

void TextureCache::keep_decoded(const std::string& key, const std::shared_ptr<DecodedTexture>& d) {
    if (batch_depth > 0 && texture_take_once() && batch_shared_keys.count(key)) batch_taken.emplace(key, d);
}

static bool layer_triplanar(const formats::Model& m, int material, const char* usage) {
    const std::string u = usage ? usage : "";
    static const bool kTriNormal = std::getenv("OMC_TRIPLANAR_NORMAL") != nullptr;
    static const bool kTriDiffuseOnly = std::getenv("OMC_TRIPLANAR_DIFFUSE_ONLY") != nullptr;
    static const bool kNoTri = std::getenv("OMC_NO_TRIPLANAR") != nullptr;
    if ((u == "Diffuse" || ((u == "Normal" || u == "Specular") && kTriNormal && !kTriDiffuseOnly)) && !kNoTri)
        if (const formats::M3Layer* tl = layer_ptr_of(m, material, usage))
            return !tl->raw_record.empty() && tl->word40 >= 16 && tl->word40 <= 18;
    return false;
}

std::vector<ModelTexReq> model_texture_reqs(const formats::Model& m, uint32_t max_dim, int top_off) {
    std::vector<ModelTexReq> out;
    static const char* const kUsages[] = {"Diffuse", "Normal", "Emissive", "Specular", "AlphaMask", "EnvironmentVIOMask",
                                          "Decal", "AmbientOcclusion", "AlphaMask2", "Emissive2"};
    for (int mat = 0; mat < int(m.materials.size()); ++mat) {
        for (const char* usage : kUsages) {
            if (const formats::M3Layer* layer = layer_ptr_of(m, mat, usage))
                if (!layer->inline_rgba.empty() && layer->inline_w && layer->inline_h) continue;
            ModelTexReq r;
            r.path = layer_of(m, mat, usage);
            if (r.path.empty()) continue;
            r.normal = std::string(usage) == "Normal";
            r.tri = layer_triplanar(m, mat, usage);
            r.key = texture_key_2d(r.path, r.normal, r.tri, max_dim) + level_cut_tag(top_off);
            out.push_back(std::move(r));
        }
        ModelTexReq e;
        e.path = layer_of(m, mat, "EnvironmentVIO");
        if (e.path.empty()) continue;
        e.env = true;
        e.key = texture_key_env(e.path);
        out.push_back(std::move(e));
    }
    return out;
}

std::vector<std::string> model_texture_keys(const formats::Model& m, uint32_t max_dim, int top_off) {
    std::vector<std::string> keys;
    for (ModelTexReq& r : model_texture_reqs(m, max_dim, top_off)) keys.push_back(std::move(r.key));
    return keys;
}

bool SceneRenderer::request_model_textures(const formats::Model& m, const casc::Storage* storage, const std::string& texture_root,
                                           uint32_t max_dim) {
    if (!storage) return true;
    TextureDecodePool& pool = TextureDecodePool::instance();
    bool ready = true;
    const int top_off = max_dim == 0 ? world_top_level_off().load() : 0;
    for (const ModelTexReq& r : model_texture_reqs(m, max_dim, top_off)) {
        if (pool.ready(r.key)) continue;
        ready = false;
        const std::string root = texture_root, path = r.path;
        const bool normal = r.normal, tri = r.tri;
        if (r.env)
            pool.request(r.key, [storage, root, path] { return decode_texture_env(*storage, root, path); });
        else
            pool.request(r.key, [storage, root, path, normal, tri, max_dim, top_off] {
                DecodedTexture d = decode_texture_2d(*storage, root, path, normal, tri, max_dim);
                if (top_off) drop_top_level(d, top_off);
                return d;
            });
    }
    return ready;
}

bool request_model_textures(const formats::Model& m, const casc::Storage* storage, const std::string& texture_root, uint32_t max_dim) {
    return SceneRenderer::request_model_textures(m, storage, texture_root, max_dim);
}

int TextureCache::resolve(const GpuContext& gpu, UploadQueue& uploads, const formats::Model& m, int material, const char* usage, int def) {
    const int idx = find(gpu, uploads, m, material, usage, def);
    touch(idx);
    return idx;
}

int TextureCache::resolve_env(const GpuContext& gpu, UploadQueue& uploads, const formats::Model& m, int material) {
    const int idx = find_env(gpu, uploads, m, material);
    touch(idx);
    return idx;
}

int TextureCache::find(const GpuContext& gpu, UploadQueue& uploads, const formats::Model& m, int material, const char* usage, int def) {
    const std::string u = usage ? usage : "";
    static const bool kSpecSrgb = std::getenv("OMC_SPEC_SRGB") != nullptr;
    const bool srgb = u == "Diffuse" || u == "Emissive" || u == "Decal" || u == "LightMap" || (kSpecSrgb && u == "Specular");
    if (const formats::M3Layer* layer = layer_ptr_of(m, material, usage)) {
        if (!layer->inline_rgba.empty() && layer->inline_w && layer->inline_h &&
            (!image_limit_old() || (layer->inline_w <= 16384 && layer->inline_h <= 16384)) &&
            layer->inline_rgba.size() >= size_t(layer->inline_w) * layer->inline_h * 4) {
            const std::pair<std::uint64_t, const void*> inline_key{SceneRenderer::model_key_old() ? 0 : SceneRenderer::model_key(m), layer};
            auto it = inline_index.find(inline_key);
            if (it != inline_index.end()) return it->second;
            std::vector<std::uint8_t> own;
            if (decal_changes(*layer)) decal_bake(*layer, own = layer->inline_rgba);
            const GpuNameScope name(layer->image_path);
            const GpuHowScope how("picture inside the model");
            int idx = upload(gpu, uploads, layer->inline_w, layer->inline_h, own.empty() ? layer->inline_rgba : own, srgb);
            inline_index[inline_key] = idx;
            return idx;
        }
    }
    std::string path = layer_of(m, material, usage);
    if (path.empty() || !storage) return def;
    if (const formats::M3Layer* layer = layer_ptr_of(m, material, usage); layer && moving_layer(*layer)) return moving_slot(gpu, uploads, m, *layer, srgb);
    bool triplanar = false;
    static const bool kTriNormal = std::getenv("OMC_TRIPLANAR_NORMAL") != nullptr;
    static const bool kTriDiffuseOnly = std::getenv("OMC_TRIPLANAR_DIFFUSE_ONLY") != nullptr;
    static const bool kNoTri = std::getenv("OMC_NO_TRIPLANAR") != nullptr;
    if ((u == "Diffuse" || ((u == "Normal" || u == "Specular") && kTriNormal && !kTriDiffuseOnly)) && !kNoTri)
        if (const formats::M3Layer* tl = layer_ptr_of(m, material, usage))
            triplanar = !tl->raw_record.empty() && tl->word40 >= 16 && tl->word40 <= 18;
    static const bool kAlphaOnlyOld = std::getenv("OMC_ACTOR_VISUALS_OLD") != nullptr;
    bool alpha_only = false;
    if (!kAlphaOnlyOld && (u == "Diffuse" || u == "Emissive") && material >= 0 && std::size_t(material) < m.materials.size() &&
        formats::material_is_additive(m.materials[std::size_t(material)]))
        if (const formats::M3Layer* al = layer_ptr_of(m, material, usage)) alpha_only = !al->raw_record.empty() && al->word44 == 2;
    static const bool kDiffuseChannelOld = std::getenv("OMC_DIFFUSE_CHANNEL_OLD") != nullptr;
    int one_channel = alpha_only ? 3 : -1;
    if (!kDiffuseChannelOld && u == "Diffuse" && !triplanar)
        if (const formats::M3Layer* cl = layer_ptr_of(m, material, usage); cl && !cl->raw_record.empty() && cl->word44 >= 3 && cl->word44 <= 5) one_channel = int(cl->word44) - 3;
    static const bool kOcclusionChannelOld = std::getenv("OMC_AO_CHANNEL_OLD") != nullptr;
    const bool occlusion = !kOcclusionChannelOld && u == "AmbientOcclusion";
    if (const formats::M3Layer* cl = occlusion ? layer_ptr_of(m, material, usage) : nullptr; cl && !cl->raw_record.empty() && cl->word44 >= 3 && cl->word44 <= 5) one_channel = int(cl->word44) - 3;
    static const bool kNormalShareOld = std::getenv("OMC_NORMAL_SHARE_OLD") != nullptr;
    const formats::M3Layer* decal = u == "Decal" ? layer_ptr_of(m, material, usage) : nullptr;
    if (decal && !decal_changes(*decal)) decal = nullptr;
    const std::string cache_key = (srgb ? path + "#srgb" : path) + (u == "Normal" && !kNormalShareOld ? "#normal" : "") + (triplanar ? "#tri" : "") + (alpha_only ? "#aonly" : one_channel >= 0 ? (occlusion ? "#occ" : "#ch") + std::to_string(one_channel) : "") +
                                  (decal ? "#decal" + std::to_string(decal->word44) + (decal->word36 & 0x10u ? "i" : "") + std::to_string(decal->anim.bright_mult) + "," +
                                               std::to_string(decal->anim.midtone_offset) + "," + std::to_string(decal->anim.brightness)
                                         : std::string());
    if (const auto it = index.find(cache_key); it != index.end()) return it->second;
    int idx = def;
    static const bool kDecodeOld = std::getenv("OMC_TEX_DECODE_OLD") != nullptr;
    if (!kDecodeOld) {
        const bool normal = u == "Normal";
        const std::string pool_key = texture_key_2d(path, normal, triplanar, max_dim) + (halve ? "#half" : "") + level_cut_tag(top_off);
        std::shared_ptr<DecodedTexture> taken = take_decoded(pool_key);
        if (!taken && left_for_later()) return def;
        if (!taken) {
            OMC_PROF_SCOPE("sr.sync_decode");
            frame_prof_count("sr.sync_decodes", 1.0);
            if (OMC_ENV_ONCE("OMC_TEX_TRACE")) std::fprintf(stderr, "texsync %s %s\n", usage ? usage : "", pool_key.c_str());
            taken = std::make_shared<DecodedTexture>(decode_texture_2d(*storage, texture_root, path, normal, triplanar, max_dim));
            if (halve) halve_decoded(*taken);
            if (top_off) drop_top_level(*taken, top_off);
            keep_decoded(pool_key, taken);
        }
        const DecodedTexture& d = *taken;
        if (d.ok) {
            OMC_PROF_SCOPE("sr.tex_upload");
            const GpuNameScope name(path);
            VkComponentMapping view{};
            const bool by_view = !decal && one_channel >= 0 && one_channel_view(gpu, d, one_channel, occlusion, srgb, view);
            const GpuHowScope how(decal ? "decal with its own changes" : one_channel >= 0 && !by_view ? "one channel taken" : nullptr);
            try {
                if (decal) {
                    std::vector<uint8_t> own = unpack_decoded(d);
                    decal_bake(*decal, own);
                    idx = upload(gpu, uploads, d.w, d.h, own, srgb);
                } else if (by_view) {
                    idx = upload_decoded(gpu, uploads, d, srgb, &view);
                } else if (one_channel >= 0) {
                    std::vector<uint8_t> mono = unpack_decoded(d);
                    for (std::size_t px = 0; px + 3 < mono.size(); px += 4) {
                        const std::uint8_t value = mono[px + std::size_t(one_channel)];
                        mono[px] = mono[px + 1] = mono[px + 2] = value;
                        if (occlusion) mono[px + 3] = value;
                    }
                    idx = upload(gpu, uploads, d.w, d.h, mono, srgb);
                } else {
                    idx = upload_decoded(gpu, uploads, d, srgb);
                }
            } catch (const std::exception&) {}
        }
        if (idx == def && std::getenv("OMC_TEX_TRACE")) std::fprintf(stderr, "texmiss %s %s\n", usage ? usage : "", path.c_str());
        index[cache_key] = idx;
        return idx;
    }
    std::vector<std::string> roots = {texture_root};
    for (const char* r : {"mods/liberty.sc2mod/base.sc2assets/", "mods/core.sc2mod/base.sc2assets/",
                          "mods/void.sc2mod/base.sc2assets/", "mods/swarm.sc2mod/base.sc2assets/", "",
                          "mods/liberty.sc2mod/enus.sc2assets/", "mods/swarm.sc2mod/enus.sc2assets/",
                          "mods/void.sc2mod/enus.sc2assets/", "mods/core.sc2mod/enus.sc2assets/"})
        roots.push_back(r);
    for (const std::string& root : roots) {
        try {
            auto bytes = storage->read_by_name(root + path);
            formats::DdsInfo info;
            auto rgba = formats::dds_decode_rgba(bytes, info);
            if (!rgba.empty() && info.width && info.height) {
                if (u == "Normal") dxt5nm_to_rgb(rgba);
                if (triplanar) {
                    std::string sib = path;
                    const std::size_t at = sib.rfind("_00.");
                    bool built = false;
                    if (at != std::string::npos) {
                        sib.replace(at, 3, "_01");
                        try {
                            formats::DdsInfo si;
                            auto top = formats::dds_decode_rgba(storage->read_by_name(root + sib), si);
                            if (!top.empty() && si.width == info.width && si.height == info.height) {
                                if (u == "Normal") dxt5nm_to_rgb(top);
                                const std::size_t W = info.width, H = info.height;
                                std::vector<uint8_t> atlas(W * 2 * H * 4);
                                for (std::size_t y = 0; y < H; ++y) {
                                    std::memcpy(&atlas[y * W * 2 * 4], &top[y * W * 4], W * 4);
                                    std::memcpy(&atlas[(y * W * 2 + W) * 4], &rgba[y * W * 4], W * 4);
                                }
                                idx = upload(gpu, uploads, std::uint32_t(W * 2), std::uint32_t(H), atlas, srgb);
                                built = true;
                            }
                        } catch (const std::exception&) {}
                    }
                    if (!built) {
                        const std::size_t W = info.width, H = info.height;
                        std::vector<uint8_t> atlas(W * 2 * H * 4);
                        for (std::size_t y = 0; y < H; ++y) {
                            std::memcpy(&atlas[y * W * 2 * 4], &rgba[y * W * 4], W * 4);
                            std::memcpy(&atlas[(y * W * 2 + W) * 4], &rgba[y * W * 4], W * 4);
                        }
                        idx = upload(gpu, uploads, std::uint32_t(W * 2), std::uint32_t(H), atlas, srgb);
                    }
                    break;
                }
                idx = upload(gpu, uploads, info.width, info.height, rgba, srgb);
                break;
            }
        } catch (const std::exception&) {   }
    }
    if (idx == def && std::getenv("OMC_TEX_TRACE")) std::fprintf(stderr, "texmiss %s %s\n", usage ? usage : "", path.c_str());
    index[cache_key] = idx;
    return idx;
}

int TextureCache::find_env(const GpuContext& gpu, UploadQueue& uploads, const formats::Model& m, int material) {
    const std::string path = layer_of(m, material, "EnvironmentVIO");
    if (path.empty() || !storage) return emissive_none;
    const std::string key = path + "#envll";
    if (auto it = index.find(key); it != index.end()) return it->second;
    int idx = emissive_none;
    static const bool kDecodeOld = std::getenv("OMC_TEX_DECODE_OLD") != nullptr;
    if (!kDecodeOld) {
        const std::string pool_key = texture_key_env(path);
        std::shared_ptr<DecodedTexture> taken = take_decoded(pool_key);
        if (!taken && left_for_later()) return emissive_none;
        if (!taken) {
            OMC_PROF_SCOPE("sr.sync_decode");
            frame_prof_count("sr.sync_decodes", 1.0);
            if (std::getenv("OMC_TEX_TRACE")) std::fprintf(stderr, "texsync env %s\n", pool_key.c_str());
            taken = std::make_shared<DecodedTexture>(decode_texture_env(*storage, texture_root, path));
            keep_decoded(pool_key, taken);
        }
        const DecodedTexture& d = *taken;
        if (d.ok) {
            OMC_PROF_SCOPE("sr.tex_upload");
            const GpuNameScope name(path);
            try {
                idx = upload_decoded(gpu, uploads, d, true);
                if (d.sphere) env_spheres.insert(idx);
            } catch (const std::exception&) {}
        }
        if (idx == emissive_none && std::getenv("OMC_TEX_TRACE")) std::fprintf(stderr, "envmiss %s\n", path.c_str());
        index[key] = idx;
        return idx;
    }
    std::vector<std::string> roots = {texture_root};
    for (const char* r : {"mods/liberty.sc2mod/base.sc2assets/", "mods/core.sc2mod/base.sc2assets/",
                          "mods/void.sc2mod/base.sc2assets/", "mods/swarm.sc2mod/base.sc2assets/", ""})
        roots.push_back(r);
    for (const std::string& root : roots) {
        try {
            const std::vector<uint8_t> bytes = storage->read_by_name(root + path);
            if (bytes.size() < 128 + 6) continue;
            const uint32_t caps2 = uint32_t(bytes[112]) | uint32_t(bytes[113]) << 8 | uint32_t(bytes[114]) << 16 | uint32_t(bytes[115]) << 24;
            const bool dx10 = bytes[84] == 'D' && bytes[85] == 'X' && bytes[86] == '1' && bytes[87] == '0';
            if (dx10) break;
            if (!(caps2 & 0x200u)) {
                if (std::getenv("OMC_NO_SPHERE_ENVIO")) break;
                formats::DdsInfo info;
                const std::vector<uint8_t> rgba = formats::dds_decode_rgba(bytes, info);
                if (!rgba.empty() && info.width && info.height) {
                    idx = upload(gpu, uploads, info.width, info.height, rgba, true);
                    env_spheres.insert(idx);
                }
                break;
            }
            const size_t face = (bytes.size() - 128) / 6;
            std::vector<uint8_t> faces[6];
            uint32_t fw = 0, fh = 0;
            bool ok = true;
            for (int k = 0; k < 6 && ok; ++k) {
                std::vector<uint8_t> one(128 + face);
                std::memcpy(one.data(), bytes.data(), 128);
                std::memcpy(one.data() + 128, bytes.data() + 128 + size_t(k) * face, face);
                one[112] = one[113] = one[114] = one[115] = 0;
                formats::DdsInfo info;
                faces[k] = formats::dds_decode_rgba(one, info);
                if (faces[k].empty() || info.width == 0 || info.height == 0 || (k && (info.width != fw || info.height != fh))) ok = false;
                fw = info.width;
                fh = info.height;
            }
            if (!ok) break;
            const uint32_t W = 512, H = 256;
            std::vector<uint8_t> ll(size_t(W) * H * 4, 255);
            for (uint32_t j = 0; j < H; ++j)
                for (uint32_t i = 0; i < W; ++i) {
                    const float ph = ((float(i) + 0.5f) / float(W) - 0.5f) * 6.2831853f;
                    const float th = (float(j) + 0.5f) / float(H) * 3.14159265f;
                    const float x = std::sin(th) * std::cos(ph), y = std::sin(th) * std::sin(ph), z = std::cos(th);
                    const float ax = std::fabs(x), ay = std::fabs(y), az = std::fabs(z);
                    int f = 0;
                    float sc = 0, tc = 0, ma = 1;
                    if (ax >= ay && ax >= az) { f = x > 0 ? 0 : 1; sc = x > 0 ? -z : z; tc = -y; ma = ax; }
                    else if (ay >= az) { f = y > 0 ? 2 : 3; sc = x; tc = y > 0 ? z : -z; ma = ay; }
                    else { f = z > 0 ? 4 : 5; sc = z > 0 ? x : -x; tc = -y; ma = az; }
                    const uint32_t px = std::min(fw - 1, uint32_t(std::max(0.0f, (sc / ma * 0.5f + 0.5f) * float(fw))));
                    const uint32_t py = std::min(fh - 1, uint32_t(std::max(0.0f, (tc / ma * 0.5f + 0.5f) * float(fh))));
                    const uint8_t* s = &faces[f][(size_t(py) * fw + px) * 4];
                    uint8_t* d = &ll[(size_t(j) * W + i) * 4];
                    d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = s[3];
                }
            idx = upload(gpu, uploads, W, H, ll, true);
            break;
        } catch (const std::exception&) {   }
    }
    if (idx == emissive_none && std::getenv("OMC_TEX_TRACE")) std::fprintf(stderr, "envmiss %s\n", path.c_str());
    index[key] = idx;
    return idx;
}

bool TextureCache::preload(const GpuContext& gpu, UploadQueue& uploads, const formats::Model& m, std::size_t byte_budget, PictureSlice* part) {
    const std::size_t start = total_bytes;
    struct BatchEnd {
        TextureCache& textures;
        const GpuContext& gpu;
        UploadQueue& uploads;
        ~BatchEnd() {
            if (textures.slice) {
                for (const auto& [key, d] : textures.batch_taken) textures.slice->taken[key] = d;
                textures.slice = nullptr;
            }
            try { textures.end_batch(gpu, uploads); } catch (...) {}
        }
    };
    begin_batch();
    if (part) {
        slice = part;
        for (const auto& [key, d] : part->taken) batch_taken[key] = d;
        std::set<std::string> once;
        for (const ModelTexReq& q : model_texture_reqs(m, max_dim, top_off))
            if (!once.insert(q.key).second) batch_shared_keys.insert(q.key);
    }
    BatchEnd batch_end{*this, gpu, uploads};
    bool done = true;
    auto over = [&] { return total_bytes > start && ((byte_budget > 0 && total_bytes - start >= byte_budget) || (part && part->spent())); };
    for (int mat = 0; mat < int(m.materials.size()); ++mat) {
        const std::function<void()> steps[] = {
            [&] { resolve(gpu, uploads, m, mat, "Diffuse", black_base(m, mat) ? emissive_none : white); },
            [&] { resolve(gpu, uploads, m, mat, "Normal", normal_flat); },
            [&] { resolve(gpu, uploads, m, mat, "Emissive", emissive_none); },
            [&] { resolve(gpu, uploads, m, mat, "Specular", specular_none); },
            [&] { resolve(gpu, uploads, m, mat, "AlphaMask", white); },
            [&] { resolve_env(gpu, uploads, m, mat); },
            [&] { resolve(gpu, uploads, m, mat, "EnvironmentVIOMask", white); },
            [&] { if (!std::getenv("OMC_NO_DECAL_LAYER")) resolve(gpu, uploads, m, mat, "Decal", clear); },
            [&] { if (std::getenv("OMC_AO_LAYER")) resolve(gpu, uploads, m, mat, "AmbientOcclusion", white); },
            [&] { resolve(gpu, uploads, m, mat, second_mask_usage(m, mat), white); },
            [&] { if (!std::getenv("OMC_NO_EMISSIVE2")) resolve(gpu, uploads, m, mat, "Emissive2", emissive_none); },
        };
        for (const auto& s : steps) {
            if (over()) { done = false; break; }
            s();
            if (part && part->missing) { done = false; break; }
        }
        if (!done) break;
    }
    return done;
}

void TextureCache::drop(FrameRing& frames, FrameSlots& slots, const std::set<int>& dead) {
    for (auto it = index.begin(); it != index.end();) it = dead.count(it->second) ? index.erase(it) : std::next(it);
    for (auto it = inline_index.begin(); it != inline_index.end();) it = dead.count(it->second) ? inline_index.erase(it) : std::next(it);
    moving.erase(std::remove_if(moving.begin(), moving.end(), [&](const Moving& s) { return dead.count(s.idx) != 0; }), moving.end());
    for (const int i : dead) {
        env_spheres.erase(i);
        for (FrameSlot& slot : slots.at)
            if (slot.cloak_tile == i) slot.cloak_tile = -1;
        frames.keep(std::exchange(pictures[std::size_t(i)], Image{}));
        total_bytes -= sizes[std::size_t(i)];
        sizes[std::size_t(i)] = 0;
        free_slots.push_back(i);
    }
}

void TextureCache::bind_cloak_tile(const GpuContext& gpu, FrameSlot& slot, int idx) {
    if (idx < 0 || std::size_t(idx) >= pictures.size() || slot.global_set == VK_NULL_HANDLE) return;
    cloak_tile = idx;
    if (idx == slot.cloak_tile) return;
    if (slot.cloak_tile >= 0 && UploadQueue::old()) queue_drain(gpu.dev, gpu.queue);
    VkDescriptorImageInfo ii{gpu.linear.get(), pictures[std::size_t(idx)].view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkWriteDescriptorSet w = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    w.dstSet = slot.global_set;
    w.dstBinding = 7;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(gpu.dev, 1, &w, 0, nullptr);
    slot.cloak_tile = idx;
    ++slot.touched;
}

bool SceneRenderer::preload_model_textures(const formats::Model& m, std::size_t byte_budget) {
    return has_mesh(&m) || textures_.preload(gpu_, uploads_, m, byte_budget);
}

bool SceneRenderer::upload_pictures(const formats::Model& m, std::size_t& bytes, PictureSlice& slice) {
    const std::size_t before = textures_.total_bytes;
    const bool done = textures_.preload(gpu_, uploads_, m, std::max<std::size_t>(bytes, 1), &slice);
    bytes -= std::min(bytes, textures_.total_bytes - before);
    return done;
}

std::size_t SceneRenderer::upload_mesh(const formats::Model& m, std::uint64_t version) {
    const SceneMesh& mesh = ensure_mesh(m, version);
    std::size_t indices = 0;
    for (const Draw& d : mesh.draws) indices += d.index_count;
    return std::size_t(m.vertex_count) * sizeof(Vertex) + indices * sizeof(std::uint32_t);
}

}
