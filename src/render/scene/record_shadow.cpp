#include "frame_record.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>

#include "draw_boxes.hpp"
#include "mesh_materials.hpp"
#include "omc/render/look_env.hpp"
#include "omc/render/shadow_mesh.hpp"

namespace omc::render {

static bool material_unshadowed(const formats::Model& m, int mi) {
    static const char* kList = std::getenv("OMC_NO_SHADOW_MATERIAL");
    if (!kList || mi < 0 || std::size_t(mi) >= m.materials.size()) return false;
    const std::string list = std::string(",") + kList + ",";
    return list.find("," + m.materials[std::size_t(mi)].name + ",") != std::string::npos;
}


struct SceneRenderer::ShadowPass {
    VkPipeline bound = VK_NULL_HANDLE;
    bool groups = false, by_kind = false;
    int group = -1;
    Mat4 vp;
    VkBuffer list = VK_NULL_HANDLE;
    float texels_per_unit = 0.0f, most_texels = 0.0f;
    bool asked = false, slim = false, keeps = false, whole_kept = false, still = false, facing = false, by_rest = false;
    float dim = 0.0f;
    StillHash key;
    double full = 0.0, drawn = 0.0;
};

static void caster_mask(const SceneInstance& inst, int dmi, float maskpc[4]) {
    const bool masked =
        dmi >= 0 && std::size_t(dmi) < inst.model->materials.size() && !inst.model->vertex_alpha_coverage &&
        formats::material_is_alpha_blended(inst.model->materials[dmi]) &&
        formats::material_alpha_mask_channel(inst.model->materials[dmi]) > 0;
    if (masked) {
        maskpc[0] = 1.0f;
        maskpc[1] = float(formats::material_alpha_mask_channel(inst.model->materials[dmi]));
    }
    if (dmi >= 0 && std::size_t(dmi) < inst.model->materials.size()) {
        const formats::M3Material& sm = inst.model->materials[dmi];
        bool has_mask = false;
        for (const formats::M3Layer& ly : sm.layers) has_mask = has_mask || ly.usage == "AlphaMask";
        bool diffuse_rgb = false;
        static const bool kRgbCutout = std::getenv("OMC_RGB_CUTOUT") != nullptr;
        if (!kRgbCutout)
            for (const formats::M3Layer& ly : sm.layers)
                if (ly.usage == "Diffuse" && !ly.raw_record.empty() && ly.word44 == 0) diffuse_rgb = true;
        maskpc[2] = (sm.cutout_thresh > 0 && !(diffuse_rgb && !has_mask)) ? cutout_threshold(sm, &inst) : (has_mask ? 0.5f : 0.0f);
        if (const int cm = cutout_mask_channel(sm); cm > 0 && !masked) {
            maskpc[0] = 2.0f;
            maskpc[1] = float(cm);
            static const bool kMaskUvOld = std::getenv("OMC_MASK_CUTOUT_UV_OLD") != nullptr;
            for (const formats::M3Layer& ly : sm.layers)
                if (!kMaskUvOld && ly.usage == "AlphaMask" && ly.word40 == 1) maskpc[1] += 8.0f;
        }
        if (maskpc[2] > 0.0f && material_cutout_without_team(sm)) maskpc[3] = -2.0f;
    }
}

static bool caster_mask_place(const SceneInstance& inst, const SceneMesh& mesh, std::size_t d, float maskpc[12]) {
    static const bool kPlaceOld = std::getenv("OMC_SHADOW_MASK_UV_OLD") != nullptr;
    if (kPlaceOld || maskpc[0] <= 0.0f || !mesh.any_maskx) return false;
    const bool sweeps = mask_place_now(inst, mesh, d, maskpc + 4, maskpc + 8);
    if (maskpc[7] > 0.5f && maskpc[7] != 2.0f) return sweeps;
    for (std::size_t k = 4; k < 12; ++k) maskpc[k] = 0.0f;
    return false;
}

static bool material_casts(const formats::Model& m, int mi) {
    if (material_unshadowed(m, mi)) return false;
    if (mi < 0 || std::size_t(mi) >= m.materials.size()) return true;
    const formats::M3Material& mat = m.materials[std::size_t(mi)];
    if (mat.volume || formats::material_is_additive(mat) || formats::material_is_modulate(mat)) return false;
    static const bool kDisplaceCasts = std::getenv("OMC_DISPLACE_CASTS") != nullptr;
    if (!kDisplaceCasts && mat.displace > 0.0f) return false;
    static const bool kNoCast = std::getenv("OMC_SHADOW_IGNORE_NOCAST") == nullptr;
    return !(kNoCast && !m.vertex_alpha_coverage && !m.cliff_skin_opaque && (mat.flags & 0x20u) != 0);
}

static std::shared_ptr<ShadowJob> no_lists() {
    auto job = std::make_shared<ShadowJob>();
    job->done = true;
    return job;
}

void want_shadow_lists(SceneMesh& mesh, const formats::Model& m, const std::vector<std::uint32_t>& tri, const std::vector<Vertex>& verts) {
    if (m.vertex_alpha_coverage || (m.has_splat_payload() && m.caster_region_end <= m.caster_region_first)) {
        mesh.shadow = no_lists();
        return;
    }
    if (!shadow_list_room(verts.size(), tri.size())) return;
    SceneInstance probe;
    probe.model = &m;
    ShadowSource in;
    std::vector<std::uint32_t> name(verts.size(), UINT32_MAX);
    bool any = false;
    for (std::size_t d = 0; d < mesh.draws.size(); ++d) {
        const Draw& dr = mesh.draws[d];
        ShadowRegion r{std::uint32_t(in.index.size()), 0, true};
        const bool ground = m.has_splat_payload() && (d < m.caster_region_first || d >= m.caster_region_end);
        if (!ground && material_casts(m, dr.material) && std::size_t(dr.first_index) + dr.index_count <= tri.size()) {
            float mask[4] = {0.0f, 0.0f, 0.0f, 0.0f};
            caster_mask(probe, dr.material, mask);
            r.whole = mask[0] > 0.0f || mask[2] > 0.0f;
            any = any || !r.whole;
            for (std::size_t k = dr.first_index; k < std::size_t(dr.first_index) + dr.index_count; ++k) {
                if (tri[k] >= verts.size()) {
                    in.index.push_back(UINT32_MAX);
                    continue;
                }
                std::uint32_t& n = name[tri[k]];
                if (n == UINT32_MAX) {
                    n = std::uint32_t(in.names.size());
                    in.names.push_back(tri[k]);
                    const Vertex& v = verts[tri[k]];
                    ShadowVertex s;
                    std::memcpy(s.pos, v.pos, sizeof(s.pos));
                    std::memcpy(s.weight, v.weight, sizeof(s.weight));
                    std::memcpy(s.bone, v.bone, sizeof(s.bone));
                    in.verts.push_back(s);
                }
                in.index.push_back(n);
            }
            r.count = std::uint32_t(in.index.size()) - r.first;
        }
        in.regions.push_back(r);
    }
    mesh.shadow = any ? ask_shadow_lists(std::move(in)) : no_lists();
}

const ShadowLists* SceneRenderer::shadow_lists_of(const SceneInstance& inst, SceneMesh& mesh, ShadowPass& pass) {
    if (!(pass.most_texels > 0.0f) || mesh.version != 0) return nullptr;
    if (!mesh.shadow && !pass.asked && shadow_list_room(inst.model->vertex_count, inst.model->indices.size())) {
        pass.asked = true;
        std::vector<Draw> draws;
        const std::vector<std::uint32_t> tri = resolve_indices(*inst.model, draws);
        want_shadow_lists(mesh, *inst.model, tri, build_vertices(*inst.model, tri));
        if (!mesh.shadow) mesh.shadow = no_lists();
    }
    if (!mesh.shadow || !mesh.shadow->done.load(std::memory_order_acquire)) return nullptr;
    ShadowLists& lists = mesh.shadow->lists;
    if (!lists.index.empty()) {
        try {
            mesh.shadow_ibuf = make_mapped_buffer(gpu_.pd, gpu_.dev, sizeof(std::uint32_t) * lists.index.size(), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, lists.index.data());
        } catch (const std::exception&) {
            lists = {};
        }
        std::vector<std::uint32_t>().swap(lists.index);
    }
    return mesh.shadow_ibuf.buf.get() ? &lists : nullptr;
}

static float widest_axis(const Mat4& world) {
    float most = 0.0f;
    for (std::size_t c = 0; c < 12; c += 4) most = std::max(most, std::sqrt(world.m[c] * world.m[c] + world.m[c + 1] * world.m[c + 1] + world.m[c + 2] * world.m[c + 2]));
    return most;
}

void find_same_draws(SceneMesh& mesh, const std::vector<std::uint32_t>& tri) {
    mesh.draw_same.resize(mesh.draws.size());
    for (std::uint32_t d = 0; d < mesh.draws.size(); ++d) {
        const Draw& dr = mesh.draws[d];
        mesh.draw_same[d] = d;
        if (!dr.overlay || std::size_t(dr.first_index) + dr.index_count > tri.size()) continue;
        const auto from = tri.begin() + std::ptrdiff_t(dr.first_index);
        for (std::uint32_t e = 0; e < d && mesh.draw_same[d] == d; ++e)
            if (mesh.draws[e].index_count == dr.index_count && std::equal(from, from + std::ptrdiff_t(dr.index_count), tri.begin() + std::ptrdiff_t(mesh.draws[e].first_index)))
                mesh.draw_same[d] = mesh.draw_same[e];
    }
}

static bool shadow_part_old() {
    static const bool old = std::getenv("OMC_SHADOW_PART_OLD") != nullptr;
    return old;
}

static bool shadow_redraw_old() {
    static const bool old = std::getenv("OMC_SHADOW_REDRAW_OLD") != nullptr;
    return old;
}

static std::uint64_t picture_key(const std::vector<ShadowLater>& casters, const StillHash& key) {
    if (casters.empty()) return ~std::uint64_t(0);
    return std::all_of(casters.begin(), casters.end(), [](const ShadowLater& l) { return l.still; }) ? key.at : 0;
}

static bool box_past_light(const Mat4& light, const std::array<Vec3, 2>& box) {
    return box[0].x <= box[1].x && box[0].y <= box[1].y && box[0].z <= box[1].z && box_outside_clip(light, box[0], box[1]);
}

static bool box_under_texel(const Mat4& light, const std::array<Vec3, 2>& box, float dim) {
    const Vec3 wide = sub(box[1], box[0]);
    if (!(wide.x >= 0.0f && wide.y >= 0.0f && wide.z >= 0.0f)) return false;
    const auto across = [&](std::size_t row) {
        return 0.5f * dim * (std::fabs(light.m[row]) * wide.x + std::fabs(light.m[row + 4]) * wide.y + std::fabs(light.m[row + 8]) * wide.z);
    };
    return across(0) < 1.0f && across(1) < 1.0f;
}

void SceneRenderer::bind_shadow(const FrameRecord& fr, ShadowPass& pass, VkPipeline want) {
    const VkCommandBuffer cmd = fr.cmd;
    if (want == pass.bound) return;
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, want);
    pass.bound = want;
}

