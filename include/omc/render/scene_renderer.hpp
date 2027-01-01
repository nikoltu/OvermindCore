#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "omc/render/frame_poses.hpp"
#include "omc/render/depth_format.hpp"
#include "omc/render/fog_field.hpp"
#include "omc/render/image_limit.hpp"
#include "omc/render/shared_pipelines.hpp"
#include "omc/render/texture_decode.hpp"
#include "omc/render/frame_ring.hpp"
#include "omc/render/upload_queue.hpp"
#include "omc/render/gpu_prof.hpp"
#include "omc/render/light_rig.hpp"
#include "omc/render/scene.hpp"
#include "omc/render/shadow_fit.hpp"
#include "omc/render/vk_helpers.hpp"
#include "omc/render/vk_raii.hpp"
#include "mesh_build.hpp"
#include "scene/fog_textures.hpp"
#include "scene/frame_scratch.hpp"
#include "scene/gpu_context.hpp"
#include "scene/mesh_cache.hpp"
#include "scene/render_targets.hpp"
#include "scene/scene_pipelines.hpp"
#include "scene/shadow_map.hpp"
#include "scene/shadow_still.hpp"
#include "scene/texture_cache.hpp"

namespace omc::casc {
class Storage;
}
namespace omc::data {
struct EnvLight;
}

