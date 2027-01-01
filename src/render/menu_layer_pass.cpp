#include "omc/render/menu_layer_pass.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

#include "omc/render/device.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/queue_lock.hpp"
#include "omc/render/shared_pipelines.hpp"

static const uint32_t kLayerVertSpv[] =
#include "overlay.vert.spv.h"
    ;
static const uint32_t kLayerFragSpv[] =
#include "overlay.frag.spv.h"
    ;

namespace omc::render {

namespace {

constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr std::size_t kRing = 4;

struct LayerRing {
    std::mutex lock;
    std::vector<std::shared_ptr<LayerImage>> images[2];
};

LayerRing& ring() {
    static LayerRing* r = new LayerRing();
    return *r;
}

std::shared_ptr<LayerImage> free_image(VkPhysicalDevice pd, VkDevice dev, uint32_t w, uint32_t h, bool over) {
    LayerRing& r = ring();
    const std::lock_guard<std::mutex> hold(r.lock);
    std::vector<std::shared_ptr<LayerImage>>& v = r.images[over ? 1 : 0];
    v.erase(std::remove_if(v.begin(), v.end(), [&](const std::shared_ptr<LayerImage>& i) { return i->w != w || i->h != h; }), v.end());
    for (const std::shared_ptr<LayerImage>& i : v)
        if (i.use_count() == 1) return i;
    auto made = std::make_shared<LayerImage>();
    made->w = w;
    made->h = h;
    made->image = make_image(pd, dev, kFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                             VK_IMAGE_ASPECT_COLOR_BIT, w, h);
    if (v.size() < kRing) v.push_back(made);
    return made;
}

void turn(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags src, VkAccessFlags src_access,
          VkPipelineStageFlags dst, VkAccessFlags dst_access) {
    VkImageMemoryBarrier b = vk_init<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    b.srcAccessMask = src_access;
    b.dstAccessMask = dst_access;
    vkCmdPipelineBarrier(cmd, src, dst, 0, 0, nullptr, 0, nullptr, 1, &b);
}

Unique<VkPipeline> layer_pipeline(SharedPipelines& shared, VkRenderPass pass, VkPipelineLayout layout, VkShaderModule vs, VkShaderModule fs, bool blend) {
    VkPipelineShaderStageCreateInfo stages[2]{};
    for (int i = 0; i < 2; ++i) {
        stages[i].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        stages[i].stage = i ? VK_SHADER_STAGE_FRAGMENT_BIT : VK_SHADER_STAGE_VERTEX_BIT;
        stages[i].module = i ? fs : vs;
        stages[i].pName = "main";
    }
    const auto vin = vk_init<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    auto ia = vk_init<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    auto vps = vk_init<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
    vps.viewportCount = vps.scissorCount = 1;
    const VkDynamicState states[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    auto dyn = vk_init<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = states;
    auto rs = vk_init<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    auto ms = vk_init<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    const auto dss = vk_init<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    VkPipelineColorBlendAttachmentState cba{};
    cba.blendEnable = blend ? VK_TRUE : VK_FALSE;
    cba.srcColorBlendFactor = cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstColorBlendFactor = cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp = cba.alphaBlendOp = VK_BLEND_OP_ADD;
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT;
    auto cb = vk_init<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    auto gpi = vk_init<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    gpi.stageCount = 2;
    gpi.pStages = stages;
    gpi.pVertexInputState = &vin;
    gpi.pInputAssemblyState = &ia;
    gpi.pViewportState = &vps;
    gpi.pRasterizationState = &rs;
    gpi.pMultisampleState = &ms;
    gpi.pDepthStencilState = &dss;
    gpi.pColorBlendState = &cb;
    gpi.pDynamicState = &dyn;
    gpi.layout = layout;
    gpi.renderPass = pass;
    return shared.create(gpi, "vkCreateGraphicsPipelines(menu layers)");
}

std::vector<uint8_t> read_image(const LayerImage& image) {
    Device& gpu = Device::shared_headless("menu_layers");
    const VkDevice dev = gpu.device();
    const VkDeviceSize bytes = VkDeviceSize(image.w) * image.h * 4;
    Buffer back = make_buffer(gpu.physical(), dev, bytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, nullptr);
    auto cpi = vk_init<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    cpi.queueFamilyIndex = gpu.graphics_family();
    VkCommandPool raw_pool = VK_NULL_HANDLE;
    check(vkCreateCommandPool(dev, &cpi, nullptr, &raw_pool), "vkCreateCommandPool(menu layers)");
    const Unique<VkCommandPool> pool(raw_pool, [dev](VkCommandPool p) { vkDestroyCommandPool(dev, p, nullptr); });
    auto cbi = vk_init<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    cbi.commandPool = raw_pool;
    cbi.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbi.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    check(vkAllocateCommandBuffers(dev, &cbi, &cmd), "vkAllocateCommandBuffers(menu layers)");
    const auto bbi = vk_init<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    check(vkBeginCommandBuffer(cmd, &bbi), "vkBeginCommandBuffer(menu layers)");
    turn(cmd, image.image.img.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
         VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {image.w, image.h, 1};
    vkCmdCopyImageToBuffer(cmd, image.image.img.get(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, back.buf.get(), 1, &region);
    turn(cmd, image.image.img.get(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, 0,
         VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_READ_BIT);
    check(vkEndCommandBuffer(cmd), "vkEndCommandBuffer(menu layers)");
    auto si = vk_init<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    check(queue_submit(gpu.graphics_queue(), 1, &si, VK_NULL_HANDLE), "vkQueueSubmit(menu layers)");
    check(queue_drain(dev, gpu.graphics_queue()), "vkWaitForFences(menu layers)");
    std::vector<uint8_t> out(static_cast<std::size_t>(bytes));
    void* at = nullptr;
    check(vkMapMemory(dev, back.mem.get(), 0, bytes, 0, &at), "vkMapMemory(menu layers)");
    std::memcpy(out.data(), at, out.size());
    vkUnmapMemory(dev, back.mem.get());
    return out;
}

}

void release_layer_images() {
    LayerRing& r = ring();
    const std::lock_guard<std::mutex> hold(r.lock);
    for (auto& v : r.images) v.clear();
}

void record_layer_copy(VkPhysicalDevice pd, VkDevice dev, VkCommandBuffer cmd, VkImage from, uint32_t w, uint32_t h, LayerSink& sink) {
    sink.got = free_image(pd, dev, sink.w, sink.h, sink.over);
    const VkImage to = sink.got->image.img.get();
    turn(cmd, to, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT,
         VK_ACCESS_TRANSFER_WRITE_BIT);
    VkImageBlit bl{};
    bl.srcSubresource = bl.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    bl.srcOffsets[1] = {int32_t(w), int32_t(h), 1};
    bl.dstOffsets[1] = {int32_t(sink.w), int32_t(sink.h), 1};
    vkCmdBlitImage(cmd, from, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl,
                   w == sink.w && h == sink.h ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
    turn(cmd, to, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
         VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_READ_BIT);
}

std::vector<std::uint8_t> compose_menu_layers(const MenuLayers& l) {
    const std::size_t n = std::size_t(l.w) * l.h;
    std::vector<std::uint8_t> out(n * 4, 0);
    for (std::size_t i = 3; i < out.size(); i += 4) out[i] = 255;
    const auto over = [&](const std::vector<std::uint8_t>& src) {
        if (src.size() != out.size()) return;
        for (std::size_t i = 0; i < out.size(); i += 4) {
            const float k = 1.0f - float(src[i + 3]) / 255.0f;
            for (std::size_t c = 0; c < 3; ++c) out[i + c] = std::uint8_t(std::min(255.0f, float(src[i + c]) + float(out[i + c]) * k + 0.5f));
        }
    };
    std::vector<std::uint8_t> front;
    if (l.back && l.back->w == l.w && l.back->h == l.h) {
        out = read_image(*l.back);
        for (std::size_t i = 3; i < out.size(); i += 4) out[i] = 255;
    }
    if (l.over && l.over->w == l.w && l.over->h == l.h) front = read_image(*l.over);
    over(front);
    over(l.canvas[0]);
    if (l.over_front) {
        over(front);
        over(l.canvas[1]);
    }
    return out;
}

MenuLayerPass::MenuLayerPass(VkPhysicalDevice pd, VkDevice dev, VkRenderPass pass, FrameRing& frames, FrameStage* stage)
    : pd_(pd), dev_(dev), frames_(frames), stage_(stage) {
    auto smi = vk_init<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    smi.magFilter = smi.minFilter = VK_FILTER_LINEAR;
    smi.addressModeU = smi.addressModeV = smi.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    VkSampler raw_sampler = VK_NULL_HANDLE;
    check(vkCreateSampler(dev, &smi, nullptr, &raw_sampler), "vkCreateSampler(menu layers)");
    sampler_ = Unique<VkSampler>(raw_sampler, [dev](VkSampler s) { vkDestroySampler(dev, s, nullptr); });

    VkDescriptorSetLayoutBinding tex{};
    tex.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    tex.descriptorCount = 1;
    tex.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    auto sli = vk_init<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    sli.bindingCount = 1;
    sli.pBindings = &tex;
    VkDescriptorSetLayout raw_set = VK_NULL_HANDLE;
    check(vkCreateDescriptorSetLayout(dev, &sli, nullptr, &raw_set), "vkCreateDescriptorSetLayout(menu layers)");
    set_layout_ = Unique<VkDescriptorSetLayout>(raw_set, [dev](VkDescriptorSetLayout l) { vkDestroyDescriptorSetLayout(dev, l, nullptr); });
    auto pli = vk_init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    pli.setLayoutCount = 1;
    pli.pSetLayouts = &raw_set;
    VkPipelineLayout raw_layout = VK_NULL_HANDLE;
    check(vkCreatePipelineLayout(dev, &pli, nullptr, &raw_layout), "vkCreatePipelineLayout(menu layers)");
    layout_ = Unique<VkPipelineLayout>(raw_layout, [dev](VkPipelineLayout l) { vkDestroyPipelineLayout(dev, l, nullptr); });

    const Unique<VkShaderModule> vs = make_shader(dev, kLayerVertSpv, sizeof(kLayerVertSpv));
    const Unique<VkShaderModule> fs = make_shader(dev, kLayerFragSpv, sizeof(kLayerFragSpv));
    const std::shared_ptr<SharedPipelines> shared = SharedPipelines::of(dev, pd);
    opaque_ = layer_pipeline(*shared, pass, raw_layout, vs.get(), fs.get(), false);
    over_ = layer_pipeline(*shared, pass, raw_layout, vs.get(), fs.get(), true);

    const uint32_t count = uint32_t(frames.count());
    const VkDescriptorPoolSize psz{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kSlots * count};
    auto dpi = vk_init<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    dpi.maxSets = kSlots * count;
    dpi.poolSizeCount = 1;
    dpi.pPoolSizes = &psz;
    VkDescriptorPool raw_pool = VK_NULL_HANDLE;
    check(vkCreateDescriptorPool(dev, &dpi, nullptr, &raw_pool), "vkCreateDescriptorPool(menu layers)");
    pool_ = Unique<VkDescriptorPool>(raw_pool, [dev](VkDescriptorPool p) { vkDestroyDescriptorPool(dev, p, nullptr); });
    VkDescriptorSetLayout all[kSlots];
    std::fill(std::begin(all), std::end(all), raw_set);
    auto dsa = vk_init<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    dsa.descriptorPool = raw_pool;
    dsa.descriptorSetCount = kSlots;
    dsa.pSetLayouts = all;
    for (uint32_t i = 0; i < count; ++i) check(vkAllocateDescriptorSets(dev, &dsa, sets_[i]), "vkAllocateDescriptorSets(menu layers)");
}

void MenuLayerPass::bind(Slot slot, VkImageView view) {
    view_[slot] = view;
    ++given_[slot];
}

void MenuLayerPass::show(std::shared_ptr<LayerImage>& held, const std::shared_ptr<LayerImage>& next) {
    if (held == next) return;
    if (held) frames_.keep_from_last(std::move(held));
    held = next;
}

void MenuLayerPass::settle(Slot slot) {
    if (bound_[frames_.slot()][slot] == given_[slot]) return;
    bound_[frames_.slot()][slot] = given_[slot];
    const VkDescriptorImageInfo ii{sampler_.get(), view_[slot], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    auto w = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    w.dstSet = sets_[frames_.slot()][slot];
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(dev_, 1, &w, 0, nullptr);
}

void MenuLayerPass::size(Canvas& c, uint32_t w, uint32_t h, Slot slot) {
    if (c.w == w && c.h == h) return;
    if (c.w) frames_.keep(std::move(c));
    c = Canvas{};
    if (!w || !h) return;
    c.tex = make_image(pd_, dev_, kFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, w, h);
    if (!stage_) c.stage = make_mapped_buffer(pd_, dev_, VkDeviceSize(w) * h * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, nullptr);
    c.w = w;
    c.h = h;
    c.fresh = true;
    bind(slot, c.tex.view.get());
}

void MenuLayerPass::copy(VkCommandBuffer cmd, VkImage image, bool& fresh, VkBuffer from, const std::vector<VkBufferImageCopy>& regions) {
    if (regions.empty()) return;
    turn(cmd, image, fresh ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT);
    vkCmdCopyBufferToImage(cmd, from, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, uint32_t(regions.size()), regions.data());
    turn(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    fresh = false;
}

void MenuLayerPass::upload(VkCommandBuffer cmd, MenuLayers& l) {
    const ui::PaintRect all{0, 0, int(l.w), int(l.h)};
    bool want[2];
    for (int n = 0; n < 2; ++n) {
        want[n] = l.on && l.w && l.h && l.canvas[n].size() == std::size_t(l.w) * l.h * 4 && (n == 0 || l.over_front);
        Canvas& c = canvas_[n];
        if (!l.on || (want[n] && (c.w != l.w || c.h != l.h))) {
            slices_[n] = SliceCanvas{};
            size(c, want[n] ? l.w : 0, want[n] ? l.h : 0, n ? kHigh : kLow);
        }
        slices_[n].want(want[n], all);
        if (want[n])
            for (const MenuLayers::Dirty& d : l.dirty)
                if (d.layer == n) slices_[n].dirty(d.rect);
    }
    struct Part {
        int n;
        bool aside;
        VkBuffer from;
        std::vector<VkBufferImageCopy> regions;
    };
    std::vector<Part> parts;
    const auto put = [&](int n, bool aside, const ui::PaintRect& r) {
        Canvas& c = canvas_[n];
        const std::vector<std::uint8_t>& px = l.canvas[n];
        const std::size_t row = std::size_t(l.w) * 4, off = std::size_t(r.x0) * 4, len = std::size_t(r.x1 - r.x0) * 4, place = std::size_t(r.y0) * row + off;
        const FrameStage::Piece to = stage_ ? stage_->take(std::size_t(r.area()) * 4)
                                            : FrameStage::Piece{static_cast<std::uint8_t*>(c.stage.at) + place, c.stage.buf.get(), VkDeviceSize(place)};
        const std::size_t step = stage_ ? len : row;
        for (int y = r.y0; y < r.y1; ++y) std::memcpy(to.at + std::size_t(y - r.y0) * step, px.data() + std::size_t(y) * row + off, len);
        VkBufferImageCopy b{};
        b.bufferOffset = to.offset;
        b.bufferRowLength = stage_ ? 0 : l.w;
        b.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        b.imageOffset = {r.x0, r.y0, 0};
        b.imageExtent = {uint32_t(r.x1 - r.x0), uint32_t(r.y1 - r.y0), 1};
        if (parts.empty() || parts.back().n != n || parts.back().from != to.buf) parts.push_back(Part{n, aside, to.buf, {}});
        parts.back().regions.push_back(b);
        l.upload_px += std::uint64_t(r.area());
    };
    const auto spare = [&](int n) {
        canvas_[n].spare = make_image(pd_, dev_, kFormat, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, l.w, l.h);
        canvas_[n].spare_fresh = true;
    };
    const auto record = [&] {
        for (const Part& p : parts) {
            Canvas& c = canvas_[p.n];
            copy(cmd, p.aside ? c.spare.img.get() : c.tex.img.get(), p.aside ? c.spare_fresh : c.fresh, p.from, p.regions);
        }
        parts.clear();
    };
    const auto swap = [&](int n) {
        record();
        std::swap(canvas_[n].tex, canvas_[n].spare);
        std::swap(canvas_[n].fresh, canvas_[n].spare_fresh);
        bind(n ? kHigh : kLow, canvas_[n].tex.view.get());
    };
    const bool live = want[0] && slices_[0].seen && (back_ || !l.back);
    const bool whole = slice_step(pace_, slices_, want, all, live, put, spare, swap, &UploadPace::now);
    record();
    if (whole) {
        show(back_, l.on ? l.back : nullptr);
        show(over_image_, l.on ? l.over : nullptr);
        front_ = l.on && l.over_front;
        for (int n = 0; n < 2; ++n)
            if (!want[n]) canvas_[n].fresh = true;
    }
    if (l.on) {
        frame_prof_count("layers.upload_bytes", double(pace_.bytes));
        frame_prof_count("layers.upload_ms", pace_.ms);
        frame_prof_count("layers.upload_waits", double(pace_.waits));
    }
    if (back_) bind(kBack, back_->image.view.get());
    if (over_image_) bind(kOver, over_image_->image.view.get());
    for (const LayerImage* i : {back_.get(), over_image_.get()})
        if (i)
            turn(cmd, i->image.img.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
                 VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
    l.dirty.clear();
    const MenuCursor& cur = l.cursor;
    if (!cur.on || !cur.rgba || !cur.w || !cur.h) return;
    ui::PaintHash key;
    key.image(cur.rgba, cur.w, cur.h);
    size(cursor_, cur.w, cur.h, kCursor);
    if (!cursor_.fresh && key.h == cursor_key_) return;
    cursor_key_ = key.h;
    const FrameStage::Piece piece = stage_ ? stage_->take(std::size_t(cur.w) * cur.h * 4)
                                           : FrameStage::Piece{static_cast<std::uint8_t*>(cursor_.stage.at), cursor_.stage.buf.get(), 0};
    std::uint8_t* const to = piece.at;
    for (std::size_t i = 0; i < std::size_t(cur.w) * cur.h * 4; i += 4) {
        const std::uint32_t a = cur.rgba[i + 3];
        for (std::size_t k = 0; k < 3; ++k) to[i + k] = std::uint8_t((cur.rgba[i + k] * a + 127) / 255);
        to[i + 3] = std::uint8_t(a);
    }
    VkBufferImageCopy b{};
    b.bufferOffset = piece.offset;
    b.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    b.imageExtent = {cur.w, cur.h, 1};
    copy(cmd, cursor_.tex.img.get(), cursor_.fresh, piece.buf, {b});
}

void MenuLayerPass::quad(VkCommandBuffer cmd, Slot slot, bool opaque) {
    settle(slot);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, opaque ? opaque_.get() : over_.get());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_.get(), 0, 1, &sets_[frames_.slot()][slot], 0, nullptr);
    vkCmdDraw(cmd, 3, 1, 0, 0);
}

void MenuLayerPass::draw(VkCommandBuffer cmd, const MenuLayers& l, uint32_t width, uint32_t height, LayerPart part) {
    const VkViewport full{0.0f, 0.0f, float(width), float(height), 0.0f, 1.0f};
    const VkRect2D all{{0, 0}, {width, height}};
    vkCmdSetViewport(cmd, 0, 1, &full);
    vkCmdSetScissor(cmd, 0, 1, &all);
    if (l.on && part != LayerPart::Front) {
        if (back_) quad(cmd, kBack, true);
        if (over_image_) quad(cmd, kOver, false);
    }
    if (l.on && part != LayerPart::Behind) {
        if (!canvas_[0].fresh) quad(cmd, kLow, false);
        if (front_) {
            if (over_image_) quad(cmd, kOver, false);
            if (!canvas_[1].fresh) quad(cmd, kHigh, false);
        }
    }
}

void MenuLayerPass::draw_cursor(VkCommandBuffer cmd, const MenuLayers& l, uint32_t width, uint32_t height) {
    const MenuCursor& cur = l.cursor;
    if (!cur.on || cursor_.fresh || !cursor_.w || !l.view_w || !l.view_h) return;
    const float sx = float(width) / float(l.view_w), sy = float(height) / float(l.view_h);
    const VkViewport vp{cur.x * sx, cur.y * sy, float(cursor_.w) * cur.scale * sx, float(cursor_.h) * cur.scale * sy, 0.0f, 1.0f};
    const int x0 = std::clamp(int(std::floor(vp.x)), 0, int(width)), y0 = std::clamp(int(std::floor(vp.y)), 0, int(height));
    const int x1 = std::clamp(int(std::ceil(vp.x + vp.width)), x0, int(width)), y1 = std::clamp(int(std::ceil(vp.y + vp.height)), y0, int(height));
    if (x1 <= x0 || y1 <= y0) return;
    const VkRect2D box{{x0, y0}, {uint32_t(x1 - x0), uint32_t(y1 - y0)}};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &box);
    quad(cmd, kCursor, false);
}

}