void SceneRenderer::bind_caster(const FrameRecord& fr, ShadowPass& pass, const SceneInstance& inst, const SceneMesh& mesh, std::size_t i) {
    const VkCommandBuffer cmd = fr.cmd;
    float pc[20];
    const Mat4 to_light = pass.vp * inst.world;
    std::memcpy(pc, to_light.m.data(), 64);
    for (std::size_t k = 0; k < 4; ++k) pc[16 + k] = inst.team[k];
    vkCmdPushConstants(cmd, pipes_.layout.get(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 80, pc);
    const VkDeviceSize off = 0;
    const VkBuffer vb = mesh.vbuf.buf.get();
    vkCmdBindVertexBuffers(cmd, 0, 1, &vb, &off);
    pass.list = VK_NULL_HANDLE;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 1, 1, &scratch_.bone_set[i], 0, nullptr);
}

void SceneRenderer::bind_list(const FrameRecord& fr, ShadowPass& pass, VkBuffer list) {
    if (list == pass.list) return;
    vkCmdBindIndexBuffer(fr.cmd, list, 0, VK_INDEX_TYPE_UINT32);
    pass.list = list;
}

void SceneRenderer::draw_caster(const FrameRecord& fr, ShadowPass& pass, std::size_t i, std::size_t caster_first, std::size_t caster_end) {
    const VkCommandBuffer cmd = fr.cmd;
    const std::vector<const SceneInstance*>& live = fr.live;
    const SceneInstance& inst = *live[i];
    SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
    const bool cutout = inst.team[3] <= -1.5f;
    bool any_masked = false;
    for (const auto& dr : mesh.draws) {
        const int m = dr.material;
        if (m >= 0 && std::size_t(m) < inst.model->materials.size() && !inst.model->vertex_alpha_coverage &&
            (formats::material_is_alpha_blended(inst.model->materials[m]) || material_cutout_without_team(inst.model->materials[m]))) {
            any_masked = true;
            break;
        }
    }
    if (inst.model->vertex_alpha_coverage) any_masked = true;
    const VkPipeline want_shadow =
        (cutout || any_masked) ? pipes_.shadow_cutout.get() : pipes_.shadow.get();
    if (!pass.by_kind) {
        bind_shadow(fr, pass, want_shadow);
        bind_caster(fr, pass, inst, mesh, i);
    }
    const ShadowLists* lists = shadow_lists_of(inst, mesh, pass);
    const float texels = lists ? widest_axis(inst.world) * pass.texels_per_unit : 0.0f;
    const Mat4 light_world = pass.vp * inst.world;
    if (pass.slim) scratch_.shadow_solid.assign(mesh.draws.size(), 0);
    for (size_t d = 0; d < mesh.draws.size(); ++d) {
        if (d < caster_first || d >= caster_end) continue;
        const std::array<Vec3, 2>* box = record_switches().shadow_cull_old ? nullptr : draw_box_now(scratch_, mesh, i, d);
        if (box && (box_outside_light(light_world, *box) || (pass.slim && box_past_light(light_world, *box)))) {
            ++scratch_.shadow_culled;
            continue;
        }
        std::array<float, 12> maskpc{};
        const int dmi = mesh.draws[d].material;
        caster_mask(inst, dmi, maskpc.data());
        const bool sweeps = caster_mask_place(inst, mesh, d, maskpc.data());
        if (!pass.by_kind && (cutout || any_masked))
            vkCmdPushConstants(cmd, pipes_.layout.get(),
                               VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 80, 48,
                               maskpc.data());
        if (!pass.by_kind && (cutout || any_masked))
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 0, 1, &mesh.draw_set[d], 0, nullptr);
        const int mi = mesh.draws[d].material;
        if (!material_casts(*inst.model, mi) || !region_visible(*inst.model, inst.seq, inst.time_ms, d, glayers(inst))) continue;
        const bool cuts = inst.model->vertex_alpha_coverage || maskpc[0] > 0.0f || ((cutout || maskpc[3] < -1.5f) && maskpc[2] > 0.0f);
        pass.full += mesh.draws[d].index_count / 3;
        if (pass.slim) {
            std::uint8_t& solid = scratch_.shadow_solid[mesh.draw_same[d]];
            if (solid) continue;
            solid = !cuts;
        }
        const ShadowRange* less = lists && !cuts ? shadow_range(*lists, d, texels, pass.most_texels) : nullptr;
        const std::uint32_t first = less ? less->first : mesh.draws[d].first_index, count = less ? less->count : mesh.draws[d].index_count;
        const VkBuffer list = less ? mesh.shadow_ibuf.buf.get() : mesh.ibuf.buf.get();
        if (pass.by_kind) {
            const bool one_side = pass.facing && mi >= 0 && std::size_t(mi) < inst.model->materials.size() && (inst.model->materials[std::size_t(mi)].flags & 0x8u) == 0 &&
                                  !inst.model->vertex_alpha_coverage && !mirrored(inst.world);
            scratch_.shadow_later.push_back({i, d, maskpc, cuts, pass.still && !sweeps, one_side, first, count, list});
            if (pass.still && !sweeps) {
                for (const std::uint32_t w : {std::uint32_t(d), first, count, std::uint32_t(less != nullptr)}) pass.key.word(w);
                pass.key.floats(maskpc.data(), maskpc.size());
            }
            continue;
        }
        bind_list(fr, pass, list);
        vkCmdDrawIndexed(cmd, count, 1, first, 0, 0);
        pass.drawn += count / 3;
    }
}

