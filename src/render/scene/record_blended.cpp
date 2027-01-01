#include "frame_record.hpp"
#include "clip_blend.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include "omc/render/anim.hpp"

namespace omc::render {

namespace {

struct BlendedLook {
    int mi = -1;
    float child_alpha = 1.0f;
    bool inst_alpha = false, overlay = false, unshaded = false;
};

}

bool SceneRenderer::displaces(const FrameRecord& fr, const BlendedDraw& d) {
    const std::vector<const SceneInstance*>& live = fr.live;
    const SceneInstance& si = *live[d.inst];
    const SceneMesh& me = ensure_mesh(*si.model, si.mesh_version);
    const int dm = me.draws[d.draw].material;
    return me.any_displace && dm >= 0 && std::size_t(dm) < si.model->materials.size() && si.model->materials[std::size_t(dm)].displace > 0.0f;
}

bool SceneRenderer::additive_light(const FrameRecord& fr, const BlendedDraw& d) {
    const std::vector<const SceneInstance*>& live = fr.live;
    const SceneInstance& si = *live[d.inst];
    const SceneMesh& me = ensure_mesh(*si.model, si.mesh_version);
    const int dm = me.draws[d.draw].material;
    return dm >= 0 && std::size_t(dm) < si.model->materials.size() && si.model->materials[std::size_t(dm)].blend_mode == formats::kBlendAdd;
}

static bool lights_nearest_only(const formats::M3Material& mat) {
    static const bool old = std::getenv("OMC_ADD_DEPTH_FIRST_OLD") != nullptr;
    return !old && (mat.flags & 0x100u) != 0 && mat.displace <= 0.0f && (mat.blend_mode == formats::kBlendAdd || mat.blend_mode == formats::kBlendAlphaAdd);
}

bool SceneRenderer::depth_first_light(const FrameRecord& fr, const BlendedDraw& bd) {
    if (fr.env.no_depth_prepass) return false;
    const SceneInstance& si = *fr.live[bd.inst];
    const int dm = ensure_mesh(*si.model, si.mesh_version).draws[bd.draw].material;
    return dm >= 0 && std::size_t(dm) < si.model->materials.size() && lights_nearest_only(si.model->materials[std::size_t(dm)]);
}

void SceneRenderer::order_blended(FrameRecord& fr) {
    static const bool kAddAfterOld = std::getenv("OMC_DISPLACE_ADD_AFTER_OLD") != nullptr;
    std::unordered_map<std::size_t, std::size_t> last_displacer;
    if (record_switches().displace_copy_after && !kAddAfterOld)
        for (const BlendedDraw& d : fr.blended)
            if (displaces(fr, d)) {
                std::size_t& m = last_displacer[std::size_t(d.inst)];
                m = std::max(m, std::size_t(d.draw) + 1);
            }
    auto tier = [&](const BlendedDraw& d) {
        if (displaces(fr, d)) return 1;
        if (last_displacer.empty() || !additive_light(fr, d)) return 0;
        const auto it = last_displacer.find(std::size_t(d.inst));
        return it != last_displacer.end() && std::size_t(d.draw) + 1 < it->second ? 2 : 0;
    };
    fr.lap.lap("rec.lit_list");
    std::stable_sort(fr.blended.begin(), fr.blended.end(), [&](const BlendedDraw& a, const BlendedDraw& b) {
        const int ta = tier(a), tb = tier(b);
        if (ta != tb) return record_switches().displace_copy_after ? ta < tb : ta > tb;
        return a.dist2 > b.dist2;
    });
}

static float child_alpha_now(const SceneInstance& inst, const Draw& cd) {
    float child_alpha = 1.0f;
    if (cd.composite >= 0 && cd.child >= 0 && !composite_alpha_old() &&
                                               std::size_t(cd.composite) < inst.model->composites.size() &&
                                               std::size_t(cd.child) < inst.model->composites[std::size_t(cd.composite)].children.size()) {
        const formats::M3CompositeChild& cc = inst.model->composites[std::size_t(cd.composite)].children[std::size_t(cd.child)];
        child_alpha = composite_child_static_alpha(cc);
        if (inst.seq >= 0)
            layer_field_now(inst, cc.alpha_interp, cc.alpha_flags, cc.alpha_id, 1, &cc.alpha, &child_alpha);
        if (!(child_alpha > 0.0f)) return -1.0f;
        child_alpha = std::min(child_alpha, 1.0f);
    }
    return child_alpha;
}

static bool over_nearest_light(const formats::Model& m, const Draw& d) {
    if (!d.overlay || d.composite < 0 || std::size_t(d.composite) >= m.composites.size()) return false;
    for (const formats::M3CompositeChild& ch : m.composites[std::size_t(d.composite)].children)
        if (ch.resolved && ch.type == 1 && ch.index < m.materials.size() && lights_nearest_only(m.materials[ch.index])) return true;
    return false;
}

static VkPipeline light_at_depth(const ScenePipelines& pipes, VkPipeline p) {
    return p == pipes.add.get()              ? pipes.add_equal.get()
           : p == pipes.alpha_add.get()      ? pipes.alpha_add_equal.get()
           : p == pipes.add_glow.get()       ? pipes.add_glow_equal.get()
           : p == pipes.alpha_add_glow.get() ? pipes.alpha_add_glow_equal.get()
                                             : p;
}

static VkPipeline blended_pipeline(const ScenePipelines& pipes, const formats::M3Material& mat, const BlendedLook& look, const Camera& cam) {
    static const bool kMeshGlowMask = std::getenv("OMC_NO_GLOW_MASK") == nullptr;
    const bool mesh_glow = kMeshGlowMask && !cam.transparent_clear && (mat.flags & 0x10u) != 0;
    return mat.displace > 0.0f                           ? pipes.blend_over(cam.transparent_clear)
                            : formats::material_is_modulate(mat)          ? (mat.blend_mode == formats::kBlendMod ? pipes.modulate.get() : pipes.modulate_2x.get())
                            : look.overlay                                     ? pipes.blend_over_equal(cam.transparent_clear)
                            : look.inst_alpha                                  ? pipes.blend_over(cam.transparent_clear)
                            : mat.blend_mode == formats::kBlendAlphaAdd    ? (mesh_glow ? pipes.alpha_add_glow.get() : pipes.alpha_add.get())
                            : mat.blend_mode == formats::kBlendAlphaBlend ? pipes.blend_over(cam.transparent_clear)
                                                                          : (mesh_glow ? pipes.add_glow.get() : pipes.add.get());
}

static PixelBlend pixel_blend(const ScenePipelines& pipes, VkPipeline want) {
    const auto one_of = [want](std::initializer_list<VkPipeline> list) { return std::find(list.begin(), list.end(), want) != list.end(); };
    if (want == pipes.depth_prepass.get()) return PixelBlend::None;
    if (want == pipes.modulate.get()) return PixelBlend::Mod;
    if (want == pipes.modulate_2x.get()) return PixelBlend::Mod2x;
    if (one_of({pipes.add.get(), pipes.add_glow.get(), pipes.add_equal.get(), pipes.add_glow_equal.get()})) return PixelBlend::Add;
    if (one_of({pipes.alpha_add.get(), pipes.alpha_add_glow.get(), pipes.alpha_add_equal.get(), pipes.alpha_add_glow_equal.get()})) return PixelBlend::AlphaAdd;
    return PixelBlend::Alpha;
}

static PixelPass pixel_pass(const ScenePipelines& pipes, VkPipeline want) {
    if (want == pipes.depth_prepass.get()) return PixelPass::Depth;
    for (const VkPipeline p : {pipes.add_equal.get(), pipes.add_glow_equal.get(), pipes.alpha_add_equal.get(), pipes.alpha_add_glow_equal.get(), pipes.alpha_blend_equal.get(),
                               pipes.alpha_blend_equal_cover.get()})
        if (want == p) return PixelPass::OverEqual;
    return PixelPass::Over;
}

static float blended_add_alpha(const SceneInstance& inst, const formats::M3Material& mat, const BlendedLook& look, float team) {
    static const bool kAddAlpha = std::getenv("OMC_ADD_DIFFUSE_NO_ALPHA") == nullptr;
    float add_alpha = (kAddAlpha && mat.blend_mode == formats::kBlendAdd && look.mi >= 0) ? 0.25f : 0.0f;
    static const bool kDecalAddRgbOld = std::getenv("OMC_DECAL_ADD_RGB_OLD") != nullptr;
    if (add_alpha > 0.0f && !kDecalAddRgbOld && inst.model->projected)
        for (const formats::M3Layer& dl : mat.layers)
            if (dl.usage == "Diffuse") {
                if (!dl.raw_record.empty() && dl.word44 == 0) add_alpha = 0.0f;
                break;
            }
    if (add_alpha > 0.0f && inst.fx.uv_clamp[2] > 0.5f && team == 1.25f && mat.blend_mode == formats::kBlendAdd) add_alpha = 0.0f;
    static const bool kMaskCover = std::getenv("OMC_MASK_DIFFUSE_TEST") == nullptr;
    if (kMaskCover && mat.blend_mode == formats::kBlendAlphaBlend && formats::material_alpha_mask_channel(mat) == 1) {
        const formats::M3Layer* ml = formats::material_alpha_mask(mat);
        for (const formats::M3Layer& dl : mat.layers)
            if (dl.usage == "Diffuse" && ml && !ml->image_path.empty() && dl.image_path == ml->image_path) add_alpha = 0.25f;
    }
    static const bool kUvSrcCover = std::getenv("OMC_UVSRC_DIFFUSE_TEST") == nullptr && std::getenv("OMC_NO_UV_SOURCE") == nullptr;
    if (kUvSrcCover && mat.blend_mode == formats::kBlendAlphaBlend && formats::material_alpha_mask_channel(mat) != 0) {
        bool apart = false;
        for (const formats::M3Layer& L : mat.layers)
            if (!L.raw_record.empty() && ((L.usage == "AlphaMask" && L.word40 == 1) || (L.usage == "Diffuse" && L.word40 == 5))) apart = true;
        if (apart) add_alpha = 0.25f;
    }
    static const bool kConstMaskCover = std::getenv("OMC_CONST_MASK_DIFFUSE_TEST") == nullptr;
    if (kConstMaskCover && mat.blend_mode == formats::kBlendAlphaBlend && formats::material_alpha_mask_channel(mat) != 0) {
        const formats::M3Layer* cml = formats::material_alpha_mask(mat);
        if (cml && cml->const_colour) add_alpha = 0.25f;
    }
    static const bool kAlphaAddMasks = std::getenv("OMC_ALPHAADD_DIFFUSE_ALPHA") == nullptr;
    if (kAlphaAddMasks && mat.blend_mode == formats::kBlendAlphaAdd) add_alpha = 0.25f;
    static const bool kMaskedCover = std::getenv("OMC_MASKED_DIFFUSE_TEST") == nullptr;
    if (kMaskedCover && mat.blend_mode == formats::kBlendAlphaBlend && formats::material_alpha_mask_channel(mat) != 0) add_alpha = 0.25f;
    if (look.overlay && formats::material_alpha_mask_channel(mat) != 0) add_alpha = 0.25f;
    if (mat.blend_mode == formats::kBlendAlphaBlend && formats::material_alpha_mask_channel(mat) == 0 && !look.inst_alpha) add_alpha = 0.25f;
    return add_alpha;
}

static float ao_channel(const FrameRecord& fr, const formats::M3Material& mat) {
    float ao_uv1 = 0.0f;
    for (const formats::M3Layer& aol : mat.layers)
        if (aol.usage == "AmbientOcclusion" && aol.word40 == 1) ao_uv1 = 0.25f;
    if (const char* au = fr.env.ao_uv) {
        const std::string m = au;
        ao_uv1 = m == "uv1" ? 0.25f : m == "uv1v" ? 0.5f : m == "uv0v" ? 0.75f : 0.0f;
    }
    return ao_uv1;
}

static int blended_mask_code(const formats::M3Material& mat, const BlendedLook& look) {
    int mask_code = formats::material_alpha_mask_channel(mat);
    static const bool kUnmaskedDiffuseB = !(std::getenv("OMC_UNMASKED_BLEND") && std::string(std::getenv("OMC_UNMASKED_BLEND")) == "opaque");
    if (kUnmaskedDiffuseB && mask_code == 0 && mat.blend_mode == formats::kBlendAlphaBlend && !look.inst_alpha) mask_code = 6;
    static const bool kConstMaskAlone = std::getenv("OMC_CONST_MASK_X_DIFFUSE_ALPHA") == nullptr;
    if (!kConstMaskAlone && mask_code == 1 && mat.blend_mode == formats::kBlendAlphaBlend) {
        const formats::M3Layer* cml7 = formats::material_alpha_mask(mat);
        if (cml7 && cml7->const_colour) mask_code = 7;
    }
    return mask_code;
}

static float blended_sides(const SceneInstance& inst, const formats::M3Material& mat, const BlendedLook& look) {
    static const bool kTwoSidedB = std::getenv("OMC_NO_TWO_SIDED") == nullptr;
    float two_sided = (kTwoSidedB && look.mi >= 0 && (mat.flags & 0x8u) != 0 && !inst.model->vertex_alpha_coverage) ? 100000.0f : 0.0f;
    static const bool kBlendCull = std::getenv("OMC_BLEND_ALL_FACES") == nullptr;
    if (kBlendCull && look.mi >= 0 && !look.unshaded && (mat.flags & 0x8u) == 0 && mat.blend_mode != formats::kBlendOpaque && !inst.model->vertex_alpha_coverage) two_sided = 200000.0f;
    static const bool kShellOld = std::getenv("OMC_ADD_SHELL_CULL_OLD") != nullptr;
    if (!kShellOld && look.unshaded && look.mi >= 0 && mat.blend_mode == formats::kBlendAdd && (mat.flags & 0x8u) == 0 && !inst.model->vertex_alpha_coverage)
        for (const formats::M3Layer& sl : mat.layers) {
            std::uint32_t sm = 0;
            float se = 0.0f, sb = 0.0f, ss = 0.0f;
            static const bool kShellDiffOld = std::getenv("OMC_ADD_SHELL_DIFFUSE_OLD") != nullptr;
            const bool shell_layer = sl.usage == "Emissive" || (!kShellDiffOld && sl.usage == "Diffuse");
            if (shell_layer && formats::layer_fresnel(sl, sm, se, sb, ss) && sm == 2) two_sided = 400000.0f;
        }
    return two_sided;
}

static void blended_constants(const FrameRecord& fr, const SceneInstance& inst, const formats::M3Material& mat, const BlendedLook& look, const BlendedDraw& bd, float team, float mpc[4]) {
    const float add_alpha = blended_add_alpha(inst, mat, look, team);
    const float ao_uv1 = ao_channel(fr, mat);
    const int mask_code = blended_mask_code(mat, look);
    const float two_sided = blended_sides(inst, mat, look);
    mpc[0] = look.unshaded ? (two_sided > 350000.0f ? 399999.0f : -1.0f) : mat.specularity + two_sided;
    mpc[1] = float(mat.blend_mode) + add_alpha;
    mpc[2] = float(mask_code) + ao_uv1;
    mpc[3] = inst.opacity < 1.0f ? inst.opacity : 0.0f;
    if (mat.displace > 0.0f) {
        float s = mat.displace;
        if (inst.seq >= 0)
            layer_field_now(inst, mat.displace_interp, mat.displace_flags, mat.displace_id, 1, &mat.displace, &s);
        static const float kDisplaceScale = std::getenv("OMC_DISPLACE_SCALE") ? float(std::atof(std::getenv("OMC_DISPLACE_SCALE"))) : 0.05f;
        mpc[1] = 100.0f + std::clamp(s, 0.0f, 50.0f);
        mpc[2] = kDisplaceScale;
        mpc[3] = (!mat.layers.empty() && mat.layers[0].word40 == 1) ? 1.0f : 0.0f;
        static const bool kDisplaceVSignOld = std::getenv("OMC_DISPLACE_VSIGN_OLD") != nullptr;
        if (record_switches().displace_depth_fix) mpc[3] += 2.0f;
        if (!kDisplaceVSignOld) mpc[3] += 4.0f;
        static const bool kDisplacePointOld = std::getenv("OMC_DISPLACE_POINT_OLD") != nullptr;
        if (kDisplacePointOld) mpc[3] += 8.0f;
        mpc[3] += 16.0f * float(formats::displacement_strength_channel(mat));
        static const bool kDisplaceFresnelOld = std::getenv("OMC_DISPLACE_FRESNEL_OLD") != nullptr;
        if (kDisplaceFresnelOld) mpc[3] += 64.0f;
    }
    if (bd.lit_body) std::memcpy(mpc, bd.body_mpc, sizeof(bd.body_mpc));
    if (look.child_alpha < 1.0f && mat.displace <= 0.0f) mpc[3] = mpc[3] > 0.0f ? mpc[3] * look.child_alpha : look.child_alpha;
}

void SceneRenderer::draw_blended(FrameRecord& fr, const BlendedDraw& bd, VkPipeline& bound, bool depth_only) {
    const VkCommandBuffer cmd = fr.cmd;
    const std::vector<const SceneInstance*>& live = fr.live;
    const Camera& cam = fr.cam;
    const SceneInstance& inst = *live[bd.inst];
    const SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
    BlendedLook look;
    if (fr.env.no_blended && inst.team[3] <= -1.5f) return;
    const int mi = look.mi = mesh.draws[bd.draw].material;
    if (material_hidden(*inst.model, mi) || zero_mask_hidden(inst, mi)) return;
    if (!region_visible(*inst.model, inst.seq, inst.time_ms, bd.draw, glayers(inst))) return;
    look.child_alpha = child_alpha_now(inst, mesh.draws[bd.draw]);
    if (look.child_alpha < 0.0f) return;
    static const formats::M3Material kNoMaterial{};
    const formats::M3Material& mat = (mi >= 0 && std::size_t(mi) < inst.model->materials.size())
                                         ? inst.model->materials[std::size_t(mi)] : kNoMaterial;
    if (mat.volume) {
        if (!depth_only) draw_volume(fr, bd.inst, bd.draw);
        bound = VK_NULL_HANDLE;
        return;
    }
    const bool refractive = inst.fx.kind == FxKind::Cloak || inst.fx.kind == FxKind::Water || inst.fx.kind == FxKind::Creep;
    look.inst_alpha = (inst.opacity < 1.0f || refractive) && !formats::material_is_additive(mat);
    look.overlay = mesh.draws[bd.draw].overlay && mat.blend_mode == formats::kBlendAlphaBlend && !look.inst_alpha;
    look.unshaded = (mat.flags & 0x10u) != 0 && !fr.env.no_unshaded;
    VkPipeline want = blended_pipeline(pipes_, mat, look, cam);
    if (depth_only) want = pipes_.depth_prepass.get();
    else if (depth_first_light(fr, bd) || (!fr.env.no_depth_prepass && over_nearest_light(*inst.model, mesh.draws[bd.draw]))) want = light_at_depth(pipes_, want);
    const bool no_fx = inst.fx.kind == FxKind::None && !record_switches().lit_plain_old;
    const auto fitting = [&](VkPipeline general) { return no_fx ? pipes_.without_fx(general) : general; };
    if (fitting(want) != bound) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fitting(want));
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 2, 1, &fr.frame.global_set, 0, nullptr);
        bound = fitting(want);
    }
    float pc[20];
    std::memcpy(pc, inst.world.m.data(), 64);
    pc[16] = inst.team[0]; pc[17] = inst.team[1];
    pc[18] = inst.team[2]; pc[19] = inst.team[3];
    static const bool kBlendedTeam = std::getenv("OMC_BLENDED_NO_TEAM_MIX") == nullptr;
    if (kBlendedTeam && !bd.lit_body && inst.team[3] > 0.0f && inst.team[3] < 1.5f && mi >= 0 && std::size_t(mi) < inst.model->materials.size())
        for (const formats::M3Layer& ly : inst.model->materials[std::size_t(mi)].layers)
            if (ly.usage == "Diffuse") {
                if (!ly.raw_record.empty() && ly.word44 == 1) pc[19] = 1.25f;
                break;
            }
    vkCmdPushConstants(cmd, pipes_.layout.get(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80, pc);
    float mpc[4];
    blended_constants(fr, inst, mat, look, bd, pc[19], mpc);
    if (const char* dt = fr.env.draw_trace; dt && mat.name.find(dt) != std::string::npos) {
        static int printed = 0;
        if (printed++ < 4)
            std::fprintf(stderr, "[drawtrace] '%s' mat %.3f %.3f %.3f %.3f masklv %.3f %.3f team %.2f %.2f %.2f %.2f tex diffuse %d mask %d\n", mat.name.c_str(), double(mpc[0]),
                         double(mpc[1]), double(mpc[2]), double(mpc[3]), double(bd.draw < mesh.draw_masklv.size() ? mesh.draw_masklv[bd.draw][0] : -99.0f),
                         double(bd.draw < mesh.draw_masklv.size() ? mesh.draw_masklv[bd.draw][1] : -99.0f), double(pc[16]), double(pc[17]), double(pc[18]), double(pc[19]),
                         mesh.draw_tex[bd.draw][0], mesh.draw_tex[bd.draw][4]);
    }
    push_draw(cmd, pipes_.layout.get(), mpc, scratch_.draw_row[bd.inst] + std::uint32_t(bd.draw));
    VkDeviceSize off = 0;
    VkBuffer vb = mesh.vbuf.buf.get();
    vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
    vkCmdBindIndexBuffer(cmd, mesh.ibuf.buf.get(), 0, VK_INDEX_TYPE_UINT32);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 1, 1, &scratch_.bone_set[bd.inst], 0, nullptr);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 0, 1, &mesh.draw_set[bd.draw], 0, nullptr);
    const bool depth_before = (mat.flags & 0x100u) != 0 && want == pipes_.blend_over(cam.transparent_clear) && !look.inst_alpha && !fr.env.no_depth_prepass;
    if (fr.tap) {
        if (depth_before) tap_surface(fr, PixelPass::Depth, PixelBlend::None, bd.inst, bd.draw, pc + 16, mpc);
        tap_surface(fr, depth_before ? PixelPass::OverEqual : pixel_pass(pipes_, want), pixel_blend(pipes_, want), bd.inst, bd.draw, pc + 16, mpc);
    }
    if (depth_before) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, fitting(pipes_.depth_prepass.get()));
        vkCmdDrawIndexed(cmd, mesh.draws[bd.draw].index_count, 1, mesh.draws[bd.draw].first_index, 0, 0);
        bound = fitting(pipes_.blend_over_equal(cam.transparent_clear));
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bound);
    }
    vkCmdDrawIndexed(cmd, mesh.draws[bd.draw].index_count, 1, mesh.draws[bd.draw].first_index, 0, 0);
}

void SceneRenderer::draw_blended_list(FrameRecord& fr, bool backdrop) {
    if (fr.blended.empty()) return;
    order_blended(fr);
    VkPipeline bound = VK_NULL_HANDLE;
    bool recopied = false;
    std::unordered_set<std::size_t> depth_done;
    for (const BlendedDraw& bd : fr.blended) {
        if (backdrop && displaces(fr, bd)) continue;
        if (depth_first_light(fr, bd) && depth_done.insert(bd.inst).second)
            for (const BlendedDraw& part : fr.blended)
                if (part.inst == bd.inst && depth_first_light(fr, part)) draw_blended(fr, part, bound, true);
        if (record_switches().displace_copy_after && fr.need_copy && !recopied && displaces(fr, bd)) {
            recopied = true;
            copy_for_displacers(fr);
            bound = VK_NULL_HANDLE;
        }
        draw_blended(fr, bd, bound);
    }
}

void SceneRenderer::record_blended(FrameRecord& fr) {
    draw_blended_list(fr, false);
    now().timer.mark(fr.cmd, "gpu.blended");
}

}
