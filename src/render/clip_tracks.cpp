#include "omc/render/clip_tracks.hpp"

#include <algorithm>
#include <cstdlib>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>

namespace omc::render {

namespace {

constexpr std::uint32_t kSlots = 13;

std::size_t place(std::uint32_t id, std::size_t mask) { return (id * 0x9E3779B1u >> 7) & mask; }

const formats::M3Track* track_at(const formats::M3STC& c, std::size_t k) {
    const std::uint32_t slot = c.anim_refs[k] >> 16, at = c.anim_refs[k] & 0xFFFF;
    return slot < kSlots && at < c.sd[slot].size() ? &c.sd[slot][at] : nullptr;
}

std::uint64_t blend(std::uint64_t h, std::uint64_t v) { return (h ^ v) * 0x9E3779B97F4A7C15ull ^ (h >> 29); }

std::uint64_t stamp_of(const formats::Model& m, std::uint32_t seq) {
    std::uint64_t h = blend(m.bones.size(), std::uint64_t(reinterpret_cast<std::uintptr_t>(m.bones.data())));
    for (const std::uint32_t i : m.stg[seq].stc_indices) {
        h = blend(h, i);
        if (i >= m.stc.size()) continue;
        const formats::M3STC& c = m.stc[i];
        h = blend(h, std::uint64_t(reinterpret_cast<std::uintptr_t>(c.anim_ids.data())));
        h = blend(h, std::uint64_t(reinterpret_cast<std::uintptr_t>(c.anim_refs.data())));
        h = blend(h, c.anim_ids.size() * 0x100000001ull ^ c.anim_refs.size());
        for (const std::vector<formats::M3Track>& s : c.sd)
            if (!s.empty()) h = blend(h, std::uint64_t(reinterpret_cast<std::uintptr_t>(s.data())) + s.size());
    }
    return h;
}

bool stands(const ClipTracks& t, const formats::Model& m, std::uint32_t seq) {
    const std::vector<std::uint32_t>& picks = m.stg[seq].stc_indices;
    return t.stg == m.stg.data() && t.stg_count == m.stg.size() && t.stc == m.stc.data() && t.stc_count == m.stc.size() && t.picks == picks.data() &&
           t.pick_count == picks.size();
}

std::shared_ptr<ClipTracks> build(const formats::Model& m, std::uint32_t seq) {
    auto t = std::make_shared<ClipTracks>();
    const std::vector<std::uint32_t>& picks = m.stg[seq].stc_indices;
    t->stg = m.stg.data();
    t->stg_count = m.stg.size();
    t->stc = m.stc.data();
    t->stc_count = m.stc.size();
    t->picks = picks.data();
    t->pick_count = picks.size();
    std::size_t count = 0;
    for (const std::uint32_t i : picks)
        if (i < m.stc.size()) count += m.stc[i].anim_ids.size();
    std::size_t room = 8;
    while (room < count * 2) room *= 2;
    t->spots.resize(room);
    for (const std::uint32_t i : picks) {
        if (i >= m.stc.size()) continue;
        const formats::M3STC& c = m.stc[i];
        for (std::size_t k = 0; k < c.anim_ids.size() && k < c.anim_refs.size(); ++k) {
            if (!track_at(c, k)) continue;
            std::size_t p = place(c.anim_ids[k], room - 1);
            while (t->spots[p].stc != UINT32_MAX && t->spots[p].anim_id != c.anim_ids[k]) p = (p + 1) & (room - 1);
            if (t->spots[p].stc == UINT32_MAX) t->spots[p] = {c.anim_ids[k], i, std::uint32_t(k)};
        }
    }
    return t;
}

void add_bones(ClipTracks& t, const formats::Model& m, std::uint32_t seq) {
    t.stamp = stamp_of(m, seq);
    t.bones.resize(m.bones.size());
    for (std::size_t b = 0; b < t.bones.size(); ++b) {
        const formats::M3Bone& bone = m.bones[b];
        const formats::M3AnimRef* refs[] = {&bone.location, &bone.rotation, &bone.scale, &bone.visibility};
        for (std::size_t c = 0; c < 4; ++c) {
            t.bones[b].anim_id[c] = refs[c]->anim_id;
            const formats::M3Track* tr = t.find(m, refs[c]->anim_id);
            t.bones[b].track[c] = tr;
            if (tr && std::is_sorted(tr->keys.begin(), tr->keys.end())) t.bones[b].ordered |= std::uint8_t(1u << c);
        }
    }
}

struct ModelTracks {
    std::weak_ptr<const std::uint64_t> alive;
    std::unordered_map<std::uint32_t, std::shared_ptr<const ClipTracks>> clips;
    std::shared_ptr<const BoneOrder> order;
};

struct Shelf {
    std::shared_mutex lock;
    std::unordered_map<std::uint64_t, ModelTracks> models;
    std::size_t sweep_at = 256;