void SceneRenderer::draw_casters(FrameRecord& fr, ShadowPass& pass, const std::vector<std::uint8_t>& shown) {
    const VkCommandBuffer cmd = fr.cmd;
    const std::vector<const SceneInstance*>& live = fr.live;
    scratch_.shadow_later.clear();
    for (size_t i = 0; i < live.size() && fr.shadow_q != ShadowQuality::Off; ++i) {
        const SceneInstance& inst = *live[i];
        if (pass.groups && int(inst.pass_group) != pass.group) {
            if (pass.group >= 0) now().timer.mark(cmd, shadow_group_label(std::uint8_t(pass.group)));
            pass.group = int(inst.pass_group);
        }
        if (!shown[i]) {
            ++scratch_.shadow_culled;
            continue;
        }
        if (fr.shadow_q == ShadowQuality::Units &&
            (inst.pass_group == std::uint8_t(PassGroup::Terrain) || inst.pass_group == std::uint8_t(PassGroup::Doodads) ||
             inst.pass_group == std::uint8_t(PassGroup::Foliage)))
            continue;
        if (inst.model->vertex_count == 0 && !inst.model->has_splat_payload()) continue;
        if (inst.emit_end_ms >= 0.0f) continue;
        if (inst.team[3] >= 1.5f || inst.fx.kind == FxKind::Cloak || inst.fx.kind == FxKind::Water || inst.fx.kind == FxKind::Creep) continue;
        std::size_t caster_first = 0, caster_end = std::size_t(-1);
        if (tun_.gamma_space && tun_.rig.present && inst.model->has_splat_payload() && !fr.env.ground_casts) {
            if (inst.model->caster_region_end <= inst.model->caster_region_first || fr.env.no_ground_doodad_shadow) continue;
            caster_first = inst.model->caster_region_first;
            caster_end = inst.model->caster_region_end;
        }
        if (pass.slim && i < scratch_.inst_aabb.size() && !moves_past_box(inst) &&
            ((!record_switches().shadow_cull_old && box_past_light(pass.vp, scratch_.inst_aabb[i])) ||
             (pass.most_texels > 0.0f && box_under_texel(pass.vp, scratch_.inst_aabb[i], pass.dim)))) {
            ++scratch_.shadow_culled;
            continue;
        }
        pass.still = false;
        if ((pass.keeps || pass.whole_kept) && caster_still(inst)) {
            StillHash own;
            own.word(inst.model->identity.value());
            own.word(inst.mesh_version);
            own.word(inst.model->bones.empty() ? std::uint64_t(-1) : std::uint64_t(inst.seq));
            own.floats(inst.world.m.data(), 16);
            own.floats(inst.team.data(), 4);
            pass.still = (pass.whole_kept && !pass.by_rest) || still_.stood(own.at);
            if (pass.still) pass.key.word(own.at);
        }
        draw_caster(fr, pass, i, caster_first, caster_end);
    }
}

