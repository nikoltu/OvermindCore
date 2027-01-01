#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace omc::render {

struct PipelineDriver {
    std::uint32_t vendor = 0, device = 0, version = 0;
    std::array<std::uint8_t, 16> uuid{};
};

enum class PipelineFile { Off, Used, Absent, TooLarge, Damaged, OtherVersion, OtherDriver, Refused, LastStartDied };

inline constexpr std::size_t kPipelineFileHead = 60;
inline constexpr std::size_t kPipelineDataHead = 32;
inline constexpr std::size_t kPipelineFileMost = std::size_t(64) << 20;

const char* pipeline_file_word(PipelineFile state);

std::vector<std::uint8_t> pack_pipelines(const std::vector<std::uint8_t>& data, const PipelineDriver& driver);
PipelineFile unpack_pipelines(const std::vector<std::uint8_t>& file, const PipelineDriver& driver, std::vector<std::uint8_t>& data);

PipelineFile read_pipeline_file(const std::string& path, const PipelineDriver& driver, std::vector<std::uint8_t>& data);
bool write_pipeline_file(const std::string& path, const PipelineDriver& driver, const std::vector<std::uint8_t>& data);

}
