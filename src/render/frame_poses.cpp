#include "omc/render/frame_poses.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <unordered_map>

#include "omc/core/par_rows.hpp"
#include "omc/render/clip_tracks.hpp"

namespace omc::render {

namespace {

std::uint32_t bits(float v) {
    std::uint32_t u;
    std::memcpy(&u, &v, 4);
    return u;
}

std::uint64_t mixed(std::uint64_t h, std::uint64_t v) {
    h = (h ^ v) * 0x9E3779B97F4A7C15ull;
    return h ^ (h >> 32);
}

bool same(const ClipLayers& a, const ClipLayers& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].seq != b[i].seq || bits(a[i].time_ms) != bits(b[i].time_ms) || bits(a[i].weight) != bits(b[i].weight)) return false;
    return true;
}

bool same(const LookAims& a, const LookAims& b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (a[i].group != b[i].group || bits(a[i].weight) != bits(b[i].weight) || std::memcmp(a[i].target, b[i].target, sizeof(a[i].target)) != 0) return false;
    return true;
}

}

bool frame_pose_old() {
    static const bool old = std::getenv("OMC_FRAME_POSE_OLD") != nullptr;
    return old;
}

void FramePoses::begin() {
    static const bool kOld = std::getenv("OMC_KEPT_POSES_OLD") != nullptr;
    computed_ = 0;
    if (!kOld) {
        if (used_ == 0) return;
        std::swap(entries_, last_);
        std::swap(table_, last_table_);
    }
    used_ = pending_ = 0;
    ++round_;
}

void FramePoses::grow() {
    table_.assign(std::max<std::size_t>(256, table_.size() * 2), Slot{});
    for (std::size_t i = 0; i < used_; ++i) {
        std::size_t k = entries_[i]->hash & (table_.size() - 1);
        while (table_[k].round == round_) k = (k + 1) & (table_.size() - 1);
        table_[k] = {round_, int(i)};
    }
}

int FramePoses::want(const formats::Model& model, std::uint32_t seq, float time_ms, int yaw_bone, float yaw_rad, const ClipLayers* global,
                     const LookAims* look) {
    if ((used_ + 1) * 2 > table_.size()) grow();
    const std::uint64_t identity = model.identity.value();
    static const bool kHeldOld = std::getenv("OMC_HELD_POSES_OLD") != nullptr;
    if (!kHeldOld && !global && pose_holds(model, seq)) time_ms = 0.0f;
    const std::uint32_t time = bits(time_ms), yaw = bits(yaw_rad);
    std::uint64_t h = mixed(identity, std::uint64_t(seq) << 32 | time);
    h = mixed(h, std::uint64_t(std::uint32_t(yaw_bone)) << 32 | yaw);
    if (global)
        for (const ClipLayer& l : *global) h = mixed(mixed(h, std::uint64_t(l.seq) << 32 | bits(l.time_ms)), bits(l.weight));
    if (look) h = mixed(h, look->size() + 7);
    const auto asked = [&](const Entry& e) {
        return e.hash == h && e.model == &model && e.identity == identity && e.bones == model.bones.data() && e.bone_count == model.bones.size() &&
               e.seq == seq && e.time == time && e.yaw_bone == yaw_bone && e.yaw == yaw && e.has_global == (global != nullptr) &&
               e.has_look == (look != nullptr) && (!global || same(e.global, *global)) && (!look || same(e.look, *look));
    };
    std::size_t k = h & (table_.size() - 1);
    for (; table_[k].round == round_; k = (k + 1) & (table_.size() - 1))
        if (asked(*entries_[std::size_t(table_[k].entry)])) return table_[k].entry;
    if (used_ == entries_.size()) entries_.push_back(std::make_unique<Entry>());
    Entry& e = *entries_[used_];
    e.model = &model;
    e.bones = model.bones.data();
    e.bone_count = model.bones.size();
    e.identity = identity;
    e.hash = h;
    e.seq = seq;
    e.time = time;
    e.yaw = yaw;
    e.yaw_bone = yaw_bone;
    e.has_global = global != nullptr;
    e.has_look = look != nullptr;
    if (global) e.global.assign(global->begin(), global->end());
    if (look) e.look.assign(look->begin(), look->end());
    e.ready = false;
    if (!last_table_.empty())
        for (std::size_t j = h & (last_table_.size() - 1); last_table_[j].round + 1 == round_; j = (j + 1) & (last_table_.size() - 1))
            if (Entry& kept = *last_[std::size_t(last_table_[j].entry)]; asked(kept)) {
                std::swap(e.world, kept.world);
                e.ready = true;
                break;
            }
    table_[k] = {round_, int(used_)};
    return int(used_++);
}

