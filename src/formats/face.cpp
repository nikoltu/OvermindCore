#include "omc/formats/face.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace omc::formats {

namespace {

char small(char c) { return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c; }

void turn_times(const float a[4], const float b[4], float out[4]) {
    const float x = a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1];
    const float y = a[3] * b[1] + a[1] * b[3] + a[2] * b[0] - a[0] * b[2];
    const float z = a[3] * b[2] + a[2] * b[3] + a[0] * b[1] - a[1] * b[0];
    const float w = a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2];
    out[0] = x;
    out[1] = y;
    out[2] = z;
    out[3] = w;
}

void turn_part(const float turn[4], float part, float out[4]) {
    const float side = turn[3] < 0.0f ? -1.0f : 1.0f;
    const float length = std::sqrt(turn[0] * turn[0] + turn[1] * turn[1] + turn[2] * turn[2]);
    out[0] = out[1] = out[2] = 0.0f;
    out[3] = 1.0f;
    if (!(length > 1e-9f)) return;
    const float half = std::atan2(length, side * turn[3]) * part, k = side * std::sin(half) / length;
    for (int c = 0; c < 3; ++c) out[c] = turn[c] * k;
    out[3] = std::cos(half);
}

}

bool face_name_same(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return small(x) == small(y); });
}

std::string face_line_name(std::string_view sound_file) {
    const std::size_t folder = sound_file.find_last_of("/\\");
    if (folder != std::string_view::npos) sound_file.remove_prefix(folder + 1);
    return std::string(sound_file.substr(0, sound_file.rfind('.')));
}

float face_between(const FaceKey& a, const FaceKey& b, float seconds) {
    const float span = b.time - a.time;
    if (!(span > 0.0f)) return b.value;
    const float s = (seconds - a.time) / span, s2 = s * s, s3 = s2 * s;
    return (2.0f * s3 - 3.0f * s2 + 1.0f) * a.value + (s3 - 2.0f * s2 + s) * span * a.slope_out + (3.0f * s2 - 2.0f * s3) * b.value +
           (s3 - s2) * span * b.slope_in;
}

float face_value(const FaceChannel& channel, float seconds) {
    const std::vector<FaceKey>& keys = channel.keys;
    if (keys.empty()) return 0.0f;
    if (!(seconds > keys.front().time)) return keys.front().value;
    if (seconds >= keys.back().time) return keys.back().value;
    const auto next = std::upper_bound(keys.begin(), keys.end(), seconds, [](float t, const FaceKey& k) { return t < k.time; });
    return face_between(*(next - 1), *next, seconds);
}

int face_channel(const FaceClip& clip, std::string_view name) {
    for (std::size_t i = 0; i < clip.channels.size(); ++i)
        if (face_name_same(clip.channels[i].name, name)) return int(i);
    return -1;
}

const FaceClip* face_clip(const FaceActor& actor, std::string_view line) {
    for (const FaceClip& clip : actor.clips)
        if (face_name_same(clip.name, line)) return &clip;
    return nullptr;
}

float face_weight(const FaceClip& clip, float seconds) {
    bool any = false;
    float from = 0.0f, to = 0.0f;
    for (const FaceChannel& c : clip.channels) {
        if (c.keys.empty()) continue;
        from = any ? std::min(from, c.keys.front().time) : c.keys.front().time;
        to = any ? std::max(to, c.keys.back().time) : c.keys.back().time;
        any = true;
    }
    if (!any) return 0.0f;
    const float in = clip.blend_in > 0.0f ? (seconds - from) / clip.blend_in : seconds < from ? 0.0f : 1.0f;
    const float out = clip.blend_out > 0.0f ? (to - seconds) / clip.blend_out : seconds > to ? 0.0f : 1.0f;
    return std::clamp(std::min(in, out), 0.0f, 1.0f);
}

int face_node(const FaceActor& actor, std::string_view name) {
    for (std::size_t i = 0; i < actor.nodes.size(); ++i)
        if (face_name_same(actor.nodes[i].name, name)) return int(i);
    return -1;
}

void face_graph(const FaceActor& actor, const std::vector<float>& channels, std::vector<float>& values) {
    values.assign(actor.nodes.size(), 0.0f);
    for (std::size_t n = 0; n < values.size(); ++n) {
        const FaceNode& node = actor.nodes[n];
        float v = node.product && !node.inputs.empty() ? 1.0f : 0.0f;
        for (const FaceNode::Input& in : node.inputs) {
            const float term = (in.node >= 0 && std::size_t(in.node) < n ? values[std::size_t(in.node)] : 0.0f) * in.factor + in.offset;
            v = node.product ? v * term : v + term;
        }
        if (n < channels.size()) v += channels[n];
        values[n] = std::max(node.least, std::min(node.most, v));
    }
}

void face_turn_then(float turn[4], const float change[4]) {
    static const bool first = std::getenv("OMC_FACE_CHANGE_FIRST") != nullptr;
    float out[4];
    if (first) turn_times(change, turn, out);
    else turn_times(turn, change, out);
    std::copy(out, out + 4, turn);
}

FaceChange face_change(const FaceBone& bone, const std::vector<float>& values, float weight) {
    FaceChange out;
    for (const FaceChange& c : bone.changes) {
        const float v = c.node >= 0 && std::size_t(c.node) < values.size() ? values[std::size_t(c.node)] : 0.0f;
        if (v == 0.0f) continue;
        out.node = c.node;
        for (int k = 0; k < 3; ++k) out.move[k] += v * weight * c.move[k];
        for (int k = 0; k < 3; ++k) out.size[k] += v * weight * c.size[k];
        float part[4];
        turn_part(c.turn, v, part);
        float all[4];
        turn_times(out.turn, part, all);
        std::copy(all, all + 4, out.turn);
    }
    float turn[4];
    turn_part(out.turn, weight, turn);
    std::copy(turn, turn + 4, out.turn);
    return out;
}

FacePlace face_changed(const FacePlace& base, const FaceChange& change) {
    FacePlace out = base;
    for (int k = 0; k < 3; ++k) out.move[k] += change.move[k];
    for (int k = 0; k < 3; ++k) out.size[k] += change.size[k];
    face_turn_then(out.turn, change.turn);
    float length = 0.0f;
    for (const float k : out.turn) length += k * k;
    length = std::sqrt(length);
    for (int k = 0; k < 4; ++k) out.turn[k] = length > 1e-6f ? out.turn[k] / length : base.turn[k];
    return out;
}

}
