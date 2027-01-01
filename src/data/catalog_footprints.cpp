#include "omc/data/catalog.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace omc::data {

bool Catalog::mover_placement_bit(const std::string& mover_id, const char* slot, const char* bit) const {
    bool on = false;
    for (const core::XmlNode& n : resolved("CMover", mover_id)) {
        if (n.name != "PlacementArray" || n.attr_or("index", "") != slot) continue;
        for (const core::XmlNode& b : n.children)
            if (b.name == "Bits" && b.attr_or("index", "") == bit) on = b.attr_or("value", "1") != "0";
    }
    return on;
}

std::optional<PlacedObstacleSpec> Catalog::placed_obstacle_spec(const std::string& abil_id) const {
    std::string placed;
    for (const core::XmlNode& n : resolved("CAbil", abil_id))
        if (n.name == "PlaceUnit") {
            const std::string v = n.attr_or("value", "");
            if (!v.empty()) placed = v;
        }
    if (placed.empty()) return std::nullopt;
    auto flag_set = [&](const char* name) {
        bool on = false;
        for (const core::XmlNode& n : resolved("CUnit", placed))
            if (n.name == "FlagArray" && n.attr_or("index", "") == name)
                on = n.attr_or("value", "") == "1";
        return on;
    };
    if (!flag_set("Unselectable") || !flag_set("Untargetable") || !flag_set("Uncommandable"))
        return std::nullopt;
    bool ground = false;
    for (const core::XmlNode& n : resolved("CUnit", placed))
        if (n.name == "PlaneArray" && n.attr_or("index", "") == "Ground")
            ground = n.attr_or("value", "") == "1";
    if (!ground) return std::nullopt;

    PlacedObstacleSpec sp;
    sp.unit = placed;
    sp.radius = scalar_num("CUnit", placed, "Radius").value_or(0.0);
    static const bool kNameOld = std::getenv("OMC_OBSTACLE_LIFE_OLD") != nullptr;
    const std::string made_by = kNameOld ? std::string() : cabil_effect_link(abil_id);
    if (auto cu = effect_create_unit(made_by.empty() ? abil_id : made_by)) {
        if (!cu->spawn_effect.empty())
            if (auto beh = scalar("CEffect", cu->spawn_effect, "Behavior"))
                sp.duration = scalar_num("CBehavior", *beh, "Duration").value_or(0.0);
    }
    for (const core::XmlNode& c : resolved("CAbil", abil_id)) {
        if (c.name != "Cost") continue;
        for (const core::XmlNode& g : c.children)
            if (g.name == "Vital" && g.attr_or("index", "") == "Energy") {
                const std::string v = g.attr_or("value", "");
                if (!v.empty()) sp.energy = std::atof(v.c_str());
            }
    }
    return sp;
}

int Catalog::footprint_place_cells(const std::string& footprint_id) const {
    return int(footprint_place_offsets(footprint_id).size());
}

double Catalog::footprint_place_radius(const std::string& fp_id) const {
    double best = 0;
    for (const auto& [dx, dy] : footprint_place_offsets(fp_id)) best = std::max(best, std::sqrt(double(dx * dx + dy * dy)));
    return best;
}

double Catalog::creep_source_radius(const std::string& unit_id) const {
    double best = 0;
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorCreepSource") continue;
        if (auto fp = scalar("CBehavior", beh, "Grown")) {
            const double r = footprint_place_radius(*fp);
            if (r > best) best = r;
        }
    }
    return best;
}

std::string Catalog::creep_source_footprint(const std::string& unit_id, const char* field) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        const Entry* e = beh.empty() ? nullptr : find("CBehavior", beh);
        if (e && e->tag == "CBehaviorCreepSource") return scalar("CBehavior", beh, field).value_or("");
    }
    return {};
}

std::string Catalog::unit_toggled_creep_source(const std::string& unit_id) const {
    for (const std::string& ab : array_links("CUnit", unit_id, "AbilArray"))
        for (const std::string& beh : array_links("CAbil", ab, "BehaviorArray")) {
            if (beh.empty()) continue;
            const Entry* e = find("CBehavior", beh);
            if (e && e->tag == "CBehaviorCreepSource") return beh;
        }
    return {};
}

double Catalog::toggled_creep_radius(const std::string& unit_id) const {
    const std::string beh = unit_toggled_creep_source(unit_id);
    if (beh.empty()) return 0;
    auto fp = scalar("CBehavior", beh, "Grown");
    return fp ? footprint_place_radius(*fp) : 0;
}

