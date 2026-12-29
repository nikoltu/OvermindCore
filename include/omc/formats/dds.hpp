#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace omc::formats {

struct DdsInfo {
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t mip_count = 1;
    std::string fourcc;
    uint32_t dxgi_format = 0;
    size_t data_offset = 128;
    uint32_t pf_flags = 0;
    uint32_t rgb_bit_count = 0;
    uint32_t r_mask = 0, g_mask = 0, b_mask = 0, a_mask = 0;
    bool uncompressed() const { return fourcc.empty() && rgb_bit_count != 0; }
};

DdsInfo dds_parse(const std::vector<uint8_t>& data);

std::vector<uint8_t> decode_dxt(const std::vector<uint8_t>& data, size_t off,
                                uint32_t w, uint32_t h, const std::string& fourcc);

std::vector<uint8_t> decode_bc45(const std::vector<uint8_t>& data, size_t off,
                                 uint32_t w, uint32_t h, bool two_channel);

std::vector<uint8_t> dds_decode_rgba(const std::vector<uint8_t>& data, DdsInfo& out);

DdsInfo dds_measure(const std::vector<uint8_t>& data);

enum class BlockForm { None, Bc1, Bc2, Bc3, Bc4, Bc5 };

struct BlockLevel {
    uint32_t width = 0, height = 0;
    size_t offset = 0, bytes = 0;
};

struct BlockPicture {
    BlockForm form = BlockForm::None;
    std::vector<BlockLevel> levels;
    size_t block_bytes() const { return form == BlockForm::Bc1 || form == BlockForm::Bc4 ? 8 : 16; }
};

BlockPicture dds_blocks(const std::vector<uint8_t>& data);
std::vector<uint8_t> decode_level(const std::vector<uint8_t>& data, const BlockPicture& picture, size_t level);
bool widen_bc1(const uint8_t* bc1, size_t bytes, std::vector<uint8_t>& bc3);

}
