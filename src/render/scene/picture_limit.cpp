#include "scene_internal.hpp"

#include <algorithm>
#include <set>
#include <vector>

#include "omc/core/frame_prof.hpp"

namespace omc::render {

namespace {

constexpr std::uint64_t kRoundsAway = 600;

struct Oldest {
    std::uint64_t used = 0;
    bool mesh = false;
    std::uint64_t key = 0;
};

}

void MeshCache::limit_pictures(UploadQueue& uploads, FrameRing& frames, FrameSlots& slots, TextureCache& textures, std::size_t limit) {
    if (limit == 0 || textures.total_bytes <= limit || textures.round % 30 != 0 || uploads.bytes() != 0) return;
    OMC_PROF_SCOPE("sr.limit_pictures");
    const std::uint64_t now = textures.round;
    const auto away = [now](std::uint64_t used) { return used + kRoundsAway < now; };
    std::vector<std::uint32_t> users(textures.pictures.size(), 0);
    std::vector<std::uint8_t> fixed(textures.pictures.size(), 0);
    for (const int i : {textures.white, textures.normal_flat, textures.emissive_none, textures.specular_none, textures.clear, textures.cloak_tile})
        if (i >= 0) fixed[std::size_t(i)] = 1;
    for (const int i : textures.free_slots) fixed[std::size_t(i)] = 1;
    for (const TextureCache::Moving& s : textures.moving) fixed[std::size_t(s.idx)] = 1;
    textures.used.resize(textures.pictures.size(), now);
    std::vector<Oldest> order;
    for (const auto& [key, mesh] : meshes) {
        for (const std::array<int, 11>& row : mesh.draw_tex)
            for (const int i : row) ++users[std::size_t(i)];
        if (away(mesh.used)) order.push_back({mesh.used, true, key});
    }
    for (std::size_t i = 0; i < users.size(); ++i)
        if (!users[i] && !fixed[i] && away(textures.used[i])) order.push_back({textures.used[i], false, i});
    std::sort(order.begin(), order.end(), [](const Oldest& a, const Oldest& b) {
        return a.used != b.used ? a.used < b.used : a.mesh != b.mesh ? a.mesh : a.key < b.key;
    });
    const std::size_t aim = limit - limit / 10;
    std::size_t left = textures.total_bytes, dropped = 0;
    std::set<int> dead;
    const auto free_picture = [&](std::size_t i) {
        if (users[i] || fixed[i] || !away(textures.used[i]) || !dead.insert(int(i)).second) return;
        left -= std::min(left, textures.sizes[i]);
    };
    for (const Oldest& o : order) {
        if (left <= aim) break;
        if (!o.mesh) {
            free_picture(std::size_t(o.key));
            continue;
        }
        const auto it = meshes.find(o.key);
        std::set<std::size_t> own;
        for (const std::array<int, 11>& row : it->second.draw_tex)
            for (const int i : row) {
                --users[std::size_t(i)];
                own.insert(std::size_t(i));
            }
        for (const std::size_t i : own) free_picture(i);
        drop(frames, it);
        ++dropped;
    }
    if (!dead.empty()) textures.drop(frames, slots, dead);
    frame_prof_count("sr.limit_meshes", double(dropped));
    frame_prof_count("sr.limit_pictures", double(dead.size()));
}

}
