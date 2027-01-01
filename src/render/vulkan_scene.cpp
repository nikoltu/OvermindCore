#include "omc/data/environment.hpp"
#include "omc/render/face_pose.hpp"
#include "omc/render/menu_layer_pass.hpp"
#include "omc/render/queue_lock.hpp"
#include "omc/render/pixel_ids.hpp"
#include "omc/render/scene.hpp"

#include <vulkan/vulkan.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/casc/storage.hpp"
#include "omc/formats/dds.hpp"
#include "omc/render/anim.hpp"
#include "omc/render/device.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/scene_kept.hpp"
#include "omc/render/scene_renderer.hpp"
#include "omc/render/texture_decode.hpp"
#include "omc/render/vk_helpers.hpp"
#include "omc/render/vk_raii.hpp"
#include "mesh_build.hpp"

namespace omc::render {

namespace {

bool readback_cached_old() {
    static const bool old = std::getenv("OMC_READBACK_CACHED_OLD") != nullptr;
    return old;
}

Buffer make_readback_buffer(VkPhysicalDevice pd, VkDevice dev, VkDeviceSize size) {
    if (readback_cached_old()) return make_buffer(pd, dev, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, nullptr);
    VkBufferCreateInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = size ? size : 4;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    VkBuffer raw = VK_NULL_HANDLE;
    check(vkCreateBuffer(dev, &bi, nullptr, &raw), "vkCreateBuffer(readback)");
    Buffer out;
    out.buf = Unique<VkBuffer>(raw, [dev](VkBuffer b) { vkDestroyBuffer(dev, b, nullptr); });
    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(dev, raw, &req);
    VkPhysicalDeviceMemoryProperties mp{};
    vkGetPhysicalDeviceMemoryProperties(pd, &mp);
    const VkMemoryPropertyFlags want =
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
    uint32_t type = UINT32_MAX;
    for (uint32_t i = 0; i < mp.memoryTypeCount && type == UINT32_MAX; ++i)
        if ((req.memoryTypeBits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want) type = i;
    if (type == UINT32_MAX) return make_buffer(pd, dev, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, nullptr);
    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    VkDeviceMemory rawmem = VK_NULL_HANDLE;
    if (vkAllocateMemory(dev, &ai, nullptr, &rawmem) != VK_SUCCESS) return make_buffer(pd, dev, size, VK_BUFFER_USAGE_TRANSFER_DST_BIT, nullptr);
    gpu_alloc_bytes()[1] += (long long)req.size;
    gpu_use_bytes(GpuUse::Other) += (long long)req.size;
    out.mem = Unique<VkDeviceMemory>(rawmem, [dev, sz = (long long)req.size](VkDeviceMemory m) {
        vkFreeMemory(dev, m, nullptr);
        gpu_alloc_bytes()[1] -= sz;
        gpu_use_bytes(GpuUse::Other) -= sz;
    });
    check(vkBindBufferMemory(dev, raw, rawmem, 0), "vkBindBufferMemory(readback)");
    out.note = note_buffer(bi.usage, req.size);
    return out;
}

bool ahead_fail_seam() {
    static const long at = [] {
        const char* e = std::getenv("OMC_BACKDROP_AHEAD_FAIL");
        return e ? std::atol(e) : 0L;
    }();
    static std::atomic<long> n{0};
    return at > 0 && ++n == at;
}

struct MappedGuard {
    VkDevice dev;
    VkDeviceMemory mem;
    bool armed = true;
    ~MappedGuard() {
        if (armed) vkUnmapMemory(dev, mem);
    }
};

struct AheadSlot {
    bool& pending;
    std::uint64_t& pending_sig;
    RenderResult& pending_meta;
    std::future<std::vector<std::uint8_t>>& pending_copy;
};

void submit_ahead(VkDevice dev, VkQueue queue, const VkSubmitInfo& si, VkFence fence, VkDeviceMemory mem, VkDeviceSize bytes,
                  AheadSlot slot, std::uint64_t sig, const RenderResult& meta, const char* what) {
    void* mapped = nullptr;
    check(vkMapMemory(dev, mem, 0, bytes, 0, &mapped), "vkMapMemory(ahead readback)");
    MappedGuard guard{dev, mem};
    check(queue_submit(queue, 1, &si, fence), what);
    try {
        const bool fail = ahead_fail_seam();
        slot.pending_copy = std::async(std::launch::async, [dev, fence, mapped, bytes, fail] {
            const VkResult r = vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX);
            if (fail || r != VK_SUCCESS) throw std::runtime_error("backdrop ahead copy failed");
            std::vector<std::uint8_t> px(static_cast<std::size_t>(bytes));
            std::memcpy(px.data(), mapped, std::size_t(bytes));
            return px;
        });
    } catch (...) {
        vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX);
        throw;
    }
    guard.armed = false;
    slot.pending = true;
    slot.pending_sig = sig;
    slot.pending_meta = meta;
    ++scene_ahead_stats().submitted;
    scene_ahead_stats().pending_bytes += std::int64_t(bytes);
}

bool take_copy(VkDevice dev, VkDeviceMemory mem, VkFence fence, bool& pending, std::future<std::vector<std::uint8_t>>& f,
               VkDeviceSize bytes, std::vector<std::uint8_t>& px) {
    pending = false;
    scene_ahead_stats().pending_bytes -= std::int64_t(bytes);
    MappedGuard guard{dev, mem};
    try {
        px = f.get();
        return true;
    } catch (...) {
        vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX);
        ++scene_ahead_stats().failed;
        frame_prof_count("ahead.fail", 1.0);
        return false;
    }
}

}

