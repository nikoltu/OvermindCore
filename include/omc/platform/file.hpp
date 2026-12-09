#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace omc::platform {

std::filesystem::path u8path(const std::string& utf8);
std::string u8string(const std::filesystem::path& p);
bool utf8_command_line(std::vector<std::string>& out);

std::vector<uint8_t> read_file(const std::string& path);

std::vector<uint8_t> read_file_at(const std::string& path, uint64_t offset,
                                  size_t count);

uint64_t file_size(const std::string& path);
bool file_exists(const std::string& path);

std::vector<std::string> list_dir(const std::string& dir,
                                  const std::string& suffix);

}
