#pragma once

#include <cstdint>
#include <string>

namespace omc::app {

void note_setting_unwritten(const std::string& folder, std::uintmax_t bytes);
std::string setting_trouble(const std::string& words = "Setting could not be saved");

}
