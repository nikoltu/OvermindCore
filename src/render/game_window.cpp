#include "omc/core/frame_prof.hpp"
#include "omc/audio/mixer.hpp"
#include "omc/render/gamma_pass.hpp"
#include "omc/render/quality.hpp"
#include "omc/render/first_level.hpp"
#include "omc/render/frame_limit.hpp"
#include "omc/render/gpu_report.hpp"
#include "omc/render/window_control.hpp"
#include "omc/render/game_window.hpp"

#include "omc/platform/app_host.hpp"
#include "omc/platform/app_window.hpp"
#include "omc/platform/display_control.hpp"
#include "omc/platform/host_clock.hpp"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

#include "omc/casc/storage.hpp"
#include "omc/render/device.hpp"
#include "omc/render/overlay_pass.hpp"
#include "omc/render/pipeline_store.hpp"
#include "omc/render/look_trials.hpp"
#include "omc/render/pixel_ids.hpp"
#include "omc/render/scene.hpp"
#include "omc/render/scene_renderer.hpp"
#include "omc/render/surface_choice.hpp"
#include "omc/render/shared_pipelines.hpp"
#include "omc/render/texture_decode.hpp"
#include "omc/render/vk_helpers.hpp"
#include "omc/render/vk_raii.hpp"
#include "omc/render/wsi_device.hpp"
#include "omc/render/blur_pass.hpp"
#include "omc/render/menu_layer_pass.hpp"
#include "omc/render/offscreen.hpp"
#include "omc/render/queue_lock.hpp"
#include "omc/render/scene_kept.hpp"
#include "scene/upload_slices.hpp"

static const uint32_t kOverlayVertSpv[] =
#include "overlay.vert.spv.h"
    ;
static const uint32_t kOverlayFragSpv[] =
#include "overlay.frag.spv.h"
    ;

namespace omc::render {

namespace {

[[noreturn]] void unavailable(const char* what) {
    throw WindowUnavailable(std::string("run_game_window: ") + what);
}

using platform::FrameClock;

}

void set_os_cursor_hidden(bool hidden) { platform::host_hide_cursor(hidden); }

namespace {

struct DecodeGuard {
    ~DecodeGuard() {
        if (std::getenv("OMC_DECODE_DRAIN_OLD")) return;
        if (TextureDecodePool* pool = TextureDecodePool::existing()) pool->drain();
    }
};

struct OfferGuard {
    VkDevice dev;
    ~OfferGuard() {
        const std::lock_guard<std::mutex> nobody_draws(offscreen_mutex());
        MenuLayers& layers = menu_layers();
        if (layers.stop) layers.stop();
        layers.clear();
        layers.supported = layers.window = false;
        layers.news.taken = layers.news.wanted = false;
        layers.news.picture = nullptr;
        layers.cursor = MenuCursor{};
        if (Device::shared_is_adopted()) {
            device_idle(dev);
            release_scene_sessions();
        }
        release_layer_images();
        Device::withdraw_window_device();
    }
};

struct LostGuard {
    platform::AppWindow& window;
    ~LostGuard() { window.on_surface_lost(nullptr); }
};

struct DisplayGuard {
    platform::AppWindow& window;
    explicit DisplayGuard(platform::AppWindow& w) : window(w) { window.open_display(); }
    ~DisplayGuard() { window.close_display(); }
};

struct IdleGuard {
    VkDevice dev;
    ~IdleGuard() {
        if (dev != VK_NULL_HANDLE) device_idle(dev);
    }
};

struct InFlight {
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    Unique<VkSemaphore> acquired;
    Unique<VkFence> done;
};

enum class Turn { Go, Again, Stop };

struct GameWindow {
    const GameFrameFn& frame;
    const casc::Storage* const storage;
    uint32_t width, height;
    const std::string& texture_root;
    const uint32_t max_frames;
    const std::function<data::EnvLight()>& env_provider;
    const float shadow_clip;
    const std::function<const FogField*()>& fog_provider;
    static constexpr VkFormat kTexColor = VK_FORMAT_R8G8B8A8_UNORM;

    const std::unique_ptr<platform::AppWindow> window = open_window();
    platform::WindowInput& accum = window->input;
    uint32_t val_errors = 0;
    WsiDevice wsi = open_device();
    VkSurfaceKHR rawSurf = wsi.surface.get();
    VkPhysicalDevice pd = wsi.pd;
    uint32_t gfx = wsi.gfx_family;
    VkDevice dev = wsi.device.get();
    VkQueue queue = wsi.queue;
    OfferGuard offer_guard{offer_device()};
    SurfaceFacts facts;
    const VkSurfaceFormatKHR fmt = read_surface();
    const bool two_frames = max_frames == 0 && frames_in_flight() > 1;
    UploadSlices slices;
    SceneRenderer scene_renderer = SceneRenderer(pd, dev, queue, gfx, scaled_extent(width, render_quality().scale_pct),
                                                 scaled_extent(height, render_quality().scale_pct), fmt.format, storage, texture_root, tunables());
    FrameRing& frames = renderer_frames();
    FrameStage stage = FrameStage(pd, dev);
    bool first_present_marked = false;
    Unique<VkCommandPool> cmdPool = make_command_pool();
    VkCommandPool rawCmdPool = cmdPool.get();
    Unique<VkSampler> sampler = make_sampler();
    VkSampler rawSampler = sampler.get();
    Unique<VkRenderPass> renderPass = make_render_pass();
    VkRenderPass rawPass = renderPass.get();
    Unique<VkDescriptorSetLayout> ovlSetLayout = make_overlay_set_layout();
    VkDescriptorSetLayout rawOvlSetLayout = ovlSetLayout.get();
    Unique<VkPipelineLayout> ovlLayout = make_overlay_layout();
    VkPipelineLayout rawOvlLayout = ovlLayout.get();
    Unique<VkShaderModule> ovlVs = make_shader(dev, kOverlayVertSpv, sizeof(kOverlayVertSpv));
    Unique<VkShaderModule> ovlFs = make_shader(dev, kOverlayFragSpv, sizeof(kOverlayFragSpv));
    Unique<VkPipeline> ovlPipeline = make_overlay_pipeline();
    VkPipeline rawOvlPipeline = ovlPipeline.get();
    std::unique_ptr<MenuLayerPass> layer_pass = make_layer_pass();
    std::unique_ptr<BlurPass> blur_pass;
    std::unique_ptr<GammaPass> gamma_pass;
    bool swap_reads = false;
    Image ovlTex = make_image(pd, dev, kTexColor,
                              VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                              VK_IMAGE_ASPECT_COLOR_BIT, width, height);
    Buffer ovlStaging = make_overlay_staging();
    uint32_t ovl_w = width, ovl_h = height;
    std::vector<uint8_t> ovl_shown;
    std::unique_ptr<PixelShot> pixels;
    Unique<VkDescriptorPool> ovlPool = make_overlay_pool();
    VkDescriptorPool rawOvlPool = ovlPool.get();
    VkDescriptorSet ovlSet = make_overlay_set();
    std::array<InFlight, kMostFramesInFlight> flights = make_flights();
    Unique<VkSwapchainKHR> swapchain = Unique<VkSwapchainKHR>(VK_NULL_HANDLE, [dev = dev](VkSwapchainKHR s) {
        if (s) vkDestroySwapchainKHR(dev, s, nullptr); });
    std::vector<VkImage> swap_images;
    std::vector<Unique<VkImageView>> swap_views;
    std::vector<Unique<VkFramebuffer>> framebuffers, scene_frames;
    bool drawn_straight = false;
    std::vector<Unique<VkSemaphore>> submitSem;
    uint32_t nimg = 0;
    uint32_t sc_w = width, sc_h = height;
    uint32_t ui_w = width, ui_h = height;
    int applied_vsync = 1;
    const bool surface_lost_old = std::getenv("OMC_SURFACE_LOST_OLD") != nullptr;
    int surface_losses = 0;
    const bool device_results_old = std::getenv("OMC_DEVICE_RESULTS_OLD") != nullptr;
    const bool swapchain_made = first_swapchain();
    LostGuard lost_guard{watch_surface()};
    FrameClock frame_clock;
    FramePacer pacer;
    double heat_asked_ms = -1e9, screen_hz = 0.0;
    platform::WindowInput prev = accum;
    platform::HeldKeys held_keys;
    WindowResult result = first_result();
    std::vector<SceneInstance> scene;
    std::vector<uint8_t> overlay;
    uint64_t news_shown = 0;
    bool ovl_up = false;

