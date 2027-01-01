#include <algorithm>
#include <cstdlib>

#include "scene_internal.hpp"

namespace omc::render {

static const uint32_t kSceneVertSpv[] =
#include "scene.vert.spv.h"
    ;
static const uint32_t kSceneNoAoFragSpv[] =
#include "scene_no_ao.frag.spv.h"
    ;
static const uint32_t kSceneFragSpv[] =
#include "scene.frag.spv.h"
    ;
static const uint32_t kVolumeDepthFragSpv[] =
#include "volume_depth.frag.spv.h"
    ;
static const uint32_t kVolumeFragSpv[] =
#include "volume.frag.spv.h"
    ;
static const uint32_t kShadowVertSpv[] =
#include "shadow.vert.spv.h"
    ;
static const uint32_t kShadowFragSpv[] =
#include "shadow.frag.spv.h"
    ;
static const uint32_t kShadowStillFragSpv[] =
#include "shadow_still.frag.spv.h"
    ;
static const uint32_t kParticleVertSpv[] =
#include "particle.vert.spv.h"
    ;
static const uint32_t kParticleFragSpv[] =
#include "particle.frag.spv.h"
    ;
static const uint32_t kOverlayVertSpv[] =
#include "overlay.vert.spv.h"
    ;
static const uint32_t kTonemapFragSpv[] =
#include "tonemap.frag.spv.h"
    ;
static const uint32_t kSsaoVertSpv[] =
#include "ssao.vert.spv.h"
    ;
static const uint32_t kSsaoFragSpv[] =
#include "ssao.frag.spv.h"
    ;
static const uint32_t kBloomFragSpv[] =
#include "bloom.frag.spv.h"
    ;
static const uint32_t kTerrainSplatFragSpv[] =
#include "terrain_splat.frag.spv.h"
    ;
static const uint32_t kTerrainSplatQ1FragSpv[] =
#include "terrain_splat_q1.frag.spv.h"
    ;
static const uint32_t kTerrainSplatQ2FragSpv[] =
#include "terrain_splat_q2.frag.spv.h"
    ;

FixedState::FixedState(std::uint32_t width, std::uint32_t height)
    : vib{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX},
      via{{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
          {1, 0, VK_FORMAT_R32G32B32_SFLOAT, 12},
          {2, 0, VK_FORMAT_R32G32_SFLOAT, 24},
          {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 32},
          {4, 0, VK_FORMAT_R32G32B32A32_UINT, 48},
          {5, 0, VK_FORMAT_R32G32_SFLOAT, 64},
          {6, 0, VK_FORMAT_R8G8B8A8_UNORM, 72}},
      vp{0, 0, float(width), float(height), 0, 1},
      scis{{0, 0}, {width, height}},
      dyn_states{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR} {
    vin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vin.vertexBindingDescriptionCount = 1;
    vin.pVertexBindingDescriptions = &vib;
    vin.vertexAttributeDescriptionCount = 7;
    vin.pVertexAttributeDescriptions = via;
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    vps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vps.viewportCount = 1;
    vps.pViewports = &vp;
    vps.scissorCount = 1;
    vps.pScissors = &scis;
    dyn.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates = dyn_states;
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth = 1.0f;
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
}

void ScenePipelines::create_layouts(const GpuContext& gpu) {
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(gpu.pd, &props);
    const uint32_t most_pictures = std::min(props.limits.maxPerStageDescriptorSamplers, props.limits.maxPerStageDescriptorSampledImages);
    ao_layer = std::getenv("OMC_AO_BINDING_OLD") != nullptr || (std::getenv("OMC_AO_LAYER") != nullptr && most_pictures >= 17);
    VkDescriptorSetLayoutBinding texb[11]{};
    uint32_t ntexb = 0;
    for (int s = 0; s < 11; ++s) {
        if (s == 8 && !ao_layer) continue;
        VkDescriptorSetLayoutBinding& tb = texb[ntexb++];
        tb.binding = uint32_t(s);
        tb.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        tb.descriptorCount = 1;
        tb.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo texli{};
    texli.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    texli.bindingCount = ntexb;
    texli.pBindings = texb;
    VkDescriptorSetLayout rawTexLayout = VK_NULL_HANDLE;
    check(vkCreateDescriptorSetLayout(gpu.dev, &texli, nullptr, &rawTexLayout), "vkCreateDescriptorSetLayout(tex)");
    tex_layout = Unique<VkDescriptorSetLayout>(rawTexLayout, [dev = gpu.dev](VkDescriptorSetLayout l) { vkDestroyDescriptorSetLayout(dev, l, nullptr); });

    VkDescriptorSetLayoutBinding boneb{};
    boneb.binding = 0;
    boneb.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    boneb.descriptorCount = 1;
    boneb.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    VkDescriptorSetLayoutCreateInfo boneli{};
    boneli.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    boneli.bindingCount = 1;
    boneli.pBindings = &boneb;
    VkDescriptorSetLayout rawBoneLayout = VK_NULL_HANDLE;
    check(vkCreateDescriptorSetLayout(gpu.dev, &boneli, nullptr, &rawBoneLayout), "vkCreateDescriptorSetLayout(bone)");
    bone_layout = Unique<VkDescriptorSetLayout>(rawBoneLayout, [dev = gpu.dev](VkDescriptorSetLayout l) { vkDestroyDescriptorSetLayout(dev, l, nullptr); });

    VkDescriptorSetLayoutBinding gb[9]{};
    gb[8].binding = 8;
    gb[8].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    gb[8].descriptorCount = 1;
    gb[8].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    gb[7].binding = 7;
    gb[7].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    gb[7].descriptorCount = 1;
    gb[7].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    gb[6].binding = 6;
    gb[6].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    gb[6].descriptorCount = 1;
    gb[6].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    gb[0].binding = 0;
    gb[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    gb[0].descriptorCount = 1;
    gb[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    gb[1].binding = 1;
    gb[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    gb[1].descriptorCount = 1;
    gb[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    gb[2].binding = 2;
    gb[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    gb[2].descriptorCount = 1;
    gb[2].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    gb[3].binding = 3;
    gb[3].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    gb[3].descriptorCount = 1;
    gb[3].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    gb[4].binding = 4;
    gb[4].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    gb[4].descriptorCount = 1;
    gb[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    gb[5].binding = 5;
    gb[5].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    gb[5].descriptorCount = 1;
    gb[5].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    VkDescriptorSetLayoutCreateInfo gli{};
    gli.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    gli.bindingCount = 9;
    gli.pBindings = gb;
    VkDescriptorSetLayout rawGlobalLayout = VK_NULL_HANDLE;
    check(vkCreateDescriptorSetLayout(gpu.dev, &gli, nullptr, &rawGlobalLayout), "vkCreateDescriptorSetLayout(global)");
    global_layout = Unique<VkDescriptorSetLayout>(rawGlobalLayout, [dev = gpu.dev](VkDescriptorSetLayout l) { vkDestroyDescriptorSetLayout(dev, l, nullptr); });

    VkDescriptorSetLayoutBinding pb[5]{};
    for (uint32_t b = 0; b < 5; ++b) {
        pb[b].binding = b;
        pb[b].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        pb[b].descriptorCount = 1;
        pb[b].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo pli2{};
    pli2.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    pli2.bindingCount = 5;
    pli2.pBindings = pb;
    VkDescriptorSetLayout rawPartLayout = VK_NULL_HANDLE;
    check(vkCreateDescriptorSetLayout(gpu.dev, &pli2, nullptr, &rawPartLayout), "vkCreateDescriptorSetLayout(particle)");
    part_layout = Unique<VkDescriptorSetLayout>(rawPartLayout, [dev = gpu.dev](VkDescriptorSetLayout l) { vkDestroyDescriptorSetLayout(dev, l, nullptr); });

    VkDescriptorSetLayoutBinding tmb[4]{};
    for (uint32_t i = 0; i < 4; ++i) {
        tmb[i].binding = i;
        tmb[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        tmb[i].descriptorCount = 1;
        tmb[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo tmli{};
    tmli.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    tmli.bindingCount = 4;
    tmli.pBindings = tmb;
    VkDescriptorSetLayout rawTmLayout = VK_NULL_HANDLE;
    check(vkCreateDescriptorSetLayout(gpu.dev, &tmli, nullptr, &rawTmLayout), "vkCreateDescriptorSetLayout(tonemap)");
    tm_layout = Unique<VkDescriptorSetLayout>(rawTmLayout, [dev = gpu.dev](VkDescriptorSetLayout l) { vkDestroyDescriptorSetLayout(dev, l, nullptr); });
}

void ScenePipelines::create_lit(PipelineBatch& batch, const GpuContext& gpu, const FixedState& fixed) {
    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128};
    VkDescriptorSetLayout set_layouts[3] = {tex_layout.get(), bone_layout.get(), global_layout.get()};
    VkPipelineLayoutCreateInfo pli{};
    pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pli.setLayoutCount = 3;
    pli.pSetLayouts = set_layouts;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &pcr;
    VkPipelineLayout rawLayout = VK_NULL_HANDLE;
    check(vkCreatePipelineLayout(gpu.dev, &pli, nullptr, &rawLayout), "vkCreatePipelineLayout(scene)");
    layout = Unique<VkPipelineLayout>(rawLayout, [dev = gpu.dev](VkPipelineLayout l) { vkDestroyPipelineLayout(dev, l, nullptr); });
    vs = shared->shader(kSceneVertSpv, sizeof(kSceneVertSpv));
    fs = ao_layer ? shared->shader(kSceneFragSpv, sizeof(kSceneFragSpv)) : shared->shader(kSceneNoAoFragSpv, sizeof(kSceneNoAoFragSpv));
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs.get();
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fs.get();
    stages[1].pName = "main";
    VkPipelineDepthStencilStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    VkGraphicsPipelineCreateInfo gpi{};
    gpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gpi.stageCount = 2;
    gpi.pStages = stages;
    gpi.pVertexInputState = &fixed.vin;
    gpi.pInputAssemblyState = &fixed.ia;
    gpi.pViewportState = &fixed.vps;
    gpi.pDynamicState = &fixed.dyn;
    gpi.pRasterizationState = &fixed.rs;
    gpi.pMultisampleState = &fixed.ms;
    gpi.pDepthStencilState = &ds;
    gpi.pColorBlendState = &cb;
    gpi.layout = layout.get();
    gpi.renderPass = lit_pass.get();
    const VkBool32 light[3] = {VK_TRUE, VK_TRUE, VK_TRUE};
    const VkSpecializationMapEntry light_entry[3] = {{1, 0, sizeof(VkBool32)}, {2, sizeof(VkBool32), sizeof(VkBool32)}, {3, 2 * sizeof(VkBool32), sizeof(VkBool32)}};
    const VkSpecializationInfo plain_info{2, light_entry, sizeof(light), light};
    const VkSpecializationInfo one_sided_info{3, light_entry, sizeof(light), light};
    const VkSpecializationInfo no_fx_info{1, light_entry, sizeof(light), light};
    const auto add_pair = [&](Unique<VkPipeline>& general, const char* what) {
        no_fx.emplace_back();
        batch.add(general, gpi, what, VK_FORMAT_UNDEFINED, &no_fx.back().first);
        stages[1].pSpecializationInfo = &no_fx_info;
        batch.add(no_fx.back().second, gpi, std::string(what) + " no fx");
        stages[1].pSpecializationInfo = nullptr;
    };
    add_pair(lit, "vkCreateGraphicsPipelines(lit)");
    stages[1].pSpecializationInfo = &plain_info;
    batch.add(lit_plain, gpi, "vkCreateGraphicsPipelines(lit plain)");
    stages[1].pSpecializationInfo = &one_sided_info;
    batch.add(lit_plain_one_sided, gpi, "vkCreateGraphicsPipelines(lit plain one-sided)");
    stages[1].pSpecializationInfo = nullptr;

    ds.depthWriteEnable = VK_FALSE;
    cba.blendEnable = VK_TRUE;
    cba.colorBlendOp = VK_BLEND_OP_ADD;
    cba.alphaBlendOp = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    auto make_blended = [&](Unique<VkPipeline>& into, VkBlendFactor src, VkBlendFactor dst, const char* what) {
        cba.srcColorBlendFactor = src;
        cba.dstColorBlendFactor = dst;
        add_pair(into, what);
    };
    make_blended(add, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, "vkCreateGraphicsPipelines(lit add)");
    make_blended(alpha_add, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE,
                                     "vkCreateGraphicsPipelines(lit alpha-add)");
    make_blended(alpha_blend, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                       "vkCreateGraphicsPipelines(lit alpha-blend)");
    make_blended(modulate, VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_ZERO, "vkCreateGraphicsPipelines(lit modulate)");
    make_blended(modulate_2x, VK_BLEND_FACTOR_DST_COLOR, VK_BLEND_FACTOR_SRC_COLOR, "vkCreateGraphicsPipelines(lit modulate 2x)");
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    make_blended(add_glow, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, "vkCreateGraphicsPipelines(lit add glow)");
    make_blended(alpha_add_glow, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE,
                                         "vkCreateGraphicsPipelines(lit alpha-add glow)");
    ds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    make_blended(add_glow_equal, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, "vkCreateGraphicsPipelines(lit add glow at prepass depth)");
    make_blended(alpha_add_glow_equal, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE, "vkCreateGraphicsPipelines(lit alpha-add glow at prepass depth)");
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    make_blended(add_equal, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, "vkCreateGraphicsPipelines(lit add at prepass depth)");
    make_blended(alpha_add_equal, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE, "vkCreateGraphicsPipelines(lit alpha-add at prepass depth)");
    make_blended(alpha_blend_equal, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                            "vkCreateGraphicsPipelines(lit alpha-blend at prepass depth)");
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    make_blended(alpha_blend_equal_cover, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                           "vkCreateGraphicsPipelines(lit alpha-blend at prepass depth, coverage)");
    ds.depthCompareOp = VK_COMPARE_OP_LESS;
    make_blended(alpha_blend_cover, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                     "vkCreateGraphicsPipelines(lit alpha-blend, coverage)");
    ds.depthWriteEnable = VK_TRUE;
    cba.blendEnable = VK_FALSE;
    cba.colorWriteMask = 0;
    make_blended(depth_prepass, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ZERO, "vkCreateGraphicsPipelines(lit depth prepass)");
}

bool ScenePipelines::cover_old() {
    static const bool old = std::getenv("OMC_OVERLAY_COVERAGE_OLD") != nullptr;
    return old;
}

void ScenePipelines::create_volume(const GpuContext& gpu, const FixedState& fixed) {
    const VkDescriptorSetLayoutBinding sum{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    VkDescriptorSetLayoutCreateInfo sli = vk_init<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    sli.bindingCount = 1;
    sli.pBindings = &sum;
    VkDescriptorSetLayout set = VK_NULL_HANDLE;
    check(vkCreateDescriptorSetLayout(gpu.dev, &sli, nullptr, &set), "vkCreateDescriptorSetLayout(volume)");
    volume_set = Unique<VkDescriptorSetLayout>(set, [dev = gpu.dev](VkDescriptorSetLayout l) { vkDestroyDescriptorSetLayout(dev, l, nullptr); });
    const VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128};
    const VkDescriptorSetLayout sets[4] = {tex_layout.get(), bone_layout.get(), global_layout.get(), set};
    VkPipelineLayoutCreateInfo pli = vk_init<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    pli.setLayoutCount = 4;
    pli.pSetLayouts = sets;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges = &range;
    VkPipelineLayout whole = VK_NULL_HANDLE;
    check(vkCreatePipelineLayout(gpu.dev, &pli, nullptr, &whole), "vkCreatePipelineLayout(volume)");
    volume_layout = Unique<VkPipelineLayout>(whole, [dev = gpu.dev](VkPipelineLayout l) { vkDestroyPipelineLayout(dev, l, nullptr); });

    VkAttachmentDescription att{};
    att.format = kVolumeSum;
    att.samples = VK_SAMPLE_COUNT_1_BIT;
    att.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    att.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    att.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    att.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    const VkAttachmentReference ref{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 1;
    sub.pColorAttachments = &ref;
    const VkAccessFlags colour = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    const VkSubpassDependency deps[2] = {
        {VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
         VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, colour, 0},
        {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, 0}};
    VkRenderPassCreateInfo rpi = vk_init<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
    rpi.attachmentCount = 1;
    rpi.pAttachments = &att;
    rpi.subpassCount = 1;
    rpi.pSubpasses = &sub;
    rpi.dependencyCount = 2;
    rpi.pDependencies = deps;
    VkRenderPass pass = VK_NULL_HANDLE;
    check(vkCreateRenderPass(gpu.dev, &rpi, nullptr, &pass), "vkCreateRenderPass(volume)");
    volume_pass = Unique<VkRenderPass>(pass, [dev = gpu.dev](VkRenderPass p) { vkDestroyRenderPass(dev, p, nullptr); });

    volume_depth_fs = shared->shader(kVolumeDepthFragSpv, sizeof(kVolumeDepthFragSpv));
    volume_fs = shared->shader(kVolumeFragSpv, sizeof(kVolumeFragSpv));
    VkPipelineShaderStageCreateInfo stages[2]{};
    for (VkPipelineShaderStageCreateInfo& s : stages) {
        s.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        s.pName = "main";
    }
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs.get();
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = volume_depth_fs.get();
    const VkPipelineDepthStencilStateCreateInfo ds = vk_init<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
    VkPipelineColorBlendAttachmentState cba{};
    cba.blendEnable = VK_TRUE;
    cba.srcColorBlendFactor = cba.dstColorBlendFactor = cba.srcAlphaBlendFactor = cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    VkPipelineColorBlendStateCreateInfo cb = vk_init<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    VkGraphicsPipelineCreateInfo gpi = vk_init<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
    gpi.stageCount = 2;
    gpi.pStages = stages;
    gpi.pVertexInputState = &fixed.vin;
    gpi.pInputAssemblyState = &fixed.ia;
    gpi.pViewportState = &fixed.vps;
    gpi.pDynamicState = &fixed.dyn;
    gpi.pRasterizationState = &fixed.rs;
    gpi.pMultisampleState = &fixed.ms;
    gpi.pDepthStencilState = &ds;
    gpi.pColorBlendState = &cb;
    gpi.layout = whole;
    gpi.renderPass = pass;
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT;
    volume_sum[0] = shared->pipeline(gpi, "vkCreateGraphicsPipelines(volume sum)");
    cba.colorWriteMask = VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    volume_sum[1] = shared->pipeline(gpi, "vkCreateGraphicsPipelines(volume sum)");
    stages[1].module = volume_fs.get();
    gpi.renderPass = lit_pass.get();
    cba.colorWriteMask |= VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    volume_over = shared->pipeline(gpi, "vkCreateGraphicsPipelines(volume)");
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    volume_over_cover = shared->pipeline(gpi, "vkCreateGraphicsPipelines(volume, coverage)");
}

void ScenePipelines::create_splat(PipelineBatch& batch, const GpuContext& gpu, const FixedState& fixed, bool live_quality) {
    VkDescriptorSetLayoutBinding sb[3]{};
    for (int s = 0; s < 3; ++s) {
        sb[s].binding = uint32_t(s);
        sb[s].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        sb[s].descriptorCount = 1;
        sb[s].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    VkDescriptorSetLayoutCreateInfo sli{};
    sli.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    sli.bindingCount = 3;
    sli.pBindings = sb;
    VkDescriptorSetLayout rawSplat = VK_NULL_HANDLE;
    check(vkCreateDescriptorSetLayout(gpu.dev, &sli, nullptr, &rawSplat), "vkCreateDescriptorSetLayout(splat)");
    splat_layout = Unique<VkDescriptorSetLayout>(rawSplat, [dev = gpu.dev](VkDescriptorSetLayout l) { vkDestroyDescriptorSetLayout(dev, l, nullptr); });

    VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128};
    VkDescriptorSetLayout splat_sets[3] = {splat_layout.get(), bone_layout.get(), global_layout.get()};
    VkPipelineLayoutCreateInfo spli{};
    spli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    spli.setLayoutCount = 3;
    spli.pSetLayouts = splat_sets;
    spli.pushConstantRangeCount = 1;
    spli.pPushConstantRanges = &pcr;
    VkPipelineLayout rawSpl = VK_NULL_HANDLE;
    check(vkCreatePipelineLayout(gpu.dev, &spli, nullptr, &rawSpl), "vkCreatePipelineLayout(splat)");
    splat_pipe_layout = Unique<VkPipelineLayout>(rawSpl, [dev = gpu.dev](VkPipelineLayout l) { vkDestroyPipelineLayout(dev, l, nullptr); });

    splatfs = shared->shader(kTerrainSplatFragSpv, sizeof(kTerrainSplatFragSpv));
    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vs.get();
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = splatfs.get();
    stages[1].pName = "main";
    const VkBool32 branch_lod = std::getenv("OMC_TERRAIN_LOD_OLD") ? VK_TRUE : VK_FALSE;
    const VkSpecializationMapEntry lod_entry{0, 0, sizeof(branch_lod)};
    const VkSpecializationInfo lod_info{1, &lod_entry, sizeof(branch_lod), &branch_lod};
    stages[1].pSpecializationInfo = &lod_info;
    VkPipelineDepthStencilStateCreateInfo ds{};
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable = VK_TRUE;
    ds.depthWriteEnable = VK_TRUE;
    ds.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                         VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    VkGraphicsPipelineCreateInfo gpi{};
    gpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gpi.stageCount = 2;
    gpi.pStages = stages;
    gpi.pVertexInputState = &fixed.vin;
    gpi.pInputAssemblyState = &fixed.ia;
    gpi.pViewportState = &fixed.vps;
    gpi.pDynamicState = &fixed.dyn;
    gpi.pRasterizationState = &fixed.rs;
    gpi.pMultisampleState = &fixed.ms;
    gpi.pDepthStencilState = &ds;
    gpi.pColorBlendState = &cb;
    gpi.layout = rawSpl;
    gpi.renderPass = lit_pass.get();
    batch.add(splat, gpi, "vkCreateGraphicsPipelines(splat)");
    if (live_quality) {
        const uint32_t* q_code[2] = {kTerrainSplatQ1FragSpv, kTerrainSplatQ2FragSpv};
        const std::size_t q_size[2] = {sizeof(kTerrainSplatQ1FragSpv), sizeof(kTerrainSplatQ2FragSpv)};
        const float q_aniso[2] = {4.0f, 1.0f};
        for (int q = 0; q < 2; ++q) {
            splatfs_q[q] = shared->shader(q_code[q], q_size[q]);
            stages[1].module = splatfs_q[q].get();
            batch.add(splat_q[q], gpi, "vkCreateGraphicsPipelines(splat quality)");
            VkSamplerCreateInfo qsi = gpu.linear_info;
            qsi.anisotropyEnable = (gpu.linear_info.anisotropyEnable && q_aniso[q] > 1.0f) ? VK_TRUE : VK_FALSE;
            qsi.maxAnisotropy = qsi.anisotropyEnable ? std::min(gpu.linear_info.maxAnisotropy, q_aniso[q]) : 1.0f;
            VkSampler rawS = VK_NULL_HANDLE;
            check(vkCreateSampler(gpu.dev, &qsi, nullptr, &rawS), "vkCreateSampler(splat quality)");
            splat_sampler_q[q] = Unique<VkSampler>(rawS, [dev = gpu.dev](VkSampler s) { vkDestroySampler(dev, s, nullptr); });
        }
        stages[1].module = splatfs.get();
    }
}

void ScenePipelines::create_shadow(PipelineBatch& batch, const FixedState& fixed, std::uint32_t shadow_dim, float raster_const, float raster_slope) {
    svs = shared->shader(kShadowVertSpv, sizeof(kShadowVertSpv));
    VkPipelineShaderStageCreateInfo sstage{};
    sstage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    sstage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    sstage.module = svs.get();
    sstage.pName = "main";
    VkViewport svp{0, 0, float(shadow_dim), float(shadow_dim), 0, 1};
    VkRect2D sscis{{0, 0}, {shadow_dim, shadow_dim}};
    VkPipelineViewportStateCreateInfo svps{};
    svps.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    svps.viewportCount = 1;
    svps.pViewports = &svp;
    svps.scissorCount = 1;
    svps.pScissors = &sscis;
    VkPipelineRasterizationStateCreateInfo srs{};
    srs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    srs.polygonMode = VK_POLYGON_MODE_FILL;
    srs.cullMode = VK_CULL_MODE_NONE;
    srs.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    srs.lineWidth = 1.0f;
    srs.depthBiasEnable = VK_TRUE;
    srs.depthBiasConstantFactor = raster_const;
    srs.depthBiasSlopeFactor = raster_slope;
    if (const char* sr = std::getenv("OMC_SHADOW_RASTER")) {
        float rc = raster_const, rs = raster_slope;
        if (std::sscanf(sr, "%f:%f", &rc, &rs) >= 1) {
            srs.depthBiasConstantFactor = rc;
            srs.depthBiasSlopeFactor = rs;
        }
    }
    VkPipelineDepthStencilStateCreateInfo sds{};
    sds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    sds.depthTestEnable = VK_TRUE;
    sds.depthWriteEnable = VK_TRUE;
    sds.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendStateCreateInfo scb{};
    scb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    scb.attachmentCount = 0;
    VkGraphicsPipelineCreateInfo sgpi{};
    sgpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    sgpi.stageCount = 1;
    sgpi.pStages = &sstage;
    sgpi.pVertexInputState = &fixed.vin;
    sgpi.pInputAssemblyState = &fixed.ia;
    sgpi.pViewportState = &svps;
    sgpi.pDynamicState = &fixed.dyn;
    sgpi.pRasterizationState = &srs;
    sgpi.pMultisampleState = &fixed.ms;
    sgpi.pDepthStencilState = &sds;
    sgpi.pColorBlendState = &scb;
    sgpi.layout = layout.get();
    sgpi.renderPass = shadow_pass.get();
    batch.add(shadow, sgpi, "vkCreateGraphicsPipelines(shadow)");
    srs.cullMode = VK_CULL_MODE_BACK_BIT;
    batch.add(shadow_facing, sgpi, "vkCreateGraphicsPipelines(shadow facing)");
    srs.cullMode = VK_CULL_MODE_NONE;
    sfs = shared->shader(kShadowFragSpv, sizeof(kShadowFragSpv));
    VkPipelineShaderStageCreateInfo cstages[2]{};
    cstages[0] = sstage;
    cstages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cstages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    cstages[1].module = sfs.get();
    cstages[1].pName = "main";
    sgpi.stageCount = 2;
    sgpi.pStages = cstages;
    batch.add(shadow_cutout, sgpi, "vkCreateGraphicsPipelines(shadow cutout)");
    srs.cullMode = VK_CULL_MODE_BACK_BIT;
    batch.add(shadow_facing_cutout, sgpi, "vkCreateGraphicsPipelines(shadow facing cutout)");
    srs.cullMode = VK_CULL_MODE_NONE;
    stvs = shared->shader(kOverlayVertSpv, sizeof(kOverlayVertSpv));
    stfs = shared->shader(kShadowStillFragSpv, sizeof(kShadowStillFragSpv));
    cstages[0].module = stvs.get();
    cstages[1].module = stfs.get();
    const VkPipelineVertexInputStateCreateInfo none = vk_init<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    sgpi.pVertexInputState = &none;
    srs.depthBiasEnable = VK_FALSE;
    batch.add(shadow_still, sgpi, "vkCreateGraphicsPipelines(shadow still)");
}

void ScenePipelines::create_particle(PipelineBatch& batch, const GpuContext& gpu, const FixedState& fixed) {
    VkPushConstantRange ppcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128};
    VkPipelineLayoutCreateInfo ppli{};
    ppli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    ppli.setLayoutCount = 1;
    VkDescriptorSetLayout ppl = part_layout.get();
    ppli.pSetLayouts = &ppl;
    ppli.pushConstantRangeCount = 1;
    ppli.pPushConstantRanges = &ppcr;
    VkPipelineLayout rawPartPipeLayout = VK_NULL_HANDLE;
    check(vkCreatePipelineLayout(gpu.dev, &ppli, nullptr, &rawPartPipeLayout), "vkCreatePipelineLayout(particle)");
    part_pipe_layout = Unique<VkPipelineLayout>(rawPartPipeLayout, [dev = gpu.dev](VkPipelineLayout l) { vkDestroyPipelineLayout(dev, l, nullptr); });
    pvs = shared->shader(kParticleVertSpv, sizeof(kParticleVertSpv));
    pfs = shared->shader(kParticleFragSpv, sizeof(kParticleFragSpv));
    VkPipelineShaderStageCreateInfo pstages[2]{};
    pstages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pstages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    pstages[0].module = pvs.get();
    pstages[0].pName = "main";
    pstages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    pstages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    pstages[1].module = pfs.get();
    pstages[1].pName = "main";
    VkVertexInputBindingDescription pvib{0, sizeof(SceneRenderer::ParticleVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    VkVertexInputAttributeDescription pvia[6] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0},
                                                 {1, 0, VK_FORMAT_R32G32_SFLOAT, 12},
                                                 {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 20},
                                                 {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 36},
                                                 {4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, 52},
                                                 {5, 0, VK_FORMAT_R32G32_SFLOAT, 68}};
    VkPipelineVertexInputStateCreateInfo pvin{};
    pvin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    pvin.vertexBindingDescriptionCount = 1;
    pvin.pVertexBindingDescriptions = &pvib;
    pvin.vertexAttributeDescriptionCount = 6;
    pvin.pVertexAttributeDescriptions = pvia;
    VkPipelineColorBlendAttachmentState pcba{};
    pcba.blendEnable = VK_TRUE;
    pcba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    pcba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    pcba.colorBlendOp = VK_BLEND_OP_ADD;
    pcba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    pcba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    pcba.alphaBlendOp = VK_BLEND_OP_ADD;
    pcba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                          VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo pcb{};
    pcb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    pcb.attachmentCount = 1;
    pcb.pAttachments = &pcba;
    VkPipelineDepthStencilStateCreateInfo pds{};
    pds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    pds.depthTestEnable = VK_TRUE;
    pds.depthWriteEnable = VK_FALSE;
    pds.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkGraphicsPipelineCreateInfo pgpi{};
    pgpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pgpi.stageCount = 2;
    pgpi.pStages = pstages;
    pgpi.pVertexInputState = &pvin;
    pgpi.pInputAssemblyState = &fixed.ia;
    pgpi.pViewportState = &fixed.vps;
    pgpi.pDynamicState = &fixed.dyn;
    pgpi.pRasterizationState = &fixed.rs;
    pgpi.pMultisampleState = &fixed.ms;
    pgpi.pDepthStencilState = &pds;
    pgpi.pColorBlendState = &pcb;
    pgpi.layout = rawPartPipeLayout;
    pgpi.renderPass = lit_pass.get();
    auto make_part = [&](Unique<VkPipeline>& into, VkBlendFactor src, VkBlendFactor dst, const char* what) {
        pcba.srcColorBlendFactor = src;
        pcba.dstColorBlendFactor = dst;
        batch.add(into, pgpi, what);
    };
    make_part(part, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE, "vkCreateGraphicsPipelines(particle)");
    make_part(part_add, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, "vkCreateGraphicsPipelines(particle add)");
    make_part(part_alpha_blend, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                        "vkCreateGraphicsPipelines(particle alpha)");
    pcba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    make_part(part_glow, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE, "vkCreateGraphicsPipelines(particle glow)");
    make_part(part_glow_add, VK_BLEND_FACTOR_ONE, VK_BLEND_FACTOR_ONE, "vkCreateGraphicsPipelines(particle glow add)");
    make_part(part_glow_alpha_blend, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                            "vkCreateGraphicsPipelines(particle glow alpha)");
    pcba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    make_part(part_alpha_blend_cover, VK_BLEND_FACTOR_SRC_ALPHA, VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
                                       "vkCreateGraphicsPipelines(particle alpha, coverage)");
}

void ScenePipelines::create_post(PipelineBatch& batch, const GpuContext& gpu, const FixedState& fixed, VkFormat ldr_format) {
    VkPushConstantRange tmpcr{VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(TonemapPC)};
    VkPipelineLayoutCreateInfo tmpli{};
    tmpli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    tmpli.setLayoutCount = 1;
    VkDescriptorSetLayout tml = tm_layout.get();
    tmpli.pSetLayouts = &tml;
    tmpli.pushConstantRangeCount = 1;
    tmpli.pPushConstantRanges = &tmpcr;
    VkPipelineLayout rawTmPipeLayout = VK_NULL_HANDLE;
    check(vkCreatePipelineLayout(gpu.dev, &tmpli, nullptr, &rawTmPipeLayout), "vkCreatePipelineLayout(tonemap)");
    tm_pipe_layout = Unique<VkPipelineLayout>(rawTmPipeLayout, [dev = gpu.dev](VkPipelineLayout l) { vkDestroyPipelineLayout(dev, l, nullptr); });
    tmvs = shared->shader(kOverlayVertSpv, sizeof(kOverlayVertSpv));
    tmfs = shared->shader(kTonemapFragSpv, sizeof(kTonemapFragSpv));
    VkPipelineShaderStageCreateInfo tmstages[2]{};
    tmstages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    tmstages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    tmstages[0].module = tmvs.get();
    tmstages[0].pName = "main";
    tmstages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    tmstages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    tmstages[1].module = tmfs.get();
    tmstages[1].pName = "main";
    const VkBool32 raw_reads = std::getenv("OMC_HDR_CLAMP_OLD") ? VK_TRUE : VK_FALSE;
    const VkSpecializationMapEntry raw_entry{0, 0, sizeof(raw_reads)};
    const VkSpecializationInfo raw_info{1, &raw_entry, sizeof(raw_reads), &raw_reads};
    tmstages[1].pSpecializationInfo = &raw_info;
    VkPipelineVertexInputStateCreateInfo tmvin{};
    tmvin.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineColorBlendAttachmentState tmcba{};
    tmcba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                           VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo tmcb{};
    tmcb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    tmcb.attachmentCount = 1;
    tmcb.pAttachments = &tmcba;
    VkGraphicsPipelineCreateInfo tmgpi{};
    tmgpi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    tmgpi.stageCount = 2;
    tmgpi.pStages = tmstages;
    tmgpi.pVertexInputState = &tmvin;
    tmgpi.pInputAssemblyState = &fixed.ia;
    tmgpi.pViewportState = &fixed.vps;
    tmgpi.pDynamicState = &fixed.dyn;
    tmgpi.pRasterizationState = &fixed.rs;
    tmgpi.pMultisampleState = &fixed.ms;
    tmgpi.pColorBlendState = &tmcb;
    tmgpi.layout = rawTmPipeLayout;
    tmgpi.renderPass = tm_pass.get();
    batch.add(tonemap, tmgpi, "vkCreateGraphicsPipelines(tonemap)", ldr_format);
    if (tm_pass_rooms.get()) {
        tmgpi.renderPass = tm_pass_rooms.get();
        batch.add(tonemap_rooms, tmgpi, "vkCreateGraphicsPipelines(tonemap)", kRoomFormat);
    }
    bloomfs = shared->shader(kBloomFragSpv, sizeof(kBloomFragSpv));
    tmstages[1].module = bloomfs.get();
    tmgpi.renderPass = bloom_pass.get();
    batch.add(bloom, tmgpi, "vkCreateGraphicsPipelines(bloom)");
    aofs = shared->shader(kSsaoFragSpv, sizeof(kSsaoFragSpv));
    aovs = shared->shader(kSsaoVertSpv, sizeof(kSsaoVertSpv));
    tmstages[0].module = aovs.get();
    tmstages[1].module = aofs.get();
    tmstages[1].pSpecializationInfo = nullptr;
    tmgpi.renderPass = ao_pass.get();
    tmcba.blendEnable = VK_TRUE;
    tmcba.colorBlendOp = VK_BLEND_OP_ADD;
    tmcba.alphaBlendOp = VK_BLEND_OP_ADD;
    tmcba.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
    tmcba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    tmcba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    tmcba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    tmcba.colorWriteMask = VK_COLOR_COMPONENT_A_BIT;
    batch.add(ao_a, tmgpi, "vkCreateGraphicsPipelines(ssao A)");
    tmcba.dstColorBlendFactor = VK_BLEND_FACTOR_DST_ALPHA;
    tmcba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
    tmcba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    batch.add(ao_b, tmgpi, "vkCreateGraphicsPipelines(ssao B)");
}

}
