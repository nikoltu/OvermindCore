#include "omc/render/blur_pass.hpp"

#include <algorithm>
#include <cmath>

namespace omc::render {

namespace {

void ready(VkCommandBuffer cmd) {
    auto b = vk_init<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
    b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
}

void turn(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to) {
    auto b = vk_init<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

struct Box {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
};

void scale(VkCommandBuffer cmd, VkImage from, VkImageLayout layout, const Box& a, VkImage to, const Box& b) {
    VkImageBlit bl{};
    bl.srcSubresource = bl.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    bl.srcOffsets[0] = {a.x0, a.y0, 0};
    bl.srcOffsets[1] = {a.x1, a.y1, 1};
    bl.dstOffsets[0] = {b.x0, b.y0, 0};
    bl.dstOffsets[1] = {b.x1, b.y1, 1};
    vkCmdBlitImage(cmd, from, layout, to, VK_IMAGE_LAYOUT_GENERAL, 1, &bl, VK_FILTER_LINEAR);
    ready(cmd);
}

}

bool blur_format_ok(VkPhysicalDevice pd, VkFormat format) {
    VkFormatProperties p{};
    vkGetPhysicalDeviceFormatProperties(pd, format, &p);
    const VkFormatFeatureFlags want = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    return (p.optimalTilingFeatures & want) == want;
}

void BlurPass::size(uint32_t width, uint32_t height) {
    if (steps_.w == width && steps_.h == height) return;
    if (steps_.w) frames_.keep(std::move(steps_));
    steps_ = Steps{};
    for (int i = 0; i < kSteps; ++i)
        steps_.image[i] = make_image(pd_, dev_, format_, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                     VK_IMAGE_ASPECT_COLOR_BIT, std::max(1u, (width >> i) + 1), std::max(1u, (height >> i) + 1));
    steps_.w = width;
    steps_.h = height;
}

void BlurPass::record(VkCommandBuffer cmd, VkImage picture, uint32_t width, uint32_t height, const std::vector<ui::BlurArea>& areas) {
    if (areas.empty() || !width || !height) return;
    size(width, height);
    if (steps_.fresh)
        for (const Image& i : steps_.image) turn(cmd, i.img.get(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    steps_.fresh = false;
    for (const ui::BlurArea& a : areas) area(cmd, picture, a);
}

void BlurPass::area(VkCommandBuffer cmd, VkImage picture, const ui::BlurArea& a) {
    const int w = int(steps_.w), h = int(steps_.h);
    const Box out{std::clamp(int(std::lround(a.x0 * float(w))), 0, w), std::clamp(int(std::lround(a.y0 * float(h))), 0, h),
                  std::clamp(int(std::lround(a.x1 * float(w))), 0, w), std::clamp(int(std::lround(a.y1 * float(h))), 0, h)};
    const float factor = std::min(1.0f + ui::blur_radius_px(a.amount, float(h)), float(1 << (kSteps - 1)));
    if (out.x1 <= out.x0 || out.y1 <= out.y0 || factor < 1.05f) return;
    int last = 1;
    while (float(1 << last) < factor) ++last;
    const int unit = 1 << last, margin = 2 * unit;
    const Box in{std::max(0, (out.x0 - margin) / unit * unit), std::max(0, (out.y0 - margin) / unit * unit), std::min(w, (out.x1 + margin + unit - 1) / unit * unit),
                 std::min(h, (out.y1 + margin + unit - 1) / unit * unit)};
    Box step[kSteps];
    for (int i = 0; i <= last; ++i) {
        const float down = i == last ? factor : float(1 << i);
        step[i] = {0, 0, std::max(1, int(std::ceil(float(in.x1 - in.x0) / down))), std::max(1, int(std::ceil(float(in.y1 - in.y0) / down)))};
    }
    turn(cmd, picture, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    scale(cmd, picture, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, in, steps_.image[1].img.get(), step[1]);
    for (int i = 1; i < last; ++i) scale(cmd, steps_.image[i].img.get(), VK_IMAGE_LAYOUT_GENERAL, step[i], steps_.image[i + 1].img.get(), step[i + 1]);
    for (int i = last; i > 0; --i) scale(cmd, steps_.image[i].img.get(), VK_IMAGE_LAYOUT_GENERAL, step[i], steps_.image[i - 1].img.get(), step[i - 1]);
    turn(cmd, picture, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    VkImageCopy back{};
    back.srcSubresource = back.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    back.srcOffset = {out.x0 - in.x0, out.y0 - in.y0, 0};
    back.dstOffset = {out.x0, out.y0, 0};
    back.extent = {uint32_t(out.x1 - out.x0), uint32_t(out.y1 - out.y0), 1};
    vkCmdCopyImage(cmd, steps_.image[0].img.get(), VK_IMAGE_LAYOUT_GENERAL, picture, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &back);
    ready(cmd);
}

}
