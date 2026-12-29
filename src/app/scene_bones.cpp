#include "omc/app/scene_bones.hpp"

#include <algorithm>
#include <cmath>

#include "omc/render/anim.hpp"

namespace omc::app {

std::vector<campaign::SceneClip> scene_clips(const formats::Model& model, const std::string& group) {
    std::vector<campaign::SceneClip> out;
    for (const int i : render::variation_takes(model, group).cands) {
        const formats::M3Sequence& s = model.sequences[std::size_t(i)];
        out.push_back({s.name, std::int64_t(s.length_ms()) * 1000, s.frequency ? s.frequency : 1});
    }
    return out;
}

SceneBones::SceneBones(const formats::Model& model) : mixer_(model) {
    for (std::size_t i = 0; i < model.sequences.size(); ++i) sequences_.emplace(model.sequences[i].name, int(i));
}

bool SceneBones::set_layer(const std::string& layer, const std::vector<std::string>& roots) {
    std::vector<int> bones;
    for (const std::string& name : roots) {
        const int b = mixer_.bone(name);
        if (b < 0) return false;
        bones.push_back(b);
    }
    layers_[layer] = roots.empty() ? render::BoneSet{} : mixer_.under(bones);
    return true;
}

bool SceneBones::set_part(const std::string& part, const std::string& bone, float yaw_limit, float pitch_limit, float front) {
    render::BoneTurn t;
    t.bone = mixer_.bone(bone);
    if (t.bone < 0 || !(yaw_limit >= 0.0f) || !(pitch_limit >= 0.0f)) return false;
    t.yaw_limit = yaw_limit;
    t.pitch_limit = pitch_limit;
    t.front = front;
    parts_[part] = t;
    return true;
}

SceneBonePose SceneBones::pose(const std::vector<campaign::ScenePose>& poses, const std::vector<campaign::SceneLookPose>& looks, double tick_part,
                               const render::BoneOwn& own) {
    SceneBonePose out;
    std::vector<render::BoneClip> clips;
    render::BoneSets sets;
    const std::string* layer = nullptr;
    int number = -1;
    for (const campaign::ScenePose& p : poses) {
        if (!layer || *layer != p.layer) {
            layer = &p.layer;
            ++number;
            const auto set = layers_.find(p.layer);
            if (set != layers_.end()) sets.emplace(number, set->second);
        }
        const auto seq = sequences_.find(p.clip);
        if (seq == sequences_.end()) continue;
        const double length = double(mixer_.model().sequences[std::size_t(seq->second)].length_ms());
        double at = double(p.time) / 1000.0 + double(p.time_per_second) * std::clamp(tick_part, 0.0, 1.0) / 16000.0;
        if (p.loops && length > 0.0 && at >= length) at = std::fmod(at, length);
        else if (!p.loops) at = std::min(at, length);
        clips.push_back({seq->second, float(at), float(p.weight.to_double()), number, p.layer.empty()});
    }
    std::vector<render::BoneTurn> turns;
    for (const campaign::SceneLookPose& k : looks) {
        const auto part = parts_.find(k.part);
        if (part == parts_.end()) continue;
        render::BoneTurn t = part->second;
        t.yaw = float(k.yaw.to_double());
        t.pitch = float(k.pitch.to_double());
        turns.push_back(t);
    }
    if (clips.empty() && (turns.empty() || own.seq < 0)) return out;
    out.world = mixer_.world(clips, sets, turns, own);
    out.skin = mixer_.skin(out.world);
    return out;
}

}
