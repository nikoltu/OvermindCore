#include "frame_scratch.hpp"

#include <cstring>
#include <iterator>

#include "scene_internal.hpp"

namespace omc::render {

void FrameSlots::create_sets(const GpuContext& gpu, std::size_t count, VkDescriptorSetLayout layout, VkImageView shadow_view, VkImageView fog_view) {
    GlobalsUBO zero{};
    const uint32_t frames = std::uint32_t(count);
    for (uint32_t i = 0; i < frames; ++i) at[i].globals = make_buffer(gpu.pd, gpu.dev, sizeof(GlobalsUBO), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, &zero);

    VkDescriptorPoolSize gpsizes[3] = {{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, frames},
                                       {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 7 * frames},
                                       {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, frames}};
    VkDescriptorPoolCreateInfo gdpi{};
    gdpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    gdpi.maxSets = frames;
    gdpi.poolSizeCount = 3;
    gdpi.pPoolSizes = gpsizes;
    VkDescriptorPool rawGlobalPool = VK_NULL_HANDLE;
    check(vkCreateDescriptorPool(gpu.dev, &gdpi, nullptr, &rawGlobalPool), "vkCreateDescriptorPool(global)");
    global_pool = Unique<VkDescriptorPool>(rawGlobalPool, [dev = gpu.dev](VkDescriptorPool p) { vkDestroyDescriptorPool(dev, p, nullptr); });
    for (uint32_t i = 0; i < frames; ++i) {
        FrameSlot& slot = at[i];
        VkDescriptorSetAllocateInfo gdsa{};
        gdsa.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        gdsa.descriptorPool = rawGlobalPool;
        gdsa.descriptorSetCount = 1;
        VkDescriptorSetLayout gl = layout;
        gdsa.pSetLayouts = &gl;
        check(vkAllocateDescriptorSets(gpu.dev, &gdsa, &slot.global_set), "vkAllocateDescriptorSets(global)");
        VkDescriptorBufferInfo ubi{slot.globals.buf.get(), 0, sizeof(GlobalsUBO)};
        VkDescriptorImageInfo smi2{gpu.shadow.get(), shadow_view,
                                   VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo fgi{gpu.clamp.get(), fog_view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet gw[4]{};
        gw[0] = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        gw[0].dstSet = slot.global_set;
        gw[0].dstBinding = 0;
        gw[0].descriptorCount = 1;
        gw[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        gw[0].pBufferInfo = &ubi;
        gw[1] = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        gw[1].dstSet = slot.global_set;
        gw[1].dstBinding = 1;
        gw[1].descriptorCount = 1;
        gw[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        gw[1].pImageInfo = &smi2;
        gw[2] = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        gw[2].dstSet = slot.global_set;
        gw[2].dstBinding = 2;
        gw[2].descriptorCount = 1;
        gw[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        gw[2].pImageInfo = &fgi;
        gw[3] = gw[1];
        gw[3].dstBinding = 8;
        vkUpdateDescriptorSets(gpu.dev, 4, gw, 0, nullptr);
        slot.fit_fx(gpu, 64);
    }
}

void FrameSlots::create_pools(const GpuContext& gpu, std::size_t count) {
    const std::uint32_t kMaxBoneSets = 4096, kMaxPartSets = 256;
    VkDescriptorPoolSize boneSize{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, kMaxBoneSets};
    VkDescriptorPoolCreateInfo bonedpi{};
    bonedpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    bonedpi.maxSets = kMaxBoneSets;
    bonedpi.poolSizeCount = 1;
    bonedpi.pPoolSizes = &boneSize;
    for (uint32_t i = 0; i < count; ++i) {
        VkDescriptorPool rawBonePool = VK_NULL_HANDLE;
        check(vkCreateDescriptorPool(gpu.dev, &bonedpi, nullptr, &rawBonePool), "vkCreateDescriptorPool(bone)");
        at[i].bone_pool = Unique<VkDescriptorPool>(rawBonePool, [dev = gpu.dev](VkDescriptorPool p) { vkDestroyDescriptorPool(dev, p, nullptr); });
    }

    VkDescriptorPoolSize partSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kMaxPartSets * 5};
    VkDescriptorPoolCreateInfo partdpi{};
    partdpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    partdpi.maxSets = kMaxPartSets;
    partdpi.poolSizeCount = 1;
    partdpi.pPoolSizes = &partSize;
    for (uint32_t i = 0; i < count; ++i) {
        VkDescriptorPool rawPartPool = VK_NULL_HANDLE;
        check(vkCreateDescriptorPool(gpu.dev, &partdpi, nullptr, &rawPartPool), "vkCreateDescriptorPool(particle)");
        at[i].part_pool = Unique<VkDescriptorPool>(rawPartPool, [dev = gpu.dev](VkDescriptorPool p) { vkDestroyDescriptorPool(dev, p, nullptr); });
    }
}

void FrameSlots::write_globals(VkDevice dev, VkWriteDescriptorSet w) {
    for (FrameSlot& slot : at) {
        if (slot.global_set == VK_NULL_HANDLE) continue;
        ++slot.touched;
        w.dstSet = slot.global_set;
        vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
    }
}

void FrameSlot::fit_fx(const GpuContext& gpu, std::uint32_t records) {
    if (records <= fx_cap && fx.buf.get()) return;
    ++touched;
    uint32_t cap = fx_cap ? fx_cap : 64;
    while (cap < records) cap *= 2;
    std::vector<FxRecord> zero(cap, FxRecord{});
    fx = make_buffer(gpu.pd, gpu.dev, VkDeviceSize(cap) * sizeof(FxRecord), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, zero.data());
    fx_cap = cap;
    if (global_set != VK_NULL_HANDLE) {
        VkDescriptorBufferInfo fbi{fx.buf.get(), 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet fw = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
        fw.dstSet = global_set;
        fw.dstBinding = 3;
        fw.descriptorCount = 1;
        fw.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        fw.pBufferInfo = &fbi;
        vkUpdateDescriptorSets(gpu.dev, 1, &fw, 0, nullptr);
    }
}

bool FrameSlot::bone_homes_old() {
    static const bool old = std::getenv("OMC_BONE_HOMES_OLD") != nullptr;
    return old;
}

void FrameSlot::fit_bones(const GpuContext& gpu, VkDescriptorSetLayout layout, BoneSlot& slot, std::size_t bones) {
    static_assert(sizeof(Mat4) == 64);
    if (slot.buf.at && bones <= slot.bones) return;
    if (slot.set || bone_homes_old()) ++touched;
    slot.bones = (bones + 31) & ~std::size_t(31);
    slot.buf = make_mapped_buffer(gpu.pd, gpu.dev, VkDeviceSize(slot.bones) * sizeof(Mat4), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, nullptr);
    if (!slot.set) slot.set = gpu.alloc_set(bone_pool, bone_pools_extra, layout, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, 4096, "bone");
    const VkDescriptorBufferInfo info{slot.buf.buf.get(), 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet w = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    w.dstSet = slot.set;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w.pBufferInfo = &info;
    vkUpdateDescriptorSets(gpu.dev, 1, &w, 0, nullptr);
}

void FrameScratch::trail_note(std::uint64_t key, float now_s, const Vec3& current) {
    std::vector<TrailSample>& h = trails[key];
    if (!h.empty() && now_s < h.back().t) h.clear();
    if (!h.empty() && now_s - h.back().t < 1e-4f) { h.back().p = current; return; }
    h.push_back({now_s, current});
    size_t drop = 0;
    while (drop + 1 < h.size() && (now_s - h[drop].t > 6.0f || h.size() - drop > 256)) ++drop;
    if (drop) h.erase(h.begin(), h.begin() + long(drop));
    if (trails.size() > 4096) {
        for (auto it = trails.begin(); it != trails.end();)
            it = (it->second.empty() || now_s - it->second.back().t > 6.0f) ? trails.erase(it) : std::next(it);
    }
}

Vec3 FrameScratch::trail_origin(std::uint64_t key, float now_s, float age_s, const Vec3& current) const {
    const auto it = trails.find(key);
    if (it == trails.end() || it->second.empty()) return current;
    const std::vector<TrailSample>& h = it->second;
    const float want = now_s - age_s;
    if (want <= h.front().t) return h.front().p;
    for (size_t i = h.size(); i-- > 1;)
        if (h[i - 1].t <= want) {
            const float span = h[i].t - h[i - 1].t;
            const float u = span > 1e-6f ? (want - h[i - 1].t) / span : 1.0f;
            return {h[i - 1].p.x + (h[i].p.x - h[i - 1].p.x) * u, h[i - 1].p.y + (h[i].p.y - h[i - 1].p.y) * u,
                    h[i - 1].p.z + (h[i].p.z - h[i - 1].p.z) * u};
        }
    return current;
}

}