RenderResult render_scene(const std::vector<SceneInstance>& instances,
                          uint32_t width, uint32_t height, const Camera* cam_in,
                          const casc::Storage* storage,
                          const std::string& texture_root, bool enable_particles,
                          const data::EnvLight* env, const FogField* fog, uint32_t resize_from,
                          const float* window_shadow_clip, bool halve_textures) {
    std::vector<const SceneInstance*> live;
    for (const auto& inst : instances)
        if (inst.model && inst.model->vertex_count && !inst.model->indices.empty())
            live.push_back(&inst);
    if (live.empty()) throw std::runtime_error("render_scene: no drawable instances");

    Device& gpu = Device::shared_headless("render_scene");
    const bool marks = mem_lap_marks();
    if (marks) mem_mark(Device::shared_is_adopted() ? "render_scene: device (the window's)" : "render_scene: device (its own)");
    const VkPhysicalDevice pd = gpu.physical();
    const VkDevice dev = gpu.device();
    const VkQueue queue = gpu.graphics_queue();
    const uint32_t gfx = gpu.graphics_family();

    SceneRenderer::Tunables tun;
    if (window_shadow_clip) {
        tun.camera_fit_shadow = true;
        tun.shadow_clip = *window_shadow_clip;
        tun.clear_color[0] = tun.clear_color[1] = tun.clear_color[2] = 0.0f;
    }
    tun.upload_batch_mb = upload_batch_budget_mb();
    tun.halve_textures = halve_textures;
    SceneRenderer sr(pd, dev, queue, gfx, resize_from ? resize_from : width, resize_from ? resize_from : height,
                     VK_FORMAT_R8G8B8A8_UNORM, storage, texture_root, tun);
    if (resize_from) sr.resize(width, height);
    if (env) sr.set_environment(*env);
    if (fog) sr.set_fog(*fog);
    if (marks) mem_mark("render_scene: renderer (pipelines, targets)");
    std::vector<const SceneInstance*> light_only;
    for (const auto& inst : instances)
        if (inst.model && !(inst.model->vertex_count && !inst.model->indices.empty()) && !inst.model->lights.empty())
            light_only.push_back(&inst);
    sr.prepare(live, &light_only);
    if (marks) mem_mark("render_scene: prepare (meshes, textures)");

    Camera cam;
    if (cam_in) {
        cam = *cam_in;
    } else {
        Vec3 wmn = sr.aabb_min(), wmx = sr.aabb_max();
        Vec3 center{(wmn.x + wmx.x) * 0.5f, (wmn.y + wmx.y) * 0.5f, (wmn.z + wmx.z) * 0.5f};
        float radius = 0.5f * std::sqrt(dot(sub(wmx, wmn), sub(wmx, wmn)));
        if (radius < 1e-4f) radius = 1.0f;
        float dist = radius / std::tan(cam.fovy * 0.5f) * 1.5f;
        Vec3 dir = normalize({0.9f, -1.3f, 0.7f});
        cam.center = center;
        cam.eye = {center.x + dir.x * dist, center.y + dir.y * dist, center.z + dir.z * dist};
        cam.up = {0, 0, 1};
        cam.znear = dist * 0.02f;
        cam.zfar = dist + radius * 4.0f;
    }

    std::vector<SceneRenderer::ParticleVertex> pverts;
    std::vector<SceneRenderer::ParticleGroup> pgroups;
    std::vector<const SceneInstance*> emitting = live;
    for (const auto& inst : instances)
        if (inst.model && !(inst.model->vertex_count && !inst.model->indices.empty()) &&
            (!inst.model->particles.empty() || !inst.model->ribbons.empty()))
            emitting.push_back(&inst);
    if (enable_particles) build_particles(sr, emitting, cam, pverts, pgroups);

    VkDeviceSize rbytes = VkDeviceSize(width) * height * 4;
    Buffer readback = make_buffer(pd, dev, rbytes, VK_BUFFER_USAGE_TRANSFER_DST_BIT, nullptr);

    VkCommandPoolCreateInfo cpi{};

    cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpi.queueFamilyIndex = gfx;
    VkCommandPool rawCmdPool = VK_NULL_HANDLE;
    check(vkCreateCommandPool(dev, &cpi, nullptr, &rawCmdPool), "vkCreateCommandPool");
    Unique<VkCommandPool> cmdPool(rawCmdPool, [dev](VkCommandPool p) { vkDestroyCommandPool(dev, p, nullptr); });
    VkCommandBufferAllocateInfo cbi{};
    cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    cbi.commandPool = rawCmdPool;
    cbi.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbi.commandBufferCount = 1;
    VkCommandBuffer cmd;
    check(vkAllocateCommandBuffers(dev, &cbi, &cmd), "vkAllocateCommandBuffers");
    VkCommandBufferBeginInfo bbi{};
    bbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(cmd, &bbi), "vkBeginCommandBuffer");

    PixelShot pixels;
    const bool number = pixel_ids_path() && !Device::shared_is_adopted();
    pixel_shot() = number ? &pixels : nullptr;
    sr.record(cmd, live, cam, pverts, pgroups);
    pixel_shot() = nullptr;

    VkImageMemoryBarrier lb{};
    lb.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    lb.oldLayout = lb.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    lb.srcQueueFamilyIndex = lb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    lb.image = sr.ldr_image();
    lb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    lb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    lb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &lb);

    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {width, height, 1};
    vkCmdCopyImageToBuffer(cmd, sr.ldr_image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           readback.buf.get(), 1, &region);
    check(vkEndCommandBuffer(cmd), "vkEndCommandBuffer");

    VkFenceCreateInfo fi{};

    fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    VkFence rawFence = VK_NULL_HANDLE;
    check(vkCreateFence(dev, &fi, nullptr, &rawFence), "vkCreateFence");
    Unique<VkFence> fence(rawFence, [dev](VkFence f) { vkDestroyFence(dev, f, nullptr); });
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    check(queue_submit(queue, 1, &si, rawFence), "vkQueueSubmit");
    check(vkWaitForFences(dev, 1, &rawFence, VK_TRUE, UINT64_MAX), "vkWaitForFences");

    RenderResult out;
    out.width = width;
    out.height = height;
    out.mvp = cam.view_proj(float(width) / float(height));
    out.lit_drawn = sr.lit_drawn();
    out.lit_culled = sr.lit_culled();
    out.shadow_culled = sr.shadow_culled();
    out.lit_light = sr.lit_light();
    out.rgba.resize(size_t(rbytes));
    void* mapped = nullptr;
    check(vkMapMemory(dev, readback.mem.get(), 0, rbytes, 0, &mapped), "vkMapMemory(readback)");
    std::memcpy(out.rgba.data(), mapped, size_t(rbytes));
    vkUnmapMemory(dev, readback.mem.get());
    if (number) write_pixel_ids(dev, pixels, out.rgba, width, height, {});
    if (marks) mem_mark("render_scene: drawn + read back");
    return out;
}

