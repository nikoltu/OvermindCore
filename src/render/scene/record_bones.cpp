#include "frame_record.hpp"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <functional>
#include <map>
#include "omc/render/anim.hpp"
#include "omc/render/frame_poses.hpp"

namespace omc::render {

namespace {

struct PoseKey {
    const void* model = nullptr;
    int seq = -1;
    std::uint32_t time_bits = 0;
    int turret_bone = -1;
    std::uint32_t yaw_bits = 0;
    std::vector<std::uint32_t> extra;
    bool operator<(const PoseKey& o) const {
        if (model != o.model) return model < o.model;
        if (seq != o.seq) return seq < o.seq;
        if (time_bits != o.time_bits) return time_bits < o.time_bits;
        if (turret_bone != o.turret_bone) return turret_bone < o.turret_bone;
        if (yaw_bits != o.yaw_bits) return yaw_bits < o.yaw_bits;
        return extra < o.extra;
    }
};

}

VkDescriptorSet SceneRenderer::old_bone_set(FrameRecord& fr, std::size_t& bidx, const std::vector<float>& flat) {
    const VkDeviceSize need = VkDeviceSize(flat.size()) * 4;
    if (bidx >= fr.frame.bonebufs.size()) {
        fr.frame.bonebufs.push_back(make_mapped_buffer(gpu_.pd, gpu_.dev, need, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                        const_cast<float*>(flat.data())));
        fr.frame.bone_cap.push_back(need == 0 ? 4 : need);
    } else if (need > fr.frame.bone_cap[bidx]) {
        fr.frame.bonebufs[bidx] = make_mapped_buffer(gpu_.pd, gpu_.dev, need, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                      const_cast<float*>(flat.data()));
        fr.frame.bone_cap[bidx] = need;
    } else if (need > 0) {
        std::memcpy(fr.frame.bonebufs[bidx].at, flat.data(), size_t(need));
    }
    Buffer& slot = fr.frame.bonebufs[bidx];
    ++bidx;
    VkDescriptorSet set = gpu_.alloc_set(fr.frame.bone_pool, fr.frame.bone_pools_extra, pipes_.bone_layout.get(),
                                    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, 4096, "bone");
    VkDescriptorBufferInfo bdi{slot.buf.get(), 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet bw{};
    bw.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    bw.dstSet = set;
    bw.dstBinding = 0;
    bw.descriptorCount = 1;
    bw.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bw.pBufferInfo = &bdi;
    vkUpdateDescriptorSets(gpu_.dev, 1, &bw, 0, nullptr);
    return set;
}

void SceneRenderer::upload_bones_old(FrameRecord& fr) {
    const std::vector<const SceneInstance*>& live = fr.live;
    const Camera& cam = fr.cam;
    std::size_t bidx = 0;
    vkResetDescriptorPool(gpu_.dev, fr.frame.bone_pool.get(), 0);
    for (auto& p : fr.frame.bone_pools_extra) vkResetDescriptorPool(gpu_.dev, p.get(), 0);
    size_t static_bones = 1;
    for (const SceneInstance* p : live)
        if (!(p->seq >= 0 && !p->model->bones.empty()))
            static_bones = std::max(static_bones, std::max<size_t>(1, p->model->bones.size()));
    std::vector<float> id_flat(static_bones * 16, 0.0f);
    for (size_t b = 0; b < static_bones; ++b) {
        const Mat4 I = Mat4::identity();
        for (int k = 0; k < 16; ++k) id_flat[b * 16 + k] = I.m[k];
    }
    const VkDescriptorSet shared_static = old_bone_set(fr, bidx, id_flat);
    std::map<PoseKey, VkDescriptorSet> pose_cache;
    std::size_t pose_hits = 0;
    std::size_t layered_hits = 0;
    std::size_t posed = 0;
    for (size_t i = 0; i < live.size(); ++i) {
        const SceneInstance& inst = *live[i];
        if (!(inst.seq >= 0 && !inst.model->bones.empty())) { scratch_.bone_set[i] = shared_static; continue; }
        ++posed;
        const BoneAsk ask = bone_ask(inst);
        const ClipLayers* glb = ask.global;
        const bool blending = ask.blending;
        const bool cacheable_inst = ask.shareable;
        PoseKey pkey{};
        if (cacheable_inst) {
            pkey = PoseKey{static_cast<const void*>(inst.model), inst.seq,
                           float_bits(inst.time_ms), inst.turret_bone, float_bits(inst.turret_yaw), {}};
            const auto put_layers = [&](const ClipLayers& ls) {
                pkey.extra.push_back(std::uint32_t(ls.size()));
                for (const ClipLayer& l : ls) {
                    pkey.extra.push_back(l.seq);
                    pkey.extra.push_back(float_bits(l.time_ms));
                    pkey.extra.push_back(float_bits(l.weight));
                }
            };
            if (glb) put_layers(*glb);
            if (blending) {
                pkey.extra.push_back(0xb1e0dU);
                pkey.extra.push_back(std::uint32_t(inst.blend_seq));
                pkey.extra.push_back(float_bits(inst.blend_time_ms));
                pkey.extra.push_back(float_bits(inst.blend_weight));
                put_layers(inst.blend_layers);
                pkey.extra.push_back(std::uint32_t(inst.blend2_seq));
                pkey.extra.push_back(float_bits(inst.blend2_time_ms));
                pkey.extra.push_back(float_bits(inst.blend2_weight));
                put_layers(inst.blend2_layers);
            }
            auto hit = pose_cache.find(pkey);
            if (hit != pose_cache.end()) {
                scratch_.bone_set[i] = hit->second;
                ++pose_hits;
                if (glb || blending) ++layered_hits;
                continue;
            }
        }
        std::vector<Mat4> bone_mats;
        {
            std::vector<Mat4> own[5];
            BoneWorlds w;
            const auto put = [&](int k, const std::vector<Mat4>*& to, std::uint32_t seq, float time_ms, int yaw_bone, float yaw, const ClipLayers* layers, const LookAims* look) {
                if (frame_pose_old()) own[k] = pose_world(*inst.model, seq, time_ms, yaw_bone, yaw, layers, look);
                to = frame_pose_old() ? &own[k] : &scratch_.poses.get(*inst.model, seq, time_ms, yaw_bone, yaw, layers, look);
            };
            put(0, w.main, uint32_t(inst.seq), inst.time_ms, inst.turret_bone, inst.turret_yaw, ask.global, ask.look);
            if (inst.beam_bone >= 0) put(1, w.plain, uint32_t(inst.seq), inst.time_ms, -1, 0.0f, nullptr, nullptr);
            if (inst.reach_tip_bone >= 0) put(2, w.reach, uint32_t(inst.seq), inst.time_ms, inst.turret_bone, inst.turret_yaw, ask.global, nullptr);
            if (ask.blending) put(3, w.prev, uint32_t(inst.blend_seq), inst.blend_time_ms, inst.turret_bone, inst.turret_yaw, ask.prev_layers, ask.look);
            if (ask.second) put(4, w.prev2, uint32_t(inst.blend2_seq), inst.blend2_time_ms, inst.turret_bone, inst.turret_yaw, ask.prev2_layers, ask.look);
            skin_instance(inst, cam, ask, w, bone_mats);
        }
        std::vector<float> flat;
        flat.reserve(bone_mats.size() * 16);
        for (const Mat4& mm : bone_mats)
            for (int k = 0; k < 16; ++k) flat.push_back(mm.m[k]);
        scratch_.bone_set[i] = old_bone_set(fr, bidx, flat);
        if (cacheable_inst) pose_cache.emplace(pkey, scratch_.bone_set[i]);
    }
    frame_prof_count("bone.posed_instances", double(posed));
    frame_prof_count("bone.pose_hits", double(pose_hits));
    frame_prof_count("bone.layered_hits", double(layered_hits));
    frame_prof_count("bone.distinct_poses", double(pose_cache.size()));
}

static void count_calls(const std::vector<const SceneInstance*>& live, const MeshCache& meshes, const std::vector<std::uint8_t>& shown, const std::vector<VkDescriptorSet>& bones,
                        const char* single, const char* one_pose, const char* one_model) {
    struct Drawn {
        std::uint64_t model = 0;
        VkDescriptorSet pose = VK_NULL_HANDLE;
        std::size_t draws = 0;
    };
    static thread_local std::vector<Drawn> drawn;
    drawn.clear();
    std::size_t all = 0, by_pose = 0, by_model = 0;
    for (std::size_t i = 0; i < live.size(); ++i) {
        const auto it = shown[i] ? meshes.meshes.find(SceneRenderer::model_key(*live[i]->model)) : meshes.meshes.end();
        if (it != meshes.meshes.end()) drawn.push_back({it->first, bones[i], it->second.draws.size()});
    }
    std::sort(drawn.begin(), drawn.end(), [](const Drawn& a, const Drawn& b) {
        return a.model != b.model ? a.model < b.model : std::less<VkDescriptorSet>()(a.pose, b.pose);
    });
    for (std::size_t i = 0; i < drawn.size(); ++i) {
        const Drawn& d = drawn[i];
        const bool model = i == 0 || drawn[i - 1].model != d.model;
        all += d.draws;
        if (model || drawn[i - 1].pose != d.pose) by_pose += d.draws;
        if (model) by_model += d.draws;
    }
    frame_prof_count(single, double(all));
    frame_prof_count(one_pose, double(by_pose));
    frame_prof_count(one_model, double(by_model));
}

void SceneRenderer::record_bones(FrameRecord& fr) {
    const std::vector<const SceneInstance*>& live = fr.live;
    const Camera& cam = fr.cam;
    const bool bones_old = bone_upload_old();
    scratch_.seen.assign(live.size(), 1);
    if (!bones_old)
        for (size_t i = 0; i < live.size(); ++i) scratch_.seen[i] = scratch_.in_view[i] || scratch_.in_light[i] || scratch_.in_lamp[i];
    scratch_.bone_set.assign(live.size(), VK_NULL_HANDLE);
    scratch_.pose_of.assign(live.size(), -1);
    const auto t_bone0 = std::chrono::steady_clock::now();
    if (!bones_old) {
        upload_bones(live, cam);
    } else {
        upload_bones_old(fr);
    }
    frame_prof_add("rec.bone_pose", std::chrono::duration_cast<std::chrono::duration<double, std::milli>>(std::chrono::steady_clock::now() - t_bone0).count());
    frame_prof_count("bone.live_instances", double(live.size()));
    frame_prof_count("lit.drawn", double(scratch_.lit_drawn));
    frame_prof_count("lit.culled", double(scratch_.lit_culled));
    if (frame_prof().on) {
        count_calls(live, meshes_, scratch_.in_view, scratch_.bone_set, "calls.view", "calls.view_by_pose", "calls.view_by_model");
        count_calls(live, meshes_, scratch_.in_light, scratch_.bone_set, "calls.shadow", "calls.shadow_by_pose", "calls.shadow_by_model");
    }
}

}
