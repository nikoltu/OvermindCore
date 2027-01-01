#include "scene_internal.hpp"
#include "omc/render/volume_light.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/render/gpu_report.hpp"
#include "omc/render/quality.hpp"
#include <functional>

#include "omc/render/queue_lock.hpp"
#include "omc/render/texture_decode.hpp"

namespace omc::render {

SceneRenderer::SceneRenderer(VkPhysicalDevice pd, VkDevice dev, VkQueue queue,
                             uint32_t gfx_family, uint32_t width, uint32_t height,
                             VkFormat ldr_format, const casc::Storage* storage,
                             std::string texture_root, const Tunables& tun)
    : gpu_(pd, dev, queue, gfx_family, tun.upload_batch_mb * 1048576u), tun_(tun), frames_(tun.frames_in_flight) {
    tun_.light_dir = normalize(tun_.light_dir);
    textures_.storage = storage;
    textures_.texture_root = std::move(texture_root);
    textures_.max_dim = tun_.max_texture_dim;
    textures_.halve = tun_.halve_textures;
    targets_.width = width;
    targets_.height = height;
    targets_.ldr_format = ldr_format;
    pipes_.shared = SharedPipelines::of(gpu_.dev, gpu_.pd);
    if (tun_.live_quality) {
        textures_.top_off = texture_cut();
        world_top_level_off() = textures_.top_off;
    }
    if (const char* sd = std::getenv("OMC_SHADOW_DIM")) {
        const int v = std::atoi(sd);
        if (v >= 1024 && v <= 8192) tun_.shadow_dim = uint32_t(v);
    }
    tun_.shadow_dim = std::min(tun_.shadow_dim, gpu_.image_limit);
    shadow_.base_dim = tun_.shadow_dim;
    for (std::size_t i = 0; i < frames_.count() && tun_.gpu_timing; ++i)
        slots_.at[i].timer.init(gpu_.pd, gpu_.dev, gpu_.family, tun_.gpu_timing == 2 ? "gpu.portrait" : "gpu.frame", tun_.gpu_timing == 1, tun_.gpu_timing == 3);

    gpu_.create_pool();
    gpu_.create_samplers();
    fog_.upload(gpu_, uploads_, frames_, slots_, targets_.tm_set, 1, 1, {0, 0, 0, 0});

    pipes_.create_layouts(gpu_);

    shadow_.lent = tun_.shared_shadow;
    if (!shadow_.lent) shadow_.create_image(gpu_, tun_.shadow_dim);
    slots_.create_sets(gpu_, frames_.count(), pipes_.global_layout.get(), shadow_.image().view.get(), fog_.image.view.get());
    fog_.upload_creep(gpu_, uploads_, frames_, slots_, 1, 1, {0});

    meshes_.create_pool(gpu_);
    slots_.create_pools(gpu_, frames_.count());

    textures_.create_defaults(gpu_, uploads_, slots_);

    PipelineBatch batch(*pipes_.shared);
    const FixedState fixed(targets_.width, targets_.height);
    pipes_.create_lit_passes(gpu_);
    pipes_.create_lit(batch, gpu_, fixed);
    if (!volume_light_old()) pipes_.create_volume(gpu_, fixed);
    pipes_.create_splat(batch, gpu_, fixed, tun_.live_quality);
    meshes_.create_splat_pool(gpu_);
    pipes_.create_shadow_pass(gpu_);
    shadow_.create_framebuffer(gpu_, pipes_.shadow_pass.get(), tun_.shadow_dim, "vkCreateFramebuffer(shadow)");
    pipes_.create_shadow(batch, fixed, tun_.shadow_dim, tun_.raster_const, tun_.raster_slope);
    pipes_.create_particle(batch, gpu_, fixed);
    pipes_.create_tonemap_pass(gpu_, targets_.ldr_format, tun_.live_quality);
    targets_.create_tonemap_set(gpu_, pipes_.tm_layout.get(), fog_.image.view.get());
    pipes_.create_ao_pass(gpu_);
    pipes_.create_bloom_pass(gpu_);
    targets_.create_bloom_sets(gpu_, pipes_.tm_layout.get());
    targets_.create(gpu_, uploads_, pipes_, slots_, tun_.shared_targets.get());
    pipes_.create_post(batch, gpu_, fixed, targets_.ldr_format);
    batch.run();
}

void SceneRenderer::sync_live_quality() {
    const RenderQuality& q = render_quality();
    const uint32_t dim = q.shadow_dim >= 2048 ? shadow_.base_dim : std::max<uint32_t>(256, q.shadow_dim);
    if (dim != tun_.shadow_dim) set_shadow_dim(dim);
    const std::uint8_t tq = pipes_.splat_q[0].get() ? std::min<std::uint8_t>(2, std::uint8_t(q.terrain)) : 0;
    if (tq != pipes_.terrain_q) set_terrain_quality(tq);
}

int SceneRenderer::texture_cut() const {
    if (tun_.max_texture_dim != 0) return 0;
    return std::max(render_quality().texture_cut(), texture_choice(gpu_.pd).top_level ? 0 : 1);
}

void SceneRenderer::follow_texture_level() {
    const int cut = texture_cut();
    if (cut == textures_.top_off) return;
    uploads_.retire(true);
    textures_.top_off = cut;
    world_top_level_off() = cut;
    drop_unused({});
    for (auto& kv : meshes_.splats) {
        frames_.after([this, set = kv.second.set] { meshes_.free_splat_sets.push_back(set); });
        frames_.keep(std::move(kv.second));
    }
    meshes_.splats.clear();
}

void SceneRenderer::set_terrain_quality(std::uint8_t q) {
    queue_drain(gpu_.dev, gpu_.queue);
    pipes_.terrain_q = q;
    meshes_.bind_splat_samplers(gpu_, pipes_);
}

std::size_t SceneRenderer::gpu_bytes_estimate() const {
    std::size_t b = textures_.total_bytes;
    if (!shadow_.lent) b += std::size_t(tun_.shadow_dim) * tun_.shadow_dim * 4;
    b += std::size_t(still_.dim) * still_.dim * 4;
    if (!tun_.shared_targets) b += std::size_t(targets_.width) * targets_.height * (8 + 8 + 4 + 4 + 4) + std::size_t(targets_.bloom_w) * targets_.bloom_h * 8 * 3;
    return b;
}

}
