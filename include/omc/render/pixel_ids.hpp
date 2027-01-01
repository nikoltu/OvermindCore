#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "omc/render/vk_helpers.hpp"

namespace omc::render {

constexpr std::uint32_t kPixelInterface = 1;
constexpr std::uint32_t kPixelMenuScene = 2;
constexpr std::uint32_t kPixelFirst = 16;

struct PixelShot {
    std::uint32_t width = 0, height = 0;
    std::uint32_t shown_w = 0, shown_h = 0;
    bool shown_bgra = false;
    Buffer ids, shown;
    std::vector<std::string> rows;
    std::vector<std::shared_ptr<void>> kept;
};

struct PixelCover {
    const std::vector<std::uint8_t>* rgba = nullptr;
    std::uint32_t w = 0, h = 0;
};

const char* pixel_ids_path();
bool pixel_ids_asked();
PixelShot*& pixel_shot();

void copy_shown(VkPhysicalDevice pd, VkDevice dev, VkCommandBuffer cmd, VkImage image, VkFormat format, std::uint32_t w, std::uint32_t h, PixelShot& shot);
std::vector<std::uint8_t> shown_rgba(VkDevice dev, const PixelShot& shot);
void write_pixel_ids(VkDevice dev, const PixelShot& shot, const std::vector<std::uint8_t>& shown, std::uint32_t w, std::uint32_t h, const std::vector<PixelCover>& covers);

}