bool SceneRenderer::caster_still(const SceneInstance& inst) {
    if (inst.seq < 0 || inst.model->bones.empty()) return true;
    const BoneAsk ask = bone_ask(inst);
    return !ask.global && !ask.billboarded && !moves_past_box(inst) && still_.clip_stands(*inst.model, std::uint32_t(inst.seq));
}

void SceneRenderer::draw_planned(const FrameRecord& fr, ShadowPass& pass, bool moving, bool still) {
    const VkCommandBuffer cmd = fr.cmd;
    for (const bool cuts : {false, true}) {
        std::size_t caster_at = SIZE_MAX;
        for (const ShadowLater& l : scratch_.shadow_later) {
            if (l.cuts != cuts || !(l.still ? still : moving)) continue;
            const SceneInstance& inst = *fr.live[l.inst];
            const SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
            bind_shadow(fr, pass, l.facing ? (cuts ? pipes_.shadow_facing_cutout.get() : pipes_.shadow_facing.get()) : cuts ? pipes_.shadow_cutout.get() : pipes_.shadow.get());
            if (caster_at != l.inst) bind_caster(fr, pass, inst, mesh, l.inst);
            caster_at = l.inst;
            if (cuts) {
                vkCmdPushConstants(cmd, pipes_.layout.get(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 80, 48, l.mask.data());
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 0, 1, &mesh.draw_set[l.draw], 0, nullptr);
            }
            bind_list(fr, pass, l.list);
            vkCmdDrawIndexed(cmd, l.count, 1, l.first, 0, 0);
            pass.drawn += l.count / 3;
        }
    }
}