namespace omc::render {

struct DecodedTexture;

struct SceneTargets {
    Image color, copy, ldr, depth, depth_copy, bloom_a, bloom_b, bloom_c;
    std::uint64_t generation = 0;
    int drawing = 0;
    std::chrono::steady_clock::time_point used{};
    bool filled() const { return color.img.get() != VK_NULL_HANDLE; }
    void clear();
};

struct BlendedDraw;
struct FrameRecord;
struct TonemapPC;
struct PixelShot;
enum class PixelPass : std::uint8_t;
enum class PixelBlend : std::uint32_t;

class SceneRenderer {
public:
    FramePoses& frame_poses() { return scratch_.poses; }
    std::unordered_set<std::uint64_t>& particle_models() { return scratch_.particle_models; }
    struct ParticleVertex {
        float pos[3];
        float uv[2];
        float color[4];
        float fog[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        float tile[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        float dtile[2] = {1.0f, 1.0f};
    };
    struct ParticleGroup {
        int tex;
        uint32_t first;
        uint32_t count;
        uint32_t blend = 3;
        int mask_tex = -1;
        float mask_code = 0.0f;
        float mask_mul = 1.0f, mask_add = 0.0f;
        int mask2_tex = -1;
        float mask2_code = 0.0f, mask2_mul = 1.0f, mask2_add = 0.0f;
        bool glow = false;
        float emis[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        int emis_tex = -1;
        bool mask_alone = false;
        float depth_blend = 0.0f;
        bool displace = false;
    };

    struct Tunables {
        float exposure = 1.0f;
        int32_t curve = 0;
        float white_point = 1.85f;
        float col_blend = 0.0f;
        float col_contrast = 1.0f;
        float col_hue = 0.0f;
        float col_saturation = 1.0f;
        float col_lightness = 0.0f;
        float col_brightness = 1.0f, col_input_low = 0.0f, col_input_high = 1.0f, col_input_gamma = 1.0f;
        bool col_levels = false;
        float bloom_threshold = 0.0f, bloom_gain = 0.0f, bloom_scale = 0.0f;
        Vec3 light_dir{-0.4f, -0.6f, -0.7f};
        uint32_t shadow_dim = 2048;
        float depth_bias = 0.0015f;
        float shadow_strength = 1.0f;
        float raster_const = 1.25f;
        float raster_slope = 1.75f;
        float fit_pad = 0.5f;
        float gloss = 24.0f;
        float spec_strength = 1.0f;
        LightRig rig;
        float rig_shadow_floor = 0.51f;
        bool camera_fit_shadow = false;
        float shadow_clip = 0.0f;
        float clear_color[3] = {0.06f, 0.07f, 0.09f};
        float shadow_penumbra = 0.0f;
        float creep_spec_mult = 0.0f, creep_spec_exp = 0.0f;
        float terrain_diffuse = 1.0f, terrain_spec = 0.0f, terrain_spec_exp = 100.0f;
        bool gamma_space = false;
        bool spec_no_energy_dim = false;
        int32_t hdr_operator = 0;
        float hdr_ambient_mult = 1.0f, hdr_diffuse_mult = 1.0f, hdr_emis_mult = 1.0f;
        float ao_radius = 0.1f, ao_power = 1.97f, ao_no_occlusion = 0.02f;
        float ao_detail_radius = 0.023f, ao_detail_power = 3.61f, ao_detail_no_occlusion = 0.015f;
        float hdr_spec_mult = 1.0f;
        float planar_scale[2] = {0.09375f, 0.09375f}, planar_offset[2] = {0.0f, 0.0f};
        bool height_fog = false;
        float fog_color[3] = {0, 0, 0};
        float fog_density = 0.0f, fog_falloff = 0.0f, fog_start = 0.0f;
        std::shared_ptr<Image> shared_shadow;
        std::shared_ptr<SceneTargets> shared_targets;
        uint32_t max_texture_dim = 0;
        bool halve_textures = false;
        std::size_t upload_batch_mb = upload_limit_old() ? 0 : upload_batch_budget_mb();
        std::uint8_t gpu_timing = 0;
        bool live_quality = false;
        std::uint8_t frames_in_flight = 1;
    };
    static bool request_model_textures(const formats::Model& m, const casc::Storage* storage, const std::string& texture_root,
                                       uint32_t max_dim);
    std::size_t gpu_bytes_estimate() const;
    bool has_mesh(const formats::Model* m) const { return meshes_.meshes.count(model_key(*m)) != 0 || meshes_.model_at.count(m) != 0; }
    static bool model_key_old();
    static std::uint64_t model_key(const formats::Model& m) {
        return model_key_old() ? std::uint64_t(reinterpret_cast<std::uintptr_t>(&m)) : m.identity.value();
    }
    std::size_t cached_meshes() const { return meshes_.meshes.size(); }
    std::size_t cached_splats() const { return meshes_.splats.size(); }
    std::size_t cached_textures() const { return textures_.pictures.size() - textures_.free_slots.size(); }
    bool preload_model_textures(const formats::Model& m, std::size_t byte_budget);
    bool upload_pictures(const formats::Model& m, std::size_t& bytes, PictureSlice& slice);
    std::size_t upload_mesh(const formats::Model& m, std::uint64_t version);

    SceneRenderer(VkPhysicalDevice pd, VkDevice dev, VkQueue queue, uint32_t gfx_family,
                  uint32_t width, uint32_t height, VkFormat ldr_format,
                  const casc::Storage* storage, std::string texture_root,
                  const Tunables& tun);
    SceneRenderer(VkPhysicalDevice pd, VkDevice dev, VkQueue queue, uint32_t gfx_family,
                  uint32_t width, uint32_t height, VkFormat ldr_format,
                  const casc::Storage* storage, std::string texture_root)
        : SceneRenderer(pd, dev, queue, gfx_family, width, height, ldr_format, storage,
                        std::move(texture_root), Tunables()) {}

    void set_environment(const data::EnvLight& env);
    void set_fog(const FogField& fog);
    float fog_alpha_at(float x, float y) const;
    bool fog_field_contains(float x, float y) const {
        return !fog_.present || fog_.world_w <= 0.0f || fog_.world_h <= 0.0f || (x >= 0.0f && y >= 0.0f && x <= fog_.world_w && y <= fog_.world_h);
    }
    void resize(uint32_t w, uint32_t h);
    void ensure_targets();
    void retire_uploads() { if (!upload_limit_old()) uploads_.retire(false); }
    uint32_t lit_drawn() const { return scratch_.lit_drawn; }
    uint32_t lit_culled() const { return scratch_.lit_culled; }
    uint32_t lit_light() const { return scratch_.lit_light; }
    uint32_t shadow_culled() const { return scratch_.shadow_culled; }
    static void apply_environment(Tunables& tun, const data::EnvLight& env);
    const Tunables& tunables() const { return tun_; }
    void restore(const Tunables& kept) { tun_ = kept; }

    int resolve_texture(const formats::Model& m, int material, const char* usage, int def) { return textures_.resolve(gpu_, uploads_, m, material, usage, def); }
    int default_white() const { return textures_.white; }
    Vec3 trail_origin(std::uint64_t key, float now_s, float age_s, const Vec3& current) const { return scratch_.trail_origin(key, now_s, age_s, current); }
    void trail_note(std::uint64_t key, float now_s, const Vec3& current) { scratch_.trail_note(key, now_s, current); }
    size_t lights_seen() const { return scratch_.lights_seen; }
    size_t lights_drawn() const { return scratch_.lights_drawn; }
    size_t lamps_casting() const { return scratch_.lamps_casting; }

    void prepare(const std::vector<const SceneInstance*>& live, const std::vector<const SceneInstance*>* light_only = nullptr);

    void record(VkCommandBuffer cmd, const std::vector<const SceneInstance*>& live,
                const Camera& cam,
                const std::vector<ParticleVertex>& pverts = {},
                const std::vector<ParticleGroup>& pgroups = {});

    Vec3 aabb_min() const { return scratch_.aabb_min; }
    Vec3 aabb_max() const { return scratch_.aabb_max; }

    struct WindowPicture {
        VkFramebuffer frame = VK_NULL_HANDLE;
        VkImage image = VK_NULL_HANDLE;
    };
    Unique<VkFramebuffer> window_frame(VkImageView view, std::uint32_t w, std::uint32_t h) const;
    void show_in(const WindowPicture& to) { window_ = to; }
    VkImage light_image() const { return targets_.color.img.get(); }
    VkImage ldr_image() const { return targets_.ldr.img.get(); }
    VkFormat ldr_format() const { return targets_.ldr_format; }
    uint32_t width() const { return targets_.width; }
    uint32_t height() const { return targets_.height; }
    GpuPassTimer& gpu_timer() { return now().timer; }
    FrameRing& frames() { return frames_; }

private:
    GpuContext gpu_;
    RenderTargets targets_;
    VolumeSums volume_sums_;
    ScenePipelines pipes_;

    bool boxed_without_pose(const SceneInstance& inst);
    std::array<Vec3, 2> still_box(const SceneInstance& inst);
    std::array<Vec3, 2> rough_box(const SceneInstance& inst);
    void find_lamps(const std::vector<const SceneInstance*>& lit);
    std::array<Vec3, 2> posed_box(const SceneInstance& inst);
    bool moves_past_box(const SceneInstance& inst) const;
    std::array<Vec3, 2> farthest_box(const SceneInstance& inst);
    std::array<Vec3, 2> moved_box(const SceneInstance& inst);
    void want_moved(const std::vector<const SceneInstance*>& live, const std::vector<std::size_t>& which);
    float drawn_time(const SceneInstance& inst);
    void settle_boxes(const std::vector<const SceneInstance*>& live, const std::vector<std::size_t>& which);
    Tunables tun_;

    SceneMesh& ensure_mesh(const formats::Model& m, std::uint64_t version = 0) { return meshes_.ensure(gpu_, uploads_, frames_, pipes_, textures_, m, version); }
    TerrainSplat* ensure_splat(const formats::Model& m) { return meshes_.ensure_splat(gpu_, uploads_, pipes_, textures_, m); }
    void drop_unused(const std::vector<const SceneInstance*>& live);

    void sync_live_quality();
    int texture_cut() const;
    void follow_texture_level();
    void set_shadow_dim(uint32_t dim);
    void set_terrain_quality(std::uint8_t q);

    TextureCache textures_;
    MeshCache meshes_;
    ShadowMap shadow_, lamps_;
    std::array<std::uint64_t, 4> lamp_holds_{};
    HeldShadowBox shadow_box_;
    ShadowStill still_;
    FogTextures fog_;
    FrameSlots slots_;
    FrameSlot& now() { return slots_.at[frames_.slot()]; }
    FrameScratch scratch_;
    void upload_bones(const std::vector<const SceneInstance*>& live, const Camera& cam);

    struct ShadowPass;
    struct BloomStep;
    void record_start(FrameRecord& fr);
    void fit_light(FrameRecord& fr);
    void view_globals(FrameRecord& fr);
    void rig_globals(FrameRecord& fr);
    void ground_globals(FrameRecord& fr);
    void light_globals(FrameRecord& fr);
    void kernel_globals(FrameRecord& fr);
    void tone_globals(FrameRecord& fr);
    void record_globals(FrameRecord& fr);
    void cull_instances(FrameRecord& fr);
    bool instance_shows(const FrameRecord& fr, std::size_t i, bool displacing);
    void fill_draw_fx(const FrameRecord& fr, FxAsk& ask, FxPart& part, std::size_t d) const;
    void take_fx_parts(FrameRecord& fr);
    void fill_fx_records(FrameRecord& fr);
    void share_fx_rows(const std::vector<const SceneInstance*>& live);
    void fill_light_lists(FrameRecord& fr);
    void upload_records(FrameRecord& fr);
    VkDescriptorSet old_bone_set(FrameRecord& fr, std::size_t& bidx, const std::vector<float>& flat);
    void upload_bones_old(FrameRecord& fr);
    void record_bones(FrameRecord& fr);
    void upload_particles(FrameRecord& fr);
    void choose_copies(FrameRecord& fr);
    void draw_particle_groups(FrameRecord& fr);
    void record_particles(FrameRecord& fr);
    void bind_shadow(const FrameRecord& fr, ShadowPass& pass, VkPipeline want);
    void bind_caster(const FrameRecord& fr, ShadowPass& pass, const SceneInstance& inst, const SceneMesh& mesh, std::size_t i);
    void bind_list(const FrameRecord& fr, ShadowPass& pass, VkBuffer list);
    const ShadowLists* shadow_lists_of(const SceneInstance& inst, SceneMesh& mesh, ShadowPass& pass);
    void draw_caster(const FrameRecord& fr, ShadowPass& pass, std::size_t i, std::size_t caster_first, std::size_t caster_end);
    void draw_casters(FrameRecord& fr, ShadowPass& pass, const std::vector<std::uint8_t>& shown);
    bool caster_still(const SceneInstance& inst);
    void draw_planned(const FrameRecord& fr, ShadowPass& pass, bool moving, bool still);
    void open_shadow(const FrameRecord& fr, VkFramebuffer to);
    void open_shadow_part(const FrameRecord& fr, const VkRect2D& part);
    VkRect2D caster_texels(const FrameRecord& fr, const ShadowPass& pass, const ShadowLater& l);
    VkRect2D shadow_part(const FrameRecord& fr, ShadowPass& pass);
    StillPlan::Step plan_still(FrameRecord& fr, ShadowPass& pass);
    void record_shadow(FrameRecord& fr);
    void fit_lamp_map();
    void lamp_globals(FrameRecord& fr, const std::vector<FrameLight>& lights, std::size_t count);
    void record_lamp_shadows(FrameRecord& fr);
    void begin_lit_pass(FrameRecord& fr, const std::vector<std::size_t>& order);
    void set_lit_state(FrameRecord& fr);
    bool rows_stand(const SceneInstance& inst, SceneMesh& mesh);
    bool commands_stand(const SceneInstance& inst, SceneMesh& mesh);
    std::uint64_t kept_key(const FrameRecord& fr, std::size_t i, const SceneMesh& mesh);
    void fill_draw_rows(FrameRecord& fr);
    void plan_kept(FrameRecord& fr, const std::vector<std::size_t>& order);
    void begin_part(const FrameRecord& fr, VkCommandBuffer cmd, bool again);
    void open_part(FrameRecord& fr);
    void close_part(FrameRecord& fr);
    void end_parts(FrameRecord& fr);
    void draw_kept(FrameRecord& fr, std::size_t i);
    void draw_opaque(FrameRecord& fr, std::size_t i);
    const std::vector<std::size_t>& parts_from_front(const FrameRecord& fr, std::size_t i, const SceneMesh& mesh);
    const std::vector<std::size_t>& things_from_front(const FrameRecord& fr, bool grouped);
    void bind_opaque(const FrameRecord& fr, std::size_t i);
    void draw_solid(FrameRecord& fr, std::size_t i, std::size_t d, const float mpc[4], VkPipeline want);
    void draw_cutouts(FrameRecord& fr);
    void record_backdrop(FrameRecord& fr);
    void record_opaque(FrameRecord& fr);
    void record_ground(FrameRecord& fr);
    void copy_depth(const FrameRecord& fr);
    void plan_copies(FrameRecord& fr);
    void record_ssao(const FrameRecord& fr);
    void copy_colour(const FrameRecord& fr);
    void record_copies(FrameRecord& fr);
    void copy_for_displacers(FrameRecord& fr);
    void find_volumes(FrameRecord& fr);
    void record_volumes(const FrameRecord& fr);
    void push_volume(const FrameRecord& fr, std::size_t slot, std::size_t draw);
    void draw_volume(const FrameRecord& fr, std::size_t inst, std::size_t draw);
    bool displaces(const FrameRecord& fr, const BlendedDraw& d);
    bool additive_light(const FrameRecord& fr, const BlendedDraw& d);
    void order_blended(FrameRecord& fr);
    void draw_blended(FrameRecord& fr, const BlendedDraw& bd, VkPipeline& bound, bool depth_only = false);
    bool depth_first_light(const FrameRecord& fr, const BlendedDraw& bd);
    void draw_blended_list(FrameRecord& fr, bool backdrop);
    void record_blended(FrameRecord& fr);
    void post_view_constants(const FrameRecord& fr, TonemapPC& tm);
    void depth_for_reading(const FrameRecord& fr);
    TonemapPC tonemap_constants(const FrameRecord& fr);
    void draw_bloom_step(VkCommandBuffer cmd, const BloomStep& st);
    void record_bloom(const FrameRecord& fr, TonemapPC& tm);
    void record_tonemap(const FrameRecord& fr, const TonemapPC& tm);
    WindowPicture window_;
    void tap_mesh(const FrameRecord& fr, PixelPass pass, PixelBlend blend, std::size_t i, std::size_t d, const float* push);
    void tap_surface(const FrameRecord& fr, PixelPass pass, PixelBlend blend, std::size_t i, std::size_t d, const float team[4], const float mat[4]);
    void tap_particles(const FrameRecord& fr, std::size_t g, const float push[32]);
    void record_pixel_ids(const FrameRecord& fr, PixelShot& shot);

    UploadQueue uploads_;
    FrameRing frames_;
};

void build_particles(SceneRenderer& sr, const std::vector<const SceneInstance*>& live,
                     const Camera& cam,
                     std::vector<SceneRenderer::ParticleVertex>& pverts,
                     std::vector<SceneRenderer::ParticleGroup>& pgroups);

}