    const std::vector<uint8_t>& canvas() const { return menu_layers().news.picture ? *menu_layers().news.picture : overlay; }
    Camera cam;
    bool running = true;
    DisplayGuard display_guard{*window};
    IdleGuard idle_guard{two_frames ? dev : VK_NULL_HANDLE};

    GameWindow(const GameFrameFn& frame_fn, const casc::Storage* from, uint32_t w, uint32_t h, const std::string& root, uint32_t most,
               const std::function<data::EnvLight()>& env, float clip, const std::function<const FogField*()>& fog)
        : frame(frame_fn), storage(from), width(w), height(h), texture_root(root), max_frames(most), env_provider(env), shadow_clip(clip), fog_provider(fog) {}

    std::unique_ptr<platform::AppWindow> open_window() const {
        std::string error;
        auto opened = platform::host_open_window(platform::WindowKind::Game, int(width), int(height), error);
        if (!opened) unavailable(error.c_str());
        return opened;
    }

    WsiDevice open_device() { return create_wsi_device(window->handle(), "run_game_window: ", &val_errors); }

    platform::AppWindow& watch_surface() {
        window->on_surface_lost([this] {
                drop_surface();
                save_pipelines();
                surface_losses = 0;
            });
        return *window;
    }

    VkDevice offer_device() {
        Device::offer_window_device(wsi.instance.get(), pd, dev, wsi.side_queue, gfx);
        menu_layers().supported = offscreen_on_window_device() && !menu_gpu_layers_old() && !scene_kept_old();
        menu_layers().window = true;
        return dev;
    }

    VkSurfaceFormatKHR read_surface() {
        {
            VkSurfaceCapabilitiesKHR caps0{};
            check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd, rawSurf, &caps0),
                  "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
            const VkExtent2D e0 = choose_extent(caps0, width, height);
            if (e0.width == 0 || e0.height == 0) unavailable("surface extent is zero (minimized)");
            width = e0.width;
            height = e0.height;
            facts.caps = caps0;
            facts.extent = e0;
        }
        uint32_t nfmt = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(pd, rawSurf, &nfmt, nullptr);
        if (nfmt == 0) unavailable("surface reports no formats");
        std::vector<VkSurfaceFormatKHR> fmts(nfmt);
        vkGetPhysicalDeviceSurfaceFormatsKHR(pd, rawSurf, &nfmt, fmts.data());
        const VkSurfaceFormatKHR fmt = choose_surface_format(fmts, std::getenv("OMC_SURFACE_FORMAT_OLD") != nullptr);
        {
            VkPhysicalDeviceProperties props{};
            vkGetPhysicalDeviceProperties(pd, &props);
            VkFormatProperties depth{};
            vkGetPhysicalDeviceFormatProperties(pd, VK_FORMAT_D32_SFLOAT, &depth);
            facts.format = fmt;
            facts.alpha = choose_composite_alpha(facts.caps.supportedCompositeAlpha, std::getenv("OMC_SURFACE_ALPHA_OLD") != nullptr);
            facts.stage_samplers = props.limits.maxPerStageDescriptorSamplers;
            facts.allocations = props.limits.maxMemoryAllocationCount;
            facts.depth_linear = (depth.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;
            std::fprintf(stderr, "%s\n", surface_line(facts).c_str());
            device_facts().kind.store(int(props.deviceType));
            device_facts().heap_mb.store(device_local_mb(pd));
            device_facts().fresh.store(true);
        }
        return fmt;
    }

    SceneRenderer::Tunables tunables() const {
        SceneRenderer::Tunables tun;
        tun.camera_fit_shadow = true;
        tun.shadow_clip = shadow_clip;
        tun.clear_color[0] = tun.clear_color[1] = tun.clear_color[2] = 0.0f;
        tun.gpu_timing = gpu_prof_switch() ? 1 : 3;
        tun.live_quality = true;
        tun.frames_in_flight = two_frames ? std::uint8_t(frames_in_flight()) : std::uint8_t(1);
        mem_mark("window: device + swapchain");
        return tun;
    }

    FrameRing& renderer_frames() {
        mem_mark("window: scene renderer");
        return scene_renderer.frames();
    }

    Unique<VkCommandPool> make_command_pool() const {
        VkCommandPoolCreateInfo cpi{};
        cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpi.queueFamilyIndex = gfx;
        VkCommandPool rawCmdPool = VK_NULL_HANDLE;
        check(vkCreateCommandPool(dev, &cpi, nullptr, &rawCmdPool), "vkCreateCommandPool");
        return Unique<VkCommandPool>(rawCmdPool, [dev = dev](VkCommandPool p) { vkDestroyCommandPool(dev, p, nullptr); });
    }

    Unique<VkSampler> make_sampler() const {
        VkSamplerCreateInfo smi{};
        smi.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        smi.magFilter = smi.minFilter = VK_FILTER_LINEAR;
        smi.addressModeU = smi.addressModeV = smi.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
        smi.maxLod = 1.0f;
        VkSampler rawSampler = VK_NULL_HANDLE;
        check(vkCreateSampler(dev, &smi, nullptr, &rawSampler), "vkCreateSampler");
        return Unique<VkSampler>(rawSampler, [dev = dev](VkSampler s) { vkDestroySampler(dev, s, nullptr); });
    }

