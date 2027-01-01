#include "frame_record.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <utility>

#include "clip_blend.hpp"
#include "omc/core/par_rows.hpp"
#include "shadow_still.hpp"

namespace omc::render {

static Unique<VkCommandPool> pool_for(const GpuContext& gpu, VkCommandPoolCreateFlags flags) {
    VkCommandPoolCreateInfo ci = vk_init<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    ci.flags = flags;
    ci.queueFamilyIndex = gpu.family;
    VkCommandPool raw = VK_NULL_HANDLE;
    check(vkCreateCommandPool(gpu.dev, &ci, nullptr, &raw), "vkCreateCommandPool(kept draws)");
    return Unique<VkCommandPool>(raw, [dev = gpu.dev](VkCommandPool p) { vkDestroyCommandPool(dev, p, nullptr); });
}

static VkCommandBuffer buffer_from(const GpuContext& gpu, VkCommandPool pool) {
    VkCommandBufferAllocateInfo ai = vk_init<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    ai.commandPool = pool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
    ai.commandBufferCount = 1;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    check(vkAllocateCommandBuffers(gpu.dev, &ai, &cmd), "vkAllocateCommandBuffers(kept draws)");
    return cmd;
}

void KeptDraws::begin(const GpuContext& gpu, std::uint64_t sets_touched) {
    if (!pool.get()) {
        pool = pool_for(gpu, VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT);
        part_pool = pool_for(gpu, VK_COMMAND_POOL_CREATE_TRANSIENT_BIT);
    } else if (parts_used) {
        check(vkResetCommandPool(gpu.dev, part_pool.get(), 0), "vkResetCommandPool(kept draws)");
    }
    ++round;
    parts_used = 0;
    asked_before.swap(asked);
    asked.clear();
    const bool all = touched != sets_touched;
    touched = sets_touched;
    if (!all && round % 32 != 0) return;
    for (auto it = things.begin(); it != things.end();) {
        if (!all && it->second.used + kRoundsAway >= round) {
            ++it;
            continue;
        }
        spare.push_back(it->second.cmd);
        free_rows[it->second.rows].push_back(it->second.row);
        it = things.erase(it);
    }
    if (!things.empty()) return;
    free_rows.clear();
    rows_top = 0;
}

std::uint32_t KeptDraws::take_rows(std::uint32_t count) {
    std::vector<std::uint32_t>& same = free_rows[count];
    if (same.empty()) {
        rows_top += count;
        return rows_top - count;
    }
    const std::uint32_t at = same.back();
    same.pop_back();
    return at;
}

VkCommandBuffer KeptDraws::take(const GpuContext& gpu) {
    if (!spare.empty()) {
        const VkCommandBuffer cmd = spare.back();
        spare.pop_back();
        return cmd;
    }
    return buffer_from(gpu, pool.get());
}

VkCommandBuffer KeptDraws::next_part(const GpuContext& gpu) {
    if (parts_used == parts.size()) parts.push_back(buffer_from(gpu, part_pool.get()));
    return parts[parts_used++];
}

bool SceneRenderer::rows_stand(const SceneInstance& inst, SceneMesh& mesh) {
    if (mesh.any_soft || !inst.global_layers.empty() || !inst.fx.is_default()) return false;
    if (mesh.still_rows < 0) mesh.still_rows = material_rows_stand(*inst.model) ? 1 : 0;
    return mesh.still_rows == 1;
}

static bool kept_people_old() {
    static const bool old = std::getenv("OMC_KEPT_PEOPLE_OLD") != nullptr;
    return old;
}

bool SceneRenderer::commands_stand(const SceneInstance& inst, SceneMesh& mesh) {
    if (kept_people_old()) return inst.blend_seq < 0 && inst.blend2_seq < 0 && rows_stand(inst, mesh);
    if (mesh.still_rows < 0) mesh.still_rows = material_rows_stand(*inst.model) ? 1 : 0;
    return inst.fx.kind != FxKind::Cloak && inst.fx.kind != FxKind::Water && inst.fx.kind != FxKind::Creep;
}

std::uint64_t SceneRenderer::kept_key(const FrameRecord& fr, std::size_t i, const SceneMesh& mesh) {
    const SceneInstance& inst = *fr.live[i];
    StillHash key;
    const auto handle = [&key](auto h) {
        std::uint64_t bits = 0;
        std::memcpy(&bits, &h, sizeof(h));
        key.word(bits);
    };
    key.word(model_key(*inst.model));
    key.word(inst.mesh_version);
    key.word(std::uint64_t(targets_.width) << 32 | targets_.height);
    handle(fr.pass);
    handle(scratch_.bone_set[i]);
    key.word(std::uint64_t(std::uint32_t(inst.seq)));
    key.floats(inst.world.m.data(), 16);
    key.floats(inst.team.data(), 4);
    key.floats(&inst.opacity, 1);
    const std::vector<std::size_t>& order = parts_from_front(fr, i, mesh);
    for (std::size_t d = 0; d < mesh.draws.size(); ++d) {
        const int mi = mesh.draws[d].material;
        float cut = 0.0f;
        std::uint32_t bits = 0;
        if (mesh.still_rows != 1 && mi >= 0 && std::size_t(mi) < inst.model->materials.size() && inst.model->materials[std::size_t(mi)].cutout_thresh > 0)
            cut = zero_mask_hidden(inst, mi) ? -1.0f : cutout_threshold(inst.model->materials[std::size_t(mi)], &inst);
        std::memcpy(&bits, &cut, sizeof(bits));
        const bool visible = mesh.still_rows == 1 || region_visible(*inst.model, inst.seq, inst.time_ms, d, glayers(inst));
        key.word(std::uint64_t(bits) << 32 | std::uint64_t(order.empty() ? d : order[d]) << 1 | std::uint64_t(visible));
    }
    key.word(std::uint64_t(inst.fx.kind));
    return key.at;
}

void SceneRenderer::plan_kept(FrameRecord& fr, const std::vector<std::size_t>& order) {
    static const bool kOld = std::getenv("OMC_KEPT_DRAWS_OLD") != nullptr;
    fr.kept_at.clear();
    if (kOld || fr.tap || fr.env.draw_trace || now().timer.grouped() || bone_upload_old() || model_key_old()) return;
    KeptDraws& kept = now().kept;
    kept.begin(gpu_, now().touched + meshes_.dropped);
    fr.kept_at.assign(fr.live.size(), 0);
    std::size_t ready = 0, fresh = 0, shown = 0, stood = 0;
    for (const std::size_t i : order) {
        const SceneInstance& inst = *fr.live[i];
        if (!scratch_.in_view[i] || inst.backdrop || inst.model->vertex_count == 0 || inst.model->has_splat_payload() || inst.emit_end_ms >= 0.0f) continue;
        ++shown;
        SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
        if (!commands_stand(inst, mesh)) continue;
        const std::uint64_t key = kept_key(fr, i, mesh);
        if (!kept.asked.insert(key).second) continue;
        const bool known = kept.things.count(key) != 0;
        if (!known && kept.asked_before.count(key) == 0) continue;
        ++stood;
        if (!known && fresh == KeptDraws::kMostNew) continue;
        fresh += !known;
        fr.kept_at[i] = key;
        ++ready;
    }
    if (ready < KeptDraws::kFewest || stood * 2 < shown) {
        fr.kept_at.clear();
        ready = fresh = 0;
    }
    frame_prof_count("kept.asked", double(kept.asked.size()));
    frame_prof_count("kept.served", double(ready - fresh));
    frame_prof_count("kept.recorded", double(fresh));
}

void SceneRenderer::fill_draw_rows(FrameRecord& fr) {
    struct Fill {
        const SceneInstance* inst;
        const SceneMesh* mesh;
        std::size_t i;
        std::uint32_t row;
    };
    static thread_local std::vector<Fill> fills;
    fills.clear();
    KeptDraws& kept = now().kept;
    scratch_.draw_row.assign(fr.live.size(), 0u);
    std::uint32_t next = 0;
    for (const bool keeps : {true, false}) {
        if (!keeps) next = kept.rows_top;
        for (std::size_t i = 0; i < fr.live.size(); ++i) {
            const SceneInstance& inst = *fr.live[i];
            const bool keep = !fr.kept_at.empty() && fr.kept_at[i] != 0;
            if (keep != keeps || !scratch_.in_view[i] || inst.model->vertex_count == 0 || inst.model->has_splat_payload()) continue;
            SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
            const std::uint32_t count = std::uint32_t(mesh.draws.size());
            if (mesh.still_rows < 0) mesh.still_rows = material_rows_stand(*inst.model) ? 1 : 0;
            if (mesh.still_rows == 1 && mesh.still_anim.size() != count) {
                mesh.still_anim.resize(count);
                for (std::size_t d = 0; d < count; ++d) draw_anim_now(inst, mesh.draws[d].material, mesh.still_anim[d].data());
            }
            std::uint32_t row = next;
            if (keep) {
                KeptThing& thing = kept.things[fr.kept_at[i]];
                if (thing.cmd == VK_NULL_HANDLE) {
                    thing.rows = count;
                    thing.row = kept.take_rows(count);
                }
                row = thing.row;
            } else {
                next += count;
            }
            scratch_.draw_row[i] = row;
            fills.push_back({&inst, &mesh, i, row});
        }
    }
    if (fills.empty()) return;
    check(next <= fr.draw_rows ? VK_SUCCESS : VK_ERROR_UNKNOWN, "rows of the draws");
    const VkDeviceSize from = (VkDeviceSize(fr.lists_at) * sizeof(FxRecord)) + (kMostLightLists + 1) * 4 * sizeof(float);
    void* mapped = nullptr;
    check(vkMapMemory(gpu_.dev, now().fx.mem.get(), from, VkDeviceSize(next) * kDrawRowFloats * sizeof(float), 0, &mapped), "vkMapMemory(rows of the draws)");
    float* const rows = static_cast<float*>(mapped);
    const auto fill = [&, list = &fills](int a, int b) {
        for (int k = a; k < b; ++k) {
            const Fill& f = (*list)[std::size_t(k)];
            for (std::size_t d = 0; d < f.mesh->draws.size(); ++d) {
                float row[kDrawRowFloats];
                if (f.mesh->still_rows == 1) std::memcpy(row, f.mesh->still_anim[d].data(), 4 * sizeof(float));
                else draw_anim_now(*f.inst, f.mesh->draws[d].material, row);
                for (std::size_t c = 0; c < 3; ++c) row[4 + c] = f.inst->tint[c];
                row[7] = fx_slot(scratch_, f.i, d);
                std::memcpy(rows + (f.row + d) * kDrawRowFloats, row, sizeof(row));
            }
        }
    };
    constexpr int kChunk = 16;
    if (int(fills.size()) <= kChunk * 2) fill(0, int(fills.size()));
    else core::RowPool::instance().run(0, int(fills.size()), kChunk, fill);
    vkUnmapMemory(gpu_.dev, now().fx.mem.get());
}

void SceneRenderer::begin_part(const FrameRecord& fr, VkCommandBuffer cmd, bool again) {
    VkCommandBufferInheritanceInfo in = vk_init<VkCommandBufferInheritanceInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO);
    in.renderPass = fr.pass;
    VkCommandBufferBeginInfo bi = vk_init<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    bi.flags = VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT | (again ? VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT : VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT);
    bi.pInheritanceInfo = &in;
    check(vkBeginCommandBuffer(cmd, &bi), "vkBeginCommandBuffer(kept draws)");
}

