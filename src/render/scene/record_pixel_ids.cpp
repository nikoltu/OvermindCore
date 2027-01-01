#include <algorithm>
#include <cstdio>
#include <cstring>

#include "frame_record.hpp"
#include "omc/render/pixel_ids.hpp"

namespace omc::render {

static const uint32_t kSceneVertIds[] =
#include "pixel_ids_scene.vert.spv.h"
    ;
static const uint32_t kSceneFragIds[] =
#include "pixel_ids_scene.frag.spv.h"
    ;
static const uint32_t kParticleVertIds[] =
#include "pixel_ids_particle.vert.spv.h"
    ;
static const uint32_t kParticleFragIds[] =
#include "pixel_ids_particle.frag.spv.h"
    ;
static const uint32_t kTerrainFragIds[] =
#include "pixel_ids_terrain_splat.frag.spv.h"
    ;
static const uint32_t kVolumeFragIds[] =
#include "pixel_ids_volume.frag.spv.h"
    ;

constexpr VkFormat kPixelNumbers = VK_FORMAT_R32G32_UINT;

namespace {

struct PixelPassObjects {
    Image numbers, depth;
    Unique<VkRenderPass> pass;
    Unique<VkFramebuffer> frame;
    Unique<VkShaderModule> shaders[6];
    Unique<VkPipeline> pipelines[kPixelPasses];
};

std::string plain(std::string s) {
    for (char& c : s)
        if (std::uint8_t(c) < 32) c = ' ';
    return s;
}

std::string stem(const std::string& path) {
    const std::size_t cut = path.find_last_of("/\\");
    const std::string name = cut == std::string::npos ? path : path.substr(cut + 1);
    return plain(name.substr(0, name.find_last_of('.')));
}

const char* thing_kind(const SceneInstance& inst) {
    if (inst.model->has_splat_payload()) return "terrain";
    if (inst.fx.kind == FxKind::Water) return "water";
    if (inst.fx.kind == FxKind::Creep) return "creep";
    if (inst.model->projected) return "decal";
    if (inst.backdrop) return "backdrop";
    switch (PassGroup(inst.pass_group)) {
        case PassGroup::Terrain: return "terrain part";
        case PassGroup::Units: return "unit";
        case PassGroup::Effects: return "effect";
        case PassGroup::Foliage: return "foliage";
        case PassGroup::Doodads: return "doodad";
        case PassGroup::Other: break;
    }
    return "object";
}

std::string blend_name(std::uint32_t mode) {
    static const char* const names[] = {"opaque", "alpha", "add", "alpha add", "mod", "mod 2x"};
    return mode < 6 ? names[mode] : "blend " + std::to_string(mode);
}

std::string material_kind(const formats::M3Material& mat) {
    if (mat.volume) return "volume";
    if (mat.displace > 0.0f) return "displacement";
    return blend_name(mat.blend_mode) + (mat.cutout_thresh > 0 ? " cutout" : "") + ((mat.flags & 0x10u) != 0 ? " unshaded" : "");
}

VkShaderStageFlagBits stage_of(std::size_t shader) { return shader == 0 || shader == 2 ? VK_SHADER_STAGE_VERTEX_BIT : VK_SHADER_STAGE_FRAGMENT_BIT; }

Unique<VkRenderPass> number_pass(const GpuContext& gpu) {
    VkAttachmentDescription att[2]{};
    for (VkAttachmentDescription& a : att) {
        a.samples = VK_SAMPLE_COUNT_1_BIT;
        a.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        a.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        a.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        a.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    }
    att[0].format = kPixelNumbers;
    att[0].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    att[0].finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    att[1].format = gpu.depth_format;
    att[1].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    att[1].finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    const VkAttachmentReference colours[2] = {{VK_ATTACHMENT_UNUSED, VK_IMAGE_LAYOUT_UNDEFINED}, {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL}};
    const VkAttachmentReference depth{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription sub{};
    sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    sub.colorAttachmentCount = 2;
    sub.pColorAttachments = colours;
    sub.pDepthStencilAttachment = &depth;
    const VkAccessFlags all = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    const VkSubpassDependency deps[2] = {{VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, all, all, 0},
                                         {0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, all, all, 0}};
    VkRenderPassCreateInfo info = vk_init<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
    info.attachmentCount = 2;
    info.pAttachments = att;
    info.subpassCount = 1;
    info.pSubpasses = &sub;
    info.dependencyCount = 2;
    info.pDependencies = deps;
    VkRenderPass raw = VK_NULL_HANDLE;
    check(vkCreateRenderPass(gpu.dev, &info, nullptr, &raw), "vkCreateRenderPass(pixel ids)");
    return Unique<VkRenderPass>(raw, [dev = gpu.dev](VkRenderPass p) { vkDestroyRenderPass(dev, p, nullptr); });
}

void number_targets(const GpuContext& gpu, std::uint32_t w, std::uint32_t h, PixelPassObjects& o) {
    o.numbers = make_image(gpu.pd, gpu.dev, kPixelNumbers, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_IMAGE_ASPECT_COLOR_BIT, w, h);
    o.depth = make_image(gpu.pd, gpu.dev, gpu.depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, w, h);
    o.pass = number_pass(gpu);
    const VkImageView views[2] = {o.numbers.view.get(), o.depth.view.get()};
    VkFramebufferCreateInfo info = vk_init<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
    info.renderPass = o.pass.get();
    info.attachmentCount = 2;
    info.pAttachments = views;
    info.width = w;
    info.height = h;
    info.layers = 1;
    VkFramebuffer raw = VK_NULL_HANDLE;
    check(vkCreateFramebuffer(gpu.dev, &info, nullptr, &raw), "vkCreateFramebuffer(pixel ids)");
    o.frame = Unique<VkFramebuffer>(raw, [dev = gpu.dev](VkFramebuffer f) { vkDestroyFramebuffer(dev, f, nullptr); });
}

VkPipelineLayout layout_of(const ScenePipelines& pipes, PixelPass pass) {
    switch (pass) {
        case PixelPass::Ground: return pipes.splat_pipe_layout.get();
        case PixelPass::Particle: return pipes.part_pipe_layout.get();
        case PixelPass::Volume: return pipes.volume_layout.get();
        default: return pipes.layout.get();
    }
}

std::uint32_t sets_of(PixelPass pass) { return pass == PixelPass::Particle ? 1u : pass == PixelPass::Volume ? 4u : 3u; }

void number_pipelines(const GpuContext& gpu, const ScenePipelines& pipes, const FixedState& fixed, PixelPassObjects& o) {
    const std::pair<const uint32_t*, std::size_t> code[6] = {{kSceneVertIds, sizeof(kSceneVertIds)},       {kSceneFragIds, sizeof(kSceneFragIds)},
                                                             {kParticleVertIds, sizeof(kParticleVertIds)}, {kParticleFragIds, sizeof(kParticleFragIds)},
                                                             {kTerrainFragIds, sizeof(kTerrainFragIds)},   {kVolumeFragIds, sizeof(kVolumeFragIds)}};
    for (std::size_t i = 0; i < 6; ++i) o.shaders[i] = make_shader(gpu.dev, code[i].first, code[i].second);
    using PV = SceneRenderer::ParticleVertex;
    const VkVertexInputBindingDescription bind{0, sizeof(PV), VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription at[6] = {{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(PV, pos)},      {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(PV, uv)},
                                                     {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(PV, color)}, {3, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(PV, fog)},
                                                     {4, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(PV, tile)},  {5, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(PV, dtile)}};
    VkPipelineVertexInputStateCreateInfo points = vk_init<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    points.vertexBindingDescriptionCount = 1;
    points.pVertexBindingDescriptions = &bind;
    points.vertexAttributeDescriptionCount = 6;
    points.pVertexAttributeDescriptions = at;
    for (std::size_t k = 0; k < kPixelPasses; ++k) {
        const PixelPass pass = PixelPass(k);
        if (!layout_of(pipes, pass)) continue;
        const bool solid = pass == PixelPass::Solid || pass == PixelPass::Ground, writes = solid || pass == PixelPass::Depth;
        const std::size_t use[2] = {pass == PixelPass::Particle ? 2u : 0u, pass == PixelPass::Particle ? 3u : pass == PixelPass::Ground ? 4u : pass == PixelPass::Volume ? 5u : 1u};
        VkPipelineShaderStageCreateInfo stages[2]{};
        for (std::size_t s = 0; s < 2; ++s) {
            stages[s].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            stages[s].stage = stage_of(use[s]);
            stages[s].module = o.shaders[use[s]].get();
            stages[s].pName = "main";
        }
        VkPipelineDepthStencilStateCreateInfo ds = vk_init<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
        ds.depthTestEnable = pass == PixelPass::Volume ? VK_FALSE : VK_TRUE;
        ds.depthWriteEnable = writes ? VK_TRUE : VK_FALSE;
        ds.depthCompareOp = pass == PixelPass::OverEqual || pass == PixelPass::Particle ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_LESS;
        VkPipelineColorBlendAttachmentState parts[2]{};
        for (VkPipelineColorBlendAttachmentState& p : parts)
            p.colorWriteMask = solid ? VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT : writes ? 0 : VK_COLOR_COMPONENT_G_BIT;
        VkPipelineColorBlendStateCreateInfo cb = vk_init<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
        cb.attachmentCount = 2;
        cb.pAttachments = parts;
        VkGraphicsPipelineCreateInfo info = vk_init<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
        info.stageCount = 2;
        info.pStages = stages;
        info.pVertexInputState = pass == PixelPass::Particle ? &points : &fixed.vin;
        info.pInputAssemblyState = &fixed.ia;
        info.pViewportState = &fixed.vps;
        info.pDynamicState = &fixed.dyn;
        info.pRasterizationState = &fixed.rs;
        info.pMultisampleState = &fixed.ms;
        info.pDepthStencilState = &ds;
        info.pColorBlendState = &cb;
        info.layout = layout_of(pipes, pass);
        info.renderPass = o.pass.get();
        o.pipelines[k] = pipes.shared->create_untimed(info, "vkCreateGraphicsPipelines(pixel ids)");
    }
}

void clear_number_depth(VkCommandBuffer cmd, std::uint32_t w, std::uint32_t h) {
    VkClearAttachment depth{};
    depth.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    depth.clearValue.depthStencil = {1.0f, 0};
    const VkClearRect all{{{0, 0}, {w, h}}, 0, 1};
    vkCmdClearAttachments(cmd, 1, &depth, 1, &all);
}

void draw_numbers(VkCommandBuffer cmd, const ScenePipelines& pipes, const PixelPassObjects& o, const std::vector<PixelDraw>& draws, std::uint32_t w, std::uint32_t h) {
    for (const PixelDraw& d : draws) {
        if (d.pass == PixelPass::ClearDepth) {
            clear_number_depth(cmd, w, h);
            continue;
        }
        const VkPipelineLayout layout = layout_of(pipes, d.pass);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, o.pipelines[std::size_t(d.pass)].get());
        vkCmdPushConstants(cmd, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128, d.push.data());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, sets_of(d.pass), d.sets.data(), 0, nullptr);
        const VkDeviceSize off = 0;
        vkCmdBindVertexBuffers(cmd, 0, 1, &d.vertices, &off);
        if (d.indices) {
            vkCmdBindIndexBuffer(cmd, d.indices, 0, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(cmd, d.count, 1, d.first, 0, d.instance);
        } else {
            vkCmdDraw(cmd, d.count, 1, d.first, d.instance);
        }
    }
}

std::string picture_name(const TextureCache& textures, int idx) {
    std::string best;
    for (const auto& [name, at] : textures.index)
        if (at == idx && (best.empty() || name < best)) best = name;
    return plain(best);
}

std::uint32_t add_row(PixelTap& tap, const std::string& text) {
    const std::uint32_t number = kPixelFirst + std::uint32_t(tap.rows.size());
    tap.rows.push_back(std::to_string(number) + "\t" + text);
    return number;
}

std::uint32_t mesh_number(PixelTap& tap, const SceneInstance& inst, std::size_t i, int mi) {
    const auto known = tap.numbers.find({i, mi});
    if (known != tap.numbers.end()) return known->second;
    const formats::Model& m = *inst.model;
    char place[96];
    std::snprintf(place, sizeof(place), "%.1f %.1f %.1f", double(inst.world.m[12]), double(inst.world.m[13]), double(inst.world.m[14]));
    std::string text = std::string(thing_kind(inst)) + "\t" + stem(m.name) + " #" + std::to_string(i) + "\t" + place + "\t" + plain(m.name) + "\t";
    if (mi >= 0 && std::size_t(mi) < m.materials.size() && !m.has_splat_payload()) {
        const formats::M3Material& mat = m.materials[std::size_t(mi)];
        text += plain(mat.name) + "\t" + material_kind(mat) + "\t";
        std::string pictures;
        for (const formats::M3Layer& l : mat.layers)
            if (!l.image_path.empty()) pictures += (pictures.empty() ? "" : "; ") + l.usage + "=" + stem(l.image_path);
        text += plain(pictures);
    } else {
        text += "\topaque\t";
    }
    const std::uint32_t number = add_row(tap, text);
    tap.numbers.emplace(std::make_pair(i, mi), number);
    return number;
}

}

void SceneRenderer::tap_mesh(const FrameRecord& fr, PixelPass pass, PixelBlend blend, std::size_t i, std::size_t d, const float* push) {
    const SceneInstance& inst = *fr.live[i];
    const SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
    PixelDraw p;
    p.pass = pass;
    p.instance = std::uint32_t(blend) << 28 | mesh_number(*fr.tap, inst, i, mesh.draws[d].material);
    p.sets = {VK_NULL_HANDLE, scratch_.bone_set[i], fr.frame.global_set, fr.tap->volume_sum};
    if (pass == PixelPass::Ground) p.sets[0] = ensure_splat(*inst.model)->set;
    else p.sets[0] = mesh.draw_set[d];
    std::memcpy(p.push.data(), push, sizeof(p.push));
    p.vertices = mesh.vbuf.buf.get();
    p.indices = mesh.ibuf.buf.get();
    p.count = mesh.draws[d].index_count;
    p.first = mesh.draws[d].first_index;
    fr.tap->draws.push_back(p);
}

void SceneRenderer::tap_surface(const FrameRecord& fr, PixelPass pass, PixelBlend blend, std::size_t i, std::size_t d, const float team[4], const float mat[4]) {
    float push[32] = {};
    std::memcpy(push, fr.live[i]->world.m.data(), 64);
    std::memcpy(push + 16, team, 16);
    std::memcpy(push + 20, mat, 16);
    const std::uint32_t row = scratch_.draw_row[i] + std::uint32_t(d);
    std::memcpy(push + 24, &row, sizeof(row));
    tap_mesh(fr, pass, blend, i, d, push);
}

void SceneRenderer::tap_particles(const FrameRecord& fr, std::size_t g, const float push[32]) {
    const ParticleGroup& group = fr.pgroups[g];
    const std::string picture = picture_name(textures_, group.tex);
    PixelDraw p;
    p.pass = PixelPass::Particle;
    const PixelBlend blend = group.displace || group.blend <= formats::kBlendAlphaBlend ? PixelBlend::Alpha : group.blend == formats::kBlendAdd ? PixelBlend::Add : PixelBlend::AlphaAdd;
    p.instance = std::uint32_t(blend) << 28 |
                 add_row(*fr.tap, "particle\t" + stem(picture) + "\t\t\t\t" + (group.displace ? std::string("displacement") : blend_name(group.blend)) + "\tDiffuse=" + picture);
    p.sets[0] = fr.part_set[g];
    std::memcpy(p.push.data(), push, sizeof(p.push));
    p.vertices = fr.frame.particles.buf.get();
    p.count = group.count;
    p.first = group.first;
    fr.tap->draws.push_back(p);
}

void SceneRenderer::record_pixel_ids(const FrameRecord& fr, PixelShot& shot) {
    const std::uint32_t w = targets_.width, h = targets_.height;
    const auto objects = std::make_shared<PixelPassObjects>();
    number_targets(gpu_, w, h, *objects);
    const FixedState fixed(w, h);
    number_pipelines(gpu_, pipes_, fixed, *objects);
    VkClearValue clears[2]{};
    clears[1].depthStencil = {1.0f, 0};
    VkRenderPassBeginInfo begin = vk_init<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
    begin.renderPass = objects->pass.get();
    begin.framebuffer = objects->frame.get();
    begin.renderArea = {{0, 0}, {w, h}};
    begin.clearValueCount = 2;
    begin.pClearValues = clears;
    vkCmdBeginRenderPass(fr.cmd, &begin, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdSetViewport(fr.cmd, 0, 1, &fixed.vp);
    vkCmdSetScissor(fr.cmd, 0, 1, &fixed.scis);
    draw_numbers(fr.cmd, pipes_, *objects, fr.tap->draws, w, h);
    vkCmdEndRenderPass(fr.cmd);
    shot.width = w;
    shot.height = h;
    shot.ids = make_buffer(gpu_.pd, gpu_.dev, VkDeviceSize(w) * h * 8, VK_BUFFER_USAGE_TRANSFER_DST_BIT, nullptr);
    VkBufferImageCopy all{};
    all.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    all.imageExtent = {w, h, 1};
    vkCmdCopyImageToBuffer(fr.cmd, objects->numbers.img.get(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shot.ids.buf.get(), 1, &all);
    shot.rows = std::move(fr.tap->rows);
    shot.kept.push_back(objects);
}

}