void SceneRenderer::lamp_globals(FrameRecord& fr, const std::vector<FrameLight>& lights, std::size_t count) {
    GlobalsUBO& globals = fr.globals;
    fr.lamp_vp.clear();
    for (float& v : globals.lampMeta) v = 0.0f;
    const bool level = !tun_.live_quality || render_quality().lamp_shadows();
    if (level && !OMC_LOOK_ENV("OMC_LAMP_SHADOWS_OLD") && fr.shadow_q == ShadowQuality::Full && globals.shadowParams[2] > 0.0f && globals.lightMeta[0] > 0.0f) {
        const auto weight = [&](std::size_t i) { return std::max({lights[i].col.x, lights[i].col.y, lights[i].col.z}) * lights[i].att_far; };
        std::vector<std::size_t> pick;
        for (std::size_t i = 0; i < count; ++i) {
            const FrameLight& l = lights[i];
            if (!l.casts || l.cone_scale <= 0.0f || l.cos_outer < 0.1f || weight(i) <= 0.0f) continue;
            const float r = l.att_far;
            if (!box_outside_clip(fr.view_proj, {l.pos.x - r, l.pos.y - r, l.pos.z - r}, {l.pos.x + r, l.pos.y + r, l.pos.z + r})) pick.push_back(i);
        }
        std::stable_sort(pick.begin(), pick.end(), [&](std::size_t a, std::size_t b) { return weight(a) > weight(b); });
        if (pick.size() > kMaxLampShadows) pick.resize(kMaxLampShadows);
        if (!pick.empty()) fit_lamp_map();
        for (const std::size_t i : pick) {
            const FrameLight& l = lights[i];
            const Vec3 up = std::fabs(l.spot_dir.z) > 0.95f ? Vec3{0, 1, 0} : Vec3{0, 0, 1};
            const Mat4 vp = perspective(2.0f * std::acos(l.cos_outer) * 1.02f, 1.0f, l.att_far * 0.02f, l.att_far) * look_at(l.pos, {l.pos.x + l.spot_dir.x, l.pos.y + l.spot_dir.y, l.pos.z + l.spot_dir.z}, up);
            std::memcpy(globals.lampVP[fr.lamp_vp.size()], vp.m.data(), 64);
            globals.lampLight[fr.lamp_vp.size()] = float(i);
            fr.lamp_vp.push_back(vp);
        }
        globals.lampMeta[0] = float(fr.lamp_vp.size());
        globals.lampMeta[1] = 2.0f / float(std::max<std::uint32_t>(lamps_.base_dim, 2));
        globals.lampMeta[2] = 0.01f;
    }
    scratch_.lamps_casting = fr.lamp_vp.size();
}