void SceneRenderer::open_part(FrameRecord& fr) {
    if (!fr.whole || fr.cmd != fr.whole) return;
    fr.cmd = now().kept.next_part(gpu_);
    begin_part(fr, fr.cmd, false);
    set_lit_state(fr);
}

void SceneRenderer::close_part(FrameRecord& fr) {
    if (!fr.whole || fr.cmd == fr.whole) return;
    check(vkEndCommandBuffer(fr.cmd), "vkEndCommandBuffer(kept draws)");
    fr.parts.push_back(fr.cmd);
    fr.cmd = fr.whole;
}

void SceneRenderer::end_parts(FrameRecord& fr) {
    if (!fr.whole) return;
    close_part(fr);
    if (!fr.parts.empty()) vkCmdExecuteCommands(fr.whole, std::uint32_t(fr.parts.size()), fr.parts.data());
    fr.parts.clear();
    fr.whole = VK_NULL_HANDLE;
}

void SceneRenderer::draw_kept(FrameRecord& fr, std::size_t i) {
    KeptDraws& kept = now().kept;
    close_part(fr);
    KeptThing& thing = kept.things.at(fr.kept_at[i]);
    const bool fresh = thing.cmd == VK_NULL_HANDLE;
    std::vector<BlendedDraw> blended;
    std::vector<CutoutDraw> cutouts;
    if (fresh) {
        thing.cmd = kept.take(gpu_);
        begin_part(fr, thing.cmd, true);
        fr.cmd = thing.cmd;
        set_lit_state(fr);
        blended.swap(fr.blended);
        cutouts.swap(fr.cutouts);
        const std::uint32_t before = scratch_.lit_light;
        fr.keeping = true;
        draw_opaque(fr, i);
        fr.keeping = false;
        thing.light = scratch_.lit_light - before;
        scratch_.lit_light = before;
        blended.swap(fr.blended);
        cutouts.swap(fr.cutouts);
        for (const BlendedDraw& b : blended) thing.later.push_back({b.draw, true, {}});
        for (const CutoutDraw& c : cutouts) thing.later.push_back({c.draw, false, {c.mpc[0], c.mpc[1], c.mpc[2], c.mpc[3]}});
        check(vkEndCommandBuffer(thing.cmd), "vkEndCommandBuffer(kept thing)");
        fr.cmd = fr.whole;
    }
    thing.used = kept.round;
    scratch_.lit_light += thing.light;
    fr.parts.push_back(thing.cmd);
    if (thing.later.empty()) return;
    const SceneInstance& inst = *fr.live[i];
    const SceneMesh& mesh = ensure_mesh(*inst.model, inst.mesh_version);
    const Mat4 clip = fr.view_proj * inst.world;
    for (const KeptPart& p : thing.later) {
        if (!record_switches().draw_cull_old && mesh.draws.size() > 1)
            if (const std::array<Vec3, 2>* box = draw_box_now(scratch_, mesh, i, p.draw); box && box_outside_clip(clip, (*box)[0], (*box)[1])) continue;
        if (p.blended) fr.blended.push_back({i, p.draw, eye_distance2(fr.cam, inst.world)});
        else fr.cutouts.push_back({i, p.draw, {p.mpc[0], p.mpc[1], p.mpc[2], p.mpc[3]}});
    }
}

}
