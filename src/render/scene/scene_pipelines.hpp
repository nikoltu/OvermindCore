#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <utility>
#include <vector>

#include "gpu_context.hpp"
#include "omc/render/shared_pipelines.hpp"
#include "omc/render/vk_raii.hpp"

namespace omc::render {

struct FixedState {
    FixedState(std::uint32_t width, std::uint32_t height);
    FixedState(const FixedState&) = delete;
    FixedState& operator=(const FixedState&) = delete;

    VkVertexInputBindingDescription vib;
    VkVertexInputAttributeDescription via[7];
    VkPipelineVertexInputStateCreateInfo vin{};
    VkPipelineInputAssemblyStateCreateInfo ia{};
    VkViewport vp;
    VkRect2D scis;
    VkPipelineViewportStateCreateInfo vps{};
    VkDynamicState dyn_states[2];
    VkPipelineDynamicStateCreateInfo dyn{};
    VkPipelineRasterizationStateCreateInfo rs{};
    VkPipelineMultisampleStateCreateInfo ms{};
};

struct ScenePipelines {
    std::shared_ptr<SharedPipelines> shared;
    bool ao_layer = false;
    std::uint8_t terrain_q = 0;

    Unique<VkDescriptorSetLayout> tex_layout, bone_layout, global_layout, part_layout, tm_layout, splat_layout;
    Unique<VkPipelineLayout> layout, part_pipe_layout, tm_pipe_layout, splat_pipe_layout;
    Unique<VkShaderModule> vs, fs, svs, sfs, pvs, pfs, tmvs, tmfs, stvs, stfs, splatfs, splatfs_q[2], bloomfs, aofs;

    Unique<VkRenderPass> lit_pass, lit_pass_a, lit_pass_b, lit_pass_drop, lit_pass_b_drop;
    Unique<VkRenderPass> shadow_pass, tm_pass, ao_pass, bloom_pass;

    Unique<VkPipeline> lit, add, alpha_add, modulate, modulate_2x, alpha_blend, add_glow, alpha_add_glow, alpha_blend_equal, alpha_blend_cover, alpha_blend_equal_cover, depth_prepass;
    Unique<VkPipeline> lit_plain, lit_plain_one_sided;
    std::vector<std::pair<VkPipeline, Unique<VkPipeline>>> no_fx;
    VkPipeline without_fx(VkPipeline general) const {
        for (const auto& [from, to] : no_fx)
            if (from == general) return to.get();
        return general;
    }
    Unique<VkPipeline> add_equal, alpha_add_equal, add_glow_equal, alpha_add_glow_equal;
    static bool cover_old();
    VkPipeline blend_over(bool cover) const { return cover && !cover_old() ? alpha_blend_cover.get() : alpha_blend.get(); }
    VkPipeline blend_over_equal(bool cover) const { return cover && !cover_old() ? alpha_blend_equal_cover.get() : alpha_blend_equal.get(); }
    Unique<VkPipeline> splat, splat_q[2];
    Unique<VkPipeline> shadow, shadow_cutout, shadow_facing, shadow_facing_cutout, shadow_still;
    Unique<VkPipeline> part, part_add, part_alpha_blend, part_alpha_blend_cover, part_glow, part_glow_add, part_glow_alpha_blend;
    Unique<VkPipeline> tonemap, bloom, ao_a, ao_b;
    Unique<VkSampler> splat_sampler_q[2];

    void create_layouts(const GpuContext& gpu);
    void create_lit_passes(const GpuContext& gpu);
    void create_lit(const GpuContext& gpu, const FixedState& fixed);
    void create_splat(const GpuContext& gpu, const FixedState& fixed, bool live_quality);
    void create_shadow_pass(const GpuContext& gpu);
    void create_shadow(const FixedState& fixed, std::uint32_t shadow_dim, float raster_const, float raster_slope);
    void create_particle(const GpuContext& gpu, const FixedState& fixed);
    void create_tonemap_pass(const GpuContext& gpu, VkFormat ldr_format);
    void create_ao_pass(const GpuContext& gpu);
    void create_bloom_pass(const GpuContext& gpu);
    void create_post(const GpuContext& gpu, const FixedState& fixed, VkFormat ldr_format);

    VkSampler splat_sampler(const GpuContext& gpu) const { return terrain_q == 0 ? gpu.linear.get() : splat_sampler_q[terrain_q - 1].get(); }
    VkPipeline splat_pipeline() const { return terrain_q == 0 ? splat.get() : splat_q[terrain_q - 1].get(); }
};

}