namespace {

std::chrono::milliseconds targets_idle() {
    static const std::chrono::milliseconds idle = [] {
        const char* e = std::getenv("OMC_TARGETS_IDLE_MS");
        return std::chrono::milliseconds(e && *e ? std::atoi(e) : 2000);
    }();
    return idle;
}

std::recursive_mutex& targets_mutex() {
    static std::recursive_mutex m;
    return m;
}

std::shared_ptr<Image>& shared_shadow_map() {
    static std::shared_ptr<Image> map;
    return map;
}

bool g_targets_shared = false;

std::map<std::pair<uint32_t, uint32_t>, std::shared_ptr<SceneTargets>>& shared_target_sets() {
    static std::map<std::pair<uint32_t, uint32_t>, std::shared_ptr<SceneTargets>> sets;
    return sets;
}

void share_shadow(VkPhysicalDevice pd, VkDevice dev, SceneRenderer::Tunables& tun) {
    const std::lock_guard<std::recursive_mutex> hold(targets_mutex());
    uint32_t dim = tun.shadow_dim;
    if (const char* sd = std::getenv("OMC_SHADOW_DIM")) {
        const int v = std::atoi(sd);
        if (v >= 1024 && v <= 8192) dim = uint32_t(v);
    }
    dim = std::min(dim, image_limit(pd));
    tun.shadow_dim = dim;
    const GpuUseScope use(GpuUse::Shadow);
    if (!shared_shadow_map())
        shared_shadow_map() = std::make_shared<Image>(make_image(pd, dev, pick_depth_format(pd),
                                                                 VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                                                                 VK_IMAGE_ASPECT_DEPTH_BIT, dim, dim));
    tun.shared_shadow = shared_shadow_map();
}

void share_targets(SceneRenderer::Tunables& tun, uint32_t w, uint32_t h) {
    if (menu_targets_old()) return;
    const std::lock_guard<std::recursive_mutex> hold(targets_mutex());
    g_targets_shared = true;
    std::shared_ptr<SceneTargets>& set = shared_target_sets()[{w, h}];
    if (!set) set = std::make_shared<SceneTargets>();
    tun.shared_targets = set;
}

void drop_shadow_map(bool always) {
    const std::lock_guard<std::recursive_mutex> hold(targets_mutex());
    if (always || shared_shadow_map().use_count() == 1) shared_shadow_map().reset();
}

void free_targets(VkQueue queue, bool idle_only) {
    const std::lock_guard<std::recursive_mutex> hold(targets_mutex());
    const auto now = std::chrono::steady_clock::now();
    bool waited = false;
    auto& sets = shared_target_sets();
    for (auto it = sets.begin(); it != sets.end();) {
        SceneTargets& t = *it->second;
        if (t.filled() && t.drawing == 0 && (!idle_only || now - t.used > targets_idle())) {
            if (!waited) queue_drain(Device::shared_headless("render_scene").device(), queue);
            waited = true;
            t.clear();
        }
        it = !t.filled() && it->second.use_count() == 1 ? sets.erase(it) : std::next(it);
    }
}

class TargetsInUse {
public:
    TargetsInUse(VkQueue queue, SceneRenderer& sr) : set_(sr.tunables().shared_targets) {
        if (!set_) return;
        const std::lock_guard<std::recursive_mutex> hold(targets_mutex());
        set_->used = std::chrono::steady_clock::now();
        free_targets(queue, true);
        sr.ensure_targets();
        ++set_->drawing;
    }
    ~TargetsInUse() {
        if (!set_) return;
        const std::lock_guard<std::recursive_mutex> hold(targets_mutex());
        set_->used = std::chrono::steady_clock::now();
        --set_->drawing;
    }
    TargetsInUse(const TargetsInUse&) = delete;
    TargetsInUse& operator=(const TargetsInUse&) = delete;

private:
    std::shared_ptr<SceneTargets> set_;
};

void free_all_targets() {
    if (g_targets_shared) free_targets(Device::shared_headless("render_scene").graphics_queue(), false);
}

}

static bool (*g_session_find)(const std::string&, uint32_t, uint32_t) = nullptr;
static void (*g_session_release)() = nullptr;
static void (*g_session_drop)() = nullptr;

void release_portrait_scenes() {
    static const bool old = std::getenv("OMC_PORTRAIT_RELEASE_OLD") != nullptr;
    if (old) return;
    if (g_session_release) g_session_release();
    free_all_targets();
}

void release_scene_sessions() {
    if (g_session_release) g_session_release();
    release_kept_scenes();
}

