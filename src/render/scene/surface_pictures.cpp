#include "omc/render/surface_pictures.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "omc/core/frame_prof.hpp"
#include "omc/formats/film_name.hpp"
#include "scene_internal.hpp"

namespace omc::render {

namespace {

constexpr std::uint32_t kSlotW = kSurfaceWide, kSlotH = kSurfaceTall;
constexpr std::size_t kChannelAt = 92;
constexpr std::uint32_t kChannelVersion = 22;

struct UploadBuffer final : core::UploadPage {
    UploadBuffer(VkDevice on, Buffer&& from, std::size_t size) : UploadPage(static_cast<std::uint8_t*>(from.at), size), dev(on), buffer(std::move(from)) {}
    void release() override { buffer = {}; }
    VkDevice dev;
    Buffer buffer;
};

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
    const GpuNameScope name(layer.image_path);
    const GpuHowScope how("moving picture");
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

TextureCache::PagesOwner::~PagesOwner() { core::UploadPages::shared().withdraw(this); }

void TextureCache::show_moving(const GpuContext& gpu, UploadQueue& uploads, const std::vector<SurfacePicture>& shown) {
    OMC_PROF_SCOPE("films.upload");
    if (!moving.empty())
        core::UploadPages::shared().offer(&pages_owner, [pd = gpu.pd, dev = gpu.dev](std::size_t bytes) -> std::shared_ptr<core::UploadPage> {
            return std::make_shared<UploadBuffer>(dev, make_mapped_buffer(pd, dev, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, nullptr), bytes);
        });
    for (Moving& s : moving) {
        const SurfacePicture* p = picture_for(shown, s.model, s.layer, s.channel);
        const std::uint64_t serial = p ? p->serial : 0;
        if (serial == s.serial) continue;
        s.serial = serial;
        const VkImage image = pictures[std::size_t(s.idx)].img.get();
        const std::size_t bytes = std::size_t(kSlotW) * kSlotH * 4;
        if (const auto page = p ? std::dynamic_pointer_cast<UploadBuffer>(p->page) : nullptr; page && page->dev == gpu.dev && page->bytes() == bytes) {
            page->use([&](std::uint8_t*) {
                const VkBuffer from = page->buffer.buf.get();
                gpu.one_time(uploads, [image, from](VkCommandBuffer cb) { write_whole(cb, image, from, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); }, nullptr, bytes, page);
            });
            continue;
        }
        if (p && !p->rgba) continue;
        const bool fits = p && p->w == kSlotW && p->h == kSlotH;
        std::vector<std::uint8_t> rgba;
        if (p && !fits) {
            rgba = fit_picture(*p, kSlotW, kSlotH);
        } else if (!p) {
            rgba.assign(std::size_t(kSlotW) * kSlotH * 4, 0);
            for (std::size_t i = 3; i < rgba.size(); i += 4) rgba[i] = 255;
        }
        Buffer stg = make_mapped_buffer(gpu.pd, gpu.dev, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, fits ? p->rgba->data() : rgba.data());
        const VkBuffer from = stg.buf.get();
        gpu.one_time(uploads, [image, from](VkCommandBuffer cb) { write_whole(cb, image, from, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); }, &stg, bytes);
    }
}

}
