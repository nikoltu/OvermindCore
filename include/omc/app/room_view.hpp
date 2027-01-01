#pragma once

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "omc/audio/echo.hpp"
#include "omc/campaign/hub_view_state.hpp"
#include "omc/campaign/room_state.hpp"
#include "omc/data/environment.hpp"
#include "omc/render/scene.hpp"

namespace omc::data {
class Catalog;
}

namespace omc::app {

void apply_room_fog(const campaign::FogLook& fog, int enabled, data::EnvLight& env);
void apply_day_light(const std::vector<data::EnvLight>& frames, double seconds, data::EnvLight& env);
void shake_camera(const campaign::CameraShake& shake, double tick, render::Camera& cam);

void look_in_room(const campaign::CameraLook& look, double tick, float ground, render::Camera& cam);
render::Camera mix_camera(const render::Camera& from, const render::Camera& to, float part);

render::Mat4 sky_place(std::size_t kind, const formats::Model& model, const render::Camera& cam);

float fov_down(float across, float aspect);
float room_fovy(float fovy, float aspect);

class RoomCameraBlend {
  public:
    void show(const campaign::RoomCamera* request, double tick, const std::optional<render::Camera>& before, render::Camera& cam);

  private:
    std::int64_t seq_ = 0;
    std::optional<render::Camera> from_;
};

audio::EchoLook room_echo(const data::Catalog* cat, const std::string& name);

class RoomLight {
  public:
    bool follows(const std::shared_ptr<const void>& match) const { return match && owner_.lock() == match; }
    void begin(const std::shared_ptr<const void>& match, const data::EnvLight& env);
    void set_light(data::EnvLight env, double since = 0.0, double ticks = 0.0);
    const data::EnvLight& base() const { return base_; }
    bool show(const data::Catalog& cat, const campaign::FogLook& fog, const campaign::RoomState& room, double tick, data::EnvLight& env);

  private:
    std::weak_ptr<const void> owner_;
    data::EnvLight base_, before_;
    double since_ = 0.0, ticks_ = 0.0;
    std::string shown_;
    std::string frames_of_;
    std::vector<data::EnvLight> frames_;
};

}
