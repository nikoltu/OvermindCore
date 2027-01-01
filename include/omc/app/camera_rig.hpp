#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "omc/app/camera_bookmarks.hpp"
#include "omc/render/camera_control.hpp"
#include "omc/render/input.hpp"

namespace omc::data {
class StringTable;
}

namespace omc::app {

struct MatchContext;
struct MinimapExtent;

struct CameraRig {
    struct Scroll {
        float edge = 0.0f;
        bool over_bar = false;
        bool locked = false;
    };

    render::CameraControl control;
    int zoom_level = 0;
    render::CameraFollow follow;
    CameraBookmarks bookmarks;
    bool user_scrolled = false;
    bool smooth_height = true;
    std::size_t town_camera_next = 0;
    static constexpr float kGlideNear = 30.0f, kGlideSeconds = 0.35f;
    struct Glide {
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f, at = 0.0f;
    };
    std::optional<Glide> glide;

    float map_w = 0, map_h = 0;
    float playable_x0 = -1.0f, playable_y0 = -1.0f, playable_x1 = -1.0f, playable_y1 = -1.0f;
    float cam_left = 0.0f, cam_right = 0.0f, cam_bottom = 0.0f;
    struct Limits {
        float x0 = 0.0f, y0 = 0.0f, x1 = 0.0f, y1 = 0.0f;
        bool minimap = false;
    };
    std::optional<Limits> script_limits;

    std::vector<float> tier_heights;
    std::vector<float> ground_heights;
    std::vector<float> vertex_heights;
    std::vector<float> air_layer;
    std::uint32_t vertex_w = 0, vertex_h = 0;
    std::uint32_t ground_w = 0, ground_h = 0;
    float air_floor = 0.0f;

    bool has_playable() const { return playable_x1 > playable_x0 && playable_y1 > playable_y0; }
    MinimapExtent minimap_extent() const;

    void set_vertex_heights(std::vector<float> grid, std::uint32_t w, std::uint32_t h);
    void set_ground_heights(std::vector<float> grid, std::uint32_t w, std::uint32_t h);
    void rebuild_air_layer();
    float max_tier() const;
    float ground_z_at(const MatchContext& ctx, float wx, float wy) const;
    float vertex_ground_at(const MatchContext& ctx, float wx, float wy) const;
    float air_z_at(const MatchContext& ctx, float wx, float wy) const;

    void zoom(float wheel);
    void scroll(const MatchContext& ctx, const render::InputState& in, const Scroll& s, float dt_s);
    void turn(const MatchContext& ctx, const render::InputState& in, bool locked, bool touch, float dt_s);
    void go_to(const MatchContext& ctx, float x, float y, bool smart);
    void glide_on(const render::InputState& in, float dt_s);
    void hold_in_bounds();
    void settle_height(const MatchContext& ctx);
    void show_next_town(const MatchContext& ctx);
    void bookmark_keys(const MatchContext& ctx, const data::StringTable& hk, const render::InputState& in);

private:
    void clamp_to_playable();
};

}
