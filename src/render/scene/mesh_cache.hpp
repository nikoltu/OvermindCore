#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "gpu_context.hpp"
#include "mesh_build.hpp"
#include "omc/formats/m3.hpp"
#include "omc/render/mat4.hpp"
#include "omc/render/shadow_mesh.hpp"
#include "omc/render/vk_helpers.hpp"
#include "omc/render/vk_raii.hpp"
#include "scene_pipelines.hpp"
#include "texture_cache.hpp"

namespace omc::render {

struct BoneBox {
    std::uint32_t draw;
    int bone;
    std::array<Vec3, 2> box;
};

struct SceneMesh {
    Buffer vbuf;
    Buffer ibuf;
    Vec3 lmin{0, 0, 0}, lmax{0, 0, 0};
    float reach = -1.0f;
    std::vector<Draw> draws;
    std::vector<std::array<int, 11>> draw_tex;
    std::vector<std::uint16_t> draw_gone;
    bool layer_gone(std::size_t d, int slot) const { return d < draw_gone.size() && (draw_gone[d] >> slot & 1u) != 0; }
    std::vector<std::array<float, 16>> draw_maskx;
    std::vector<std::array<float, 2>> draw_mask2_shift;
    bool any_maskx = false;
    std::vector<std::array<float, 24>> draw_fres;
    bool any_fres = false;
    std::vector<std::array<float, 4>> draw_env;
    bool any_env = false;
    bool any_displace = false;
    bool any_soft = false;
    int still_rows = -1;
    std::vector<std::array<float, 4>> still_anim;
    std::vector<VkDescriptorSet> draw_set;
    std::uint64_t version = 0;
    std::vector<std::uint8_t> draw_uvx;
    bool any_uvx = false, any_glow_moved = false;
    std::vector<std::array<float, 2>> draw_masklv;
    bool any_masklv = false;
    std::vector<std::uint8_t> draw_masklv_anim;
    std::vector<float> draw_specm;
    std::vector<float> draw_spec_anim;
    bool any_specm = false;
    std::vector<std::array<float, 3>> draw_specl;
    std::vector<std::uint8_t> draw_specluma;
    std::vector<std::array<float, 3>> draw_tri;
    std::vector<std::uint16_t> draw_uvsrc;
    std::vector<std::array<Vec3, 2>> draw_box;
    std::vector<std::uint8_t> draw_box_static;
    std::vector<BoneBox> bone_box;
    bool any_uvsrc = false;
    std::vector<std::uint8_t> draw_axis_clamp;
    bool any_axis_clamp = false;
    const formats::Model* at = nullptr;
    std::weak_ptr<const std::uint64_t> alive;
    std::shared_ptr<ShadowJob> shadow;
    Buffer shadow_ibuf;
    std::vector<std::uint32_t> draw_same;
    std::uint64_t used = 0;
};

void find_same_draws(SceneMesh& mesh, const std::vector<std::uint32_t>& tri);
void want_shadow_lists(SceneMesh& mesh, const formats::Model& m, const std::vector<std::uint32_t>& tri, const std::vector<Vertex>& verts);

struct TerrainSplat {
    Image diffuse_arr, weight_arr;
    Image normal_arr;
    VkDescriptorSet set = VK_NULL_HANDLE;
    float extent[2] = {0, 0};
    std::weak_ptr<const std::uint64_t> alive;
};

struct MeshCache {
    Unique<VkDescriptorPool> pool;
    std::vector<Unique<VkDescriptorPool>> pools_extra;
    std::vector<VkDescriptorSet> free_sets;
    std::uint64_t dropped = 0;
    std::unordered_map<std::uint64_t, SceneMesh> meshes;
    std::unordered_map<const formats::Model*, std::uint64_t> model_at;
    bool shadow_lists = shadow_lists_wanted(shadow_switches(), false, {});

    Unique<VkDescriptorPool> splat_pool;
    std::vector<Unique<VkDescriptorPool>> splat_pools_extra;
    std::vector<VkDescriptorSet> free_splat_sets;
    std::unordered_map<std::uint64_t, TerrainSplat> splats;

    void create_pool(const GpuContext& gpu);
    void create_splat_pool(const GpuContext& gpu);
    SceneMesh& ensure(const GpuContext& gpu, UploadQueue& uploads, FrameRing& frames, const ScenePipelines& pipes, TextureCache& textures, const formats::Model& m, std::uint64_t version);
    TerrainSplat* ensure_splat(const GpuContext& gpu, UploadQueue& uploads, const ScenePipelines& pipes, const TextureCache& textures, const formats::Model& m);
    std::unordered_map<std::uint64_t, SceneMesh>::iterator drop(FrameRing& frames, std::unordered_map<std::uint64_t, SceneMesh>::iterator it);
    void limit_pictures(UploadQueue& uploads, FrameRing& frames, FrameSlots& slots, TextureCache& textures, std::size_t limit);
    bool drop_dead(UploadQueue& uploads, FrameRing& frames, FrameSlots& slots, TextureCache& textures);
    void bind_splat_samplers(const GpuContext& gpu, const ScenePipelines& pipes) const;

private:
    struct Near {
        std::uint64_t key = 0, version = 0;
        SceneMesh* mesh = nullptr;
    };
    std::array<Near, 512> near_{};

    void create_sets(const GpuContext& gpu, const ScenePipelines& pipes, const TextureCache& textures, SceneMesh& mesh);
    void write_splat_set(const GpuContext& gpu, const ScenePipelines& pipes, TerrainSplat& ts);
};

}
