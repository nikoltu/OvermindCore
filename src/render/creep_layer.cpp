#include "omc/render/creep_layer.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "omc/casc/storage.hpp"
#include "omc/formats/dds.hpp"

namespace omc::render {

void set_model_diffuse(formats::Model& m, const std::string& diffuse_path) {
    m.materials.clear();
    m.material_refs.clear();
    if (diffuse_path.empty()) {
        m.region_material.assign(m.regions.size(), -1);
        return;
    }
    formats::M3Layer layer;
    layer.usage = "Diffuse";
    layer.image_path = diffuse_path;
    formats::M3Material mat;
    mat.name = "terrain";
    mat.layers.push_back(layer);
    m.materials.push_back(mat);
    formats::M3MaterialRef ref;
    ref.type = 1;
    ref.index = 0;
    m.material_refs.push_back(ref);
    m.region_material.assign(m.regions.size(), 0);
}

const std::vector<std::string>& creep_texture_candidates() {
    static const std::vector<std::string> kPaths = {
        "Assets/Textures/creep.dds",
        "Assets/Textures/creepedgenormal.dds",
        "Assets/Textures/creepheight.dds",
        "Assets/Textures/creepnoise.dds",
        "Assets/Textures/creepspecularmask.dds",
        "Assets/Textures/creeptexturedisplacement.dds",
    };
    return kPaths;
}

std::string resolve_creep_diffuse(const casc::Storage& store) {
    static const char* kRoots[] = {"mods/core.sc2mod/base.sc2assets/",
                                   "mods/liberty.sc2mod/base.sc2assets/",
                                   "mods/swarm.sc2mod/base.sc2assets/",
                                   "mods/void.sc2mod/base.sc2assets/", ""};
    const std::string& rel = creep_texture_candidates().front();
    for (const char* root : kRoots) {
        try {
            std::vector<uint8_t> bytes = store.read_by_name(std::string(root) + rel);
            const formats::DdsInfo info = formats::dds_measure(bytes);
            if (info.width && info.height) return rel;
        } catch (const std::exception&) {
        }
    }
    return {};
}

formats::Model build_creep_model(const sim::CreepGrid& grid,
                                 const std::function<float(float, float)>& ground_z,
                                 float z_offset, float uv_tiles_per_cell,
                                 const std::string& diffuse_path, int fringe_cells,
                                 float map_w, float map_h, float uv_angle) {
    const bool map_uv = map_w > 0.0f && map_h > 0.0f;
    const float uvc = std::cos(uv_angle), uvs_ = std::sin(uv_angle);
    formats::Model m;
    const int w = grid.width(), h = grid.height();
    if (w <= 0 || h <= 0) return m;

    const float cell = float(grid.cell_size().to_double());
    const float ox = float(grid.origin_x().to_double());
    const float oy = float(grid.origin_y().to_double());
    if (cell <= 0.0f) return m;

    float zmin = 1e30f, zmax = -1e30f, xmin = 1e30f, xmax = -1e30f, ymin = 1e30f, ymax = -1e30f;
    std::size_t region_first = 0, region_first_index = 0;
    for (int cy = 0; cy < h; ++cy) {
        for (int cx = 0; cx < w; ++cx) {
            bool draw = grid.is_creep_cell(cx, cy);
            for (int dy = -fringe_cells; dy <= fringe_cells && !draw; ++dy)
                for (int dx = -fringe_cells; dx <= fringe_cells && !draw; ++dx)
                    if (cx + dx >= 0 && cy + dy >= 0 && cx + dx < w && cy + dy < h && grid.is_creep_cell(cx + dx, cy + dy)) draw = true;
            if (!draw) continue;
            if (m.positions.size() / 3 - region_first + 4 > 65535) {
                formats::M3Region r;
                r.first_vertex = uint32_t(region_first);
                r.num_vertices = uint32_t(m.positions.size() / 3 - region_first);
                r.first_index = uint32_t(region_first_index);
                r.num_indices = uint32_t(m.indices.size() - region_first_index);
                m.regions.push_back(r);
                region_first = m.positions.size() / 3;
                region_first_index = m.indices.size();
            }
            const float x0 = ox + float(cx) * cell, x1 = x0 + cell;
            const float y0 = oy + float(cy) * cell, y1 = y0 + cell;
            const uint16_t base = uint16_t(m.positions.size() / 3 - region_first);
            const float xs[4] = {x0, x1, x1, x0};
            const float ys[4] = {y0, y0, y1, y1};
            const float us[4] = {0.0f, uv_tiles_per_cell, uv_tiles_per_cell, 0.0f};
            const float vs[4] = {0.0f, 0.0f, uv_tiles_per_cell, uv_tiles_per_cell};
            for (int k = 0; k < 4; ++k) {
                const float z = (ground_z ? ground_z(xs[k], ys[k]) : 0.0f) + z_offset;
                m.positions.push_back(xs[k]);
                m.positions.push_back(ys[k]);
                m.positions.push_back(z);
                if (map_uv) {
                    const float tx = xs[k] / map_w, ty = -ys[k] / map_h;
                    m.uvs.push_back((uvc * tx - uvs_ * ty) * uv_tiles_per_cell);
                    m.uvs.push_back((uvs_ * tx + uvc * ty) * uv_tiles_per_cell);
                } else {
                    m.uvs.push_back(us[k]);
                    m.uvs.push_back(vs[k]);
                }
                zmin = std::min(zmin, z);
                zmax = std::max(zmax, z);
                xmin = std::min(xmin, xs[k]);
                xmax = std::max(xmax, xs[k]);
                ymin = std::min(ymin, ys[k]);
                ymax = std::max(ymax, ys[k]);
            }
            m.indices.push_back(uint16_t(base + 0));
            m.indices.push_back(uint16_t(base + 1));
            m.indices.push_back(uint16_t(base + 2));
            m.indices.push_back(uint16_t(base + 0));
            m.indices.push_back(uint16_t(base + 2));
            m.indices.push_back(uint16_t(base + 3));
        }
    }
    m.vertex_count = uint32_t(m.positions.size() / 3);
    if (m.vertex_count == 0) return m;

    formats::M3Region r;
    r.first_vertex = uint32_t(region_first);
    r.num_vertices = uint32_t(m.vertex_count - region_first);
    r.first_index = uint32_t(region_first_index);
    r.num_indices = uint32_t(m.indices.size() - region_first_index);
    m.regions.push_back(r);

    m.bounds_min[0] = xmin;
    m.bounds_min[1] = ymin;
    m.bounds_min[2] = zmin;
    m.bounds_max[0] = xmax;
    m.bounds_max[1] = ymax;
    m.bounds_max[2] = zmax;

    set_model_diffuse(m, diffuse_path);
    return m;
}

static bool creep_beside(const sim::CreepGrid& grid, int cx, int cy) {
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            if (grid.is_creep_cell(cx + dx, cy + dy)) return true;
    return false;
}

void drape_creep_model(formats::Model& creep, const sim::CreepGrid& grid, const formats::Model& ground, std::uint32_t first_region,
                       float z_offset, float uv_tiles, float map_w, float map_h, float uv_angle) {
    const float cell = float(grid.cell_size().to_double());
    if (creep.vertex_count == 0 || cell <= 0.0f || map_w <= 0.0f || map_h <= 0.0f) return;
    const float ox = float(grid.origin_x().to_double()), oy = float(grid.origin_y().to_double());
    const float uc = std::cos(uv_angle), us = std::sin(uv_angle);
    std::vector<std::int32_t> moved;
    for (std::size_t ri = first_region; ri < ground.regions.size(); ++ri) {
        const formats::M3Region& rg = ground.regions[ri];
        if (std::size_t(rg.first_index) + rg.num_indices > ground.indices.size() ||
            (std::size_t(rg.first_vertex) + rg.num_vertices) * 3 > ground.positions.size()) continue;
        formats::M3Region out;
        out.first_vertex = std::uint32_t(creep.positions.size() / 3);
        out.first_index = std::uint32_t(creep.indices.size());
        moved.assign(rg.num_vertices, -1);
        std::uint32_t count = 0;
        for (std::uint32_t t = 0; t + 2 < rg.num_indices; t += 3) {
            const auto* tri = &ground.indices[std::size_t(rg.first_index) + t];
            if (tri[0] >= rg.num_vertices || tri[1] >= rg.num_vertices || tri[2] >= rg.num_vertices) continue;
            float mx = 0.0f, my = 0.0f;
            for (int k = 0; k < 3; ++k) {
                mx += ground.positions[(std::size_t(rg.first_vertex) + tri[k]) * 3] / 3.0f;
                my += ground.positions[(std::size_t(rg.first_vertex) + tri[k]) * 3 + 1] / 3.0f;
            }
            if (!creep_beside(grid, int(std::floor((mx - ox) / cell)), int(std::floor((my - oy) / cell)))) continue;
            const float* a = &ground.positions[(std::size_t(rg.first_vertex) + tri[0]) * 3];
            const float* b = &ground.positions[(std::size_t(rg.first_vertex) + tri[1]) * 3];
            const float* c = &ground.positions[(std::size_t(rg.first_vertex) + tri[2]) * 3];
            const bool turned = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) < 0.0f;
            for (const int k : {0, turned ? 2 : 1, turned ? 1 : 2}) {
                std::int32_t& to = moved[tri[k]];
                if (to < 0) {
                    to = std::int32_t(count++);
                    const float* p = &ground.positions[(std::size_t(rg.first_vertex) + tri[k]) * 3];
                    const float z = p[2] + z_offset, tx = p[0] / map_w, ty = -p[1] / map_h;
                    creep.positions.insert(creep.positions.end(), {p[0], p[1], z});
                    creep.uvs.push_back((uc * tx - us * ty) * uv_tiles);
                    creep.uvs.push_back((us * tx + uc * ty) * uv_tiles);
                    for (int axis = 0; axis < 3; ++axis) {
                        const float v = axis == 2 ? z : p[axis];
                        creep.bounds_min[axis] = std::min(creep.bounds_min[axis], v);
                        creep.bounds_max[axis] = std::max(creep.bounds_max[axis], v);
                    }
                }
                creep.indices.push_back(std::uint16_t(to));
            }
        }
        if (count == 0) continue;
        out.num_vertices = count;
        out.num_indices = std::uint32_t(creep.indices.size()) - out.first_index;
        creep.regions.push_back(out);
        creep.region_material.push_back(creep.region_material.empty() ? -1 : creep.region_material.front());
    }
    creep.vertex_count = std::uint32_t(creep.positions.size() / 3);
}