void SceneRenderer::record_lamp_shadows(FrameRecord& fr) {
    if (fr.lamp_vp.empty()) return;
    const VkCommandBuffer cmd = fr.cmd;
    OMC_PROF_SCOPE("rec.lamp_shadows");
    ShadowPass pass;
    pass.by_kind = true;
    pass.slim = !shadow_switches().old;
    static const bool kBothSides = std::getenv("OMC_LAMP_SHADOW_SIDES_OLD") != nullptr;
    static const bool kRedrawOld = std::getenv("OMC_LAMP_REDRAW_OLD") != nullptr;
    pass.facing = !kBothSides;
    pass.whole_kept = !kRedrawOld;
    std::array<std::vector<ShadowLater>, kMaxLampShadows> casters;
    std::array<bool, kMaxLampShadows> stands{};
    std::size_t kept = 0;
    std::vector<std::uint8_t> shown(fr.live.size(), 0);
    for (std::size_t k = 0; k < fr.lamp_vp.size(); ++k) {
        pass.vp = fr.lamp_vp[k];
        pass.key = StillHash{};
        pass.key.floats(pass.vp.m.data(), 16);
        for (std::size_t i = 0; i < fr.live.size(); ++i)
            shown[i] = scratch_.in_lamp[i] && (i >= scratch_.inst_aabb.size() || !box_outside_light(pass.vp, scratch_.inst_aabb[i]));
        draw_casters(fr, pass, shown);
        casters[k] = scratch_.shadow_later;
        const std::uint64_t holds = kRedrawOld ? 0 : picture_key(casters[k], pass.key);
        stands[k] = holds != 0 && lamp_holds_[k] == holds;
        lamp_holds_[k] = holds;
        kept += stands[k];
    }
    frame_prof_count("lamps.casting", double(fr.lamp_vp.size()));
    frame_prof_count("lamps.kept", double(kept));
    if (kept == fr.lamp_vp.size()) return;
    if (kept == 0)
        for (std::size_t k = fr.lamp_vp.size(); k < kMaxLampShadows; ++k) lamp_holds_[k] = 0;
    VkClearValue clear;
    clear.depthStencil = {1.0f, 0};
    VkRenderPassBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    bi.renderPass = kept ? pipes_.shadow_pass_more.get() : pipes_.shadow_pass.get();
    bi.framebuffer = lamps_.fb.get();
    bi.renderArea = {{0, 0}, {lamps_.base_dim, lamps_.base_dim}};
    bi.clearValueCount = 1;
    bi.pClearValues = &clear;
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.shadow.get());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 2, 1, &fr.frame.global_set, 0, nullptr);
    pass.bound = pipes_.shadow.get();
    const std::uint32_t tile = lamps_.base_dim / 2;
    for (std::size_t k = 0; k < fr.lamp_vp.size(); ++k) {
        if (stands[k]) continue;
        const VkRect2D area{{std::int32_t((k & 1) * tile), std::int32_t((k >> 1) * tile)}, {tile, tile}};
        const VkViewport view{float(area.offset.x), float(area.offset.y), float(tile), float(tile), 0, 1};
        vkCmdSetViewport(cmd, 0, 1, &view);
        vkCmdSetScissor(cmd, 0, 1, &area);
        if (kept) {
            const VkClearAttachment wipe{VK_IMAGE_ASPECT_DEPTH_BIT, 0, clear};
            const VkClearRect where{area, 0, 1};
            vkCmdClearAttachments(cmd, 1, &wipe, 1, &where);
        }
        pass.vp = fr.lamp_vp[k];
        scratch_.shadow_later.swap(casters[k]);
        draw_planned(fr, pass, true, true);
    }
    vkCmdEndRenderPass(cmd);
    now().timer.mark(cmd, "gpu.lamp_shadows");
}

VkRect2D SceneRenderer::caster_texels(const FrameRecord& fr, const ShadowPass& pass, const ShadowLater& l) {
    const VkRect2D all{{0, 0}, {tun_.shadow_dim, tun_.shadow_dim}};
    const SceneInstance& inst = *fr.live[l.inst];
    const std::array<Vec3, 2>* own = draw_box_now(scratch_, ensure_mesh(*inst.model, inst.mesh_version), l.inst, l.draw);
    if (!own && (l.inst >= scratch_.inst_aabb.size() || moves_past_box(inst))) return all;
    const std::array<Vec3, 2> box = own ? turned_box(inst.world, *own) : scratch_.inst_aabb[l.inst];
    if (!(box[0].x <= box[1].x && box[0].y <= box[1].y && box[0].z <= box[1].z)) return all;
    const float dim = float(tun_.shadow_dim);
    float x0 = dim, y0 = dim, x1 = 0.0f, y1 = 0.0f;
    for (int c = 0; c < 8; ++c) {
        const float p[3] = {box[c & 1].x, box[(c >> 1) & 1].y, box[c >> 2].z};
        float at[4];
        for (std::size_t r = 0; r < 4; ++r) at[r] = pass.vp.m[r] * p[0] + pass.vp.m[r + 4] * p[1] + pass.vp.m[r + 8] * p[2] + pass.vp.m[r + 12];
        const float x = (at[0] / at[3] * 0.5f + 0.5f) * dim, y = (at[1] / at[3] * 0.5f + 0.5f) * dim;
        if (!(at[3] > 0.0f) || !std::isfinite(x) || !std::isfinite(y)) return all;
        x0 = std::min(x0, x), y0 = std::min(y0, y), x1 = std::max(x1, x), y1 = std::max(y1, y);
    }
    const auto edge = [dim](float v) { return std::int32_t(std::clamp(v, 0.0f, dim)); };
    const std::int32_t left = edge(x0 - 2.0f), top = edge(y0 - 2.0f), right = edge(x1 + 3.0f), bottom = edge(y1 + 3.0f);
    if (right <= left || bottom <= top) return {{0, 0}, {0, 0}};
    return {{left, top}, {std::uint32_t(right - left), std::uint32_t(bottom - top)}};
}