    ModelTracks& of(const formats::Model& m) {
        const auto [it, added] = models.try_emplace(m.identity.value());
        if (!added) return it->second;
        it->second.alive = m.identity.watch();
        if (models.size() < sweep_at) return it->second;
        const std::uint64_t own = it->first;
        for (auto at = models.begin(); at != models.end();) at = at->first != own && at->second.alive.expired() ? models.erase(at) : std::next(at);
        sweep_at = std::max<std::size_t>(256, models.size() * 2);
        return models.at(own);
    }
};

Shelf& shelf() {
    static Shelf* const s = new Shelf;
    return *s;
}

struct Near {
    std::uint64_t model = 0;
    std::uint32_t seq = 0;
    std::shared_ptr<const ClipTracks> clip;
};

const std::shared_ptr<const ClipTracks>& fetch(const formats::Model& m, std::uint32_t seq, bool bones) {
    static thread_local std::array<Near, 128> near;
    const std::uint64_t id = m.identity.value();
    Near& n = near[std::size_t((id * 31 + seq) & 127)];
    const auto good = [&](const std::shared_ptr<const ClipTracks>& t) {
        return t && stands(*t, m, seq) && (!bones || (t->bones.size() == m.bones.size() && t->stamp == stamp_of(m, seq)));
    };
    if (n.model == id && n.seq == seq && good(n.clip)) return n.clip;
    Shelf& s = shelf();
    std::shared_ptr<const ClipTracks> got;
    {
        const std::shared_lock<std::shared_mutex> hold(s.lock);
        const auto it = s.models.find(id);
        if (it != s.models.end())
            if (const auto c = it->second.clips.find(seq); c != it->second.clips.end()) got = c->second;
    }
    if (!good(got)) {
        std::shared_ptr<ClipTracks> made = build(m, seq);
        if (bones) add_bones(*made, m, seq);
        got = made;
        const std::unique_lock<std::shared_mutex> hold(s.lock);
        s.of(m).clips[seq] = got;
    }
    n.model = id;
    n.seq = seq;
    n.clip = std::move(got);
    return n.clip;
}

}

const formats::M3Track* ClipTracks::find(const formats::Model& model, std::uint32_t anim_id) const {
    const std::size_t mask = spots.size() - 1;
    for (std::size_t p = place(anim_id, mask); spots[p].stc != UINT32_MAX; p = (p + 1) & mask)
        if (spots[p].anim_id == anim_id) return track_at(model.stc[spots[p].stc], spots[p].at);
    return nullptr;
}

std::atomic<bool>& clip_tracks_old() {
    static std::atomic<bool> old{std::getenv("OMC_CLIP_TRACKS_OLD") != nullptr};
    return old;
}

std::shared_ptr<const ClipTracks> clip_bone_tracks(const formats::Model& model, std::uint32_t seq) {
    return seq < model.stg.size() ? fetch(model, seq, true) : nullptr;
}

const formats::M3Track* find_track_slow(const formats::Model& model, std::uint32_t seq, std::uint32_t anim_id) {
    if (seq >= model.stg.size()) return nullptr;
    for (const std::uint32_t i : model.stg[seq].stc_indices) {
        if (i >= model.stc.size()) continue;
        const formats::M3STC& c = model.stc[i];
        for (std::size_t k = 0; k < c.anim_ids.size() && k < c.anim_refs.size(); ++k)
            if (c.anim_ids[k] == anim_id)
                if (const formats::M3Track* t = track_at(c, k)) return t;
    }
    return nullptr;
}

const formats::M3Track* find_track_fast(const formats::Model& model, std::uint32_t seq, std::uint32_t anim_id) {
    if (seq >= model.stg.size()) return nullptr;
    std::size_t listed = 0;
    for (const std::uint32_t i : model.stg[seq].stc_indices)
        if (i < model.stc.size()) listed += model.stc[i].anim_ids.size();
    if (listed == 0) return nullptr;
    const ClipTracks& t = *fetch(model, seq, false);
    const std::size_t mask = t.spots.size() - 1;
    for (std::size_t p = place(anim_id, mask); t.spots[p].stc != UINT32_MAX; p = (p + 1) & mask) {
        if (t.spots[p].anim_id != anim_id) continue;
        const formats::M3STC& c = model.stc[t.spots[p].stc];
        const std::size_t k = t.spots[p].at;
        const formats::M3Track* tr = k < c.anim_ids.size() && k < c.anim_refs.size() && c.anim_ids[k] == anim_id ? track_at(c, k) : nullptr;
        return tr ? tr : find_track_slow(model, seq, anim_id);
    }
    return nullptr;
}

std::shared_ptr<const BoneOrder> bone_order(const formats::Model& model) {
    struct Kept {
        std::uint64_t model = 0;
        std::shared_ptr<const BoneOrder> order;
    };
    static thread_local std::array<Kept, 64> near;
    const std::uint64_t id = model.identity.value();
    Kept& n = near[std::size_t(id & 63)];
    const std::size_t count = model.bones.size();
    const auto good = [&](const std::shared_ptr<const BoneOrder>& o) {
        if (!o || o->parent.size() != count) return false;
        for (std::size_t b = 0; b < count; ++b)
            if (o->parent[b] != model.bones[b].parent) return false;
        return true;
    };
    if (n.model == id && good(n.order)) return n.order;
    Shelf& s = shelf();
    std::shared_ptr<const BoneOrder> got;
    {
        const std::shared_lock<std::shared_mutex> hold(s.lock);
        const auto it = s.models.find(id);
        if (it != s.models.end()) got = it->second.order;
    }
    if (!good(got)) {
        auto made = std::make_shared<BoneOrder>();
        std::vector<char> done(count, 0);
        for (const formats::M3Bone& b : model.bones) made->parent.push_back(b.parent);
        for (bool more = true; more;) {
            more = false;
            for (std::size_t b = 0; b < count; ++b) {
                const int p = made->parent[b];
                if (done[b] || (p >= 0 && std::size_t(p) < count && !done[std::size_t(p)])) continue;
                done[b] = 1;
                made->order.push_back(int(b));
                more = true;
            }
        }
        got = made;
        const std::unique_lock<std::shared_mutex> hold(s.lock);
        s.of(model).order = got;
    }
    n.model = id;
    n.order = std::move(got);
    return n.order;
}

std::size_t clip_tracks_kept() {
    Shelf& s = shelf();
    const std::shared_lock<std::shared_mutex> hold(s.lock);
    return s.models.size();
}

}