bool bone_reaches(const formats::Model& model, std::vector<float>& reach, std::vector<float>& scale) {
    const std::shared_ptr<const BoneOrder> order = bone_order(model);
    const std::size_t n = model.bones.size();
    if (order->order.size() < n) return false;
    struct Most {
        float length = 0.0f, part = 0.0f;
    };
    const auto widen = [](Most& w, const float* v, std::size_t count) {
        float sum = 0.0f;
        for (std::size_t c = 0; c < count; ++c) {
            sum += v[c] * v[c];
            w.part = std::max(w.part, std::fabs(v[c]));
        }
        w.length = std::max(w.length, std::sqrt(sum));
    };
    std::unordered_map<std::uint32_t, Most> tracks;
    for (const formats::M3Bone& b : model.bones) tracks[b.location.anim_id], tracks[b.scale.anim_id];
    for (const formats::M3STC& c : model.stc)
        for (std::size_t k = 0; k < c.anim_ids.size() && k < c.anim_refs.size(); ++k) {
            const auto it = tracks.find(c.anim_ids[k]);
            const std::uint32_t slot = c.anim_refs[k] >> 16, at = c.anim_refs[k] & 0xFFFF;
            if (it == tracks.end() || slot >= std::size(c.sd) || at >= c.sd[slot].size()) continue;
            const std::vector<float>& v = c.sd[slot][at].values;
            for (std::size_t p = 0; p + 3 <= v.size(); p += 3) widen(it->second, &v[p], 3);
        }
    reach.assign(n, 0.0f);
    scale.assign(n, 1.0f);
    for (const int i : order->order) {
        const std::size_t b = std::size_t(i);
        const formats::M3Bone& bone = model.bones[b];
        Most move = tracks[bone.location.anim_id], size = tracks[bone.scale.anim_id];
        widen(move, bone.location.init, 3);
        widen(size, bone.scale.init, 3);
        const int p = order->parent[b];
        const bool root = p < 0 || std::size_t(p) >= n;
        reach[b] = root ? move.length : reach[std::size_t(p)] + scale[std::size_t(p)] * move.length;
        scale[b] = root ? size.part : scale[std::size_t(p)] * size.part;
        if (!std::isfinite(reach[b]) || !std::isfinite(scale[b])) return false;
    }
    return true;
}

float pose_reach(const formats::Model& model) {
    std::vector<float> reach, scale;
    if (!bone_reaches(model, reach, scale)) return -1.0f;
    float most = 0.0f;
    for (const float r : reach) most = std::max(most, r);
    return most;
}

void FramePoses::compute(Entry& e) {
    float time, yaw;
    std::memcpy(&time, &e.time, 4);
    std::memcpy(&yaw, &e.yaw, 4);
    pose_world_into(*e.model, e.seq, time, e.yaw_bone, yaw, e.has_global ? &e.global : nullptr, e.has_look ? &e.look : nullptr, e.world);
}

void FramePoses::solve() {
    todo_.clear();
    for (std::size_t i = pending_; i < used_; ++i)
        if (!entries_[i]->ready) todo_.push_back(int(i));
    pending_ = used_;
    computed_ += todo_.size();
    const int count = int(todo_.size());
    if (count < 8) {
        for (const int i : todo_) compute(*entries_[std::size_t(i)]);
        return;
    }
    core::RowPool::instance().run(0, count, 4, [this](int a, int b) {
        for (int i = a; i < b; ++i) compute(*entries_[std::size_t(todo_[std::size_t(i)])]);
    });
}

const std::vector<Mat4>& FramePoses::get(const formats::Model& model, std::uint32_t seq, float time_ms, int yaw_bone, float yaw_rad,
                                         const ClipLayers* global, const LookAims* look) {
    const int e = want(model, seq, time_ms, yaw_bone, yaw_rad, global, look);
    if (std::size_t(e) >= pending_) solve();
    return at(e);
}

}