    Unique<VkRenderPass> make_render_pass() const {
        VkAttachmentDescription att{};
        att.format = fmt.format;
        att.samples = VK_SAMPLE_COUNT_1_BIT;
        att.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        att.initialLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        att.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription subp{};
        subp.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        subp.colorAttachmentCount = 1;
        subp.pColorAttachments = &colorRef;
        VkSubpassDependency dep{};
        dep.srcSubpass = VK_SUBPASS_EXTERNAL;
        dep.dstSubpass = 0;
        dep.srcStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        VkRenderPassCreateInfo rpi{};
        rpi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
        rpi.attachmentCount = 1;
        rpi.pAttachments = &att;
        rpi.subpassCount = 1;
        rpi.pSubpasses = &subp;
        rpi.dependencyCount = 1;
        rpi.pDependencies = &dep;
        VkRenderPass rawPass = VK_NULL_HANDLE;
        check(vkCreateRenderPass(dev, &rpi, nullptr, &rawPass), "vkCreateRenderPass");
        return Unique<VkRenderPass>(rawPass, [dev = dev](VkRenderPass p) { vkDestroyRenderPass(dev, p, nullptr); });
    }

    Unique<VkDescriptorSetLayout> make_overlay_set_layout() const {
        VkDescriptorSetLayoutBinding ovlB{};
        ovlB.binding = 0;
        ovlB.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        ovlB.descriptorCount = 1;
        ovlB.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
        VkDescriptorSetLayoutCreateInfo ovlLi{};
        ovlLi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        ovlLi.bindingCount = 1;
        ovlLi.pBindings = &ovlB;
        VkDescriptorSetLayout rawOvlSetLayout = VK_NULL_HANDLE;
        check(vkCreateDescriptorSetLayout(dev, &ovlLi, nullptr, &rawOvlSetLayout), "vkCreateDescriptorSetLayout(overlay)");
        return Unique<VkDescriptorSetLayout>(rawOvlSetLayout, [dev = dev](VkDescriptorSetLayout l) { vkDestroyDescriptorSetLayout(dev, l, nullptr); });
    }

    Unique<VkPipelineLayout> make_overlay_layout() const {
        VkPipelineLayoutCreateInfo ovlPli{};
        ovlPli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        ovlPli.setLayoutCount = 1;
        ovlPli.pSetLayouts = &rawOvlSetLayout;
        VkPipelineLayout rawOvlLayout = VK_NULL_HANDLE;
        check(vkCreatePipelineLayout(dev, &ovlPli, nullptr, &rawOvlLayout), "vkCreatePipelineLayout(overlay)");
        return Unique<VkPipelineLayout>(rawOvlLayout, [dev = dev](VkPipelineLayout l) { vkDestroyPipelineLayout(dev, l, nullptr); });
    }

    Unique<VkPipeline> make_overlay_pipeline() const {
        VkPipelineInputAssemblyStateCreateInfo ia{};
        ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vps{};
        vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        vps.viewportCount = 1;
        vps.scissorCount = 1;
        VkDynamicState dynStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo dyn{};
        dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dyn.dynamicStateCount = 2;
        dyn.pDynamicStates = dynStates;
        VkPipelineRasterizationStateCreateInfo rs{};
        rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{};
        ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineShaderStageCreateInfo ovlStages[2]{};
        ovlStages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ovlStages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
        ovlStages[0].module = ovlVs.get();
        ovlStages[0].pName = "main";
        ovlStages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        ovlStages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        ovlStages[1].module = ovlFs.get();
        ovlStages[1].pName = "main";
        VkPipelineVertexInputStateCreateInfo ovlVin =
            vk_init<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
        VkPipelineDepthStencilStateCreateInfo ovlDss{};
        ovlDss.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        ovlDss.depthTestEnable = VK_FALSE;
        ovlDss.depthWriteEnable = VK_FALSE;
        VkPipelineColorBlendAttachmentState ovlCba{};
        ovlCba.blendEnable = VK_TRUE;
        ovlCba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        ovlCba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        ovlCba.colorBlendOp = VK_BLEND_OP_ADD;
        ovlCba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        ovlCba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        ovlCba.alphaBlendOp = VK_BLEND_OP_ADD;
        ovlCba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        VkPipelineColorBlendStateCreateInfo ovlCb{};
        ovlCb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        ovlCb.attachmentCount = 1;
        ovlCb.pAttachments = &ovlCba;
        VkGraphicsPipelineCreateInfo ovlGpi{};
        ovlGpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        ovlGpi.stageCount = 2;
        ovlGpi.pStages = ovlStages;
        ovlGpi.pVertexInputState = &ovlVin;
        ovlGpi.pInputAssemblyState = &ia;
        ovlGpi.pViewportState = &vps;
        ovlGpi.pRasterizationState = &rs;
        ovlGpi.pMultisampleState = &ms;
        ovlGpi.pDepthStencilState = &ovlDss;
        ovlGpi.pColorBlendState = &ovlCb;
        ovlGpi.pDynamicState = &dyn;
        ovlGpi.layout = rawOvlLayout;
        ovlGpi.renderPass = rawPass;
        return SharedPipelines::of(dev, pd)->create(ovlGpi, "vkCreateGraphicsPipelines(overlay)");
    }

    std::unique_ptr<MenuLayerPass> make_layer_pass() {
        std::unique_ptr<MenuLayerPass> layer_pass;
        if (menu_layers().supported) layer_pass = std::make_unique<MenuLayerPass>(pd, dev, rawPass, frames, two_frames ? &stage : nullptr);
        return layer_pass;
    }

    Buffer make_overlay_staging() const {
        Buffer ovlStaging;
        if (!two_frames) ovlStaging = make_buffer(pd, dev, VkDeviceSize(width) * height * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, nullptr);
        return ovlStaging;
    }