bool render_scene_session_exists(const std::string& key, uint32_t width, uint32_t height) {
    return g_session_find && g_session_find(key, width, height);
}

uint32_t render_scene_session_texture_max() { return portrait_texture_cap(); }

RenderResult render_scene_session(const std::string& key, const std::vector<SceneInstance>& instances, uint32_t width, uint32_t height,
                                  const Camera& cam, const casc::Storage* storage, const data::EnvLight* env,
                                  std::size_t preload_budget, bool* preload_done) {
    std::vector<const SceneInstance*> live;
    for (const auto& inst : instances)
        if (inst.model && inst.model->vertex_count && !inst.model->indices.empty()) live.push_back(&inst);
    if (live.empty()) throw std::runtime_error("render_scene_session: no drawable instances");

    Device& gpu = Device::shared_headless("render_scene");
    const VkPhysicalDevice pd = gpu.physical();
    const VkDevice dev = gpu.device();
    const VkQueue queue = gpu.graphics_queue();
    const uint32_t gfx = gpu.graphics_family();

    struct Session {
        std::string key;
        uint32_t w = 0, h = 0;
        uint32_t cap = 0;
        std::unique_ptr<SceneRenderer> sr;
        Buffer readback;
        Unique<VkCommandPool> pool;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        Unique<VkFence> fence;
        bool pending = false;
        std::uint64_t pending_sig = 0;
        RenderResult pending_meta;
        std::future<std::vector<std::uint8_t>> pending_copy;
        RenderResult last;
    };
    static const std::size_t kKeep = std::getenv("OMC_PORTRAIT_SESSION_ONE") ? 1u : 24u;
    static const bool kOwnShadow = std::getenv("OMC_PORTRAIT_SHADOW_OWN") != nullptr;
    std::shared_ptr<Image>& shared_shadow = shared_shadow_map();
    static thread_local std::vector<std::unique_ptr<Session>> sessions;
    struct KeysOf {
        static bool find(const std::string& k, uint32_t w, uint32_t h) {
            for (const auto& s : sessions)
                if (s->key == k && s->w == w && s->h == h) return true;
            return false;
        }
    };
    g_session_find = &KeysOf::find;
    struct DropAll {
        static void run() {
            const VkDevice d = Device::shared_headless("render_scene").device();
            for (const auto& s : sessions)
                if (s->pending) {
                    std::vector<std::uint8_t> px;
                    take_copy(d, s->readback.mem.get(), s->fence.get(), s->pending, s->pending_copy, VkDeviceSize(s->w) * s->h * 4, px);
                }
        }
    };
    g_session_drop = &DropAll::run;
    struct ReleaseAll {
        static void run() {
            DropAll::run();
            if (!sessions.empty() || shared_shadow_map()) {
                queue_drain(Device::shared_headless("render_scene").device(), Device::shared_headless("render_scene").graphics_queue());
                sessions.clear();
                drop_shadow_map(menu_targets_old());
            }
        }
    };
    g_session_release = &ReleaseAll::run;
    auto sessions_bytes = [&]() {
        std::size_t b = 0;
        if (shared_shadow)
            for (const auto& s : sessions) { b += std::size_t(s->sr->tunables().shadow_dim) * s->sr->tunables().shadow_dim * 4; break; }
        for (const auto& s : sessions) b += s->sr->gpu_bytes_estimate();
        for (const auto& t : shared_target_sets())
            if (t.second->filled()) b += std::size_t(t.first.first) * t.first.second * 59 / 2;
        return b;
    };
    for (const auto& s : sessions) s->sr->retire_uploads();
    const uint32_t cap_now = render_scene_session_texture_max();
    if (std::any_of(sessions.begin(), sessions.end(), [&](const std::unique_ptr<Session>& s) { return s->cap != cap_now; })) {
        DropAll::run();
        queue_drain(dev, queue);
        sessions.erase(std::remove_if(sessions.begin(), sessions.end(), [&](const std::unique_ptr<Session>& s) { return s->cap != cap_now; }),
                       sessions.end());
    }
    const std::size_t bytes_before = sessions_bytes();
    bool made = false;
    std::size_t hit = sessions.size();
    for (std::size_t i = 0; i < sessions.size(); ++i)
        if (sessions[i]->key == key && sessions[i]->w == width && sessions[i]->h == height) { hit = i; break; }
    if (hit < sessions.size()) {
        std::rotate(sessions.begin(), sessions.begin() + std::ptrdiff_t(hit), sessions.begin() + std::ptrdiff_t(hit) + 1);
    } else {
        OMC_PROF_SCOPE("ps.new");
        made = true;
        if (sessions.size() >= kKeep) {
            DropAll::run();
            queue_drain(dev, queue);
            sessions.resize(kKeep - 1);
        }
        auto s = std::make_unique<Session>();
        s->key = key;
        s->w = width;
        s->h = height;
        s->cap = cap_now;
        SceneRenderer::Tunables tun;
        tun.max_texture_dim = cap_now;
        tun.gpu_timing = gpu_prof_switch() ? 1 : 0;
        if (!kOwnShadow) {
            share_shadow(pd, dev, tun);
        }
        const std::lock_guard<std::recursive_mutex> hold(targets_mutex());
        share_targets(tun, width, height);
        s->sr = std::make_unique<SceneRenderer>(pd, dev, queue, gfx, width, height, VK_FORMAT_R8G8B8A8_UNORM, storage, std::string(), tun);
        if (env) s->sr->set_environment(*env);
        if (!layer_sink()) s->readback = make_readback_buffer(pd, dev, VkDeviceSize(width) * height * 4);
        VkCommandPoolCreateInfo cpi{};
        cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpi.queueFamilyIndex = gfx;
        VkCommandPool rawPool = VK_NULL_HANDLE;
        check(vkCreateCommandPool(dev, &cpi, nullptr, &rawPool), "vkCreateCommandPool(session)");
        s->pool = Unique<VkCommandPool>(rawPool, [dev](VkCommandPool p) { vkDestroyCommandPool(dev, p, nullptr); });
        VkCommandBufferAllocateInfo cbi{};
        cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cbi.commandPool = rawPool;
        cbi.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbi.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(dev, &cbi, &s->cmd), "vkAllocateCommandBuffers(session)");
        VkFenceCreateInfo fi{};
        fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        VkFence rawFence = VK_NULL_HANDLE;
        check(vkCreateFence(dev, &fi, nullptr, &rawFence), "vkCreateFence(session)");
        s->fence = Unique<VkFence>(rawFence, [dev](VkFence f) { vkDestroyFence(dev, f, nullptr); });
        sessions.insert(sessions.begin(), std::move(s));
    }
    Session& S = *sessions.front();
    SceneRenderer& sr = *S.sr;
    if (preload_done) {
        OMC_PROF_SCOPE("ps.preload");
        bool done = true;
        for (const SceneInstance* inst : live) done = sr.preload_model_textures(*inst->model, preload_budget) && done;
        *preload_done = done;
        return RenderResult{};
    }
    const VkDeviceSize rbytes = VkDeviceSize(width) * height * 4;
    const bool ahead_on = !scene_ahead_old();
    const bool ahead = ahead_on && scene_ahead() && !layer_sink();
    const bool late = ahead_on && !ahead && scene_late() && !layer_sink();
    const std::uint64_t sig = ahead_on ? scene_signature(live, nullptr, cam, width, height, env) : 0;
    auto read_out = [&](const RenderResult& meta) {
        RenderResult out = meta;
        OMC_PROF_SCOPE("ps.readback");
        out.rgba.resize(size_t(rbytes));
        void* mapped = nullptr;
        check(vkMapMemory(dev, S.readback.mem.get(), 0, rbytes, 0, &mapped), "vkMapMemory(session readback)");
        std::memcpy(out.rgba.data(), mapped, size_t(rbytes));
        vkUnmapMemory(dev, S.readback.mem.get());
        return out;
    };
    if (late && S.pending) {
        if (S.pending_copy.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return S.last;
        std::vector<std::uint8_t> px;
        if (take_copy(dev, S.readback.mem.get(), S.fence.get(), S.pending, S.pending_copy, rbytes, px)) {
            S.last = S.pending_meta;
            S.last.rgba = std::move(px);
        }
    }
    if (S.pending) {
        if (ahead && sig == S.pending_sig) return RenderResult{};
        std::vector<std::uint8_t> px;
        bool ok = false;
        {
            OMC_PROF_SCOPE("ps.ahead_wait");
            ok = take_copy(dev, S.readback.mem.get(), S.fence.get(), S.pending, S.pending_copy, rbytes, px);
        }
        if (ok && !ahead && sig == S.pending_sig) {
            ++scene_ahead_stats().hits;
            frame_prof_count("ps.ahead_hit", 1.0);
            RenderResult out = S.pending_meta;
            out.rgba = std::move(px);
            return out;
        }
        ++scene_ahead_stats().misses;
        frame_prof_count("ps.ahead_miss", 1.0);
    }
    const TargetsInUse in_use(queue, sr);
    { OMC_PROF_SCOPE("ps.prepare"); sr.prepare(live, nullptr); }
    if (made) {
        const double d = (double(sessions_bytes()) - double(bytes_before)) / (1024.0 * 1024.0);
        frame_prof_count("ps.mb_add", d);
        if (std::getenv("OMC_PORTRAIT_MEM_TRACE"))
            std::fprintf(stderr, "portrait sessions: %zu, %.1f MB (+%.1f)\n", sessions.size(), double(sessions_bytes()) / (1024.0 * 1024.0), d);
    }

    check(vkResetCommandBuffer(S.cmd, 0), "vkResetCommandBuffer(session)");
    VkCommandBufferBeginInfo bbi{};
    bbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(S.cmd, &bbi), "vkBeginCommandBuffer(session)");
    const std::vector<SceneRenderer::ParticleVertex> pverts;
    const std::vector<SceneRenderer::ParticleGroup> pgroups;
    sr.record(S.cmd, live, cam, pverts, pgroups);
    VkImageMemoryBarrier lb{};
    lb.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    lb.oldLayout = lb.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    lb.srcQueueFamilyIndex = lb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    lb.image = sr.ldr_image();
    lb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    lb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    lb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(S.cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &lb);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {width, height, 1};
    LayerSink* const sink = layer_sink();
    if (sink) {
        record_layer_copy(pd, dev, S.cmd, sr.ldr_image(), width, height, *sink);
    } else {
        if (!S.readback.buf) S.readback = make_readback_buffer(pd, dev, rbytes);
        vkCmdCopyImageToBuffer(S.cmd, sr.ldr_image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, S.readback.buf.get(), 1, &region);
    }
    check(vkEndCommandBuffer(S.cmd), "vkEndCommandBuffer(session)");

    const VkFence fence = S.fence.get();
    check(vkResetFences(dev, 1, &fence), "vkResetFences(session)");
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &S.cmd;
    RenderResult meta;
    meta.width = width;
    meta.height = height;
    meta.mvp = cam.view_proj(float(width) / float(height));
    meta.lit_drawn = sr.lit_drawn();
    meta.lit_culled = sr.lit_culled();
    meta.shadow_culled = sr.shadow_culled();
    meta.lit_light = sr.lit_light();
    if (ahead || late) {
        submit_ahead(dev, queue, si, fence, S.readback.mem.get(), rbytes, AheadSlot{S.pending, S.pending_sig, S.pending_meta, S.pending_copy}, sig,
                     meta, "queue_submit(session ahead)");
        frame_prof_count("ps.ahead_submit", 1.0);
        return late ? S.last : RenderResult{};
    }
    {
        OMC_PROF_SCOPE("ps.gpu");
        check(queue_submit(queue, 1, &si, fence), "queue_submit(session)");
        check(vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX), "vkWaitForFences(session)");
        sr.retire_uploads();
    }
    if (sink) return meta;
    return read_out(meta);
}

