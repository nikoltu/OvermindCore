#include "omc/render/surface_pictures.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "omc/formats/film_name.hpp"
#include "scene_internal.hpp"

namespace omc::render {

namespace {

constexpr std::uint32_t kSlotW = 1280, kSlotH = 720;
constexpr std::size_t kChannelAt = 92;
constexpr std::uint32_t kChannelVersion = 22;

}

bool moving_layer(const formats::M3Layer& layer) {
    static const bool old = std::getenv("OMC_SURFACE_FILMS_OLD") != nullptr;
    return !old && formats::film_file(layer.image_path);
}

int picture_channel(const formats::M3Layer& layer) {
    if (layer.layr_version != kChannelVersion || layer.raw_record.size() < kChannelAt + 4) return -1;
    std::int32_t channel = -1;
    std::memcpy(&channel, layer.raw_record.data() + kChannelAt, 4);
    return channel >= 0 && channel < 16 ? channel : -1;
}

const SurfacePicture* picture_for(const std::vector<SurfacePicture>& pictures, std::uint64_t model, const std::string& layer, int channel) {
    const SurfacePicture* film = nullptr;
    for (const SurfacePicture& p : pictures) {
        if (!p.ok()) continue;
        if (p.channel >= 0) {
            if (p.channel == channel) return &p;
        } else if (p.model && p.layer == layer && SceneRenderer::model_key(*p.model) == model) {
            film = &p;
        }
    }
    return film;
}

std::vector<std::uint8_t> fit_picture(const SurfacePicture& in, std::uint32_t w, std::uint32_t h) {
    if (in.w == w && in.h == h) return *in.rgba;
    std::vector<std::uint8_t> out(std::size_t(w) * h * 4);
    const std::vector<std::uint8_t>& src = *in.rgba;
    const float sx = float(in.w) / float(w), sy = float(in.h) / float(h);
    for (std::uint32_t y = 0; y < h; ++y) {
        const float fy = std::max(0.0f, (float(y) + 0.5f) * sy - 0.5f);
        const std::uint32_t y0 = std::min(std::uint32_t(fy), in.h - 1), y1 = std::min(y0 + 1, in.h - 1);
        const float ty = fy - float(y0);
        for (std::uint32_t x = 0; x < w; ++x) {
            const float fx = std::max(0.0f, (float(x) + 0.5f) * sx - 0.5f);
            const std::uint32_t x0 = std::min(std::uint32_t(fx), in.w - 1), x1 = std::min(x0 + 1, in.w - 1);
            const float tx = fx - float(x0);
            for (int k = 0; k < 4; ++k) {
                const auto at = [&](std::uint32_t px, std::uint32_t py) { return float(src[(std::size_t(py) * in.w + px) * 4 + std::size_t(k)]); };
                const float a = at(x0, y0) * (1.0f - tx) + at(x1, y0) * tx, b = at(x0, y1) * (1.0f - tx) + at(x1, y1) * tx;
                out[(std::size_t(y) * w + x) * 4 + std::size_t(k)] = std::uint8_t(a * (1.0f - ty) + b * ty + 0.5f);
            }
        }
    }
    return out;
}

int TextureCache::moving_slot(const GpuContext& gpu, UploadQueue& uploads, const formats::Model& m, const formats::M3Layer& layer, bool srgb) {
    const std::uint64_t key = SceneRenderer::model_key(m);
    const std::pair<std::uint64_t, const void*> own{key, &layer};
    if (const auto it = inline_index.find(own); it != inline_index.end()) return it->second;
    const int channel = picture_channel(layer);
    for (const Moving& s : moving)
        if (s.model == key && s.layer == layer.image_path && s.channel == channel && s.srgb == srgb) return inline_index[own] = s.idx;
    Moving s;
    s.model = key;
    s.layer = layer.image_path;
    s.channel = channel;
    s.srgb = srgb;
    const GpuUseScope use(GpuUse::Textures);
    Image img = make_image(gpu.pd, gpu.dev, srgb ? kTexColorSrgb : kTexColor, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, kSlotW, kSlotH, 1);
    std::vector<std::uint8_t> dark(std::size_t(kSlotW) * kSlotH * 4, 0);
    for (std::size_t i = 3; i < dark.size(); i += 4) dark[i] = 255;
    Buffer stg = make_mapped_buffer(gpu.pd, gpu.dev, dark.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, dark.data());
    const VkImage image = img.img.get();
    const VkBuffer from = stg.buf.get();
    s.idx = keep(gpu, uploads, std::move(img), std::move(stg), dark.size(), dark.size(),
                 [image, from](VkCommandBuffer cb) { write_whole(cb, image, from, VK_IMAGE_LAYOUT_UNDEFINED); });
    moving.push_back(s);
    return inline_index[own] = s.idx;
}

void TextureCache::write_whole(VkCommandBuffer cb, VkImage image, VkBuffer from, VkImageLayout before) {
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.oldLayout = before;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b.srcAccessMask = before == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_SHADER_READ_BIT;
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cb, before == VK_IMAGE_LAYOUT_UNDEFINED ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    VkBufferImageCopy part{};
    part.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    part.imageExtent = {kSlotW, kSlotH, 1};
    vkCmdCopyBufferToImage(cb, from, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &part);
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void TextureCache::show_moving(const GpuContext& gpu, UploadQueue& uploads, const std::vector<SurfacePicture>& shown) {
    for (Moving& s : moving) {
        const SurfacePicture* p = picture_for(shown, s.model, s.layer, s.channel);
        const std::uint64_t serial = p ? p->serial : 0;
        if (serial == s.serial) continue;
        s.serial = serial;
        std::vector<std::uint8_t> rgba;
        if (p) {
            rgba = fit_picture(*p, kSlotW, kSlotH);
        } else {
            rgba.assign(std::size_t(kSlotW) * kSlotH * 4, 0);
            for (std::size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
        }
        Buffer stg = make_mapped_buffer(gpu.pd, gpu.dev, rgba.size(), VK_BUFFER_USAGE_TRANSFER_SRC_BIT, rgba.data());
        const VkImage image = pictures[std::size_t(s.idx)].img.get();
        const VkBuffer from = stg.buf.get();
        gpu.one_time(uploads, [image, from](VkCommandBuffer cb) { write_whole(cb, image, from, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); }, &stg, rgba.size());
    }
}

}