double Catalog::toggled_creep_period(const std::string& unit_id) const {
    const std::string beh = unit_toggled_creep_source(unit_id);
    if (beh.empty()) return 0;
    return scalar_num("CBehavior", beh, "Period").value_or(0.0);
}

std::vector<std::pair<int, int>> Catalog::toggled_creep_footprint_offsets(const std::string& unit_id) const {
    const std::string beh = unit_toggled_creep_source(unit_id);
    if (beh.empty()) return {};
    auto fp = scalar("CBehavior", beh, "Grown");
    return fp ? footprint_place_offsets(*fp) : std::vector<std::pair<int, int>>{};
}

std::vector<std::pair<int, int>> Catalog::footprint_place_offsets(const std::string& fp_id) const {
    std::vector<std::pair<int, int>> result;
    for (const core::XmlNode& layer : resolved("CFootprint", fp_id)) {
        if (layer.name != "Layers" || layer.attr_or("index", "") != "Place") continue;
        const std::string* area = layer.attr("Area");
        int minx = 0, miny = 0, maxx = 0, maxy = 0;
        if (!area || std::sscanf(area->c_str(), "%d,%d,%d,%d", &minx, &miny, &maxx, &maxy) != 4)
            continue;
        std::vector<std::pair<int, int>> cells;
        int seq = 0;
        for (const core::XmlNode& row : layer.children) {
            if (row.name != "Rows") continue;
            const std::string* v = row.attr("value");
            const std::string& bits = v ? *v : row.text;
            const std::string* ri = row.attr("index");
            const int r = ri ? std::atoi(ri->c_str()) : seq;
            for (std::size_t col = 0; col < bits.size(); ++col) {
                const char ch = bits[col];
                if (ch == '.' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') continue;
                cells.emplace_back(minx + int(col), footprint_row_y(miny, maxy, r));
            }
            ++seq;
        }
        result = std::move(cells);
    }
    return result;
}

std::vector<std::pair<int, int>> Catalog::creep_source_footprint_offsets(const std::string& unit_id) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorCreepSource") continue;
        if (auto fp = scalar("CBehavior", beh, "Grown")) {
            auto cells = footprint_place_offsets(*fp);
            if (!cells.empty()) return cells;
        }
    }
    return {};
}

std::vector<std::pair<int, int>> Catalog::unit_pathing_footprint_offsets(const std::string& unit_id) const {
    auto fp = scalar("CUnit", unit_id, "Footprint");
    if (!fp) return {};
    return pathing_footprint_offsets(*fp);
}

std::vector<std::pair<int, int>> Catalog::doodad_pathing_footprint_offsets(const std::string& doodad_type) const {
    auto fp = scalar("CActorDoodad", doodad_type, "Footprint");
    if (!fp) return {};
    if (footprint_has_layer(*fp, "Pathing")) return pathing_footprint_offsets(*fp, "Pathing");
    return pathing_footprint_offsets(*fp);
}

bool Catalog::footprint_has_layer(const std::string& fp_id, const char* layer_name) const {
    for (const core::XmlNode& L : resolved("CFootprint", fp_id))
        if (L.name == "Layers" && L.attr_or("index", "") == layer_name) return true;
    return false;
}

