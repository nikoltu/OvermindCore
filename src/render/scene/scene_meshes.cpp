#include "scene_internal.hpp"
#include "draw_boxes.hpp"
#include "mesh_materials.hpp"

#include <algorithm>
#include <set>
#include <unordered_map>

#include "omc/core/env_once.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/queue_lock.hpp"
#include "omc/render/scene_kept.hpp"
#include "omc/render/texture_decode.hpp"

namespace omc::render {

bool SceneRenderer::model_key_old() {
    static const bool old = std::getenv("OMC_MODEL_KEY_OLD") != nullptr;
    return old;
}

std::unordered_map<std::uint64_t, SceneMesh>::iterator MeshCache::drop(FrameRing& frames, std::unordered_map<std::uint64_t, SceneMesh>::iterator it) {
    near_.fill({});
    ++dropped;
    frames.after([this, sets = std::move(it->second.draw_set)] {
        for (VkDescriptorSet s : sets)
            if (s != VK_NULL_HANDLE) free_sets.push_back(s);
    });
    if (const auto at = model_at.find(it->second.at); at != model_at.end() && at->second == it->first) model_at.erase(at);
    frames.keep(std::pair<Buffer, Buffer>(std::move(it->second.vbuf), std::move(it->second.ibuf)));
    frames.keep(std::move(it->second.shadow_ibuf));
    return meshes.erase(it);
}

static bool scene_release_old() {
    static const bool old = std::getenv("OMC_SCENE_RELEASE_OLD") != nullptr;
    return old || SceneRenderer::model_key_old();
}

bool MeshCache::drop_dead(UploadQueue& uploads, FrameRing& frames, FrameSlots& slots, TextureCache& textures) {
    if (SceneRenderer::model_key_old()) return false;
    const bool any = std::any_of(meshes.begin(), meshes.end(), [](const auto& e) { return e.second.alive.expired(); }) ||
                     std::any_of(splats.begin(), splats.end(), [](const auto& e) { return e.second.alive.expired(); });
    if (!any) return false;
    uploads.retire(true);
    std::set<int> dead;
    for (auto it = meshes.begin(); it != meshes.end();) {
        if (!it->second.alive.expired()) {
            ++it;
            continue;
        }
        if (!scene_release_old()) {
            auto own = textures.inline_index.lower_bound({it->first, nullptr});
            for (; own != textures.inline_index.end() && own->first.first == it->first; ++own)
                if (own->second != textures.cloak_tile) dead.insert(own->second);
        }
        it = drop(frames, it);
    }
    if (!dead.empty()) textures.drop(frames, slots, dead);
    bool ground_gone = false;
    for (auto it = splats.begin(); it != splats.end();) {
        if (!it->second.alive.expired()) {
            ++it;
            continue;
        }
        frames.after([this, set = it->second.set] { free_splat_sets.push_back(set); });
        frames.keep(std::move(it->second));
        it = splats.erase(it);
        ground_gone = true;
    }
    return ground_gone;
}

void SceneRenderer::drop_unused(const std::vector<const SceneInstance*>& live) {
    if (scene_release_old()) return;
    OMC_PROF_SCOPE("sr.release");
    check(queue_drain(gpu_.dev, gpu_.queue), "vkQueueWaitIdle(scene release)");
    std::set<std::uint64_t> wanted;
    for (const SceneInstance* p : live)
        if (p->model) wanted.insert(model_key(*p->model));
    std::set<int> dead;
    for (int i = 0; i < int(textures_.pictures.size()); ++i) dead.insert(i);
    for (const int i : textures_.free_slots) dead.erase(i);
    for (const int i : {textures_.white, textures_.normal_flat, textures_.emissive_none, textures_.specular_none, textures_.clear, textures_.cloak_tile}) dead.erase(i);
    for (auto it = meshes_.meshes.begin(); it != meshes_.meshes.end();) {
        if (!wanted.count(it->first)) {
            it = meshes_.drop(frames_, it);
            continue;
        }
        for (const std::array<int, 11>& used : it->second.draw_tex)
            for (const int i : used) dead.erase(i);
        ++it;
    }
    textures_.drop(frames_, slots_, dead);
    for (FrameSlot& slot : slots_.at) {
        slot.bonebufs.clear();
        slot.bone_cap.clear();
        for (BoneSlot& b : slot.bone_slots) b.drop();
        slot.still_bones.drop();
    }
    if (tun_.live_quality) release_portrait_scenes();
    frame_prof_count("sr.released_textures", double(dead.size()));
}

void MeshCache::create_pool(const GpuContext& gpu) {
    const uint32_t kMaxMeshSets = 512;
    const uint32_t mat_samplers = std::getenv("OMC_MATERIAL_POOL_OLD") ? 5 : 11;
    VkDescriptorPoolSize matSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, mat_samplers * kMaxMeshSets};
    VkDescriptorPoolCreateInfo matdpi{};
    matdpi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    matdpi.maxSets = kMaxMeshSets;
    matdpi.poolSizeCount = 1;
    matdpi.pPoolSizes = &matSize;
    VkDescriptorPool rawMatPool = VK_NULL_HANDLE;
    check(vkCreateDescriptorPool(gpu.dev, &matdpi, nullptr, &rawMatPool), "vkCreateDescriptorPool(mat)");
    pool = Unique<VkDescriptorPool>(rawMatPool, [dev = gpu.dev](VkDescriptorPool p) { vkDestroyDescriptorPool(dev, p, nullptr); });
}

