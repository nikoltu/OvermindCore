#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace omc::data {

struct TintColorArgs {
    std::array<float, 3> rgb = {1.0f, 1.0f, 1.0f};
    float blend_s = 0.0f;
    std::string mode;
    std::string key;
};

bool parse_tint_color(const std::vector<std::string>& args, TintColorArgs& out);

struct ConsoleSkinModels {
    std::string minimap, info, command;
    float minimap_pos[3] = {0, 0, 0}, info_pos[3] = {0, 0, 0}, command_pos[3] = {0, 0, 0};
    float minimap_scale[3] = {1, 1, 1}, info_scale[3] = {1, 1, 1}, command_scale[3] = {1, 1, 1};
    bool ok() const { return !minimap.empty() && !info.empty() && !command.empty(); }
};

struct CursorLook {
    std::string texture;
    int hotspot_x = 0, hotspot_y = 0;
};

struct ActorSubscription {
    std::string actor;
    std::string family;
    std::vector<std::pair<std::string, std::string>> filters;
};

struct HostAttach {
    std::string site;
    float offset[3] = {0.0f, 0.0f, 0.0f};
};

struct BeamActor {
    std::string actor;
    std::string model;
};

struct WarpBirth {
    double slow_s = 0;
    double fast_s = 0;
};

struct CloakTransition {
    std::string enter;
    std::string loop;
};

struct SelectionLook {
    std::array<std::uint8_t, 3> selected = {0, 168, 90};
    std::array<std::uint8_t, 3> subgroup = {0, 250, 25};
    std::array<std::uint8_t, 3> ally = {255, 255, 0};
    std::array<std::uint8_t, 3> enemy = {230, 0, 0};
    float width = 0.03f;
    float inner_boundary = 0.86f;
    float inner_falloff = 0.40f;
    float pre_alpha = 0.75f;
    float pre_rotation = 0.50f;
    int pre_segments = 8;
    float pre_solid = 0.80f;
};

struct OverrideColor {
    bool set = false;
    std::array<float, 3> diffuse = {0.0f, 0.0f, 0.0f};
    std::array<float, 3> emissive = {0.0f, 0.0f, 0.0f};
    std::array<float, 3> selected = {0.0f, 1.0f, 0.0f};
};

struct MinimapColors {
    std::array<std::uint8_t, 3> resource = {126, 191, 241};
    std::array<std::uint8_t, 3> frustum = {255, 255, 255};
    std::array<std::uint8_t, 3> unit_border = {0, 0, 0};
    float border_size = 1.0f;
    float min_dot_size = 3.0f;
    std::array<std::uint8_t, 3> blip = {255, 0, 0};
    float radar_alpha = 60.0f / 255.0f;
};

struct MinimapLook {
    std::string icon;
    float scale = 1.0f;
};

struct HallucinationLook {
    std::string behavior;
    std::array<float, 3> tint = {1.0f, 1.0f, 1.0f};
    float opacity = 1.0f;
    float tint_blend_s = 0.0f;
    float opacity_blend_s = 0.0f;
};

}