std::vector<std::vector<std::pair<double, double>>> Catalog::footprint_shape_rings(
    const std::string& fp_id, std::vector<int>* border_weights_out,
    double* shape_radius_out) const {
    if (border_weights_out) border_weights_out->clear();
    if (shape_radius_out) *shape_radius_out = 0;
    std::vector<std::pair<double, double>> verts;
    std::string borders;
    for (const core::XmlNode& n : resolved("CFootprint", fp_id)) {
        if (n.name != "Shape") continue;
        for (const core::XmlNode& c : n.children) {
            const std::string* v = c.attr("value");
            const std::string& s = v ? *v : c.text;
            if (s.empty()) continue;
            if (c.name == "Radius") {
                if (shape_radius_out) *shape_radius_out = std::strtod(s.c_str(), nullptr);
            } else if (c.name == "Offsets") {
                std::vector<std::pair<double, double>> vs;
                const char* p = s.c_str();
                while (*p) {
                    char* end = nullptr;
                    const double x = std::strtod(p, &end);
                    if (end == p) break;
                    p = end;
                    while (*p == ',' || *p == ' ') ++p;
                    const double y = std::strtod(p, &end);
                    if (end == p) break;
                    p = end;
                    vs.emplace_back(x, y);
                    while (*p == ';' || *p == ' ') ++p;
                }
                if (!vs.empty()) verts = std::move(vs);
            } else if (c.name == "Borders") {
                borders = s;
            }
        }
    }
    std::vector<int> next(verts.size(), -1);
    if (!borders.empty()) {
        const char* p = borders.c_str();
        while (*p) {
            char* end = nullptr;
            const long a = std::strtol(p, &end, 10);
            if (end == p) break;
            p = end;
            while (*p == ',' || *p == ' ') ++p;
            const long b = std::strtol(p, &end, 10);
            if (end == p) break;
            p = end;
            while (*p == ',' || *p == ' ') ++p;
            const long w = std::strtol(p, &end, 10);
            if (end != p) {
                p = end;
                if (border_weights_out) border_weights_out->push_back(int(w));
            }
            while (*p && *p != ';') ++p;
            while (*p == ';' || *p == ' ') ++p;
            if (a >= 0 && a < long(verts.size()) && b >= 0 && b < long(verts.size()))
                next[std::size_t(a)] = int(b);
        }
    }
    if (verts.size() < 3) return {};
    std::vector<std::vector<std::pair<double, double>>> rings;
    const bool have_edges =
        std::find_if(next.begin(), next.end(), [](int n) { return n >= 0; }) != next.end();
    if (!have_edges) {
        rings.push_back(verts);
        return rings;
    }
    std::vector<char> seen(verts.size(), 0);
    for (std::size_t start = 0; start < verts.size(); ++start) {
        if (seen[start] || next[start] < 0) continue;
        std::vector<std::pair<double, double>> ring;
        std::size_t cur = start;
        for (std::size_t guard = 0; guard <= verts.size(); ++guard) {
            if (seen[cur]) break;
            seen[cur] = 1;
            ring.push_back(verts[cur]);
            const int nx = next[cur];
            if (nx < 0) break;
            cur = std::size_t(nx);
        }
        if (ring.size() >= 3) rings.push_back(std::move(ring));
    }
    return rings;
}

std::vector<std::pair<double, double>> Catalog::unit_board_ring(const std::string& unit_id) const {
    static const bool kBoardRingOld = std::getenv("OMC_BOARD_RING_OLD") != nullptr;
    const std::optional<std::string> fp = scalar("CUnit", unit_id, "Footprint");
    if (kBoardRingOld || !fp || fp->empty() || transport_ability(unit_id).empty()) return {};
    auto rings = footprint_shape_rings(*fp);
    if (rings.size() != 1) return {};
    return std::move(rings[0]);
}

double Catalog::footprint_shape_radius(const std::string& fp_id) const {
    double r = 0;
    footprint_shape_rings(fp_id, nullptr, &r);
    return r;
}

double Catalog::footprint_corner_cut(const std::string& fp_id) const {
    const auto rings = footprint_shape_rings(fp_id);
    if (rings.size() != 1) return 0;
    const std::vector<std::pair<int, int>> cells = pathing_footprint_offsets(fp_id);
    if (cells.empty()) return 0;
    int cminx = cells[0].first, cmaxx = cminx, cminy = cells[0].second, cmaxy = cminy;
    for (const auto& c : cells) {
        cminx = std::min(cminx, c.first);
        cmaxx = std::max(cmaxx, c.first);
        cminy = std::min(cminy, c.second);
        cmaxy = std::max(cmaxy, c.second);
    }
    if (cells.size() != std::size_t((cmaxx - cminx + 1) * (cmaxy - cminy + 1))) return 0;
    const auto& ring = rings[0];
    double minx = 1e30, miny = 1e30, maxx = -1e30, maxy = -1e30;
    for (const auto& v : ring) {
        minx = std::min(minx, v.first);
        maxx = std::max(maxx, v.first);
        miny = std::min(miny, v.second);
        maxy = std::max(maxy, v.second);
    }
    if (std::fabs((maxx - minx) - double(cmaxx - cminx + 1)) > 1e-6 ||
        std::fabs((maxy - miny) - double(cmaxy - cminy + 1)) > 1e-6)
        return 0;
    double cut = -1;
    for (int sx = -1; sx <= 1; sx += 2)
        for (int sy = -1; sy <= 1; sy += 2) {
            const double X = sx > 0 ? maxx : minx, Y = sy > 0 ? maxy : miny;
            double along_x = -1e30, along_y = -1e30;
            for (const auto& v : ring) {
                if (std::fabs(v.second - Y) < 1e-6) along_x = std::max(along_x, double(sx) * v.first);
                if (std::fabs(v.first - X) < 1e-6) along_y = std::max(along_y, double(sy) * v.second);
            }
            const double cx = double(sx) * X - along_x, cy = double(sy) * Y - along_y;
            static const bool kWideCutOld = std::getenv("OMC_WALL_WIDE_CUT_OLD") != nullptr;
            const double cut_max = kWideCutOld ? 0.5 : 2.0;
            if (std::fabs(cx - cy) > 1e-6 || cx <= 1e-6 || cx > cut_max + 1e-6) return 0;
            if (cut >= 0 && std::fabs(cut - cx) > 1e-6) return 0;
            cut = cx;
        }
    return cut > 0 ? cut : 0;
}

