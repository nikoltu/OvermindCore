#include "omc/formats/map_archive.hpp"

#include <cstdint>
#include <cstdlib>
#include <vector>

#include "omc/core/xml.hpp"

namespace omc::formats {

void describe_terrain(const std::vector<std::uint8_t>& tx, LoadedMap& out, TerrainQuantize& q) {
    const auto fill = [&](const auto& doc) {
        q = parse_terrain_quantize(doc);
        out.tileset = parse_terrain_tileset(doc);
        out.cliff_set = parse_terrain_cliffset(doc);
        out.cliff_sets = parse_terrain_cliffsets(doc);
        out.cliff_cells = parse_terrain_cliffcells(doc, out.cliff_grid_w, out.cliff_grid_h);
        out.ramps = parse_terrain_ramps(doc);
        out.tileset_textures = parse_terrain_textures(doc);
        out.uv_tiling = parse_terrain_uvtiling(doc);
    };
    if (std::getenv("OMC_TERRAIN_XML_OLD")) fill(tx);
    else fill(core::xml_parse(tx));
}

}