    Unique<VkDescriptorPool> make_overlay_pool() const {
        VkDescriptorPoolSize ovlPsz{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
        VkDescriptorPoolCreateInfo ovlDpi{};
        ovlDpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        ovlDpi.maxSets = 1;
        ovlDpi.poolSizeCount = 1;
        ovlDpi.pPoolSizes = &ovlPsz;
        VkDescriptorPool rawOvlPool = VK_NULL_HANDLE;
        check(vkCreateDescriptorPool(dev, &ovlDpi, nullptr, &rawOvlPool), "vkCreateDescriptorPool(overlay)");
        return Unique<VkDescriptorPool>(rawOvlPool, [dev = dev](VkDescriptorPool p) { vkDestroyDescriptorPool(dev, p, nullptr); });
    }

    VkDescriptorSet make_overlay_set() const {
        VkDescriptorSet ovlSet = VK_NULL_HANDLE;
        VkDescriptorSetAllocateInfo dsa{};
        dsa.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        dsa.descriptorPool = rawOvlPool;
        dsa.descriptorSetCount = 1;
        dsa.pSetLayouts = &rawOvlSetLayout;
        check(vkAllocateDescriptorSets(dev, &dsa, &ovlSet), "vkAllocateDescriptorSets(overlay)");
        VkDescriptorImageInfo dii{rawSampler, ovlTex.view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{};
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = ovlSet;
        w.dstBinding = 0;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w.pImageInfo = &dii;
        vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
        return ovlSet;
    }

    std::array<InFlight, kMostFramesInFlight> make_flights() {
        VkCommandBufferAllocateInfo cbi{};
        cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cbi.commandPool = rawCmdPool;
        cbi.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbi.commandBufferCount = 1;
        VkSemaphoreCreateInfo semi{};
        semi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        VkFenceCreateInfo fi{};
        fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        std::array<InFlight, kMostFramesInFlight> flights;
        for (std::size_t i = 0; i < frames.count(); ++i) {
            check(vkAllocateCommandBuffers(dev, &cbi, &flights[i].cmd), "vkAllocateCommandBuffers");
            VkSemaphore aRaw = VK_NULL_HANDLE;
            check(vkCreateSemaphore(dev, &semi, nullptr, &aRaw), "vkCreateSemaphore(acquire)");
            flights[i].acquired = Unique<VkSemaphore>(aRaw, [dev = dev](VkSemaphore s) { vkDestroySemaphore(dev, s, nullptr); });
            VkFence fRaw = VK_NULL_HANDLE;
            check(vkCreateFence(dev, &fi, nullptr, &fRaw), "vkCreateFence");
            flights[i].done = Unique<VkFence>(fRaw, [dev = dev](VkFence x) { vkDestroyFence(dev, x, nullptr); });
        }
        return flights;
    }

    void check_device(VkResult r, const char* what) const {
        if (!device_results_old) check(r, what);
    }

    void drop_surface() {
        device_idle(dev);
        frames.idle();
        framebuffers.clear();
        scene_frames.clear();
        swap_views.clear();
        submitSem.clear();
        swap_images.clear();
        swapchain.reset();
        wsi.surface.reset();
        rawSurf = VK_NULL_HANDLE;
    }

    bool surface_was_lost(VkResult r) {
        if (surface_lost_old || !surface_failed(r)) return false;
        if (++surface_losses > kSurfaceTries) unavailable("the surface was lost and could not be made again");
        std::fprintf(stderr, "[render] surface lost (%d), making a new one\n", int(r));
        drop_surface();
        return true;
    }

    void swapchain_images(VkSwapchainKHR rawSwap, VkExtent2D extent) {
        VkSemaphoreCreateInfo semi{};
        semi.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        uint32_t n = 0;
        check_device(vkGetSwapchainImagesKHR(dev, rawSwap, &n, nullptr), "vkGetSwapchainImagesKHR");
        swap_images.resize(n);
        check_device(vkGetSwapchainImagesKHR(dev, rawSwap, &n, swap_images.data()), "vkGetSwapchainImagesKHR");
        nimg = n;

        swap_views.resize(nimg);
        framebuffers.resize(nimg);
        submitSem.resize(nimg);
        for (uint32_t i = 0; i < nimg; ++i) {
            VkImageViewCreateInfo vi{};
            vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            vi.image = swap_images[i];
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = fmt.format;
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            VkImageView rawv = VK_NULL_HANDLE;
            check(vkCreateImageView(dev, &vi, nullptr, &rawv), "vkCreateImageView(swapchain)");
            swap_views[i] = Unique<VkImageView>(rawv, [dev = dev](VkImageView v) { vkDestroyImageView(dev, v, nullptr); });
            VkImageView fbView = rawv;
            VkFramebufferCreateInfo fbi{};
            fbi.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            fbi.renderPass = rawPass;
            fbi.attachmentCount = 1;
            fbi.pAttachments = &fbView;
            fbi.width = extent.width;
            fbi.height = extent.height;
            fbi.layers = 1;
            VkFramebuffer rawFb = VK_NULL_HANDLE;
            check(vkCreateFramebuffer(dev, &fbi, nullptr, &rawFb), "vkCreateFramebuffer");
            framebuffers[i] = Unique<VkFramebuffer>(rawFb, [dev = dev](VkFramebuffer f) { vkDestroyFramebuffer(dev, f, nullptr); });
            VkSemaphore sRaw = VK_NULL_HANDLE;
            check(vkCreateSemaphore(dev, &semi, nullptr, &sRaw), "vkCreateSemaphore(submit)");
            submitSem[i] = Unique<VkSemaphore>(sRaw, [dev = dev](VkSemaphore s) { vkDestroySemaphore(dev, s, nullptr); });
        }
    }

    void overlay_size() {
        overlay_extent(sc_w, sc_h, ui_w, ui_h);
        if (ui_w != ovl_w || ui_h != ovl_h) {
            ovl_w = ui_w;
            ovl_h = ui_h;
            ovlTex = make_image(pd, dev, kTexColor, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                VK_IMAGE_ASPECT_COLOR_BIT, ui_w, ui_h);
            if (!two_frames) ovlStaging = make_buffer(pd, dev, VkDeviceSize(ui_w) * ui_h * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, nullptr);
            ovl_shown.clear();
            ovl_up = false;
            VkDescriptorImageInfo odii{rawSampler, ovlTex.view.get(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet ow{};
            ow.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            ow.dstSet = ovlSet;
            ow.dstBinding = 0;
            ow.descriptorCount = 1;
            ow.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            ow.pImageInfo = &odii;
            vkUpdateDescriptorSets(dev, 1, &ow, 0, nullptr);
        }
    }

    bool recreate_swapchain() {
        device_idle(dev);
        frames.idle();
        VkSurfaceCapabilitiesKHR caps{};
        const VkResult caps_got = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd, rawSurf, &caps);
        if (surface_was_lost(caps_got)) return false;
        check(caps_got, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR(recreate)");
        const VkExtent2D extent = choose_extent(caps, sc_w, sc_h);
        if (extent.width == 0 || extent.height == 0) return false;

        framebuffers.clear();
        scene_frames.clear();
        swap_views.clear();
        submitSem.clear();
        swap_images.clear();
        VkSwapchainKHR old = swapchain.get();

        VkSwapchainCreateInfoKHR sci{};
        sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
        sci.surface = rawSurf;
        sci.minImageCount = choose_image_count(caps);
        sci.imageFormat = fmt.format;
        sci.imageColorSpace = fmt.colorSpace;
        sci.imageExtent = extent;
        sci.imageArrayLayers = 1;
        sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        if (pixel_ids_path() || ui::layout_blur_on()) sci.imageUsage |= caps.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
        swap_reads = (sci.imageUsage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT) != 0;
        window_control().gamma_works.store(swap_reads);
        sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
        sci.preTransform = choose_transform(caps);
        sci.compositeAlpha = choose_composite_alpha(caps.supportedCompositeAlpha, std::getenv("OMC_SURFACE_ALPHA_OLD") != nullptr);
        {
            uint32_t pm_n = 0;
            vkGetPhysicalDeviceSurfacePresentModesKHR(pd, rawSurf, &pm_n, nullptr);
            std::vector<VkPresentModeKHR> pms(pm_n);
            if (pm_n) vkGetPhysicalDeviceSurfacePresentModesKHR(pd, rawSurf, &pm_n, pms.data());
            bool has_mailbox = false, has_immediate = false;
            for (VkPresentModeKHR pm : pms) {
                if (pm == VK_PRESENT_MODE_MAILBOX_KHR) has_mailbox = true;
                if (pm == VK_PRESENT_MODE_IMMEDIATE_KHR) has_immediate = true;
            }
            applied_vsync = window_control().vsync.load();
            const PresentChoice pc = choose_present_mode(applied_vsync != 0, has_mailbox, has_immediate);
            sci.presentMode = pc == PresentChoice::Immediate ? VK_PRESENT_MODE_IMMEDIATE_KHR
                              : pc == PresentChoice::Mailbox ? VK_PRESENT_MODE_MAILBOX_KHR
                                                             : VK_PRESENT_MODE_FIFO_KHR;
        }
        sci.clipped = VK_TRUE;
        sci.oldSwapchain = old;
        VkSwapchainKHR rawSwap = VK_NULL_HANDLE;
        const VkResult made = vkCreateSwapchainKHR(dev, &sci, nullptr, &rawSwap);
        if (surface_was_lost(made)) return false;
        if (made != VK_SUCCESS) unavailable("vkCreateSwapchainKHR failed");
        swapchain = Unique<VkSwapchainKHR>(rawSwap, [dev = dev](VkSwapchainKHR s) {
            if (s) vkDestroySwapchainKHR(dev, s, nullptr); });
        swapchain_images(rawSwap, extent);
        sc_w = extent.width;
        sc_h = extent.height;
        scene_renderer.resize(scaled_extent(sc_w, render_quality().scale_pct), scaled_extent(sc_h, render_quality().scale_pct));
        scene_frames.resize(swap_views.size());
        overlay_size();
        return true;
    }

    bool first_swapchain() {
        if (!recreate_swapchain()) unavailable(rawSurf == VK_NULL_HANDLE ? "the surface was lost at the start" : "surface extent is zero (minimized)");
        return true;
    }

    WindowResult first_result() const {
        WindowResult result;
        result.created = true;
        result.width = width;
        result.height = height;
        result.validation_active = bool(wsi.messenger);
        return result;
    }

    void wait_frame(const VkFence& raw_fence) {
        OMC_PROF_SCOPE_LIVE("fence_wait", Wait);
        check_device(vkWaitForFences(dev, 1, &raw_fence, VK_TRUE, UINT64_MAX), "vkWaitForFences");
        frames.started();
    }

    Turn take_messages() {
        window->pump();
        audio::house_sound().front.store(accum.active && !accum.minimized);
        if (accum.quit) running = false;
        if (!window->ready()) {
            if (!running) return Turn::Stop;
            frame_clock.reset();
            frame_live().restart();
            return Turn::Again;
        }
        window->after_pump();
        return Turn::Go;
    }

    Turn new_surface() {
        if (surface_losses > 1) platform::host_sleep_ms(50);
        VkInstance raw_inst = wsi.instance.get();
        rawSurf = platform::host_create_surface(raw_inst, window->handle());
        if (rawSurf == VK_NULL_HANDLE) {
            if (surface_was_lost(VK_ERROR_SURFACE_LOST_KHR)) return Turn::Again;
            unavailable("surface re-creation failed");
        }
        wsi.surface = Unique<VkSurfaceKHR>(rawSurf, [raw_inst](VkSurfaceKHR s) { vkDestroySurfaceKHR(raw_inst, s, nullptr); });
        if (!recreate_swapchain()) { platform::host_sleep_ms(10); return Turn::Again; }
        return Turn::Go;
    }

    Turn window_changes() {
        if (window->change_mode(window_control().mode.load())) accum.resized = true;
        if (window->traits().vsync_live && !accum.minimized && window_control().vsync.load() != applied_vsync) {
            if (!recreate_swapchain()) { platform::host_sleep_ms(10); return Turn::Again; }
        }
        return Turn::Go;
    }

    Turn surface_changes() {
        VkSurfaceCapabilitiesKHR cur_caps{};
        const VkResult cur_got = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(pd, rawSurf, &cur_caps);
        if (surface_was_lost(cur_got)) return Turn::Again;
        check_device(cur_got, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
        VkExtent2D cur_ext = cur_caps.currentExtent;
        const bool zero_surface =
            (cur_ext.width == 0 || cur_ext.height == 0) && cur_ext.width != 0xFFFFFFFFu;
        if (accum.minimized || zero_surface) {
            if (!running) return Turn::Stop;
            platform::host_sleep_ms(10);
            frame_clock.reset();
            frame_live().restart();
            return Turn::Again;
        }

        if (swapchain.get() == VK_NULL_HANDLE || accum.resized ||
            (cur_ext.width != 0xFFFFFFFFu && (cur_ext.width != sc_w || cur_ext.height != sc_h))) {
            accum.resized = false;
            if (!recreate_swapchain()) { platform::host_sleep_ms(10); return Turn::Again; }
        }
        return Turn::Go;
    }

    void mouse_scale(float& msx, float& msy) const {
        int cw = 0, ch = 0;
        if (!window->client_size(cw, ch)) return;
        if (cw > 0) msx = float(ui_w) / float(cw);
        if (ch > 0) msy = float(ui_h) / float(ch);
    }

    InputState take_input(float msx, float msy) {
        InputState in;
        in.view_w = ui_w;
        in.view_h = ui_h;
        in.mouse_x = accum.mouse_x * msx;
        in.mouse_y = accum.mouse_y * msy;
        in.mouse_dx = (accum.mouse_x - prev.mouse_x) * msx;
        in.mouse_dy = (accum.mouse_y - prev.mouse_y) * msy;
        in.wheel = accum.wheel;
        in.left_down = accum.left;
        in.left_pressed = accum.left && !prev.left;
        in.left_released = !accum.left && prev.left;
        in.right_down = accum.right;
        in.right_pressed = accum.right && !prev.right;
        in.right_released = !accum.right && prev.right;
        in.middle_down = accum.middle;
        for (int k = 0; k < 2; ++k) in.side_down[k] = accum.side[k];
        in.shift = accum.shift;
        in.key_pan_left = accum.pan_left;
        in.key_pan_right = accum.pan_right;
        in.key_pan_up = accum.pan_up;
        in.key_pan_down = accum.pan_down;
        in.key_orbit_left = accum.orbit_left;
        in.key_orbit_right = accum.orbit_right;
        in.key_train = accum.train;
        in.key_build = accum.build;
        in.key_debug = accum.debug;
        in.key_hold = accum.hold;
        in.key_stop = accum.stop;
        in.key_patrol = accum.patrol;
        in.key_ctrl = accum.ctrl;
        for (int d = 0; d < 10; ++d) in.key_num[d] = accum.num[d];
        in.key_char = accum.key_char;
        in.key_again.swap(accum.key_again);
        accum.key_again.clear();
        in.key_tokens.swap(accum.key_tokens);
        held_keys.follow(accum.key_moves, accum.active && !accum.minimized);
        in.key_moves.swap(accum.key_moves);
        accum.key_moves.clear();
        in.key_alt = accum.alt;
        in.text.swap(accum.text);
        accum.text.clear();
        in.quit = accum.quit || accum.esc;
        prev = accum;
        accum.wheel = 0;
        accum.esc = false;
        accum.key_char = 0;
        accum.key_tokens.clear();
        return in;
    }

    using Draws = std::vector<const SceneInstance*>;

    void find_draws(Draws& live, Draws& emitting, Draws& light_only, std::vector<SceneRenderer::ParticleVertex>& pverts, std::vector<SceneRenderer::ParticleGroup>& pgroups) {
        for (const SceneInstance& s : scene)
            if (s.model && s.model->vertex_count && !s.model->indices.empty()) live.push_back(&s);

        std::unordered_map<const formats::Model*, bool> model_ready;
        slices.begin();
        auto ready_to_draw = [&](const formats::Model* m, std::uint64_t version) {
            if (!world_async_loads() || !storage || result.frames_presented == 0 || scene_renderer.has_mesh(m)) return true;
            auto it = model_ready.find(m);
            if (it != model_ready.end()) return it->second;
            const bool r = slices.shown(scene_renderer, *m, version, storage, texture_root);
            model_ready.emplace(m, r);
            return r;
        };
        if (world_async_loads() && storage && result.frames_presented) slices.serve_awaited(scene_renderer, storage, texture_root);
        live.erase(std::remove_if(live.begin(), live.end(), [&](const SceneInstance* s) { return !ready_to_draw(s->model, s->mesh_version); }), live.end());
        {
            std::size_t waiting = 0;
            for (const auto& kv : model_ready) waiting += kv.second ? 0 : 1;
            frame_prof_count("world.models_waiting", double(waiting));
        }
        for (const SceneInstance& s : scene)
            if (s.model && !(s.model->vertex_count && !s.model->indices.empty()) && !s.model->lights.empty()) light_only.push_back(&s);
        { OMC_PROF_SCOPE("prepare"); scene_renderer.prepare(live, &light_only); }
        if (result.frames_presented == 0) mem_mark("first frame: world meshes + textures (prepare)");
        emitting = live;
        for (const SceneInstance& s : scene)
            if (s.model && !(s.model->vertex_count && !s.model->indices.empty()) &&
                (!s.model->particles.empty() || !s.model->ribbons.empty()) && ready_to_draw(s.model, s.mesh_version))
                emitting.push_back(&s);
        { OMC_PROF_SCOPE("particles"); build_particles(scene_renderer, emitting, cam, pverts, pgroups); }
        frame_prof_count("instances", double(scene.size()));
    }

    void record_scene(VkCommandBuffer cmd, uint32_t idx, bool covered, const Draws& live, const std::vector<SceneRenderer::ParticleVertex>& pverts,
                      const std::vector<SceneRenderer::ParticleGroup>& pgroups) {
        const bool same_size = scene_renderer.width() == sc_w && scene_renderer.height() == sc_h;
        if (same_size && !scene_frames[idx]) scene_frames[idx] = scene_renderer.window_frame(swap_views[idx].get(), sc_w, sc_h);
        const bool straight = !covered && same_size && scene_frames[idx];
        drawn_straight = straight;
        if (!covered) {
            if (straight) scene_renderer.show_in({scene_frames[idx].get(), swap_images[idx]});
            scene_renderer.record(cmd, live, cam, pverts, pgroups);
            scene_renderer.show_in({});
            scene_renderer.gpu_timer().scene_done(cmd);
        }
        frame_live().drawn = int(scene_renderer.lit_drawn());
        frame_live().width = sc_w;
        frame_live().height = sc_h;
        frame_prof_count("window.copies", covered || straight ? 0.0 : 1.0);
        if (straight) return;

        VkImageMemoryBarrier lb{};
        lb.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        lb.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        lb.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        lb.srcQueueFamilyIndex = lb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        lb.image = scene_renderer.ldr_image();
        lb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        lb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        lb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        if (!covered)
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &lb);

        VkImageMemoryBarrier sb{};
        sb.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        sb.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        sb.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        sb.srcQueueFamilyIndex = sb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        sb.image = swap_images[idx];
        sb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        sb.srcAccessMask = 0;
        sb.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &sb);

        VkImageBlit bl{};
        bl.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        bl.srcOffsets[0] = {0, 0, 0};
        bl.srcOffsets[1] = {int32_t(scene_renderer.width()), int32_t(scene_renderer.height()), 1};
        bl.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        bl.dstOffsets[0] = {0, 0, 0};
        bl.dstOffsets[1] = {int32_t(sc_w), int32_t(sc_h), 1};
        if (!covered) {
            vkCmdBlitImage(cmd, scene_renderer.ldr_image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           swap_images[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl, VK_FILTER_LINEAR);
            scene_renderer.gpu_timer().mark(cmd, "gpu.blit");
        }
    }

    std::vector<ui::BlurArea> blur_areas() {
        if (ui::blur_sheet().empty() || !swap_reads || !blur_format_ok(pd, fmt.format)) return {};
        if (!blur_pass) blur_pass = std::make_unique<BlurPass>(pd, dev, fmt.format, frames);
        return ui::blur_sheet().areas();
    }

    void picture_back(VkCommandBuffer cmd, uint32_t idx) const {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = swap_images[idx];
        b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
    }

    void record_overlay(VkCommandBuffer cmd, uint32_t idx, bool has_overlay) {
        if (layer_pass) {
            OMC_PROF_SCOPE("layers.upload");
            layer_pass->upload(cmd, menu_layers());
        }
        if (has_overlay && !menu_layers().news.stays) {
            OMC_PROF_SCOPE("ovl.upload");
            const CanvasNews& news = menu_layers().news;
            const std::vector<ui::PaintRect>* only = news.picture && news.from && news.from == news_shown ? &news.rects : nullptr;
            news_shown = news.picture ? news.serial : 0;
            if (two_frames)
                record_overlay_upload(cmd, stage, ovlTex.img.get(), ovl_shown, canvas(), ui_w, ui_h, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, only);
            else
                record_overlay_upload(dev, cmd, ovlStaging.mem.get(), ovlStaging.buf.get(), ovlTex.img.get(), ovl_shown, canvas(), ui_w, ui_h,
                                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, only);
        }

        const std::vector<ui::BlurArea> blurred = blur_areas();
        VkRenderPassBeginInfo rbi{};

        rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rbi.renderPass = rawPass;
        rbi.framebuffer = framebuffers[idx].get();
        rbi.renderArea = {{0, 0}, {sc_w, sc_h}};
        rbi.clearValueCount = 0;
        rbi.pClearValues = nullptr;
        if (!blurred.empty()) {
            if (layer_pass && menu_layers().on) {
                vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
                layer_pass->draw(cmd, menu_layers(), sc_w, sc_h, LayerPart::Behind);
                vkCmdEndRenderPass(cmd);
                picture_back(cmd, idx);
            }
            blur_pass->record(cmd, swap_images[idx], sc_w, sc_h, blurred);
        }
        vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
        if (layer_pass) layer_pass->draw(cmd, menu_layers(), sc_w, sc_h, blurred.empty() ? LayerPart::All : LayerPart::Front);
        if (has_overlay) {
        VkViewport ovp{0, 0, float(sc_w), float(sc_h), 0, 1};
        VkRect2D oscis{{0, 0}, {sc_w, sc_h}};
        vkCmdSetViewport(cmd, 0, 1, &ovp);
        vkCmdSetScissor(cmd, 0, 1, &oscis);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, rawOvlPipeline);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, rawOvlLayout, 0, 1, &ovlSet, 0, nullptr);
        vkCmdDraw(cmd, 3, 1, 0, 0);
        }
        if (layer_pass) layer_pass->draw_cursor(cmd, menu_layers(), sc_w, sc_h);
        vkCmdEndRenderPass(cmd);
    }

    void record_gamma(VkCommandBuffer cmd, uint32_t idx, float power) {
        if (!gamma_pass) gamma_pass = std::make_unique<GammaPass>(pd, dev, fmt.format, rawPass, frames);
        picture_back(cmd, idx);
        gamma_pass->copy(cmd, swap_images[idx], sc_w, sc_h);
        VkRenderPassBeginInfo rbi{};
        rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rbi.renderPass = rawPass;
        rbi.framebuffer = framebuffers[idx].get();
        rbi.renderArea = {{0, 0}, {sc_w, sc_h}};
        vkCmdBeginRenderPass(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);
        gamma_pass->draw(cmd, power);
        vkCmdEndRenderPass(cmd);
    }

    void record_plain_end(VkCommandBuffer cmd, uint32_t idx) const {
        VkImageMemoryBarrier pb{};
        pb.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        pb.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        pb.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        pb.srcQueueFamilyIndex = pb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        pb.image = swap_images[idx];
        pb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        pb.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        pb.dstAccessMask = 0;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &pb);
    }

    void record(VkCommandBuffer cmd, uint32_t idx, bool has_overlay, const Draws& live, const Draws& emitting, const std::vector<SceneRenderer::ParticleVertex>& pverts,
                const std::vector<SceneRenderer::ParticleGroup>& pgroups) {
        check(vkResetCommandBuffer(cmd, 0), "vkResetCommandBuffer");
        if (two_frames) stage.begin(frames.slot());
        VkCommandBufferBeginInfo bbi{};
        bbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        check(vkBeginCommandBuffer(cmd, &bbi), "vkBeginCommandBuffer");

        const bool has_layers = layer_pass && menu_layers().on;
        const bool under_window = has_overlay && menu_layers().canvas_covers && !room_under_window_old() && !pixel_ids_asked();
        const bool covered = under_window || (has_layers && menu_layers().back && live.empty() && emitting.empty());
        if (covered && scene_renderer.gpu_timer().grouped()) scene_renderer.gpu_timer().begin(cmd);
        if (pixel_ids_asked()) pixels = std::make_unique<PixelShot>();
        pixel_shot() = pixels.get();
        record_scene(cmd, idx, covered, live, pverts, pgroups);
        pixel_shot() = nullptr;
        const float power = swap_reads ? window_control().gamma.load() : 1.0f;
        if (has_overlay || has_layers || (layer_pass && menu_layers().cursor.on) || power != 1.0f) record_overlay(cmd, idx, has_overlay);
        else record_plain_end(cmd, idx);
        if (power != 1.0f) record_gamma(cmd, idx, power);
        if (pixels) copy_shown(pd, dev, cmd, swap_images[idx], fmt.format, sc_w, sc_h, *pixels);
        scene_renderer.gpu_timer().mark(cmd, "gpu.hud");
        check(vkEndCommandBuffer(cmd), "vkEndCommandBuffer");
    }

    void write_pixels() {
        check(queue_drain(dev, queue), "vkQueueWaitIdle(pixel ids)");
        const MenuLayers& l = menu_layers();
        std::vector<PixelCover> covers;
        if (l.on)
            for (const std::vector<std::uint8_t>& c : l.canvas) covers.push_back({&c, l.w, l.h});
        covers.push_back({&canvas(), ui_w, ui_h});
        write_pixel_ids(dev, *pixels, shown_rgba(dev, *pixels), sc_w, sc_h, covers);
        pixels.reset();
    }

    void submit(const InFlight& flight, VkFence raw_fence, VkCommandBuffer cmd, uint32_t idx, VkSwapchainKHR cur_swap, std::chrono::steady_clock::time_point input_taken) {
        VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_TRANSFER_BIT | (drawn_straight ? VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT : 0);
        VkSemaphore waitSem = flight.acquired.get(), sigSem = submitSem[idx].get();
        VkSubmitInfo si{};
        si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &waitSem;
        si.pWaitDstStageMask = &wait_stage;
        si.commandBufferCount = 1;
        si.pCommandBuffers = &cmd;
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &sigSem;
        check(queue_submit(queue, 1, &si, raw_fence), "vkQueueSubmit");
        frames.submitted();
        if (pixels) write_pixels();

        VkPresentInfoKHR ppi{};

        ppi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        ppi.waitSemaphoreCount = 1;
        ppi.pWaitSemaphores = &sigSem;
        ppi.swapchainCount = 1;
        ppi.pSwapchains = &cur_swap;
        ppi.pImageIndices = &idx;
        VkResult pr = VK_SUCCESS;
        { OMC_PROF_SCOPE_LIVE("present", Wait); pr = queue_present(queue, &ppi); }
        frame_live().add(LiveSlot::Input, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - input_taken).count());
        if (pr == VK_SUCCESS || pr == VK_SUBOPTIMAL_KHR) {
            ++result.frames_presented;
            surface_losses = 0;
        }
        if (result.frames_presented == 1 && !first_present_marked) {
            first_present_marked = true;
            mem_mark("first frame: record + submit + present");
        }
        frame_prof_tick();
        if (pr == VK_SUBOPTIMAL_KHR && window->traits().keep_suboptimal) pr = VK_SUCCESS;
        if (surface_was_lost(pr)) return;
        if (pr == VK_ERROR_OUT_OF_DATE_KHR || pr == VK_SUBOPTIMAL_KHR || accum.resized) {
            accum.resized = false;
            recreate_swapchain();
        } else if (pr != VK_SUCCESS) {
            recreate_swapchain();
        }

        if (max_frames && result.frames_presented >= max_frames) running = false;
    }