static VkRect2D both_rects(const VkRect2D& a, const VkRect2D& b) {
    if (!a.extent.width) return b;
    if (!b.extent.width) return a;
    const std::int32_t x = std::min(a.offset.x, b.offset.x), y = std::min(a.offset.y, b.offset.y);
    const std::int32_t right = std::max(a.offset.x + std::int32_t(a.extent.width), b.offset.x + std::int32_t(b.extent.width));
    const std::int32_t bottom = std::max(a.offset.y + std::int32_t(a.extent.height), b.offset.y + std::int32_t(b.extent.height));
    return {{x, y}, {std::uint32_t(right - x), std::uint32_t(bottom - y)}};
}

static bool rects_meet(const VkRect2D& a, const VkRect2D& b) {
    return a.extent.width && b.extent.width && a.offset.x < b.offset.x + std::int32_t(b.extent.width) && b.offset.x < a.offset.x + std::int32_t(a.extent.width) &&
           a.offset.y < b.offset.y + std::int32_t(b.extent.height) && b.offset.y < a.offset.y + std::int32_t(a.extent.height);
}

VkRect2D SceneRenderer::shadow_part(const FrameRecord& fr, ShadowPass& pass) {
    const VkRect2D whole{{0, 0}, {tun_.shadow_dim, tun_.shadow_dim}};
    if (shadow_part_old() || !pass.by_kind || !(pass.keeps || pass.whole_kept)) {
        still_.laid = 0;
        return whole;
    }
    VkRect2D moved{};
    for (const ShadowLater& l : scratch_.shadow_later)
        if (!l.still) moved = both_rects(moved, caster_texels(fr, pass, l));
    const VkRect2D part = still_.laid == pass.key.at ? both_rects(moved, still_.moved) : whole;
    still_.laid = pass.key.at;
    still_.moved = moved;
    if (part.extent.width == tun_.shadow_dim && part.extent.height == tun_.shadow_dim) return whole;
    std::vector<ShadowLater>& later = scratch_.shadow_later;
    later.erase(std::remove_if(later.begin(), later.end(), [&](const ShadowLater& l) { return l.still && !rects_meet(part, caster_texels(fr, pass, l)); }), later.end());
    return part;
}

void SceneRenderer::open_shadow_part(const FrameRecord& fr, const VkRect2D& part) {
    const VkCommandBuffer cmd = fr.cmd;
    VkRenderPassBeginInfo bi = vk_init<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
    bi.renderPass = pipes_.shadow_pass_more.get();
    bi.framebuffer = shadow_.fb.get();
    bi.renderArea = part;
    vkCmdBeginRenderPass(cmd, &bi, VK_SUBPASS_CONTENTS_INLINE);
    const VkViewport view{0, 0, float(tun_.shadow_dim), float(tun_.shadow_dim), 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &view);
    vkCmdSetScissor(cmd, 0, 1, &part);
    VkClearAttachment wipe{VK_IMAGE_ASPECT_DEPTH_BIT, 0, {}};
    wipe.clearValue.depthStencil = {1.0f, 0};
    const VkClearRect where{part, 0, 1};
    vkCmdClearAttachments(cmd, 1, &wipe, 1, &where);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.shadow.get());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 2, 1, &fr.frame.global_set, 0, nullptr);
}

void SceneRenderer::open_shadow(const FrameRecord& fr, VkFramebuffer to) {
    const VkCommandBuffer cmd = fr.cmd;
    VkClearValue sclear;
    sclear.depthStencil = {1.0f, 0};
    VkRenderPassBeginInfo srbi{};
    srbi.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    srbi.renderPass = pipes_.shadow_pass.get();
    srbi.framebuffer = to;
    srbi.renderArea = {{0, 0}, {tun_.shadow_dim, tun_.shadow_dim}};
    srbi.clearValueCount = 1;
    srbi.pClearValues = &sclear;
    vkCmdBeginRenderPass(cmd, &srbi, VK_SUBPASS_CONTENTS_INLINE);
    {
        const VkViewport svp{0, 0, float(tun_.shadow_dim), float(tun_.shadow_dim), 0, 1};
        const VkRect2D ssc{{0, 0}, {tun_.shadow_dim, tun_.shadow_dim}};
        vkCmdSetViewport(cmd, 0, 1, &svp);
        vkCmdSetScissor(cmd, 0, 1, &ssc);
    }
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.shadow.get());
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 2, 1, &fr.frame.global_set, 0, nullptr);
}

