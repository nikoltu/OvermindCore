#include <cstdlib>

#include "omc/render/scene_kept.hpp"
#include "scene_internal.hpp"

namespace omc::render {

static bool copy_sync() { return std::getenv("OMC_SCENE_COPY_SYNC_OLD") == nullptr; }

static std::uint32_t entry_deps() { return std::getenv("OMC_PASS_ENTRY_SYNC_OLD") ? 1u : 2u; }

void ScenePipelines::create_lit_passes(const GpuContext& gpu) {
    VkAttachmentDescription att[2]{};
    att[0].format = kHdr;
    att[0].samples = VK_SAMPLE_COUNT_1_BIT;
    att[0].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att[0].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att[0].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att[0].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att[0].finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    att[1].format = gpu.depth_format;
    att[1].samples = VK_SAMPLE_COUNT_1_BIT;
    att[1].loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att[1].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att[1].stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att[1].initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subp{};
    subp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subp.colorAttachmentCount = 1;
    subp.pColorAttachments = &colorRef;
    subp.pDepthStencilAttachment = &depthRef;
    VkSubpassDependency sdep{};
    sdep.srcSubpass = 0;
    sdep.dstSubpass = VK_SUBPASS_EXTERNAL;
    sdep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    sdep.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    sdep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    sdep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    if (copy_sync()) {
        sdep.dstStageMask |= VK_PIPELINE_STAGE_TRANSFER_BIT;
        sdep.dstAccessMask |= VK_ACCESS_TRANSFER_READ_BIT;
    }
    if (!color_sync_old()) {
        sdep.dstStageMask |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        sdep.dstAccessMask |= VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    }
    if (!depth_sync_old()) {
        sdep.srcStageMask |= VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        sdep.srcAccessMask |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
        sdep.dstStageMask |= VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
        sdep.dstAccessMask |= VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    }
    VkRenderPassCreateInfo rpi{};
    rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpi.attachmentCount = 2;
    rpi.pAttachments = att;
    rpi.subpassCount = 1;
    rpi.pSubpasses = &subp;
    VkSubpassDependency lit_deps[2] = {sdep, VkSubpassDependency{}};
    lit_deps[1].srcSubpass = VK_SUBPASS_EXTERNAL;
    lit_deps[1].dstSubpass = 0;
    lit_deps[1].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    lit_deps[1].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT |
                               VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    lit_deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    lit_deps[1].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
                                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    rpi.dependencyCount = entry_deps();
    rpi.pDependencies = lit_deps;
    VkRenderPass rawPass = VK_NULL_HANDLE;
    check(vkCreateRenderPass(gpu.dev, &rpi, nullptr, &rawPass), "vkCreateRenderPass(lit)");
    lit_pass = Unique<VkRenderPass>(rawPass, [dev = gpu.dev](VkRenderPass p) { vkDestroyRenderPass(dev, p, nullptr); });
    {
        VkAttachmentDescription a2[2] = {att[0], att[1]};
        a2[0].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        a2[1].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderPassCreateInfo r2 = rpi;
        r2.pAttachments = a2;
        VkRenderPass rawA = VK_NULL_HANDLE;
        check(vkCreateRenderPass(gpu.dev, &r2, nullptr, &rawA), "vkCreateRenderPass(lit A)");
        lit_pass_a = Unique<VkRenderPass>(rawA, [dev = gpu.dev](VkRenderPass p) { vkDestroyRenderPass(dev, p, nullptr); });
        VkAttachmentDescription b2[2] = {att[0], att[1]};
        b2[0].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        b2[0].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        b2[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        b2[1].initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        r2.pAttachments = b2;
        VkRenderPass rawB = VK_NULL_HANDLE;
        check(vkCreateRenderPass(gpu.dev, &r2, nullptr, &rawB), "vkCreateRenderPass(lit B)");
        lit_pass_b = Unique<VkRenderPass>(rawB, [dev = gpu.dev](VkRenderPass p) { vkDestroyRenderPass(dev, p, nullptr); });
        for (VkAttachmentDescription* last : {att, b2}) {
            VkAttachmentDescription drop[2] = {last[0], last[1]};
            drop[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            r2.pAttachments = drop;
            VkRenderPass raw = VK_NULL_HANDLE;
            check(vkCreateRenderPass(gpu.dev, &r2, nullptr, &raw), "vkCreateRenderPass(lit, depth not kept)");
            (last == att ? lit_pass_drop : lit_pass_b_drop) = Unique<VkRenderPass>(raw, [dev = gpu.dev](VkRenderPass p) { vkDestroyRenderPass(dev, p, nullptr); });
        }
    }
}

void ScenePipelines::create_shadow_pass(const GpuContext& gpu) {
    VkAttachmentDescription satt{};
    satt.format = gpu.depth_format;
    satt.samples = VK_SAMPLE_COUNT_1_BIT;
    satt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    satt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    satt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    satt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    satt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    satt.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    VkAttachmentReference sdepthRef{0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription ssub{};
    ssub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    ssub.colorAttachmentCount = 0;
    ssub.pDepthStencilAttachment = &sdepthRef;
    VkSubpassDependency ssdep{};
    ssdep.srcSubpass = 0;
    ssdep.dstSubpass = VK_SUBPASS_EXTERNAL;
    ssdep.srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    ssdep.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    ssdep.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    ssdep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkSubpassDependency sdeps[2] = {ssdep, VkSubpassDependency{}};
    sdeps[1].srcSubpass = VK_SUBPASS_EXTERNAL;
    sdeps[1].dstSubpass = 0;
    sdeps[1].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    sdeps[1].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    sdeps[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    sdeps[1].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    VkRenderPassCreateInfo srpi{};
    srpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    srpi.attachmentCount = 1;
    srpi.pAttachments = &satt;
    srpi.subpassCount = 1;
    srpi.pSubpasses = &ssub;
    srpi.dependencyCount = scene_ahead_old() ? 1u : 2u;
    srpi.pDependencies = sdeps;
    VkRenderPass rawShadowPass = VK_NULL_HANDLE;
    check(vkCreateRenderPass(gpu.dev, &srpi, nullptr, &rawShadowPass), "vkCreateRenderPass(shadow)");
    shadow_pass = Unique<VkRenderPass>(rawShadowPass, [dev = gpu.dev](VkRenderPass p) { vkDestroyRenderPass(dev, p, nullptr); });
    satt.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    satt.initialLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    srpi.dependencyCount = 2;
    VkRenderPass more = VK_NULL_HANDLE;
    check(vkCreateRenderPass(gpu.dev, &srpi, nullptr, &more), "vkCreateRenderPass(shadow, kept)");
    shadow_pass_more = Unique<VkRenderPass>(more, [dev = gpu.dev](VkRenderPass p) { vkDestroyRenderPass(dev, p, nullptr); });
}

Unique<VkRenderPass> ScenePipelines::make_tonemap_pass(const GpuContext& gpu, VkFormat ldr_format, VkImageLayout left) {
    VkAttachmentDescription tmatt{};
    tmatt.format = ldr_format;
    tmatt.samples = VK_SAMPLE_COUNT_1_BIT;
    tmatt.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    tmatt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    tmatt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    tmatt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    tmatt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    tmatt.finalLayout = left;
    VkAttachmentReference tmref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription tmsubp{};
    tmsubp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    tmsubp.colorAttachmentCount = 1;
    tmsubp.pColorAttachments = &tmref;
    VkRenderPassCreateInfo tmrpi{};
    tmrpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    tmrpi.attachmentCount = 1;
    tmrpi.pAttachments = &tmatt;
    tmrpi.subpassCount = 1;
    tmrpi.pSubpasses = &tmsubp;
    VkSubpassDependency tmdep{};
    tmdep.srcSubpass = 0;
    tmdep.dstSubpass = VK_SUBPASS_EXTERNAL;
    tmdep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    tmdep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    tmdep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    tmdep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
    VkSubpassDependency tm_deps[2] = {tmdep, VkSubpassDependency{}};
    tm_deps[1].srcSubpass = VK_SUBPASS_EXTERNAL;
    tm_deps[1].dstSubpass = 0;
    tm_deps[1].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT;
    tm_deps[1].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    tm_deps[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    tm_deps[1].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    tmrpi.dependencyCount = std::getenv("OMC_TONEMAP_SYNC_OLD") ? 0u : entry_deps();
    tmrpi.pDependencies = tm_deps;
    VkRenderPass rawTmPass = VK_NULL_HANDLE;
    check(vkCreateRenderPass(gpu.dev, &tmrpi, nullptr, &rawTmPass), "vkCreateRenderPass(tonemap)");
    return Unique<VkRenderPass>(rawTmPass, [dev = gpu.dev](VkRenderPass p) { vkDestroyRenderPass(dev, p, nullptr); });
}

bool ScenePipelines::shows_in_window() {
    return !std::getenv("OMC_WINDOW_COPY_OLD") && !std::getenv("OMC_TONEMAP_SYNC_OLD") && entry_deps() == 2;
}

void ScenePipelines::create_tonemap_pass(const GpuContext& gpu, VkFormat ldr_format, bool rooms_too) {
    tm_pass = make_tonemap_pass(gpu, ldr_format);
    if (shows_in_window()) tm_pass_window = make_tonemap_pass(gpu, ldr_format, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (rooms_too && shared->shares() && ldr_format != kRoomFormat && !std::getenv("OMC_PIPELINE_ROOM_OLD")) tm_pass_rooms = make_tonemap_pass(gpu, kRoomFormat);
}

void ScenePipelines::create_ao_pass(const GpuContext& gpu) {
    VkAttachmentDescription aoatt{};
    aoatt.format = kHdr;
    aoatt.samples = VK_SAMPLE_COUNT_1_BIT;
    aoatt.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    aoatt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    aoatt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    aoatt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    aoatt.initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    aoatt.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    VkAttachmentReference aoref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription aosubp{};
    aosubp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    aosubp.colorAttachmentCount = 1;
    aosubp.pColorAttachments = &aoref;
    VkRenderPassCreateInfo aorpi{};
    aorpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    aorpi.attachmentCount = 1;
    aorpi.pAttachments = &aoatt;
    aorpi.subpassCount = 1;
    aorpi.pSubpasses = &aosubp;
    VkSubpassDependency aodep{};
    aodep.srcSubpass = 0;
    aodep.dstSubpass = VK_SUBPASS_EXTERNAL;
    aodep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    aodep.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
    aodep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    aodep.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    aorpi.dependencyCount = copy_sync() ? 1u : 0u;
    aorpi.pDependencies = &aodep;
    VkRenderPass rawAoPass = VK_NULL_HANDLE;
    check(vkCreateRenderPass(gpu.dev, &aorpi, nullptr, &rawAoPass), "vkCreateRenderPass(ssao)");
    ao_pass = Unique<VkRenderPass>(rawAoPass, [dev = gpu.dev](VkRenderPass p) { vkDestroyRenderPass(dev, p, nullptr); });
}

void ScenePipelines::create_bloom_pass(const GpuContext& gpu) {
    VkAttachmentDescription blatt{};
    blatt.format = kHdr;
    blatt.samples = VK_SAMPLE_COUNT_1_BIT;
    blatt.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    blatt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    blatt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    blatt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    blatt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    blatt.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VkAttachmentReference blref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription blsubp{};
    blsubp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    blsubp.colorAttachmentCount = 1;
    blsubp.pColorAttachments = &blref;
    VkSubpassDependency bldep{};
    bldep.srcSubpass = 0;
    bldep.dstSubpass = VK_SUBPASS_EXTERNAL;
    bldep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    bldep.dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    bldep.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    bldep.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    VkRenderPassCreateInfo blrpi{};
    blrpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    blrpi.attachmentCount = 1;
    blrpi.pAttachments = &blatt;
    blrpi.subpassCount = 1;
    blrpi.pSubpasses = &blsubp;
    VkSubpassDependency bldeps[2] = {bldep, VkSubpassDependency{}};
    bldeps[1].srcSubpass = VK_SUBPASS_EXTERNAL;
    bldeps[1].dstSubpass = 0;
    bldeps[1].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    bldeps[1].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    bldeps[1].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    blrpi.dependencyCount = std::getenv("OMC_BLOOM_SYNC_OLD") ? 1u : 2u;
    blrpi.pDependencies = bldeps;
    VkRenderPass rawBlPass = VK_NULL_HANDLE;
    check(vkCreateRenderPass(gpu.dev, &blrpi, nullptr, &rawBlPass), "vkCreateRenderPass(bloom)");
    bloom_pass = Unique<VkRenderPass>(rawBlPass, [dev = gpu.dev](VkRenderPass p) { vkDestroyRenderPass(dev, p, nullptr); });
}

}