namespace {

struct KeptScene {
    std::string key;
    uint32_t w = 0, h = 0;
    std::unique_ptr<SceneRenderer> sr;
    Buffer readback;
    Unique<VkCommandPool> pool;
    VkCommandBuffer cmd = VK_NULL_HANDLE;
    Unique<VkFence> fence;
    bool pending = false;
    std::uint64_t pending_sig = 0;
    RenderResult pending_meta;
    std::future<std::vector<std::uint8_t>> pending_copy;
};

std::vector<std::unique_ptr<KeptScene>>& kept_scenes() {
    static thread_local std::vector<std::unique_ptr<KeptScene>> v;
    return v;
}

constexpr std::size_t kKeptScenes = 4;

}

bool scene_kept_old() {
    static const bool old = std::getenv("OMC_SCENE_KEEP_OLD") != nullptr;
    return old;
}

namespace {

struct SigHash {
    std::uint64_t h = 1469598103934665603ull;
    void bytes(const void* p, std::size_t n) {
        const unsigned char* c = static_cast<const unsigned char*>(p);
        for (std::size_t i = 0; i < n; ++i) {
            h ^= c[i];
            h *= 1099511628211ull;
        }
    }
    template <class T> void val(const T& v) { bytes(&v, sizeof(T)); }
    void vec(const Vec3& v) { val(v.x); val(v.y); val(v.z); }
    void str(const std::string& s) { val(s.size()); bytes(s.data(), s.size()); }
};

void sig_instance(SigHash& s, const SceneInstance& i) {
    s.val(i.model);
    s.val(i.model ? SceneRenderer::model_key(*i.model) : std::uint64_t(0));
    s.val(i.fx_model);
    s.val(i.fx_model ? SceneRenderer::model_key(*i.fx_model) : std::uint64_t(0));
    s.val(i.fx_material);
    s.bytes(i.world.m.data(), sizeof(float) * 16);
    s.bytes(i.team.data(), sizeof(float) * 4);
    s.bytes(i.team_emissive.data(), sizeof(float) * 4);
    s.val(i.seq);
    s.val(i.time_ms);
    s.val(i.alive_ms);
    s.val(i.fx_clock_ms);
    s.val(i.fx_scaled_ms);
    s.val(i.looped);
    s.val(i.clip_rate);
    s.val(i.mesh_version);
    s.val(i.opacity);
    s.bytes(i.tint.data(), sizeof(float) * 3);
    s.val(i.blend_seq);
    s.val(i.blend_time_ms);
    s.val(i.blend_weight);
    s.val(i.blend_layers.size());
    for (const ClipLayer& l : i.blend_layers) { s.val(l.seq); s.val(l.time_ms); s.val(l.weight); }
    s.val(i.blend2_seq);
    s.val(i.blend2_time_ms);
    s.val(i.blend2_weight);
    s.val(i.blend2_layers.size());
    for (const ClipLayer& l : i.blend2_layers) { s.val(l.seq); s.val(l.time_ms); s.val(l.weight); }
    s.val(i.global_layers.size());
    for (const ClipLayer& l : i.global_layers) { s.val(l.seq); s.val(l.time_ms); s.val(l.weight); s.val(l.turns); }
    s.val(i.turret_bone);
    s.val(i.turret_yaw);
    s.val(i.look.size());
    for (const LookAim& a : i.look) { s.val(a.group); s.val(a.weight); s.bytes(a.target, sizeof(float) * 3); }
    const FxRecord fx = fx_record_of(i.fx);
    s.bytes(&fx, sizeof(fx));
    s.val(i.fx.kind);
    s.val(i.beam_bone);
    s.bytes(i.beam_target.data(), sizeof(float) * 3);
    s.val(i.reach_tip_bone);
    s.val(i.reach_root_bone);
    s.val(i.reach_weapon_bone);
    s.bytes(i.reach_target.data(), sizeof(float) * 3);
    s.val(i.coverage);
    s.val(i.source_id);
    s.val(i.trail_id);
    s.val(i.trail_time_s);
    s.vec(i.path_from);
    s.val(i.path_speed);
    s.val(i.path_ended_s);
    s.val(i.emit_end_ms);
    s.val(i.clip_tail);
    s.val(i.clip_since_ms);
    s.val(i.clip_split);
    s.val(i.tail_split);
    s.val(i.pass_group);
    s.val(i.backdrop);
    if (!i.model) return;
    if (const FaceWorn face = face_worn(*i.model, i.trail_id)) {
        s.val(face.over->weight);
        s.bytes(face.over->channels.data(), sizeof(float) * face.over->channels.size());
    }
}

}

