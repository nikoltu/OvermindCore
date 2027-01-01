#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace omc::formats {

struct FaceKey {
    float time = 0.0f, value = 0.0f, slope_in = 0.0f, slope_out = 0.0f;
};

struct FaceChannel {
    std::string name;
    std::vector<FaceKey> keys;
};

struct FaceClip {
    std::string name;
    std::vector<FaceChannel> channels;
    float blend_in = 0.0f, blend_out = 0.0f;
};

struct FacePlace {
    float move[3] = {0.0f, 0.0f, 0.0f};
    float turn[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float size[3] = {1.0f, 1.0f, 1.0f};
};

struct FaceChange {
    int node = -1;
    float move[3] = {0.0f, 0.0f, 0.0f};
    float turn[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float size[3] = {0.0f, 0.0f, 0.0f};
};

struct FaceBone {
    std::string name;
    FacePlace rest;
    std::vector<FaceChange> changes;
};

struct FaceNode {
    struct Input {
        int node = -1;
        float factor = 1.0f, offset = 0.0f;
    };
    std::string name;
    bool product = false;
    float least = 0.0f, most = 1.0f;
    std::vector<Input> inputs;
};

struct FaceActor {
    std::vector<FaceBone> bones;
    std::vector<FaceNode> nodes;
    std::vector<FaceClip> clips;
};

bool face_name_same(std::string_view a, std::string_view b);
std::string face_line_name(std::string_view sound_file);

float face_between(const FaceKey& a, const FaceKey& b, float seconds);
float face_value(const FaceChannel& channel, float seconds);
int face_channel(const FaceClip& clip, std::string_view name);
const FaceClip* face_clip(const FaceActor& actor, std::string_view line);
float face_weight(const FaceClip& clip, float seconds);
int face_node(const FaceActor& actor, std::string_view name);
void face_graph(const FaceActor& actor, const std::vector<float>& channels, std::vector<float>& values);
void face_turn_then(float turn[4], const float change[4]);
FaceChange face_change(const FaceBone& bone, const std::vector<float>& values, float weight);
FacePlace face_changed(const FacePlace& base, const FaceChange& change);

}