namespace {

struct BatchScope {
    TextureCache& textures;
    const GpuContext& gpu;
    UploadQueue& uploads;
    const formats::Model& m;
    BatchScope(TextureCache& t, const GpuContext& g, UploadQueue& u, const formats::Model& mm) : textures(t), gpu(g), uploads(u), m(mm) {
        textures.begin_batch();
        std::set<std::string> once;
        for (const ModelTexReq& q : model_texture_reqs(m, textures.max_dim, textures.top_off))
            if (!once.insert(q.key).second) textures.batch_shared_keys.insert(q.key);
    }
    ~BatchScope() {
        try { textures.end_batch(gpu, uploads); } catch (...) {}
        if (TextureDecodePool* pool = TextureDecodePool::existing())
            for (const std::string& k : model_texture_keys(m, textures.max_dim, textures.top_off)) pool->erase(k);
    }
};

}

static void mesh_bounds(SceneMesh& mesh, const formats::Model& m) {
    mesh.lmin = {1e30f, 1e30f, 1e30f};
    mesh.lmax = {-1e30f, -1e30f, -1e30f};
    for (uint32_t i = 0; i < m.vertex_count; ++i)
        for (int a = 0; a < 3; ++a) {
            const float c = m.positions[i * 3 + a];
            axis(mesh.lmin, a) = std::min(axis(mesh.lmin, a), c);
            axis(mesh.lmax, a) = std::max(axis(mesh.lmax, a), c);
        }
    if (mesh.lmin.x > mesh.lmax.x) { mesh.lmin = {0, 0, 0}; mesh.lmax = {0, 0, 0}; }
    if (!m.bones.empty()) mesh.reach = pose_reach(m);
}

static void mesh_draw_boxes(SceneMesh& mesh, const std::vector<uint32_t>& tri, const std::vector<Vertex>& verts) {
    mesh.draw_box.assign(mesh.draws.size(), {Vec3{0, 0, 0}, Vec3{0, 0, 0}});
    mesh.draw_box_static.assign(mesh.draws.size(), 0);
    for (size_t d = 0; d < mesh.draws.size(); ++d) {
        Vec3 bmn{1e30f, 1e30f, 1e30f}, bmx{-1e30f, -1e30f, -1e30f};
        bool fixed = true;
        const std::size_t first = mesh.draws[d].first_index, end = first + mesh.draws[d].index_count;
        for (std::size_t k = first; k < end && k < tri.size() && fixed; ++k) {
            if (tri[k] >= verts.size()) { fixed = false; break; }
            const Vertex& v = verts[tri[k]];
            if (v.weight[0] + v.weight[1] + v.weight[2] + v.weight[3] > 0.001f) { fixed = false; break; }
            for (int a = 0; a < 3; ++a) {
                axis(bmn, a) = std::min(axis(bmn, a), v.pos[a]);
                axis(bmx, a) = std::max(axis(bmx, a), v.pos[a]);
            }
        }
        if (fixed && bmn.x <= bmx.x && end <= tri.size()) {
            mesh.draw_box[d] = {bmn, bmx};
            mesh.draw_box_static[d] = 1;
        }
    }
}

