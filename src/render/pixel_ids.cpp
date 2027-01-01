#include "omc/render/pixel_ids.hpp"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <system_error>

#include "omc/core/env_once.hpp"
#include "omc/formats/png.hpp"

namespace omc::render {

const char* pixel_ids_path() {
    const char* path = OMC_ENV_ONCE("OMC_PIXEL_IDS");
    return path && *path ? path : nullptr;
}

static std::filesystem::path beside(const char* ending) { return std::filesystem::u8path(std::string(pixel_ids_path()) + ending); }

bool pixel_ids_asked() {
    if (!pixel_ids_path()) return false;
    std::error_code none;
    return std::filesystem::exists(beside(".ask"), none);
}

PixelShot*& pixel_shot() {
    static thread_local PixelShot* shot = nullptr;
    return shot;
}

static void turn_shown(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkAccessFlags before, VkAccessFlags after) {
    VkImageMemoryBarrier b = vk_init<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b.srcAccessMask = before;
    b.dstAccessMask = after;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void copy_shown(VkPhysicalDevice pd, VkDevice dev, VkCommandBuffer cmd, VkImage image, VkFormat format, std::uint32_t w, std::uint32_t h, PixelShot& shot) {
    shot.shown_w = w;
    shot.shown_h = h;
    shot.shown_bgra = format == VK_FORMAT_B8G8R8A8_UNORM || format == VK_FORMAT_B8G8R8A8_SRGB;
    shot.shown = make_buffer(pd, dev, VkDeviceSize(w) * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, nullptr);
    turn_shown(cmd, image, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy all{};
    all.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    all.imageExtent = {w, h, 1};
    vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shot.shown.buf.get(), 1, &all);
    turn_shown(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_MEMORY_READ_BIT);
}

template <class T>
static std::vector<T> read_buffer(VkDevice dev, const Buffer& from, std::size_t count) {
    std::vector<T> out(count);
    if (!from.buf || !count) return out;
    void* at = nullptr;
    check(vkMapMemory(dev, from.mem.get(), 0, VK_WHOLE_SIZE, 0, &at), "vkMapMemory(pixel ids)");
    std::memcpy(out.data(), at, count * sizeof(T));
    vkUnmapMemory(dev, from.mem.get());
    return out;
}

std::vector<std::uint8_t> shown_rgba(VkDevice dev, const PixelShot& shot) {
    std::vector<std::uint8_t> px = read_buffer<std::uint8_t>(dev, shot.shown, std::size_t(shot.shown_w) * shot.shown_h * 4);
    for (std::size_t i = 0; i < px.size(); i += 4) {
        if (shot.shown_bgra) std::swap(px[i], px[i + 2]);
        px[i + 3] = 255;
    }
    return px;
}

static void write_file(const char* ending, const std::vector<std::uint8_t>& bytes) {
    std::ofstream f(beside(ending), std::ios::binary);
    f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
    if (!f) std::fprintf(stderr, "pixel ids: %s%s was not written\n", pixel_ids_path(), ending);
}

static std::vector<std::uint8_t> number_picture(const std::vector<std::uint32_t>& numbers, bool shares) {
    std::vector<std::uint8_t> px(numbers.size() * 4, 255);
    for (std::size_t i = 0; i < numbers.size(); ++i) {
        for (std::size_t c = 0; c < 3; ++c) px[i * 4 + c] = std::uint8_t(numbers[i] >> (16 - 8 * c));
        if (shares) px[i * 4 + 3] = std::uint8_t(numbers[i] >> 24);
    }
    return px;
}

static void lay_cover(const PixelCover& c, std::uint32_t w, std::uint32_t h, std::vector<std::uint32_t>& solid, std::vector<std::uint32_t>& layer) {
    if (!c.rgba || !c.w || !c.h || c.rgba->size() != std::size_t(c.w) * c.h * 4) return;
    for (std::uint32_t y = 0; y < h; ++y)
        for (std::uint32_t x = 0; x < w; ++x) {
            const std::uint8_t* p = c.rgba->data() + (std::size_t(std::uint64_t(y) * c.h / h) * c.w + std::size_t(std::uint64_t(x) * c.w / w)) * 4;
            const std::size_t at = std::size_t(y) * w + x;
            if (p[3] >= 250) solid[at] = kPixelInterface, layer[at] = 0;
            else if (const std::uint32_t most = std::max({p[0], p[1], p[2], p[3]}); most > 5) layer[at] = kPixelInterface | most << 24;
        }
}

void write_pixel_ids(VkDevice dev, const PixelShot& shot, const std::vector<std::uint8_t>& shown, std::uint32_t w, std::uint32_t h, const std::vector<PixelCover>& covers) {
    const std::vector<std::uint32_t> raw = read_buffer<std::uint32_t>(dev, shot.ids, std::size_t(shot.width) * shot.height * 2);
    std::vector<std::uint32_t> solid(std::size_t(w) * h, raw.empty() ? kPixelMenuScene : 0), layer(solid.size(), 0);
    if (!raw.empty())
        for (std::uint32_t y = 0; y < h; ++y)
            for (std::uint32_t x = 0; x < w; ++x) {
                const std::size_t from = (std::size_t(std::uint64_t(y) * shot.height / h) * shot.width + std::size_t(std::uint64_t(x) * shot.width / w)) * 2;
                solid[std::size_t(y) * w + x] = raw[from];
                layer[std::size_t(y) * w + x] = raw[from + 1];
            }
    for (const PixelCover& c : covers) lay_cover(c, w, h, solid, layer);
    write_file(".solid.png", formats::write_png(number_picture(solid, false), w, h));
    write_file(".layer.png", formats::write_png(number_picture(layer, true), w, h));
    if (shown.size() == std::size_t(w) * h * 4) write_file(".shown.png", formats::write_png(shown, w, h));
    std::string table = "number\tkind\tobject\tplace\tmodel\tmaterial\tblend\tpictures\n0\tnothing\tnothing drawn\t\t\t\t\t\n1\tinterface\tinterface\t\t\t\t\t\n2\tmenu\tscene of a menu\t\t\t\t\t\n";
    for (const std::string& row : shot.rows) table += row + "\n";
    write_file(".tsv", std::vector<std::uint8_t>(table.begin(), table.end()));
    std::error_code none;
    std::filesystem::remove(beside(".ask"), none);
    std::fprintf(stderr, "pixel ids: %s, %ux%u, %zu things\n", pixel_ids_path(), w, h, shot.rows.size());
}

}