    bool draw_frame(const InFlight& flight, VkFence raw_fence, VkCommandBuffer cmd, bool has_overlay, std::chrono::steady_clock::time_point input_taken) {
        OMC_PROF_SCOPE("submit_half");
        scene_renderer.resize(scaled_extent(sc_w, render_quality().scale_pct), scaled_extent(sc_h, render_quality().scale_pct));
        if (fog_provider) {
            const FogField* f = fog_provider();
            scene_renderer.set_fog(f ? *f : FogField{});
        }

        if (!running && result.frames_presented == 0 && max_frames == 0) return false;

        Draws live, light_only, emitting;
        std::vector<SceneRenderer::ParticleVertex> pverts;
        std::vector<SceneRenderer::ParticleGroup> pgroups;
        find_draws(live, emitting, light_only, pverts, pgroups);
        if (look_trials_asked() && !live.empty()) {
            const data::EnvLight env = env_provider ? env_provider() : data::EnvLight{};
            draw_look_trials({pd, dev, queue, gfx}, scene_renderer, {live, cam, pverts, pgroups, env_provider ? &env : nullptr});
        }

        VkSwapchainKHR cur_swap = swapchain.get();
        uint32_t idx = 0;
        VkResult ar = VK_SUCCESS;
        { OMC_PROF_SCOPE_LIVE("acquire", Wait); ar = vkAcquireNextImageKHR(dev, cur_swap, UINT64_MAX, flight.acquired.get(), VK_NULL_HANDLE, &idx); }
        if (surface_was_lost(ar)) return true;
        if (ar == VK_ERROR_OUT_OF_DATE_KHR) {
            recreate_swapchain();
            return true;
        }
        if (ar != VK_SUCCESS && ar != VK_SUBOPTIMAL_KHR) {
            recreate_swapchain();
            return true;
        }
        check_device(vkResetFences(dev, 1, &raw_fence), "vkResetFences");
        record(cmd, idx, has_overlay, live, emitting, pverts, pgroups);
        submit(flight, raw_fence, cmd, idx, cur_swap, input_taken);
        return true;
    }

