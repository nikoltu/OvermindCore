#include "omc/render/block_texture.hpp"

#include <algorithm>
#include <exception>

namespace omc::render {

namespace {

void add_level(BlockUpload& up, const formats::BlockLevel& level, std::uint32_t mip, std::uint32_t layer, std::size_t at) {
    VkBufferImageCopy r{};
    r.bufferOffset = at;
    r.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, mip, layer, 1};
    r.imageExtent = {level.width, level.height, 1};
    up.regions.push_back(r);
}

BlockUpload finish(BlockUpload up, formats::BlockForm form, bool srgb) {
    if (!std::getenv("OMC_BLOCK_TEXTURES_UNPACK")) return up;
    formats::BlockPicture one;
    one.form = form;
    std::vector<std::uint8_t> bytes;
    for (VkBufferImageCopy& r : up.regions) {
        const std::uint32_t w = r.imageExtent.width, h = r.imageExtent.height;
        one.levels.assign(1, {w, h, std::size_t(r.bufferOffset), std::size_t((w + 3) / 4) * ((h + 3) / 4) * one.block_bytes()});
        const std::vector<std::uint8_t> level = formats::decode_level(up.bytes, one, 0);
        r.bufferOffset = bytes.size();
        bytes.insert(bytes.end(), level.begin(), level.end());
    }
    up.bytes = std::move(bytes);
    up.format = srgb ? VK_FORMAT_R8G8B8A8_SRGB : VK_FORMAT_R8G8B8A8_UNORM;
    return up;
}

}

BlockUpload block_upload(const std::vector<std::uint8_t>& file, const formats::BlockPicture& blocks, std::uint32_t first, bool srgb) {
    BlockUpload up;
    const VkFormat format = block_format(blocks.form, srgb);
    if (format == VK_FORMAT_UNDEFINED || first >= blocks.levels.size()) return up;
    up.format = format;
    up.w = blocks.levels[first].width;
    up.h = blocks.levels[first].height;
    up.mips = std::uint32_t(blocks.levels.size()) - first;
    const std::size_t from = blocks.levels[first].offset, to = blocks.levels.back().offset + blocks.levels.back().bytes;
    up.bytes.assign(file.begin() + std::ptrdiff_t(from), file.begin() + std::ptrdiff_t(to));
    for (std::uint32_t i = 0; i < up.mips; ++i) add_level(up, blocks.levels[first + i], i, 0, blocks.levels[first + i].offset - from);
    return finish(std::move(up), blocks.form, srgb);
}

BlockUpload block_array_upload(const std::vector<const std::vector<std::uint8_t>*>& files, std::uint32_t w, std::uint32_t h, std::uint32_t first, bool srgb) {
    BlockUpload up;
    std::vector<formats::BlockPicture> pictures;
    for (const auto* f : files) {
        if (!f || f->empty()) return {};
        try {
            pictures.push_back(usable_blocks(*f, !srgb));
        } catch (const std::exception&) {
            return {};
        }
        const formats::BlockPicture& p = pictures.back();
        if (p.form == formats::BlockForm::None || p.levels[0].width != w || p.levels[0].height != h || first >= p.levels.size()) return {};
    }
    if (pictures.empty()) return {};
    formats::BlockForm form = pictures[0].form;
    for (const auto& p : pictures)
        if (p.form != form) {
            const auto wide = [](formats::BlockForm f) { return f == formats::BlockForm::Bc1 || f == formats::BlockForm::Bc3; };
            if (!wide(form) || !wide(p.form)) return {};
            form = formats::BlockForm::Bc3;
        }
    up.format = block_format(form, srgb);
    if (up.format == VK_FORMAT_UNDEFINED) return {};
    up.w = pictures[0].levels[first].width;
    up.h = pictures[0].levels[first].height;
    up.mips = std::uint32_t(pictures[0].levels.size()) - first;
    up.layers = std::uint32_t(files.size());
    for (std::uint32_t l = 0; l < up.layers; ++l)
        for (std::uint32_t i = 0; i < up.mips; ++i) {
            const formats::BlockLevel& level = pictures[l].levels[first + i];
            const std::uint8_t* src = files[l]->data() + level.offset;
            add_level(up, level, i, l, up.bytes.size());
            if (pictures[l].form == form) up.bytes.insert(up.bytes.end(), src, src + level.bytes);
            else if (!formats::widen_bc1(src, level.bytes, up.bytes)) return {};
        }
    return finish(std::move(up), form, srgb);
}

std::vector<std::uint8_t> flat_normal_blocks(const formats::BlockPicture& like) {
    std::vector<std::uint8_t> file(128, 0);
    const auto set = [&file](std::size_t at, std::uint32_t v) {
        for (int k = 0; k < 4; ++k) file[at + std::size_t(k)] = std::uint8_t(v >> (8 * k));
    };
    const bool two = like.form == formats::BlockForm::Bc5;
    file[0] = file[1] = 'D', file[2] = 'S', file[3] = ' ';
    set(4, 124);
    set(12, like.levels[0].height);
    set(16, like.levels[0].width);
    set(28, std::uint32_t(like.levels.size()));
    set(76, 32);
    set(80, 4);
    const char* name = two ? "ATI2" : "DXT5";
    for (int k = 0; k < 4; ++k) file[84 + std::size_t(k)] = std::uint8_t(name[k]);
    static const std::uint8_t kAlphaGreen[16] = {128, 128, 0, 0, 0, 0, 0, 0, 0x00, 0x04, 0xE0, 0x03, 0xFF, 0xFF, 0xFF, 0xFF};
    static const std::uint8_t kRedGreen[16] = {128, 128, 0, 0, 0, 0, 0, 0, 127, 127, 0, 0, 0, 0, 0, 0};
    for (const formats::BlockLevel& l : like.levels)
        for (std::size_t n = std::size_t((l.width + 3) / 4) * ((l.height + 3) / 4); n; --n)
            file.insert(file.end(), two ? kRedGreen : kAlphaGreen, (two ? kRedGreen : kAlphaGreen) + 16);
    return file;
}

void record_block_upload(VkCommandBuffer cb, VkImage image, VkBuffer staging, const BlockUpload& up) {
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, up.mips, 0, up.layers};
    b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    vkCmdCopyBufferToImage(cb, staging, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, std::uint32_t(up.regions.size()), up.regions.data());
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

}
