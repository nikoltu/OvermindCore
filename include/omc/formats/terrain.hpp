#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "omc/formats/m3.hpp"

namespace omc::core {
struct XmlNode;
}

namespace omc::formats {

struct HeightMap {
    uint32_t version = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t stride = 0;
    size_t data_offset = 32;

    size_t vertex_count() const { return size_t(width) * height; }

    static HeightMap parse(const std::vector<uint8_t>& data);
};

struct TerrainQuantize {
    float quantize_scale = 1.0f / 512.0f;
    float quantize_bias = 0.0f;
    float standard_height = 0.0f;
    bool found = false;
};

TerrainQuantize parse_terrain_quantize(const std::vector<uint8_t>& t3terrain_xml);
TerrainQuantize parse_terrain_quantize(const core::XmlNode& root);

struct TerrainUvTiling {
    float u = 9.0f, v = 9.0f;
    float off_u = 0.0f, off_v = 0.0f;
    bool found = false;
};
TerrainUvTiling parse_terrain_uvtiling(const std::vector<uint8_t>& t3terrain_xml);
TerrainUvTiling parse_terrain_uvtiling(const core::XmlNode& root);

std::string parse_terrain_tileset(const std::vector<uint8_t>& t3terrain_xml);
std::string parse_terrain_tileset(const core::XmlNode& root);

std::vector<std::string> parse_terrain_textures(const std::vector<uint8_t>& t3terrain_xml);
std::vector<std::string> parse_terrain_textures(const core::XmlNode& root);

std::string parse_terrain_cliffset(const std::vector<uint8_t>& t3terrain_xml);
std::string parse_terrain_cliffset(const core::XmlNode& root);

std::vector<std::string> parse_terrain_cliffsets(const std::vector<uint8_t>& t3terrain_xml);
std::vector<std::string> parse_terrain_cliffsets(const core::XmlNode& root);

struct CliffCell {
    uint32_t index = 0;
    uint8_t cid = 0;
    uint8_t cvar = 0;
    uint8_t flag = 0;
};
std::vector<CliffCell> parse_terrain_cliffcells(const std::vector<uint8_t>& t3terrain_xml,
                                                uint32_t& grid_w, uint32_t& grid_h);
std::vector<CliffCell> parse_terrain_cliffcells(const core::XmlNode& root, uint32_t& grid_w, uint32_t& grid_h);

struct RampFrame {
    float ux = 0, uy = 0;
    float rx = 0, ry = 0;
    float cx = 0, cy = 0;
    float w = 0, h = 0;
    bool used() const { return w != 0.0f || h != 0.0f; }
};

struct TerrainRamp {
    uint32_t dir = 0;
    uint32_t hi = 0, lo = 0;
    uint32_t cid = 0;
    RampFrame left_lo, left_hi, right_lo, right_hi, base, mid;
    uint32_t left_lo_var = 0xFFFFFFFFu, left_hi_var = 0xFFFFFFFFu;
    uint32_t right_lo_var = 0xFFFFFFFFu, right_hi_var = 0xFFFFFFFFu;
};

std::vector<TerrainRamp> parse_terrain_ramps(const std::vector<uint8_t>& t3terrain_xml);
std::vector<TerrainRamp> parse_terrain_ramps(const core::XmlNode& root);

Model build_terrain_mesh(const HeightMap& hm, const std::vector<uint8_t>& data,
                         float cell = 1.0f, float quantize_scale = 1.0f / 512.0f,
                         float quantize_bias = 0.0f, uint32_t max_dim = 128);

struct SyncHeightMap {
    uint32_t version = 0;
    uint32_t width = 0, height = 0;
    std::vector<int16_t> height_i16;
    std::vector<uint16_t> level;
    bool empty() const { return width == 0 || height == 0 || height_i16.empty(); }
    float world_at(uint32_t col, uint32_t row) const {
        if (empty()) return 0.0f;
        if (col >= width) col = width - 1;
        if (row >= height) row = height - 1;
        return float(height_i16[size_t(row) * width + col]) / 256.0f;
    }
    static SyncHeightMap parse(const std::vector<uint8_t>& data);
};

struct CellFlags {
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> cells;
    bool empty() const { return width == 0 || height == 0 || cells.empty(); }
    bool blocked(uint32_t x, uint32_t y) const {
        if (empty() || x >= width || y >= height) return false;
        return (cells[size_t(y) * width + x] & 0x01) != 0;
    }
    static CellFlags parse(const std::vector<uint8_t>& data);
};

struct PaintedPathing {
    static constexpr uint32_t kStride = 1024, kRows = 512, kHeader = 16;
    std::vector<uint8_t> cells;
    bool empty() const { return cells.empty(); }
    bool cell_unpathable(uint32_t x, uint32_t y) const {
        if (empty()) return false;
        const uint32_t row0 = 2u * y, col0 = 4u * x;
        if (row0 + 1 >= kRows || col0 + 3 >= kStride) return false;
        for (uint32_t dy = 0; dy < 2; ++dy)
            for (uint32_t dx = 0; dx < 4; ++dx)
                if (cells[size_t(row0 + dy) * kStride + col0 + dx] == 0) return true;
        return false;
    }
    bool cell_pathable(uint32_t x, uint32_t y) const {
        if (empty()) return false;
        const uint32_t row0 = 2u * y, col0 = 4u * x;
        if (row0 + 1 >= kRows || col0 + 3 >= kStride) return false;
        uint32_t open = 0;
        for (uint32_t dy = 0; dy < 2; ++dy)
            for (uint32_t dx = 0; dx < 4; ++dx) {
                const uint8_t mark = cells[size_t(row0 + dy) * kStride + col0 + dx];
                if (mark == 0) return false;
                if (mark == 0x81) ++open;
            }
        return open >= 4;
    }
    static PaintedPathing parse(const std::vector<uint8_t>& data);
};

struct CliffMap;

void graded_cell_corners(const CliffMap& cliff, const std::vector<float>& level_height,
                         const std::vector<uint8_t>* ramp, uint32_t i, uint32_t j, float out[4],
                         const std::vector<float>* relief = nullptr);

float graded_height_at(const CliffMap& cliff, const std::vector<float>& level_height,
                       const std::vector<uint8_t>* ramp, float cx, float cy,
                       const std::vector<float>* relief = nullptr);

Model build_terrain_mesh_stepped(const CliffMap& cliff,
                                 const std::vector<float>& level_height, float cell = 1.0f,
                                 const std::vector<uint8_t>* ramp = nullptr, bool with_walls = true,
                                 const std::vector<float>* relief = nullptr);

struct TextureInfo {
    uint32_t version = 0;
    uint32_t width = 0, height = 0;
    uint32_t field3 = 0;
    std::vector<std::string> layer_names;
    std::vector<uint8_t> slots;
    bool empty() const { return width == 0 || height == 0; }
    static TextureInfo parse(const std::vector<uint8_t>& data);
};

struct CliffMap {
    uint32_t version = 0;
    uint32_t width = 0, height = 0;
    std::vector<uint8_t> levels;
    std::vector<uint16_t> raw;
    bool empty() const { return width == 0 || height == 0 || levels.empty(); }
    static CliffMap parse(const std::vector<uint8_t>& data);
};

struct WaterPlane {
    std::string type;
    float min_x = 0, min_y = 0, max_x = 0, max_y = 0;
    std::array<float, 6> params{};
};

struct WaterMap {
    uint32_t version = 0;
    std::vector<WaterPlane> planes;
    bool empty() const { return planes.empty(); }
    static WaterMap parse(const std::vector<uint8_t>& data);
};

Model build_water_mesh(const WaterMap& water, const std::vector<float>& level, float cell = 1.0f);

struct VertexTint {
    static constexpr std::uint32_t kPlainKind = 1;
    static constexpr int kPlainSide = 5;
    struct Patch {
        std::uint32_t key = 0;
        std::uint32_t kind = 0;
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        std::vector<std::uint8_t> data;
        bool plain() const {
            return kind == kPlainKind && data.size() == std::size_t(kPlainSide * kPlainSide) &&
                   x1 > x0 && y1 > y0;
        }
        std::uint8_t at(int cx, int cy) const {
            if (!plain() || cx < 0 || cy < 0 || cx >= kPlainSide || cy >= kPlainSide) return 255;
            return data[std::size_t(cy) * std::size_t(kPlainSide) + std::size_t(cx)];
        }
    };
    std::uint32_t version = 0;
    std::vector<Patch> patches;
    bool empty() const { return patches.empty(); }
    std::size_t plain_count() const {
        std::size_t n = 0;
        for (const Patch& p : patches) n += p.plain() ? 1u : 0u;
        return n;
    }
    static VertexTint parse(const std::vector<std::uint8_t>& d);
};

struct TextureMask {
    uint32_t version = 0;
    uint32_t mask_w = 0, mask_h = 0;
    std::vector<uint8_t> texels;
    bool empty() const { return mask_w == 0 || mask_h == 0; }
    uint32_t quad_w() const { return mask_w ? (mask_w + 127) / 128 : 0; }
    uint32_t quad_h() const {
        const uint32_t cols = (mask_w / 2 + 31) / 32;
        if (cols == 0) return 0;
        return uint32_t((texels.size() / 8 / 2048) / cols);
    }
    bool planar_ok() const { return mask_w > 0 && quad_w() > 0 && quad_h() > 0; }
    uint8_t layer_weight(uint32_t layer, uint32_t x, uint32_t y) const;
    static TextureMask parse(const std::vector<uint8_t>& data);
};

}