std::uint64_t scene_signature(const std::vector<const SceneInstance*>& live, const std::vector<const SceneInstance*>* light_only, const Camera& cam,
                              uint32_t width, uint32_t height, const data::EnvLight* env) {
    SigHash s;
    s.val(width);
    s.val(height);
    s.val(live.size());
    for (const SceneInstance* i : live) sig_instance(s, *i);
    s.val(light_only ? light_only->size() : std::size_t(0));
    if (light_only)
        for (const SceneInstance* i : *light_only) sig_instance(s, *i);
    s.vec(cam.eye);
    s.vec(cam.center);
    s.vec(cam.up);
    s.val(cam.fovy);
    s.val(cam.znear);
    s.val(cam.zfar);
    s.val(cam.mirror_x);
    s.val(cam.orthographic);
    s.val(cam.ortho_half_h);
    s.val(cam.ortho_half_w);
    s.val(cam.transparent_clear);
    s.val(cam.clear_black);
    s.val(cam.dof_focus);
    s.val(cam.dof_start);
    s.val(cam.dof_end);
    s.val(cam.dof_amount);
    s.val(cam.dof_radius_px);
    s.val(cam.dof_start_near);
    s.val(cam.dof_end_near);
    s.val(env);
    if (env) {
        s.str(env->light_id);
        s.val(env->hdr_exposure);
    }
    const std::vector<ExtraLight>& extra = scene_extra_lights();
    s.val(extra.size());
    for (const ExtraLight& x : extra) {
        s.vec(x.pos);
        s.vec(x.col);
        s.val(x.att_near);
        s.val(x.att_far);
        s.vec(x.spot_dir);
        s.val(x.cos_outer);
        s.val(x.cone_scale);
        s.vec(x.spec);
        s.val(x.spec_scale);
    }
    return s.h;
}

