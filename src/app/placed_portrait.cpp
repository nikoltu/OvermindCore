#include "omc/app/placed_portrait.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <vector>

#include "omc/render/anim.hpp"
#include "omc/sim/world.hpp"

namespace omc::app {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<std::string> words_of(const std::string& name) {
    std::vector<std::string> out(1);
    for (const char c : name) {
        if (c != ' ' && c != ',') out.back() += c;
        else if (!out.back().empty()) out.emplace_back();
    }
    if (out.back().empty()) out.pop_back();
    return out;
}

}

MissionCaption portrait_speaker(const PortraitShot& shot, std::int64_t tick) {
    static const bool no_camera = std::getenv("OMC_PORTRAIT_CAMERA_OLD") != nullptr;
    MissionCaption speaker;
    speaker.model = shot.model;
    speaker.animation = shot.animation;
    if (!no_camera) speaker.camera = shot.camera;
    speaker.talking = shot.talking;
    speaker.light = shot.light;
    speaker.placed = true;
    speaker.start_tick = tick - std::int64_t(shot.animation_seconds * sim::World::kTicksPerSecond);
    speaker.loops = shot.animation_loops;
    speaker.holds = shot.holds;
    speaker.base = shot.base;
    speaker.base_holds = shot.base_holds;
    speaker.base_tick = tick - std::int64_t(shot.base_seconds * sim::World::kTicksPerSecond);
    return speaker;
}

float placed_lens(float across, int w, int h) {
    static const bool old = std::getenv("OMC_PORTRAIT_LENS_OLD") != nullptr;
    if (old || w <= h || h <= 0 || !(across > 0.01f && across < 3.0f)) return across;
    return 2.0f * std::atan(std::tan(across * 0.5f) * float(h) / float(w));
}

std::string placed_clip(const formats::Model& model, const std::string& name) {
    static const bool old = std::getenv("OMC_PORTRAIT_CLIP_OLD") != nullptr;
    static const bool rest_old = std::getenv("OMC_PORTRAIT_REST_OLD") != nullptr;
    if (old || (name.empty() && rest_old)) return name;
    if (name.empty()) {
        const int rest = render::select_sequence(model, {"Stand"});
        return rest < 0 ? name : model.sequences[std::size_t(rest)].name;
    }
    const std::string want = lower(name);
    for (const formats::M3Sequence& s : model.sequences)
        if (lower(s.name) == want) return s.name;
    for (const std::vector<std::string>& words : {words_of(name), std::vector<std::string>{"Stand"}})
        if (const int at = render::select_sequence(model, words); at >= 0) return model.sequences[std::size_t(at)].name;
    return name;
}

}
