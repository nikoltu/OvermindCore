#include "frame_record.hpp"

#include "omc/render/look_env.hpp"
#include "draw_boxes.hpp"
#include "omc/render/camera_control.hpp"
#include "clip_blend.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>

namespace omc::render {

static void trace_opaque_draw(const char* dt, const SceneInstance& inst, int mi) {
    if (dt[0] == '*' && mi >= 0 && std::size_t(mi) < inst.model->materials.size()) {
        static std::set<std::string> names;
        if (names.insert(inst.model->materials[mi].name + "#" + std::to_string(inst.model->vertex_count)).second) {
            std::fprintf(stderr, "[drawtrace] material '%s' (model verts %u, team.a %.2f, flags 0x%08x, blend %u, spec %.1f)\n", inst.model->materials[mi].name.c_str(), inst.model->vertex_count, double(inst.team[3]),
                         inst.model->materials[mi].flags, unsigned(inst.model->materials[mi].blend_mode), double(inst.model->materials[mi].specularity));
            if (dt[1] == '+')
                for (const formats::M3Layer& L : inst.model->materials[mi].layers)
                    if (!L.image_path.empty()) std::fprintf(stderr, "[drawtrace]   %s %s (uv source %u, word36 0x%x, v%u; uv offset %.3f %.3f flags %u id %08x, tiling %.2f %.2f)\n", L.usage.c_str(), L.image_path.c_str(),
                                                            unsigned(L.word40), unsigned(L.word36), unsigned(L.layr_version), double(L.anim.uv_offset[0]), double(L.anim.uv_offset[1]),
                                                            unsigned(L.anim.uv_offset_flags), unsigned(L.anim.uv_offset_id), double(L.anim.uv_tiling[0]), double(L.anim.uv_tiling[1]));
        }
    }
    if (mi >= 0 && std::size_t(mi) < inst.model->materials.size() &&
        inst.model->materials[mi].name.find(dt) != std::string::npos) {
        static int seen = 0;
        if (seen++ < 4)
            std::fprintf(stderr, "[drawtrace] '%s' reaches the opaque loop: blend %u alpha-blended %d additive %d cliff-skin %d opacity %.2f team.a %.2f\n",
                         inst.model->materials[mi].name.c_str(), unsigned(inst.model->materials[mi].blend_mode),
                         int(formats::material_is_alpha_blended(inst.model->materials[mi])), int(formats::material_is_additive(inst.model->materials[mi])),
                         int(inst.model->cliff_skin_opaque), double(inst.opacity), double(inst.team[3]));
    }
}

static void opaque_constants(const FrameRecord& fr, const SceneInstance& inst, int mi, float mpc[4]) {
    const bool unlit = (inst.model->materials[mi].flags & 0x10u) != 0 && inst.model->materials[mi].blend_mode == formats::kBlendOpaque && OMC_LOOK_ENV("OMC_OPAQUE_UNLIT");
    mpc[0] = unlit ? -1.0f : inst.model->materials[mi].specularity;
    static const bool kTwoSidedO = std::getenv("OMC_NO_TWO_SIDED") == nullptr;
    if (kTwoSidedO && (inst.model->materials[mi].flags & 0x8u) != 0 && !inst.model->vertex_alpha_coverage) mpc[0] += 100000.0f;
    static const bool kOpaqueCull = std::getenv("OMC_OPAQUE_ALL_FACES") == nullptr;
    if (kOpaqueCull && (inst.model->materials[mi].flags & 0x8u) == 0 && inst.model->materials[mi].blend_mode == formats::kBlendOpaque &&
        !inst.model->vertex_alpha_coverage)
        mpc[0] += 300000.0f;
    for (const formats::M3Layer& aol : inst.model->materials[mi].layers)
        if (aol.usage == "AmbientOcclusion" && aol.word40 == 1) mpc[2] = 0.25f;
    if (const char* au = fr.env.ao_uv) {
        const std::string m = au;
        mpc[2] = m == "uv1" ? 0.25f : m == "uv1v" ? 0.5f : m == "uv0v" ? 0.75f : 0.0f;
    }
    {
        const formats::M3Material& mm = inst.model->materials[mi];
        bool mask = false, second_uv = false;
        for (const formats::M3Layer& ly : mm.layers) {
            if (ly.usage == "AlphaMask") mask = true, second_uv = !ly.raw_record.empty() && ly.word40 == 1;
        }
        bool diffuse_rgb = false;
        static const bool kRgbCutout = std::getenv("OMC_RGB_CUTOUT") != nullptr;
        if (!kRgbCutout)
            for (const formats::M3Layer& ly : mm.layers)
                if (ly.usage == "Diffuse" && !ly.raw_record.empty() && ly.word44 == 0) diffuse_rgb = true;
        if (mm.cutout_thresh > 0 && !(diffuse_rgb && !mask)) mpc[1] = cutout_threshold(mm, &inst) * 0.5f;
        else if (!mask) mpc[1] = -1.0f;
        if (mpc[1] > 0.0f) mpc[2] += float(cutout_mask_channel(mm));
        static const bool kTeamAlways = std::getenv("OMC_TEAM_ALPHA_ALWAYS") != nullptr;
        if (!kTeamAlways)
            for (const formats::M3Layer& ly : mm.layers)
                if (ly.usage == "Diffuse") {
                    if (!ly.raw_record.empty() && ly.word44 == 0) mpc[3] = -1.0f;
                    break;
                }
        if (mpc[3] == -1.0f && mpc[1] > 0.0f && material_cutout_without_team(mm)) mpc[3] = -2.0f;
        static const bool kMaskTestOld = std::getenv("OMC_MASK_ALPHA_TEST_OLD") != nullptr;
        static const bool kMaskUvOld = std::getenv("OMC_MASK_CUTOUT_UV_OLD") != nullptr;
        if (!kMaskTestOld && (mpc[3] == 0.0f || (second_uv && !kMaskUvOld)) && mpc[1] > 0.0f && mm.blend_mode == formats::kBlendOpaque && cutout_mask_channel(mm) > 0)
            mpc[2] += 8.0f;
    }
}

static bool shell_draw(const SceneInstance& inst, int mi) {
    static const bool kShellBlend = std::getenv("OMC_NO_SHELL_BLEND") == nullptr;
    bool shell = false;
    if (kShellBlend && mi >= 0 && std::size_t(mi) < inst.model->materials.size() && !inst.model->cliff_skin_opaque &&
        inst.model->materials[mi].blend_mode == formats::kBlendAlphaBlend && !formats::material_is_alpha_blended(inst.model->materials[mi]))
        for (const formats::M3Material& om : inst.model->materials)
            if (formats::material_is_alpha_blended(om) && formats::material_alpha_mask(om)) { shell = true; break; }
    static const bool kUnmaskedDiffuse = !(std::getenv("OMC_UNMASKED_BLEND") && std::string(std::getenv("OMC_UNMASKED_BLEND")) == "opaque");
    if (kUnmaskedDiffuse && mi >= 0 && std::size_t(mi) < inst.model->materials.size() && !inst.model->cliff_skin_opaque &&
        !inst.model->vertex_alpha_coverage && inst.team[3] != -1.0f && inst.model->materials[mi].blend_mode == formats::kBlendAlphaBlend &&
        !formats::material_is_alpha_blended(inst.model->materials[mi]))
        shell = true;
    return shell;
}

static bool draws_blended(const SceneInstance& inst, int mi, bool shell) {
    if (mi >= 0 && std::size_t(mi) < inst.model->materials.size() && inst.model->materials[std::size_t(mi)].volume) return true;
    const bool refractive = inst.fx.kind == FxKind::Cloak || inst.fx.kind == FxKind::Water || inst.fx.kind == FxKind::Creep;
    return inst.opacity < 1.0f || refractive || shell ||
        (mi >= 0 && std::size_t(mi) < inst.model->materials.size() &&
         (formats::material_is_additive(inst.model->materials[mi]) || formats::material_is_modulate(inst.model->materials[mi]) ||
          (formats::material_is_alpha_blended(inst.model->materials[mi]) && !inst.model->cliff_skin_opaque)));
}

static VkPipeline opaque_pipeline(const ScenePipelines& pipes, const SceneInstance& inst, const float mpc[4]) {
    if (record_switches().lit_plain_old || inst.fx.kind != FxKind::None) return pipes.lit.get();
    const bool cuts = mpc[1] > -0.5f && (mpc[1] > 0.0f || inst.team[3] <= -1.5f);
    const bool one_sided = mpc[0] > 250000.0f;
    if (cuts || inst.team[3] >= 1.5f || (one_sided ? mpc[0] > 350000.0f : mpc[0] > 150000.0f)) return pipes.without_fx(pipes.lit.get());
    return one_sided ? pipes.lit_plain_one_sided.get() : pipes.lit_plain.get();
}

void SceneRenderer::bind_opaque(const FrameRecord& fr, std::size_t i) {
    const VkCommandBuffer cmd = fr.cmd;
    const SceneInstance& inst = *fr.live[i];
    const SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
    float pc[20];
    std::memcpy(pc, inst.world.m.data(), 64);
    for (std::size_t k = 0; k < 4; ++k) pc[16 + k] = inst.team[k];
    vkCmdPushConstants(cmd, pipes_.layout.get(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80, pc);
    const VkDeviceSize off = 0;
    const VkBuffer vb = mesh.vbuf.buf.get();
    vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
    vkCmdBindIndexBuffer(cmd, mesh.ibuf.buf.get(), 0, VK_INDEX_TYPE_UINT32);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 1, 1, &scratch_.bone_set[i], 0, nullptr);
}

void SceneRenderer::draw_solid(FrameRecord& fr, std::size_t i, std::size_t d, const float mpc[4], VkPipeline want) {
    const VkCommandBuffer cmd = fr.cmd;
    const SceneInstance& inst = *fr.live[i];
    const SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
    scratch_.lit_light += want != pipes_.lit.get();
    if (want != fr.lit_bound) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, want);
        fr.lit_bound = want;
    }
    push_draw(cmd, pipes_.layout.get(), mpc, scratch_.draw_row[i] + std::uint32_t(d));
    if (fr.tap) tap_surface(fr, PixelPass::Solid, PixelBlend::None, i, d, inst.team.data(), mpc);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 0, 1, &mesh.draw_set[d], 0, nullptr);
    vkCmdDrawIndexed(cmd, mesh.draws[d].index_count, 1, mesh.draws[d].first_index, 0, 0);
}