double Catalog::footprint_inset(const std::string& fp_id) const {
    const auto rings = footprint_shape_rings(fp_id);
    const std::vector<std::pair<int, int>> cells = pathing_footprint_offsets(fp_id);
    if (rings.size() != 1 || rings[0].size() < 3 || cells.empty()) return 0;
    int x0 = cells[0].first, x1 = x0, y0 = cells[0].second, y1 = y0;
    for (const auto& [x, y] : cells) {
        x0 = std::min(x0, x);
        x1 = std::max(x1, x);
        y0 = std::min(y0, y);
        y1 = std::max(y1, y);
    }
    const double hx = 0.5 * double(x1 - x0 + 1), hy = 0.5 * double(y1 - y0 + 1);
    if (cells.size() != std::size_t((x1 - x0 + 1) * (y1 - y0 + 1))) return 0;
    double room = 0.9375;
    for (const auto& v : rings[0]) room = std::min({room, hx - std::fabs(v.first), hy - std::fabs(v.second)});
    return std::max(room, 0.0);
}

std::vector<std::uint32_t> Catalog::footprint_corner_cuts4(const std::string& fp_id) const {
    const auto rings = footprint_shape_rings(fp_id);
    if (rings.size() != 1 || rings[0].size() < 3) return {};
    const std::vector<std::pair<int, int>> cells = pathing_footprint_offsets(fp_id);
    if (cells.empty()) return {};
    int cminx = cells[0].first, cmaxx = cminx, cminy = cells[0].second, cmaxy = cminy;
    for (const auto& c : cells) {
        cminx = std::min(cminx, c.first);
        cmaxx = std::max(cmaxx, c.first);
        cminy = std::min(cminy, c.second);
        cmaxy = std::max(cmaxy, c.second);
    }
    const double ox = -0.5 * double(cminx + cmaxx + 1), oy = -0.5 * double(cminy + cmaxy + 1);
    std::vector<std::uint32_t> out;
    out.reserve(cells.size());
    bool any = false;
    for (const auto& c : cells) {
        std::uint32_t packed = 0;
        for (int k = 0; k < 4; ++k) {
            const bool right = (k & 1) != 0, top = (k & 2) != 0;
            const double kx = double(c.first) + ox + (right ? 1.0 : 0.0), ky = double(c.second) + oy + (top ? 1.0 : 0.0);
            const double sx = right ? -1.0 : 1.0, sy = top ? -1.0 : 1.0;
            double d = 1e30;
            for (const auto& v : rings[0]) d = std::min(d, sx * (v.first - kx) + sy * (v.second - ky));
            if (d <= 1e-6) continue;
            long q = std::lround(d * 16.0);
            if (q > 255) q = 255;
            if (q <= 0) continue;
            packed |= std::uint32_t(q) << (8 * k);
            any = true;
        }
        out.push_back(packed);
    }
    if (!any) return {};
    return out;
}

double Catalog::unit_body_radius(const std::string& unit_id, double authored_radius) const {
    const std::optional<std::string> fp = scalar("CUnit", unit_id, "Footprint");
    if (!fp) return authored_radius;
    const double contour = footprint_shape_radius(*fp);
    if (contour <= 0) return authored_radius;
    const double quantised = std::ceil(contour * 16.0 - 1e-9) / 16.0;
    return quantised > authored_radius ? quantised : authored_radius;
}

int Catalog::footprint_min_border_weight(const std::string& fp_id) const {
    std::vector<int> w;
    footprint_shape_rings(fp_id, &w);
    if (w.empty()) return -1;
    return *std::min_element(w.begin(), w.end());
}

bool Catalog::unit_placement_grid_phase(const std::string& unit_id, double& fx, double& fy) const {
    const auto fp = scalar("CUnit", unit_id, "PlacementFootprint");
    if (!fp || fp->empty()) return false;
    double rx = 0.5, ry = 0.5;
    footprint_grid_phase(*fp, 0.0, 0.0, 0.0, 0.0, rx, ry);
    auto to_world = [](double f) {
        const double w = 0.5 - f;
        return w - std::floor(w);
    };
    fx = to_world(rx);
    fy = to_world(ry);
    return true;
}

