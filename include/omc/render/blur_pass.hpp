#pragma once

#include <vulkan/vulkan.h>

#include <vector>

#include "omc/render/frame_stage.hpp"
#include "omc/render/vk_helpers.hpp"
#include "omc/ui/blur_sheet.hpp"

namespace omc::render {

bool blur_format_ok(VkPhysicalDevice pd, VkFormat format);

class BlurPass {
public:
    BlurPass(VkPhysicalDevice pd, VkDevice dev, VkFormat format, FrameRing& frames) : pd_(pd), dev_(dev), format_(format), frames_(frames) {}
    BlurPass(const BlurPass&) = delete;
    BlurPass& operator=(const BlurPass&) = delete;

    void record(VkCommandBuffer cmd, VkImage picture, uint32_t width, uint32_t height, const std::vector<ui::BlurArea>& areas);

private:
    static constexpr int kSteps = 7;
    struct Steps {
        Image image[kSteps];
        uint32_t w = 0, h = 0;
        bool fresh = true;
    };
    void size(uint32_t width, uint32_t height);
    void area(VkCommandBuffer cmd, VkImage picture, const ui::BlurArea& area);

    VkPhysicalDevice pd_;
    VkDevice dev_;
    VkFormat format_;
    FrameRing& frames_;
    Steps steps_;
};

}