void SceneRenderer::draw_cutouts(FrameRecord& fr) {
    if (fr.cutouts.empty()) return;
    vkCmdBindDescriptorSets(fr.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 2, 1, &fr.frame.global_set, 0, nullptr);
    fr.lit_bound = VK_NULL_HANDLE;
    std::size_t at = SIZE_MAX;
    for (const CutoutDraw& c : fr.cutouts) {
        if (at != c.inst) bind_opaque(fr, c.inst);
        at = c.inst;
        draw_solid(fr, c.inst, c.draw, c.mpc, pipes_.without_fx(pipes_.lit.get()));
    }
    now().timer.mark(fr.cmd, "gpu.cutouts");
}

void SceneRenderer::begin_lit_pass(FrameRecord& fr, const std::vector<std::size_t>& order) {
    const VkCommandBuffer cmd = fr.cmd;
    const Camera& cam = fr.cam;
    VkClearValue clears[2];
    const float clear_share = cam.clear_black ? 0.0f : 1.0f;
    clears[0].color = {{tun_.clear_color[0] * clear_share, tun_.clear_color[1] * clear_share, tun_.clear_color[2] * clear_share, cam.transparent_clear ? 0.0f : 1.0f}};
    clears[1].depthStencil = {1.0f, 0};
    VkRenderPassBeginInfo rbi{};
    rbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    static const bool kDepthStoreOld = std::getenv("OMC_DEPTH_STORE_OLD") != nullptr;
    const bool fog_after = fog_.present && !fog_in_scene() && !cam.transparent_clear && fog_.world_w > 0.0f && fog_.world_h > 0.0f;
    const bool blur_after = dof_shows(cam);
    fr.drop_depth = !kDepthStoreOld && !fog_after && !blur_after;
    rbi.renderPass = fr.pass = (fr.need_copy || fr.ssao_on || fr.need_depth) ? pipes_.lit_pass_a.get() : fr.drop_depth ? pipes_.lit_pass_drop.get() : pipes_.lit_pass.get();
    rbi.framebuffer = targets_.lit_fb.get();
    rbi.renderArea = {{0, 0}, {targets_.width, targets_.height}};
    rbi.clearValueCount = 2;
    rbi.pClearValues = clears;
    plan_kept(fr, order);
    fill_draw_rows(fr);
    if (!fr.kept_at.empty()) fr.whole = cmd;
    vkCmdBeginRenderPass(cmd, &rbi, fr.whole ? VK_SUBPASS_CONTENTS_SECONDARY_COMMAND_BUFFERS : VK_SUBPASS_CONTENTS_INLINE);
    if (fr.whole) open_part(fr);
    else set_lit_state(fr);
}