void Catalog::footprint_grid_phase(const std::string& fp_id, double minx, double miny, double maxx,
                          double maxy, double& fx, double& fy) const {
    auto wrap = [](double f) {
        f -= std::floor(f);
        return f;
    };
    for (const char* layer_name : {"Place", "Pathing", "Check"}) {
        bool have = false, have_area = false;
        int bx = 0, by = 0, maxcols = 0, nrows = 0;
        for (const core::XmlNode& layer : resolved("CFootprint", fp_id)) {
            if (layer.name != "Layers" || layer.attr_or("index", "") != layer_name) continue;
            int seq = 0, maxrow = -1;
            for (const core::XmlNode& row : layer.children) {
                if (row.name != "Rows") continue;
                const std::string* v = row.attr("value");
                const std::string& bits = v ? *v : row.text;
                if (int(bits.size()) > maxcols) maxcols = int(bits.size());
                const std::string* ri = row.attr("index");
                const int r = ri ? std::atoi(ri->c_str()) : seq;
                if (r > maxrow) maxrow = r;
                ++seq;
            }
            if (seq == 0) continue;
            have = true;
            if (maxrow + 1 > nrows) nrows = maxrow + 1;
            int ax, ay, aw, ah;
            const std::string* area = layer.attr("Area");
            if (!have_area && area &&
                std::sscanf(area->c_str(), "%d,%d,%d,%d", &ax, &ay, &aw, &ah) == 4) {
                have_area = true;
                bx = ax;
                by = ay;
            }
        }
        if (!have || maxcols == 0) continue;
        if (!have_area) {
            bx = -(maxcols / 2);
            by = -(nrows / 2);
        }
        fx = wrap(0.5 - double(bx) - double(maxcols) / 2.0);
        fy = wrap(0.5 - double(by) - double(nrows) / 2.0);
        return;
    }
    auto bbox_phase = [&](double m) {
        const double fr = m - std::floor(m);
        return std::fabs(fr - 0.5) < 1e-6 ? 0.0 : 0.5;
    };
    (void)maxx;
    (void)maxy;
    fx = bbox_phase(minx);
    fy = bbox_phase(miny);
}

std::vector<std::pair<int, int>> Catalog::footprint_shape_offsets(const std::string& fp_id) const {
    const auto rings = footprint_shape_rings(fp_id);
    if (rings.empty()) return {};
    double minx = 1e30, miny = 1e30, maxx = -1e30, maxy = -1e30;
    for (const auto& ring : rings)
        for (const auto& v : ring) {
            minx = std::min(minx, v.first);
            maxx = std::max(maxx, v.first);
            miny = std::min(miny, v.second);
            maxy = std::max(maxy, v.second);
        }
    double fx = 0.5, fy = 0.5;
    footprint_grid_phase(fp_id, minx, miny, maxx, maxy, fx, fy);
    auto inside = [&](double px, double py) {
        bool in = false;
        for (const auto& ring : rings)
            for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
                const double xi = ring[i].first, yi = ring[i].second;
                const double xj = ring[j].first, yj = ring[j].second;
                const double cross = (xj - xi) * (py - yi) - (yj - yi) * (px - xi);
                if (std::fabs(cross) < 1e-9 && px >= std::min(xi, xj) - 1e-9 &&
                    px <= std::max(xi, xj) + 1e-9 && py >= std::min(yi, yj) - 1e-9 &&
                    py <= std::max(yi, yj) + 1e-9)
                    return true;
                if ((yi > py) != (yj > py) && px < (xj - xi) * (py - yi) / (yj - yi) + xi) in = !in;
            }
        return in;
    };
    std::vector<std::pair<int, int>> cells;
    const int y0 = int(std::floor(miny - fy)), y1 = int(std::ceil(maxy - fy));
    const int x0 = int(std::floor(minx - fx)), x1 = int(std::ceil(maxx - fx));
    for (int dy = y0; dy <= y1; ++dy)
        for (int dx = x0; dx <= x1; ++dx)
            if (inside(double(dx) + fx, double(dy) + fy)) cells.emplace_back(dx, dy);

    return cells;
}

bool Catalog::footprint_shape_bitmap_disjoint(const std::string& fp_id) const {
    const std::vector<std::pair<int, int>> poly = footprint_shape_offsets(fp_id);
    const std::vector<std::pair<int, int>> bmp = pathing_footprint_offsets(fp_id);
    if (poly.empty() || bmp.empty()) return false;
    for (const std::pair<int, int>& c : poly)
        if (std::find(bmp.begin(), bmp.end(), c) != bmp.end()) return false;
    return true;
}