namespace {

void drop_kept_pending() {
    std::vector<std::unique_ptr<KeptScene>>& v = kept_scenes();
    if (v.empty()) return;
    const VkDevice d = Device::shared_headless("render_scene").device();
    for (const auto& k : v)
        if (k->pending) {
            std::vector<std::uint8_t> px;
            take_copy(d, k->readback.mem.get(), k->fence.get(), k->pending, k->pending_copy, VkDeviceSize(k->w) * k->h * 4, px);
        }
}

}

void drop_scene_ahead() {
    if (g_session_drop) g_session_drop();
    drop_kept_pending();
}

void release_kept_scenes() {
    drop_scene_ahead();
    std::vector<std::unique_ptr<KeptScene>>& v = kept_scenes();
    if (!v.empty()) {
        queue_drain(Device::shared_headless("render_scene").device(), Device::shared_headless("render_scene").graphics_queue());
        v.clear();
        if (!menu_targets_old()) drop_shadow_map(false);
    }
    free_all_targets();
}

[[maybe_unused]] static const bool g_release_hooks = [] {
    scene_release_hooks() = SceneReleaseHooks{&release_kept_scenes, &release_kept_scenes_except, &release_portrait_scenes};
    return true;
}();

void release_kept_scenes_except(const std::vector<std::string>& tags) {
    std::vector<std::unique_ptr<KeptScene>>& v = kept_scenes();
    const auto wanted = [&tags](const std::unique_ptr<KeptScene>& k) {
        return std::any_of(tags.begin(), tags.end(), [&k](const std::string& t) { return k->key.compare(0, t.size() + 1, t + "|") == 0; });
    };
    if (std::all_of(v.begin(), v.end(), wanted)) return;
    drop_kept_pending();
    Device& gpu = Device::shared_headless("render_scene");
    queue_drain(gpu.device(), gpu.graphics_queue());
    v.erase(std::remove_if(v.begin(), v.end(), [&wanted](const std::unique_ptr<KeptScene>& k) { return !wanted(k); }), v.end());
}