void SceneRenderer::set_lit_state(FrameRecord& fr) {
    const VkCommandBuffer cmd = fr.cmd;
    {
        VkViewport dvp{0, 0, float(targets_.width), float(targets_.height), 0, 1};
        VkRect2D dsc{{0, 0}, {targets_.width, targets_.height}};
        vkCmdSetViewport(cmd, 0, 1, &dvp);
        vkCmdSetScissor(cmd, 0, 1, &dsc);
    }
    fr.lit_bound = pipes_.lit.get();
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fr.lit_bound);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 2, 1, &fr.frame.global_set, 0, nullptr);
}

static bool front_order_old() {
    static const bool old = std::getenv("OMC_FRONT_ORDER_OLD") != nullptr;
    return old;
}

static float depth_key(const Camera& cam, const std::array<Vec3, 2>& box) {
    const Vec3 mid{(box[0].x + box[1].x) * 0.5f, (box[0].y + box[1].y) * 0.5f, (box[0].z + box[1].z) * 0.5f};
    bool around = true;
    for (int a = 0; a < 3; ++a) around = around && axis(cam.eye, a) >= axis(box[0], a) && axis(cam.eye, a) <= axis(box[1], a);
    const float depth = dot(sub(mid, cam.eye), normalize(sub(cam.center, cam.eye)));
    return around || !std::isfinite(depth) ? 1e30f : depth;
}