std::vector<std::uint8_t> creep_model_cells(const formats::Model& model,
                                            const sim::CreepGrid& grid) {
    std::vector<std::uint8_t> out;
    const int w = grid.width(), h = grid.height();
    if (w <= 0 || h <= 0) return out;
    out.assign(std::size_t(w) * h, 0);
    for (const formats::M3Region& reg : model.regions)
    for (std::size_t i = reg.first_index; i + 5 < std::size_t(reg.first_index) + reg.num_indices && i + 5 < model.indices.size(); i += 6) {
        const std::size_t a = std::size_t(model.indices[i]) + reg.first_vertex, c = std::size_t(model.indices[i + 2]) + reg.first_vertex;
        if (std::size_t(a) * 3 + 2 >= model.positions.size()) continue;
        if (std::size_t(c) * 3 + 2 >= model.positions.size()) continue;
        const float mx = (model.positions[std::size_t(a) * 3] +
                          model.positions[std::size_t(c) * 3]) *
                         0.5f;
        const float my = (model.positions[std::size_t(a) * 3 + 1] +
                          model.positions[std::size_t(c) * 3 + 1]) *
                         0.5f;
        int cx = 0, cy = 0;
        grid.to_cell(sim::Fixed::from_double(mx), sim::Fixed::from_double(my), cx, cy);
        if (!grid.in_bounds(cx, cy)) continue;
        out[std::size_t(cy) * w + cx] = 1;
    }
    return out;
}

std::vector<std::uint8_t> creep_grid_cells(const sim::CreepGrid& grid) {
    std::vector<std::uint8_t> out;
    const int w = grid.width(), h = grid.height();
    if (w <= 0 || h <= 0) return out;
    out.assign(std::size_t(w) * h, 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            out[std::size_t(y) * w + x] = grid.is_creep_cell(x, y) ? 1 : 0;
    return out;
}

}
