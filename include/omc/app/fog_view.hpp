#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/render/fog_field.hpp"
#include "omc/render/scene.hpp"
#include "omc/sim/creep.hpp"
#include "omc/sim/vision.hpp"

namespace omc::app {

struct CameraRig;
struct HudContent;
struct MatchContext;
struct MinimapBackdrop;
struct RememberedBuilding;

struct FogView {
    struct Snapshot {
        render::SceneInstance inst;
        std::string catalog_id;
        int player = -1;
        float x = 0.0f, y = 0.0f;
        float minimap_radius = 0.0f;
        bool constructing = false;
        float build_progress = 0.0f;
        render::SceneInstance splat;
        bool has_splat = false;
        std::shared_ptr<const RememberedBuilding> late;
    };

    std::unordered_map<std::uint32_t, Snapshot> snapshots;
    std::vector<std::uint8_t> seen;
    std::unordered_map<std::uint32_t, render::SceneInstance> splat_frame;

    sim::VisionGrid vision;
    bool ground_on = false;
    bool reveal = false;
    std::string type = "Dark";
    bool hidden_black = false;
    std::uint8_t veil_alpha = 165;
    float dt_s = 0.0f;
    float blend_speed = -1.0f;
    std::vector<float> blend;
    render::FogField ground_field;

    sim::CreepGrid creep_seen;
    std::vector<std::int32_t> creep_vis_index;
    std::int64_t creep_seen_tick = -1;
    std::uint64_t creep_seen_dims = 0;
    std::uint64_t creep_seen_gen = 0;
    bool creep_seen_dirty = true;
    bool creep_fogged = false;
    bool creep_rgb_set = false;
    std::uint8_t creep_rgb[3] = {0, 0, 0};
    std::string creep_diffuse;

    std::vector<std::uint8_t> cells;
    int cells_w = 0, cells_h = 0;
    std::vector<std::uint8_t> terrain;
    int terrain_w = 0, terrain_h = 0;
    bool terrain_baked = false;
    bool terrain_authored = false;
    bool terrain_cropped = false;

    static std::uint64_t dims_of(const sim::CreepGrid& live, const sim::VisionGrid& vision);
    void refresh_creep_seen(const MatchContext& ctx);

    void set_type(const std::string& id);
    void update(const MatchContext& ctx, const CameraRig& camera, int viewed);
    const render::FogField* ground(const CameraRig& camera) const;

    void set_terrain_image(const std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h);
    void ensure_terrain(const MatchContext& ctx);
    void lay_terrain(const CameraRig& camera, MinimapBackdrop& backdrop);
    void minimap_content(const MatchContext& ctx, HudContent& content);

private:
    void read_look(const MatchContext& ctx);
    void clear_cells();
    bool cover_cells(const MatchContext& ctx, const CameraRig& camera, int viewed);
    void blend_cells();
    void spread_cells(int w, int h);
    void lay_rim(const CameraRig& camera);
    void veil_outside(const MatchContext& ctx, const CameraRig& camera);
    void veil_pits(const MatchContext& ctx, const CameraRig& camera);
    void veil_levels(const MatchContext& ctx, const CameraRig& camera);
    void veil_ramp(const CameraRig& camera);
    void read_creep_colour(const MatchContext& ctx);

    std::vector<std::uint8_t> cell_alpha_, last_alpha_;
    bool field_ready_ = false;
    int last_w_ = 0, last_h_ = 0;
    float last_key_[6] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
};

}