std::vector<std::pair<int, int>> Catalog::footprint_shape_occupancy(const std::string& fp_id) const {
    const std::vector<std::pair<int, int>> poly = footprint_shape_offsets(fp_id);
    const std::vector<std::pair<int, int>> bmp = pathing_footprint_offsets(fp_id);
    if (bmp.empty() || poly.empty()) return poly;
    std::vector<std::pair<int, int>> clamped;
    clamped.reserve(poly.size());
    for (const std::pair<int, int>& c : poly)
        if (std::find(bmp.begin(), bmp.end(), c) != bmp.end()) clamped.push_back(c);
    if (clamped.empty()) return bmp;
    return clamped;
}

std::vector<std::pair<int, int>> Catalog::doodad_shape_footprint_offsets(
    const std::string& doodad_type) const {
    auto fp = scalar("CActorDoodad", doodad_type, "Footprint");
    if (!fp) return {};
    return footprint_body_offsets(*fp,  false);
}

std::vector<std::pair<int, int>> Catalog::doodad_nav_footprint_offsets(const std::string& doodad_type) const {
    auto fp = scalar("CActorDoodad", doodad_type, "Footprint");
    if (!fp) return {};
    return footprint_body_offsets(*fp,  true);
}

std::vector<std::pair<int, int>> Catalog::footprint_body_offsets(const std::string& fp_id, bool nav) const {
    if (footprint_has_layer(fp_id, "Pathing")) return pathing_footprint_offsets(fp_id, "Pathing");
    if (footprint_has_shape(fp_id))
        return nav ? footprint_shape_offsets(fp_id) : footprint_shape_occupancy(fp_id);
    return pathing_footprint_offsets(fp_id);
}

std::vector<std::pair<int, int>> Catalog::unit_shape_footprint_offsets(const std::string& unit_id) const {
    auto fp = scalar("CUnit", unit_id, "Footprint");
    if (!fp) return {};
    if (footprint_min_border_weight(*fp) == 1) return {};
    return footprint_body_offsets(*fp,  false);
}

std::vector<std::pair<int, int>> Catalog::unit_nav_footprint_offsets(const std::string& unit_id) const {
    auto fp = scalar("CUnit", unit_id, "Footprint");
    if (!fp) return {};
    if (footprint_min_border_weight(*fp) == 1) return {};
    return footprint_body_offsets(*fp,  true);
}

