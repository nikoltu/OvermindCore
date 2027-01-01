#pragma once

#include <cstdint>
#include <string>

#include "omc/app/mission_text.hpp"
#include "omc/app/portraits_view.hpp"
#include "omc/formats/m3.hpp"

namespace omc::app {

MissionCaption portrait_speaker(const PortraitShot& shot, std::int64_t tick);
float placed_lens(float across, int w, int h);
std::string placed_clip(const formats::Model& model, const std::string& name);

}