RenderResult render_scene_kept(const std::string& key, const std::vector<SceneInstance>& instances, uint32_t width, uint32_t height,
                               const Camera& cam, const casc::Storage* storage, const data::EnvLight* env) {
    if (scene_kept_old()) return scene_ahead() ? RenderResult{} : render_scene(instances, width, height, &cam, storage, "", false, env);
    std::vector<const SceneInstance*> live;
    for (const auto& inst : instances)
        if (inst.model && inst.model->vertex_count && !inst.model->indices.empty()) live.push_back(&inst);
    if (live.empty()) throw std::runtime_error("render_scene: no drawable instances");
    std::vector<const SceneInstance*> light_only;
    for (const auto& inst : instances)
        if (inst.model && !(inst.model->vertex_count && !inst.model->indices.empty()) && !inst.model->lights.empty())
            light_only.push_back(&inst);

    Device& gpu = Device::shared_headless("render_scene");
    const VkPhysicalDevice pd = gpu.physical();
    const VkDevice dev = gpu.device();
    const VkQueue queue = gpu.graphics_queue();
    const uint32_t gfx = gpu.graphics_family();

    std::vector<std::unique_ptr<KeptScene>>& kept = kept_scenes();
    for (const auto& k : kept) k->sr->retire_uploads();
    std::size_t hit = kept.size();
    for (std::size_t i = 0; i < kept.size(); ++i)
        if (kept[i]->key == key && kept[i]->w == width && kept[i]->h == height) { hit = i; break; }
    if (hit < kept.size()) {
        std::rotate(kept.begin(), kept.begin() + std::ptrdiff_t(hit), kept.begin() + std::ptrdiff_t(hit) + 1);
    } else {
        OMC_PROF_SCOPE("ks.new");
        if (kept.size() >= kKeptScenes) {
            drop_kept_pending();
            queue_drain(dev, queue);
            kept.resize(kKeptScenes - 1);
        }
        auto k = std::make_unique<KeptScene>();
        k->key = key;
        k->w = width;
        k->h = height;
        SceneRenderer::Tunables tun;
        tun.upload_batch_mb = upload_batch_budget_mb();
        tun.halve_textures = false;
        tun.gpu_timing = gpu_prof_switch() ? 1 : 0;
        if (!menu_targets_old()) share_shadow(pd, dev, tun);
        const std::lock_guard<std::recursive_mutex> hold(targets_mutex());
        share_targets(tun, width, height);
        k->sr = std::make_unique<SceneRenderer>(pd, dev, queue, gfx, width, height, VK_FORMAT_R8G8B8A8_UNORM, storage, std::string(), tun);
        if (env) k->sr->set_environment(*env);
        if (!layer_sink()) k->readback = make_readback_buffer(pd, dev, VkDeviceSize(width) * height * 4);
        VkCommandPoolCreateInfo cpi{};
        cpi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpi.queueFamilyIndex = gfx;
        VkCommandPool rawPool = VK_NULL_HANDLE;
        check(vkCreateCommandPool(dev, &cpi, nullptr, &rawPool), "vkCreateCommandPool(kept)");
        k->pool = Unique<VkCommandPool>(rawPool, [dev](VkCommandPool p) { vkDestroyCommandPool(dev, p, nullptr); });
        VkCommandBufferAllocateInfo cbi{};
        cbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cbi.commandPool = rawPool;
        cbi.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbi.commandBufferCount = 1;
        check(vkAllocateCommandBuffers(dev, &cbi, &k->cmd), "vkAllocateCommandBuffers(kept)");
        VkFenceCreateInfo fi{};
        fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        VkFence rawFence = VK_NULL_HANDLE;
        check(vkCreateFence(dev, &fi, nullptr, &rawFence), "vkCreateFence(kept)");
        k->fence = Unique<VkFence>(rawFence, [dev](VkFence f) { vkDestroyFence(dev, f, nullptr); });
        kept.insert(kept.begin(), std::move(k));
    }
    KeptScene& K = *kept.front();
    SceneRenderer& sr = *K.sr;
    const VkDeviceSize rbytes = VkDeviceSize(width) * height * 4;
    const bool ahead_on = !scene_ahead_old();
    const bool ahead = ahead_on && scene_ahead() && !layer_sink();
    const std::uint64_t sig = ahead_on ? scene_signature(live, &light_only, cam, width, height, env) : 0;
    auto read_out = [&](const RenderResult& meta) {
        RenderResult out = meta;
        OMC_PROF_SCOPE("ks.readback");
        out.rgba.resize(size_t(rbytes));
        void* mapped = nullptr;
        check(vkMapMemory(dev, K.readback.mem.get(), 0, rbytes, 0, &mapped), "vkMapMemory(kept readback)");
        std::memcpy(out.rgba.data(), mapped, size_t(rbytes));
        vkUnmapMemory(dev, K.readback.mem.get());
        return out;
    };
    if (K.pending) {
        if (ahead && sig == K.pending_sig) return RenderResult{};
        std::vector<std::uint8_t> px;
        bool ok = false;
        {
            OMC_PROF_SCOPE("ks.ahead_wait");
            ok = take_copy(dev, K.readback.mem.get(), K.fence.get(), K.pending, K.pending_copy, rbytes, px);
        }
        if (ok && !ahead && sig == K.pending_sig) {
            ++scene_ahead_stats().hits;
            frame_prof_count("ks.ahead_hit", 1.0);
            RenderResult out = K.pending_meta;
            out.rgba = std::move(px);
            return out;
        }
        ++scene_ahead_stats().misses;
        frame_prof_count("ks.ahead_miss", 1.0);
    }
    const TargetsInUse in_use(queue, sr);
    { OMC_PROF_SCOPE("ks.prepare"); sr.prepare(live, &light_only); }

    check(vkResetCommandBuffer(K.cmd, 0), "vkResetCommandBuffer(kept)");
    VkCommandBufferBeginInfo bbi{};
    bbi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bbi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(K.cmd, &bbi), "vkBeginCommandBuffer(kept)");
    const std::vector<SceneRenderer::ParticleVertex> pverts;
    const std::vector<SceneRenderer::ParticleGroup> pgroups;
    sr.record(K.cmd, live, cam, pverts, pgroups);
    VkImageMemoryBarrier lb{};
    lb.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    lb.oldLayout = lb.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    lb.srcQueueFamilyIndex = lb.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    lb.image = sr.ldr_image();
    lb.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    lb.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    lb.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    vkCmdPipelineBarrier(K.cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &lb);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {width, height, 1};
    LayerSink* const sink = layer_sink();
    if (sink) {
        record_layer_copy(pd, dev, K.cmd, sr.ldr_image(), width, height, *sink);
    } else {
        if (!K.readback.buf) K.readback = make_readback_buffer(pd, dev, rbytes);
        vkCmdCopyImageToBuffer(K.cmd, sr.ldr_image(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, K.readback.buf.get(), 1, &region);
    }
    check(vkEndCommandBuffer(K.cmd), "vkEndCommandBuffer(kept)");
    const VkFence fence = K.fence.get();
    check(vkResetFences(dev, 1, &fence), "vkResetFences(kept)");
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &K.cmd;
    RenderResult meta;
    meta.width = width;
    meta.height = height;
    meta.mvp = cam.view_proj(float(width) / float(height));
    meta.lit_drawn = sr.lit_drawn();
    meta.lit_culled = sr.lit_culled();
    meta.shadow_culled = sr.shadow_culled();
    meta.lit_light = sr.lit_light();
    if (ahead) {
        submit_ahead(dev, queue, si, fence, K.readback.mem.get(), rbytes, AheadSlot{K.pending, K.pending_sig, K.pending_meta, K.pending_copy}, sig,
                     meta, "queue_submit(kept ahead)");
        frame_prof_count("ks.ahead_submit", 1.0);
        return RenderResult{};
    }
    {
        OMC_PROF_SCOPE("ks.gpu");
        check(queue_submit(queue, 1, &si, fence), "queue_submit(kept)");
        check(vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX), "vkWaitForFences(kept)");
        sr.retire_uploads();
    }
    if (sink) return meta;
    return read_out(meta);
}

}
