#pragma once

#include <vulkan/vulkan.h>

#include <memory>
#include <vector>

#include "omc/render/frame_stage.hpp"
#include "omc/render/layer_slices.hpp"
#include "omc/render/menu_layers.hpp"
#include "omc/render/vk_helpers.hpp"
#include "omc/render/vk_raii.hpp"

namespace omc::render {

struct LayerImage {
    Image image;
    uint32_t w = 0, h = 0;
};

void record_layer_copy(VkPhysicalDevice pd, VkDevice dev, VkCommandBuffer cmd, VkImage from, uint32_t w, uint32_t h, LayerSink& sink);

enum class LayerPart { All, Behind, Front };

class MenuLayerPass {
public:
    MenuLayerPass(VkPhysicalDevice pd, VkDevice dev, VkRenderPass pass, FrameRing& frames, FrameStage* stage);
    MenuLayerPass(const MenuLayerPass&) = delete;
    MenuLayerPass& operator=(const MenuLayerPass&) = delete;

    void upload(VkCommandBuffer cmd, MenuLayers& layers);
    void draw(VkCommandBuffer cmd, const MenuLayers& layers, uint32_t width, uint32_t height, LayerPart part = LayerPart::All);
    void draw_cursor(VkCommandBuffer cmd, const MenuLayers& layers, uint32_t width, uint32_t height);

private:
    enum Slot { kBack, kOver, kLow, kHigh, kCursor, kSlots };
    struct Canvas {
        Image tex, spare;
        Buffer stage;
        uint32_t w = 0, h = 0;
        bool fresh = true, spare_fresh = true;
    };
    void size(Canvas& c, uint32_t w, uint32_t h, Slot slot);
    void bind(Slot slot, VkImageView view);
    void settle(Slot slot);
    void copy(VkCommandBuffer cmd, VkImage image, bool& fresh, VkBuffer from, const std::vector<VkBufferImageCopy>& regions);
    void show(std::shared_ptr<LayerImage>& held, const std::shared_ptr<LayerImage>& next);
    void quad(VkCommandBuffer cmd, Slot slot, bool opaque);

    VkPhysicalDevice pd_;
    VkDevice dev_;
    Unique<VkSampler> sampler_;
    Unique<VkDescriptorSetLayout> set_layout_;
    Unique<VkPipelineLayout> layout_;
    Unique<VkPipeline> opaque_, over_;
    Unique<VkDescriptorPool> pool_;
    FrameRing& frames_;
    FrameStage* stage_;
    VkDescriptorSet sets_[kMostFramesInFlight][kSlots] = {};
    VkImageView view_[kSlots] = {};
    std::uint64_t given_[kSlots] = {}, bound_[kMostFramesInFlight][kSlots] = {};
    Canvas canvas_[2], cursor_;
    SliceCanvas slices_[2];
    UploadPace pace_;
    bool front_ = false;
    std::uint64_t cursor_key_ = 0;
    std::shared_ptr<LayerImage> back_, over_image_;
};

}