static std::uint16_t gone_layers(const formats::Model& m, int mat, std::array<int, 11>& tex, const TextureCache& textures) {
    static const bool kOld = std::getenv("OMC_LAYER_FILE_GONE_OLD") != nullptr;
    if (kOld || mat < 0 || std::size_t(mat) >= m.materials.size()) return 0;
    const std::pair<const char*, int> usual[11] = {{"Diffuse", textures.white}, {"Normal", textures.normal_flat}, {"Emissive", textures.emissive_none}, {"Specular", textures.specular_none},
                                                   {"AlphaMask", textures.white}, {"EnvironmentVIO", textures.emissive_none}, {"EnvironmentVIOMask", textures.white}, {"Decal", textures.clear},
                                                   {"AmbientOcclusion", textures.white}, {second_mask_usage(m, mat), textures.white}, {"Emissive2", textures.emissive_none}};
    std::uint16_t gone = 0;
    if ((tex[0] == textures.white || tex[0] == textures.emissive_none) && !layer_of(m, mat, "Diffuse").empty()) {
        gone = 1;
        tex[0] = black_base(m, mat, true) ? textures.emissive_none : textures.white;
    }
    for (std::size_t s = 1; s < 11; ++s)
        if (usual[s].first && tex[s] == usual[s].second && !layer_of(m, mat, usual[s].first).empty()) gone = std::uint16_t(gone | 1u << s);
    return gone;
}

static void mesh_textures(SceneMesh& mesh, const formats::Model& m, const GpuContext& gpu, UploadQueue& uploads, TextureCache& textures) {
    for (size_t i = 0; i < mesh.draws.size(); ++i) {
        int mat = mesh.draws[i].material;
        mesh.draw_tex[i] = {textures.resolve(gpu, uploads, m, mat, "Diffuse", black_base(m, mat) ? textures.emissive_none : textures.white),
                            textures.resolve(gpu, uploads, m, mat, "Normal", textures.normal_flat),
                            textures.resolve(gpu, uploads, m, mat, "Emissive", textures.emissive_none),
                            textures.resolve(gpu, uploads, m, mat, "Specular", textures.specular_none),
                            textures.resolve(gpu, uploads, m, mat, "AlphaMask", textures.white),
                            textures.resolve_env(gpu, uploads, m, mat),
                            textures.resolve(gpu, uploads, m, mat, "EnvironmentVIOMask", textures.white),
                            OMC_ENV_ONCE("OMC_NO_DECAL_LAYER") ? textures.clear : textures.resolve(gpu, uploads, m, mat, "Decal", textures.clear),
                            OMC_ENV_ONCE("OMC_AO_LAYER") ? textures.resolve(gpu, uploads, m, mat, "AmbientOcclusion", textures.white) : textures.white,
                            textures.resolve(gpu, uploads, m, mat, second_mask_usage(m, mat), textures.white),
                            OMC_ENV_ONCE("OMC_NO_EMISSIVE2") ? textures.emissive_none : textures.resolve(gpu, uploads, m, mat, "Emissive2", textures.emissive_none)};
        mesh.draw_gone[i] = gone_layers(m, mat, mesh.draw_tex[i], textures);
    }
}

