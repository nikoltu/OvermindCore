#pragma once

#include <cstdint>
#include <string>

namespace omc::platform {

void note_unwritten(std::uintmax_t bytes);
std::uintmax_t last_unwritten();
std::uintmax_t folder_bytes(const std::string& dir);
std::string disk_words(std::uintmax_t bytes);
std::string why_not_written(const std::string& dir, std::uintmax_t needed, const std::string& otherwise);

}