static void order_by_depth(std::vector<std::size_t>& order, const std::vector<float>& depth) {
    std::sort(order.begin(), order.end(), [&depth](std::size_t a, std::size_t b) { return depth[a] != depth[b] ? depth[a] < depth[b] : a < b; });
}

const std::vector<std::size_t>& SceneRenderer::parts_from_front(const FrameRecord& fr, std::size_t i, const SceneMesh& mesh) {
    std::vector<std::size_t>& order = scratch_.part_order;
    order.clear();
    const std::size_t n = mesh.draws.size();
    if (front_order_old() || n < 2) return order;
    scratch_.order_depth.assign(n, 1e30f);
    for (std::size_t d = 0; d < n; ++d) {
        order.push_back(d);
        const std::array<Vec3, 2>* box = draw_box_now(scratch_, mesh, i, d);
        if (box && (*box)[0].x <= (*box)[1].x) scratch_.order_depth[d] = depth_key(fr.cam, turned_box(fr.live[i]->world, *box));
    }
    order_by_depth(order, scratch_.order_depth);
    return order;
}

const std::vector<std::size_t>& SceneRenderer::things_from_front(const FrameRecord& fr, bool grouped) {
    std::vector<std::size_t>& order = scratch_.thing_order;
    order.resize(fr.live.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    if (front_order_old() || grouped) return order;
    scratch_.order_depth.assign(order.size(), 1e30f);
    for (std::size_t i = 0; i < order.size() && i < scratch_.inst_aabb.size(); ++i)
        if (scratch_.in_view[i]) scratch_.order_depth[i] = depth_key(fr.cam, scratch_.inst_aabb[i]);
    order_by_depth(order, scratch_.order_depth);
    return order;
}

template <class T>
static void as_listed(std::vector<T>& draws) {
    std::sort(draws.begin(), draws.end(), [](const T& a, const T& b) { return a.inst != b.inst ? a.inst < b.inst : a.draw < b.draw; });
}

void SceneRenderer::draw_opaque(FrameRecord& fr, std::size_t i) {
    const SceneInstance& inst = *fr.live[i];
    SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
    bind_opaque(fr, i);
    const Mat4 clip = fr.view_proj * inst.world;
    const std::vector<std::size_t>& order = parts_from_front(fr, i, mesh);
    for (size_t at = 0; at < mesh.draws.size(); ++at) {
        const std::size_t d = order.empty() ? at : order[at];
        if (!fr.keeping && !record_switches().draw_cull_old && mesh.draws.size() > 1)
            if (const std::array<Vec3, 2>* box = draw_box_now(scratch_, mesh, i, d); box && box_outside_clip(clip, (*box)[0], (*box)[1])) {
                ++fr.draws_unseen;
                continue;
            }
        const int mi = mesh.draws[d].material;
        if (material_hidden(*inst.model, mi) || zero_mask_hidden(inst, mi)) continue;
        if (!region_visible(*inst.model, inst.seq, inst.time_ms, d, glayers(inst))) continue;
        if (fr.env.draw_trace) trace_opaque_draw(fr.env.draw_trace, inst, mi);
        float mpc[4] = {0.0f, 0.0f, 0.0f, 0.0f};
        if (mi >= 0 && std::size_t(mi) < inst.model->materials.size()) opaque_constants(fr, inst, mi, mpc);
        const bool shell = shell_draw(inst, mi);
        if (draws_blended(inst, mi, shell)) {
            BlendedDraw bd{i, d, eye_distance2(fr.cam, inst.world)};
            if (!record_switches().cloak_light_old && inst.fx.kind == FxKind::Cloak && !shell && mi >= 0 && std::size_t(mi) < inst.model->materials.size() &&
                !formats::material_is_additive(inst.model->materials[mi]) && !formats::material_is_alpha_blended(inst.model->materials[mi]) &&
                !formats::material_is_modulate(inst.model->materials[mi])) {
                bd.lit_body = true;
                std::memcpy(bd.body_mpc, mpc, sizeof(mpc));
                if (inst.opacity < 1.0f) bd.body_mpc[3] = inst.opacity;
            }
            fr.blended.push_back(bd);
            continue;
        }
        const VkPipeline want = opaque_pipeline(pipes_, inst, mpc);
        if (!record_switches().lit_plain_old && want == pipes_.without_fx(pipes_.lit.get())) {
            fr.cutouts.push_back({i, d, {mpc[0], mpc[1], mpc[2], mpc[3]}});
            continue;
        }
        draw_solid(fr, i, d, mpc, want);
    }
}

void SceneRenderer::record_backdrop(FrameRecord& fr) {
    const std::vector<const SceneInstance*>& live = fr.live;
    const auto shown = [&](std::size_t i) { return live[i]->backdrop && scratch_.in_view[i] && live[i]->model->vertex_count && !live[i]->model->has_splat_payload(); };
    bool any = false;
    for (std::size_t i = 0; i < live.size(); ++i) {
        if (!shown(i)) continue;
        any = true;
        draw_opaque(fr, i);
    }
    if (!any) return;
    as_listed(fr.cutouts);
    as_listed(fr.blended);
    draw_cutouts(fr);
    fr.cutouts.clear();
    draw_blended_list(fr, true);
    fr.blended.clear();
    VkClearAttachment depth{};
    depth.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    depth.clearValue.depthStencil = {1.0f, 0};
    const VkClearRect all{{{0, 0}, {targets_.width, targets_.height}}, 0, 1};
    vkCmdClearAttachments(fr.cmd, 1, &depth, 1, &all);
    if (fr.tap) fr.tap->draws.emplace_back().pass = PixelPass::ClearDepth;
    vkCmdBindDescriptorSets(fr.cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 2, 1, &fr.frame.global_set, 0, nullptr);
    fr.lit_bound = VK_NULL_HANDLE;
}

void SceneRenderer::record_opaque(FrameRecord& fr) {
    const std::vector<const SceneInstance*>& live = fr.live;
    const bool gpu_groups = now().timer.grouped();
    const std::vector<std::size_t>& order = things_from_front(fr, gpu_groups);
    begin_lit_pass(fr, order);
    scratch_.lit_drawn = scratch_.lit_culled = scratch_.lit_light = 0;
    record_backdrop(fr);
    int gpu_group = -1;
    for (const std::size_t i : order) {
        const SceneInstance& inst = *live[i];
        if (inst.backdrop) continue;
        if (gpu_groups && int(inst.pass_group) != gpu_group) {
            if (gpu_group >= 0) now().timer.mark(fr.cmd, pass_group_label(std::uint8_t(gpu_group)));
            gpu_group = int(inst.pass_group);
        }
        if (!scratch_.in_view[i]) { ++scratch_.lit_culled; continue; }
        ++scratch_.lit_drawn;
        if (inst.model->vertex_count == 0 && !inst.model->has_splat_payload()) continue;
        if (inst.emit_end_ms >= 0.0f) continue;
        if (inst.model->has_splat_payload() && ensure_splat(*inst.model)) {
            fr.splat_draws.push_back(i);
            continue;
        }
        if (!fr.kept_at.empty() && fr.kept_at[i] != 0) {
            draw_kept(fr, i);
            continue;
        }
        open_part(fr);
        draw_opaque(fr, i);
    }
    open_part(fr);
    if (gpu_group >= 0) now().timer.mark(fr.cmd, pass_group_label(std::uint8_t(gpu_group)));
    as_listed(fr.cutouts);
    as_listed(fr.blended);
    std::sort(fr.splat_draws.begin(), fr.splat_draws.end());
    frame_prof_count("lit.draws_unseen", double(fr.draws_unseen));
}

void SceneRenderer::record_ground(FrameRecord& fr) {
    const VkCommandBuffer cmd = fr.cmd;
    const std::vector<const SceneInstance*>& live = fr.live;
    for (size_t i : fr.splat_draws) {
        const SceneInstance& inst = *live[i];
        TerrainSplat* ts = ensure_splat(*inst.model);
        SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.splat_pipeline());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.splat_pipe_layout.get(), 0, 1, &ts->set, 0, nullptr);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.splat_pipe_layout.get(), 1, 1, &scratch_.bone_set[i], 0, nullptr);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.splat_pipe_layout.get(), 2, 1, &fr.frame.global_set, 0, nullptr);
        float pc[32] = {};
        std::memcpy(pc, inst.world.m.data(), 64);
        pc[16] = inst.team[0]; pc[17] = inst.team[1];
        pc[18] = inst.team[2]; pc[19] = inst.team[3];
        vkCmdPushConstants(cmd, pipes_.splat_pipe_layout.get(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80, pc);
        VkDeviceSize off = 0;
        VkBuffer vb = mesh.vbuf.buf.get();
        vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
        vkCmdBindIndexBuffer(cmd, mesh.ibuf.buf.get(), 0, VK_INDEX_TYPE_UINT32);
        static const bool kDoodadDbl = std::getenv("OMC_DOODAD_DBL_LAMBERT") != nullptr;
        const std::size_t df = inst.model->caster_region_first, de = inst.model->caster_region_end;
        float flag_now = -1.0f;
        const Mat4 clip = fr.view_proj * inst.world;
        for (size_t d = 0; d < mesh.draws.size(); ++d) {
            if (!record_switches().draw_cull_old && mesh_draw_outside(mesh, clip, d)) continue;
            const float want = (kDoodadDbl && de > df && d >= df && d < de) ? 1.0f : 0.0f;
            if (want != flag_now) {
                pc[16] = want;
                vkCmdPushConstants(cmd, pipes_.splat_pipe_layout.get(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80, pc);
                flag_now = want;
            }
            if (fr.tap) tap_mesh(fr, PixelPass::Ground, PixelBlend::None, i, d, pc);
            vkCmdDrawIndexed(cmd, mesh.draws[d].index_count, 1, mesh.draws[d].first_index, 0, 0);
        }
    }
    now().timer.mark(cmd, "gpu.terrain.ground");
}

}