void MeshCache::create_sets(const GpuContext& gpu, const ScenePipelines& pipes, const TextureCache& textures, SceneMesh& mesh) {
    mesh.draw_set.assign(mesh.draws.size(), VK_NULL_HANDLE);
    for (size_t d = 0; d < mesh.draws.size(); ++d) {
        if (!free_sets.empty()) {
            mesh.draw_set[d] = free_sets.back();
            free_sets.pop_back();
        } else {
            mesh.draw_set[d] = gpu.alloc_set(pool, pools_extra, pipes.tex_layout.get(),
                                         VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 11, 512, "material");
        }
        VkDescriptorImageInfo dii[11];
        VkWriteDescriptorSet w[11];
        uint32_t nw = 0;
        for (int s = 0; s < 11; ++s) {
            if (s == 8 && !pipes.ao_layer) continue;
            dii[s] = {gpu.linear.get(), textures.pictures[mesh.draw_tex[d][s]].view.get(),
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet& wd = w[nw++];
            wd = vk_init<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
            wd.dstSet = mesh.draw_set[d];
            wd.dstBinding = uint32_t(s);
            wd.descriptorCount = 1;
            wd.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            wd.pImageInfo = &dii[s];
        }
        vkUpdateDescriptorSets(gpu.dev, nw, w, 0, nullptr);
    }
}

SceneMesh& MeshCache::ensure(const GpuContext& gpu, UploadQueue& uploads, FrameRing& frames, const ScenePipelines& pipes, TextureCache& textures, const formats::Model& m, std::uint64_t version) {
    static const bool kNearOld = std::getenv("OMC_MESH_NEAR_OLD") != nullptr;
    const std::uint64_t key = SceneRenderer::model_key(m);
    Near& near = near_[std::size_t(key & (near_.size() - 1))];
    if (near.mesh && near.key == key && near.version == version && !kNearOld) {
        near.mesh->used = textures.round;
        return *near.mesh;
    }
    auto it = meshes.find(key);
    if (it != meshes.end()) {
        if (it->second.version == version) {
            it->second.used = textures.round;
            near = {key, version, &it->second};
            return it->second;
        }
        drop(frames, it);
    }
    SceneMesh mesh;
    mesh.version = version;
    mesh.used = textures.round;
    mesh.at = &m;
    mesh.alive = m.identity.watch();
    std::vector<uint32_t> tri;
    std::vector<Vertex> verts;
    {
        OMC_PROF_SCOPE("sr.mesh_build");
        tri = resolve_indices(m, mesh.draws);
        verts = build_vertices(m, tri);
    }
    mesh_bounds(mesh, m);
    mesh_draw_boxes(mesh, tri, verts);
    if (!m.bones.empty()) mesh.bone_box = bone_boxes(mesh.draws, tri, verts);
    mesh.draw_tex.resize(mesh.draws.size());
    mesh.draw_gone.assign(mesh.draws.size(), 0);
    BatchScope batch_scope(textures, gpu, uploads, m);
    mesh_textures(mesh, m, gpu, uploads, textures);
    mesh_mask_rows(mesh, m, textures);
    mesh_fresnel_rows(mesh, m);
    {
        OMC_PROF_SCOPE("sr.mesh_upload");
        mesh.vbuf = make_mapped_buffer(gpu.pd, gpu.dev, sizeof(Vertex) * verts.size(),
                                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, verts.data());
        mesh.ibuf = make_mapped_buffer(gpu.pd, gpu.dev, sizeof(uint32_t) * tri.size(),
                                VK_BUFFER_USAGE_INDEX_BUFFER_BIT, tri.data());
    }
    find_same_draws(mesh, tri);
    if (shadow_lists && version == 0) want_shadow_lists(mesh, m, tri, verts);
    mesh_uv_rows(mesh, m);
    mesh_mask_levels(mesh, m);
    mesh_env_rows(mesh, m, textures);
    for (const auto& dr : mesh.draws)
        if (dr.material >= 0 && std::size_t(dr.material) < m.materials.size() && m.materials[std::size_t(dr.material)].displace > 0.0f) mesh.any_displace = true;
    mesh.draw_specm.assign(mesh.draws.size(), 0.0f);
    mesh.draw_spec_anim.assign(mesh.draws.size(), 0.0f);
    mesh.draw_specl.assign(mesh.draws.size(), std::array<float, 3>{0.0f, 0.0f, 0.0f});
    mesh.draw_specluma.assign(mesh.draws.size(), 0);
    mesh_uv_sources(mesh, m);
    mesh_axis_clamps(mesh, m);
    mesh_specular_rows(mesh, m);
    create_sets(gpu, pipes, textures, mesh);
    model_at[&m] = key;
    return meshes.emplace(key, std::move(mesh)).first->second;
}

}
