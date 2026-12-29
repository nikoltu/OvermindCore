#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "omc/render/cutscene_render.hpp"
#include "omc/data/environment.hpp"
#include "omc/render/scene.hpp"

namespace omc::casc {
class Storage;
}
namespace omc::formats {
struct Model;
}

namespace omc::render {
struct LayerImage;
}

namespace omc::app {

class MeleeModels;

struct GlueCutscene {
    struct Actor {
        std::string model;
        float pos[3] = {0, 0, 0};
        float rot_deg[3] = {0, 0, 0};
        float scale[3] = {1, 1, 1};
        float tint[3] = {1, 1, 1};
        float opacity = 1.0f;
        struct AnimElem {
            std::string name;
            float start_ms = 0.0f, duration_ms = 0.0f, time_scale = 1.0f;
            float weight = 1.0f, blend_out_ms = 0.0f;
            int priority = 0;
            bool looping = false;
        };
        std::vector<AnimElem> anim_elems;
        float life_start_ms = 0.0f, life_end_ms = -1.0f;
    };
    struct Light {
        float pos[3] = {0, 0, 0};
        float rot_deg[3] = {0, 0, 0};
        bool spot = false;
        float color[3] = {1, 1, 1};
        float multiplier = 1.0f;
        float spec_color[3] = {1, 1, 1};
        float spec_multiplier = 1.0f;
        bool specular = true;
        float att_start = 0.0f, att_end = 0.0f;
        float hotspot = 0.0f, falloff = 0.0f;
        float life_start_ms = 0.0f, life_end_ms = -1.0f;
    };
    struct TargetCamera {
        bool found = false;
        float eye[3] = {0, 0, 0};
        float target[3] = {0, 0, 0};
        float fov_deg = 0.0f;
        float znear = 0.1f;
        float zfar = 1000.0f;
        float roll_deg = 0.0f;
        bool vertical_fov = false;
        struct Key {
            int field = 0;
            float t_ms = 0.0f, value = 0.0f;
        };
        std::vector<Key> keys;
    };
    struct Bookmark {
        std::string name, jump;
        float start_ms = 0.0f;
    };
    std::vector<Bookmark> bookmarks;
    float loop_start_ms = -1.0f, loop_end_ms = -1.0f;
    float birth_ms = -1.0f;
    std::string path;
    std::string model;
    std::string light;
    std::vector<std::string> anims;
    std::vector<Actor> actors;
    std::vector<Light> lights;
    TargetCamera camera;
    std::string camera_guid;
    int camera_index = -1;
    bool ok = false;
};

// The cutscene (with the race filter after a '#') behind the Versus windows; empty when OMC_VERSUS_BACKDROP_OLD asks for the old backdrop.
std::string versus_backdrop_path(const std::string& race_name);

std::string campaign_backdrop_path(int view, int hover, int selected);
std::string coop_backdrop_path(const std::string& commander, const std::string& mode = "Standard");

render::Mat4 cutscene_actor_world(const GlueCutscene::Actor& a);

render::Mat4 cutscene_model_world(const GlueCutscene::Actor& a);

inline constexpr float kCutsceneRefAspect = 16.0f / 9.0f;

float cutscene_fovy(const GlueCutscene::TargetCamera& t, float aspect);
float cutscene_wide_fovy(const std::string& path, float fovy, float aspect);
render::Vec3 cutscene_camera_up(const GlueCutscene::TargetCamera& t);

GlueCutscene read_glue_cutscene(casc::Storage& store, const std::string& cutscene_path);

struct CutsceneRewind {
    float start_ms = 0.0f, end_ms = 0.0f;
    double by_ms = 0.0;
};

float cutscene_timeline_ms(const GlueCutscene& c, double since_open_ms, CutsceneRewind* rewind = nullptr);

std::vector<CutsceneActorPose::Overlay> cutscene_anim_stack(const GlueCutscene::Actor& a, float now_ms, const CutsceneRewind& rewind = {});

GlueCutscene::TargetCamera cutscene_camera_at(const GlueCutscene::TargetCamera& t, float now_ms);

bool cutscene_alive(float life_start_ms, float life_end_ms, float now_ms);

std::vector<std::uint8_t> box_downsample(const std::vector<std::uint8_t>& big, std::uint32_t w, std::uint32_t h, std::uint32_t ss);
std::vector<std::uint8_t> box_downsample_old(const std::vector<std::uint8_t>& big, std::uint32_t w, std::uint32_t h, std::uint32_t ss);
bool box_downsample_switched_old();
std::uint32_t portrait_supersample(std::uint32_t w, std::uint32_t h, bool phone);

class GlueBackdrop {
public:
    using Renderer = std::function<std::vector<std::uint8_t>(casc::Storage&, const formats::Model&, float fov_rad, int cam_bone, float znear,
                                                             float zfar, std::uint32_t w, std::uint32_t h, const data::EnvLight* env)>;
    using SceneRenderer = std::function<std::vector<std::uint8_t>(casc::Storage&, const std::vector<CutsceneActorPose>&, const render::Camera&,
                                                                  std::uint32_t w, std::uint32_t h, const data::EnvLight* env)>;
    static constexpr const char* kCutscene = "Cutscenes/MainMenuSpace.SC2Cutscene";

    GlueBackdrop(casc::Storage& store, MeleeModels& models, Renderer renderer) : store_(store), models_(models), renderer_(std::move(renderer)) {}

    static bool switched_off();
    bool uses_scene(const std::string& cutscene_path);
    static bool actors_old();
    static bool anim_old();
    static bool timeline_old();
    static bool over_step_old();
    static constexpr double kFrameStepMs = 1000.0 / 30.0;
    void set_scene_renderer(SceneRenderer r) { scene_renderer_ = std::move(r); }

    struct Frame {
        std::vector<std::uint8_t> rgba;
        std::uint32_t w = 0, h = 0;
        double t_ms = -1.0;
    };
    const Frame* frame(std::uint32_t w, std::uint32_t h, double t_ms = 0.0) { return frame(kCutscene, w, h, t_ms); }
    const Frame* frame(const std::string& cutscene_path, std::uint32_t w, std::uint32_t h, double t_ms = 0.0);
    const Frame* black(std::uint32_t w, std::uint32_t h);
    const Frame* foreground_layer(const std::string& cutscene_path, std::uint32_t w, std::uint32_t h) const;
    const GlueCutscene& cutscene(const std::string& cutscene_path);
    bool layers(const std::string& cutscene_path, std::uint32_t w, std::uint32_t h, double t_ms, std::shared_ptr<render::LayerImage>& back,
                std::shared_ptr<render::LayerImage>& over);

private:
    casc::Storage& store_;
    MeleeModels& models_;
    Renderer renderer_;
    SceneRenderer scene_renderer_;
    const Frame* scene_frame(const std::string& cutscene_path, const GlueCutscene& c, std::uint32_t w, std::uint32_t h, double t_ms, bool overlay = false,
                             bool ahead = false);
    const Frame* frame_now(const std::string& cutscene_path, std::uint32_t w, std::uint32_t h, double t_ms);
    void ahead(const std::string& cutscene_path, std::uint32_t w, std::uint32_t h, double t_next);
    std::map<std::string, GlueCutscene> cutscenes_;
    std::map<std::string, Frame> frames_;
    std::map<std::string, std::pair<double, double>> opened_;
    std::set<std::string> failed_;
    Frame black_;
    int depth_ = 0;
    double last_call_ms_ = -1.0;
    double call_gap_ms_ = 0.0;
};

}
