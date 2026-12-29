#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace omc::core {

inline constexpr size_t kInflateMaxOutput = size_t(256) << 20;

std::vector<uint8_t> raw_inflate(const uint8_t* data, size_t size, size_t max_output = kInflateMaxOutput);
std::vector<uint8_t> zlib_inflate(const uint8_t* data, size_t size, size_t max_output = kInflateMaxOutput);
std::vector<uint8_t> zlib_inflate_head(const uint8_t* data, size_t size, size_t bytes);
void zlib_inflate_head(const uint8_t* data, size_t size, size_t bytes, std::vector<uint8_t>& append_to);

}
