#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace omc::core {

using Sha256Digest = std::array<uint8_t, 32>;

class Sha256 {
public:
    Sha256();
    void update(const void* data, std::size_t len);
    Sha256Digest finish();

private:
    void block(const uint8_t* p);
    uint32_t h_[8];
    uint8_t buf_[64];
    std::size_t fill_ = 0;
    uint64_t total_ = 0;
};

Sha256Digest sha256(const void* data, std::size_t len);
std::string to_hex(const Sha256Digest& d);

}