    static double clock_ms() { return double(platform::host_ticks()) * 1000.0 / double(platform::host_tick_rate()); }

    void hold_rate() {
        if (graphics_rows_old()) return;
        const double now = clock_ms();
        if (now - heat_asked_ms > 5000.0) {
            heat_asked_ms = now;
            pacer.feel(platform::host_thermal_status(), platform::host_mobile());
            screen_hz = double(platform::display_control().info().desktop.mhz) / 1000.0;
        }
        const double wait = pacer.wait_ms(now, pacer.limit(frame_limit().fps.load(), window_control().vsync.load() != 0, screen_hz));
        constexpr double kSpinMs = 1.0;
        if (wait > kSpinMs) platform::host_sleep_precise(wait - kSpinMs);
        while (clock_ms() < now + wait) std::this_thread::yield();
    }

    bool turn() {
        OMC_PROF_SCOPE("loop_iter");
        InFlight& flight = flights[frames.slot()];
        VkFence raw_fence = flight.done.get();
        const VkCommandBuffer cmd = flight.cmd;
        if (two_frames) wait_frame(raw_fence);
        hold_rate();
        const auto input_taken = std::chrono::steady_clock::now();
        if (const Turn t = take_messages(); t != Turn::Go) return t == Turn::Again;
        if (rawSurf == VK_NULL_HANDLE)
            if (const Turn t = new_surface(); t != Turn::Go) return t == Turn::Again;
        if (const Turn t = window_changes(); t != Turn::Go) return t == Turn::Again;
        if (const Turn t = surface_changes(); t != Turn::Go) return t == Turn::Again;
        window->before_frame();
        float dt_ms = frame_clock.tick();
        if (dt_ms > 250.0f) dt_ms = 250.0f;
        float msx = 1.0f, msy = 1.0f;
        mouse_scale(msx, msy);
        const InputState in = take_input(msx, msy);
        scene.clear();
        overlay.clear();
        menu_layers().news.picture = nullptr;
        menu_layers().news.taken = true;
        menu_layers().news.stays = false;
        bool cont;
        { OMC_PROF_SCOPE("frame_cb"); cont = frame(in, dt_ms, scene, cam, overlay); }
        if (result.frames_presented == 0) mem_mark("first frame: step + overlay (callback)");
        if (!cont || accum.quit) running = false;
        if (rawSurf == VK_NULL_HANDLE) return true;
        if (!menu_layers().news.stays) ovl_up = canvas().size() == size_t(ui_w) * size_t(ui_h) * 4;
        const bool has_overlay = ovl_up;
        if (env_provider) scene_renderer.set_environment(env_provider());
        if (!two_frames) wait_frame(raw_fence);
        return draw_frame(flight, raw_fence, cmd, has_overlay, input_taken);
    }
};

}

WindowResult run_game_window(const GameFrameFn& frame, const casc::Storage* storage,
                             uint32_t width, uint32_t height,
                             const std::string& texture_root, uint32_t max_frames,
                             const std::function<data::EnvLight()>& env_provider, float shadow_clip, const std::function<const FogField*()>& fog_provider) {
    const DecodeGuard decode_guard;
    (void)decode_guard;
    if (!platform::host_wait_for_window()) return WindowResult{};
    GameWindow w(frame, storage, width, height, texture_root, max_frames, env_provider, shadow_clip, fog_provider);
    while (w.running)
        if (!w.turn()) break;
    device_idle(w.dev);
    w.result.validation_errors = w.val_errors;
    return w.result;
}

}