StillPlan::Step SceneRenderer::plan_still(FrameRecord& fr, ShadowPass& pass) {
    static const bool kOld = std::getenv("OMC_SHADOW_STILL_OLD") != nullptr;
    static const bool kFullOld = std::getenv("OMC_SHADOW_STILL_FULL_OLD") != nullptr;
    pass.keeps = !kOld && (meshes_.shadow_lists || !kFullOld) && pass.by_kind && fr.shadow_q == ShadowQuality::Full && !shadow_.lent && !still_.refused;
    if (!pass.keeps) still_.drop(frames_);
    pass.whole_kept = !pass.keeps && pass.by_kind && !shadow_.lent && !shadow_redraw_old();
    pass.by_rest = !shadow_part_old();
    if (still_.dim != tun_.shadow_dim) still_.plan.forget();
    still_.seen.clear();
    pass.key.word(tun_.shadow_dim);
    pass.key.floats(pass.vp.m.data(), 16);
    draw_casters(fr, pass, scratch_.in_light);
    std::sort(still_.seen.begin(), still_.seen.end());
    still_.before.swap(still_.seen);
    if (!pass.keeps) return StillPlan::Step::Whole;
    const bool any = std::any_of(scratch_.shadow_later.begin(), scratch_.shadow_later.end(), [](const ShadowLater& l) { return l.still; });
    const StillPlan::Step step = still_.plan.next(any ? pass.key.at : 0);
    if (step != StillPlan::Step::Build) return step;
    try {
        still_.fit(gpu_, frames_, pipes_.shadow_pass.get(), pipes_.tex_layout.get(), tun_.shadow_dim);
    } catch (const std::exception&) {
        still_.dim = tun_.shadow_dim;
        still_.drop(frames_);
        still_.refused = true;
        return StillPlan::Step::Whole;
    }
    open_shadow(fr, still_.map.fb.get());
    pass.bound = pipes_.shadow.get();
    draw_planned(fr, pass, false, true);
    vkCmdEndRenderPass(fr.cmd);
    return step;
}

void SceneRenderer::record_shadow(FrameRecord& fr) {
    const VkCommandBuffer cmd = fr.cmd;
    OMC_PROF_SCOPE("rec.shadow_pass");
    ShadowPass pass;
    pass.vp = fr.light_vp;
    pass.slim = !shadow_switches().old;
    pass.dim = float(tun_.shadow_dim);
    pass.groups = now().timer.grouped();
    scratch_.shadow_culled = 0;
    static const bool kShadowOrderOld = std::getenv("OMC_SHADOW_ORDER_OLD") != nullptr;
    pass.by_kind = !kShadowOrderOld && !pass.groups;
    meshes_.shadow_lists = shadow_lists_wanted(shadow_switches(), tun_.live_quality, render_quality());
    const float texel = std::min(fr.box.xmx - fr.box.xmn, fr.box.ymx - fr.box.ymn) / float(tun_.shadow_dim);
    if (meshes_.shadow_lists && texel > 0.0f) {
        pass.texels_per_unit = 1.0f / texel;
        pass.most_texels = std::min(1.0f, fr.globals.shadowParams[1] * (fr.box.zfar - fr.box.znear) / texel);
    }
    const StillPlan::Step step = pass.by_kind ? plan_still(fr, pass) : StillPlan::Step::Whole;
    const std::uint64_t holds = shadow_redraw_old() || shadow_.lent || !pass.by_kind ? 0 : picture_key(scratch_.shadow_later, pass.key);
    const bool stands = holds != 0 && step != StillPlan::Step::Build && still_.standing == holds;
    still_.standing = holds;
    frame_prof_count("shadow.pass_kept", stands ? 1.0 : 0.0);
    const VkRect2D part = stands ? VkRect2D{} : shadow_part(fr, pass);
    frame_prof_count("shadow.texels_drawn_over", double(part.extent.width) * double(part.extent.height));
    if (!stands && part.extent.width) {
        if (part.extent.width < tun_.shadow_dim || part.extent.height < tun_.shadow_dim) open_shadow_part(fr, part);
        else open_shadow(fr, shadow_.fb.get());
        pass.bound = pipes_.shadow.get();
        if (step != StillPlan::Step::Whole) {
            bind_shadow(fr, pass, pipes_.shadow_still.get());
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipes_.layout.get(), 0, 1, &still_.set, 0, nullptr);
            vkCmdDraw(cmd, 3, 1, 0, 0);
        }
        if (pass.by_kind) draw_planned(fr, pass, true, step == StillPlan::Step::Whole);
        else draw_casters(fr, pass, scratch_.in_light);
        if (pass.group >= 0) now().timer.mark(cmd, shadow_group_label(std::uint8_t(pass.group)));
        vkCmdEndRenderPass(cmd);
    }
    now().timer.mark(cmd, "gpu.shadow.end");
    frame_prof_count("shadow.triangles_whole", pass.full);
    frame_prof_count("shadow.triangles_drawn", pass.drawn);
    frame_prof_count("shadow.still_served", step == StillPlan::Step::Serve ? 1.0 : 0.0);
    frame_prof_count("shadow.lists_kb", double(shadow_list_bytes() / 1024));
}

}
