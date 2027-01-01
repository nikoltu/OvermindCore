#pragma once

#include <string>

#include "omc/campaign/mission_script.hpp"
#include "omc/render/scene.hpp"

namespace omc::app {

class MeleeGame;

std::string room_sight(MeleeGame& game, const render::Camera& cam, const campaign::MissionScript::CameraRequest& asked, bool of_model);

}
