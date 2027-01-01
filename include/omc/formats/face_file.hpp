#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "omc/formats/face.hpp"

namespace omc::formats {

bool read_face_actor(const std::vector<std::uint8_t>& bytes, FaceActor& out, std::string& error);

}