std::vector<std::pair<int, int>> Catalog::pathing_footprint_offsets(const std::string& footprint_id,
                                                          const char* layer_name,
                                                          bool include_aux,
                                                          const std::string* only_chars) const {
    const std::string* fp = &footprint_id;
    std::vector<std::pair<int, int>> result;
    auto has = [&](int x, int y) {
        for (const auto& c : result)
            if (c.first == x && c.second == y) return true;
        return false;
    };
    std::string aux;
    for (const core::XmlNode& layer : resolved("CFootprint", *fp)) {
        if (layer.name != "Layers" || layer.attr_or("index", "") != layer_name) continue;
        for (const core::XmlNode& s : layer.children)
            if (s.name == "Sets")
                if (const std::string* c = s.attr("Character"); c && !c->empty())
                    if (aux.find((*c)[0]) == std::string::npos) aux.push_back((*c)[0]);
    }
    for (const core::XmlNode& layer : resolved("CFootprint", *fp)) {
        if (layer.name != "Layers" || layer.attr_or("index", "") != layer_name) continue;
        std::vector<std::pair<std::string, int>> rows;
        int seq = 0, maxcols = 0;
        for (const core::XmlNode& row : layer.children) {
            if (row.name != "Rows") continue;
            const std::string* v = row.attr("value");
            const std::string& bits = v ? *v : row.text;
            const std::string* ri = row.attr("index");
            const int r = ri ? std::atoi(ri->c_str()) : seq;
            rows.emplace_back(bits, r);
            if (int(bits.size()) > maxcols) maxcols = int(bits.size());
            ++seq;
        }
        if (rows.empty()) continue;
        int minx, miny, maxy, mx, my, mw, mh;
        const std::string* area = layer.attr("Area");
        if (area && std::sscanf(area->c_str(), "%d,%d,%d,%d", &mx, &my, &mw, &mh) == 4) {
            minx = mx;
            miny = my;
            maxy = mh;
        } else {
            minx = -(maxcols / 2);
            miny = -(seq / 2);
            maxy = miny + seq;
        }
        for (const auto& [bits, r] : rows)
            for (std::size_t col = 0; col < bits.size(); ++col) {
                const char ch = bits[col];
                if (ch == '.' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') continue;
                if (only_chars ? only_chars->find(ch) == std::string::npos
                               : (!include_aux && aux.find(ch) != std::string::npos))
                    continue;
                const int x = minx + int(col), y = footprint_row_y(miny, maxy, r);
                if (!has(x, y)) result.emplace_back(x, y);
            }
    }
    return result;
}

bool Catalog::footprint_layer_flag(const std::string& footprint_id, const char* layer_name, const char* sign,
                          const char* flag) const {
    bool on = false;
    for (const core::XmlNode& layer : resolved("CFootprint", footprint_id)) {
        if (layer.name != "Layers" || layer.attr_or("index", "") != layer_name) continue;
        for (const core::XmlNode& set : layer.children) {
            if (set.name != "Sets") continue;
            for (const core::XmlNode& n : set.children)
                if (n.name == sign && n.attr_or("index", "") == flag) on = n.attr_or("value", "1") != "0";
        }
    }
    return on;
}

std::vector<std::pair<int, int>> Catalog::near_resources_offsets(const std::string& unit_id) const {
    auto fp = scalar("CUnit", unit_id, "Footprint");
    if (!fp || fp->empty() || !footprint_layer_flag(*fp, "Place", "Positive", "NearResources")) return {};
    return pathing_footprint_offsets(*fp, "Place",  true);
}

std::vector<std::pair<int, int>> Catalog::near_resources_check_offsets(const std::string& unit_id) const {
    auto fp = scalar("CUnit", unit_id, "PlacementFootprint");
    if (!fp || fp->empty() || !footprint_layer_flag(*fp, "Check", "Negative", "NearResources")) return {};
    return pathing_footprint_offsets(*fp, "Check",  true);
}

bool Catalog::requires_creep(const std::string& unit_id) const {
    auto fp = scalar("CUnit", unit_id, "PlacementFootprint");
    if (!fp || fp->empty()) return false;
    bool result = false;
    for (const core::XmlNode& layer : resolved("CFootprint", *fp)) {
        if (layer.name != "Layers" || layer.attr_or("index", "") != "Check") continue;
        bool creep_here = false;
        std::function<void(const core::XmlNode&)> visit = [&](const core::XmlNode& n) {
            if (n.name == "Positive") {
                const std::string* idx = n.attr("index");
                const std::string* val = n.attr("value");
                if (idx && *idx == "Creep" && (!val || *val != "0")) creep_here = true;
            }
            for (const core::XmlNode& c : n.children) visit(c);
        };
        for (const core::XmlNode& c : layer.children) visit(c);
        result = creep_here;
    }
    return result;
}

std::vector<std::pair<int, int>> Catalog::creep_check_offsets(const std::string& unit_id) const {
    if (!requires_creep(unit_id)) return {};
    auto fp = scalar("CUnit", unit_id, "PlacementFootprint");
    if (!fp || fp->empty()) return {};
    return pathing_footprint_offsets(*fp, "Check");
}

std::string Catalog::footprint_set_chars(const std::string& footprint_id, const char* layer_name, const char* sign,
                                const char* flag) const {
    std::vector<std::pair<std::string, bool>> sets;
    auto apply = [&](const core::XmlNode& layer) {
        if (layer.name != "Layers" || layer.attr_or("index", "") != layer_name) return;
        for (const core::XmlNode& s : layer.children) {
            if (s.name != "Sets") continue;
            const std::string* si = s.attr("index");
            const std::size_t k = si ? std::size_t(std::max(0, std::atoi(si->c_str()))) : sets.size();
            if (k >= sets.size()) sets.resize(k + 1);
            if (const std::string* c = s.attr("Character")) sets[k].first = *c;
            for (const core::XmlNode& n : s.children)
                if (n.name == sign && n.attr_or("index", "") == flag) sets[k].second = n.attr_or("value", "1") != "0";
        }
    };
    if (const std::vector<core::XmlNode>* d = tag_default_indexed_nodes("CFootprint"))
        for (const core::XmlNode& layer : *d) apply(layer);
    for (const core::XmlNode& layer : resolved("CFootprint", footprint_id)) apply(layer);
    std::string chars;
    for (const auto& [c, on] : sets)
        if (on && !c.empty() && chars.find(c[0]) == std::string::npos) chars.push_back(c[0]);
    return chars;
}

std::vector<std::pair<int, int>> Catalog::creep_forbidden_offsets(const std::string& unit_id) const {
    auto fp = scalar("CUnit", unit_id, "PlacementFootprint");
    if (!fp || fp->empty() || !find("CFootprint", *fp)) return {};
    const std::string chars = footprint_set_chars(*fp, "Check", "Negative", "Creep");
    if (chars.empty()) return {};
    return pathing_footprint_offsets(*fp, "Check", true, &chars);
}

std::vector<std::pair<int, int>> Catalog::placement_nospawn_offsets(const std::string& unit_id) const {
    auto fp = scalar("CUnit", unit_id, "PlacementFootprint");
    if (!fp || fp->empty() || !find("CFootprint", *fp)) return {};
    const std::string chars = footprint_set_chars(*fp, "Place", "Positive", "GroundNoSpawn");
    if (chars.empty()) return {};
    return pathing_footprint_offsets(*fp, "Place", true, &chars);
}

std::vector<std::pair<int, int>> Catalog::placement_nobuild_offsets(const std::string& unit_id) const {
    if (auto own = scalar("CUnit", unit_id, "Footprint"); own && !own->empty()) return {};
    auto fp = scalar("CUnit", unit_id, "PlacementFootprint");
    if (!fp || fp->empty() || !find("CFootprint", *fp)) return {};
    const std::string chars = footprint_set_chars(*fp, "Place", "Positive", "NoBuild");
    if (chars.empty()) return {};
    return pathing_footprint_offsets(*fp, "Place", true, &chars);
}

double Catalog::creep_source_period(const std::string& unit_id) const {
    for (const std::string& beh : array_links("CUnit", unit_id, "BehaviorArray")) {
        if (beh.empty()) continue;
        const Entry* e = find("CBehavior", beh);
        if (!e || e->tag != "CBehaviorCreepSource") continue;
        if (auto p = scalar_num("CBehavior", beh, "Period")) return *p;
    }
    return 0;
}

OffCreepDecay Catalog::off_creep_decay(const std::string& unit_id) const {
    for (const std::string& b : array_links("CUnit", unit_id, "BehaviorArray")) {
        const std::string req = b.empty() ? std::string() : scalar("CBehavior", b, "Requirements").value_or("");
        if (req.empty() || !requires_off_creep(req)) continue;
        const double period = scalar_num("CBehavior", b, "Period").value_or(0);
        const std::string eff = scalar("CBehavior", b, "PeriodicEffect").value_or("");
        const double amount = eff.empty() ? 0 : effect_amount(eff).value_or(0);
        if (period > 0 && amount > 0) return {period, amount};
    }
    return {};
}

double Catalog::death_off_creep_radius(const std::string& unit_id) const {
    for (const std::string& b : array_links("CUnit", unit_id, "BehaviorArray")) {
        const std::string eff = b.empty() ? std::string() : scalar("CBehavior", b, "PeriodicEffect").value_or("");
        if (eff.empty()) continue;
        bool kills = false;
        for (const core::XmlNode& n : resolved("CEffect", eff))
            if (n.name == "Flags" && n.attr_or("index", "") == "Kill") kills = n.attr_or("value", "") == "1";
        if (!kills) continue;
        for (const std::string& v : array_links("CBehavior", b, "DisableValidatorArray")) {
            const Entry* ve = find("CValidator", v);
            if (!ve || ve->tag != "CValidatorLocationCreep" || scalar("CValidator", v, "Find").value_or("1") != "0")
                continue;
            return scalar_num("CValidator", v, "RadiusBonus").value_or(0);
        }
    }
    return -1;
}

bool Catalog::requires_off_creep(const std::string& req) const {
    std::string node;
    for (const core::XmlNode& n : resolved("CRequirement", req))
        if (n.name == "NodeArray") node = n.attr_or("Link", "");
    const Entry* ne = node.empty() ? nullptr : find("CRequirement", node);
    if (!ne || ne->tag != "CRequirementNot") return false;
    const std::vector<std::string> ops = array_links("CRequirement", node, "OperandArray");
    const Entry* ce = ops.empty() ? nullptr : find("CRequirement", ops[0]);
    if (!ce || ce->tag != "CRequirementCountBehavior") return false;
    for (const core::XmlNode& c : resolved("CRequirement", ops[0]))
        if (c.name == "Count" && c.attr_or("Link", "") == "OnCreep") return true;
    return false;
}

int Catalog::requirement_ceiling(const std::string& req) const {
    std::string node;
    for (const core::XmlNode& n : resolved("CRequirement", req))
        if (n.name == "NodeArray" && n.attr_or("index", "") == "Use") node = n.attr_or("Link", "");
    const Entry* e = node.empty() ? nullptr : find("CRequirement", node);
    if (!e || e->tag != "CRequirementLT") return 0;
    const std::vector<std::string> ops = array_links("CRequirement", node, "OperandArray");
    return ops.size() == 2 ? std::max(0, std::atoi(ops[1].c_str())) : 0;
}

}
