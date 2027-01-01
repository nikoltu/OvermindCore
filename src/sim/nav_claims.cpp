#include "omc/sim/world.hpp"
#include <algorithm>
#include <cstdlib>
#include "omc/sim/build.hpp"
#include "omc/sim/weapon.hpp"
#include "world_internal.hpp"

namespace omc::sim {

std::uint16_t* World::nav_claim_slot(int x, int y) {
    if (!nav_.in_bounds(x, y)) return nullptr;
    const std::size_t n = std::size_t(nav_.width()) * std::size_t(nav_.height());
    if (map_.nav_claims.size() != n) map_.nav_claims.assign(n, 0);
    return &map_.nav_claims[std::size_t(y) * std::size_t(nav_.width()) + std::size_t(x)];
}

bool World::claim_nav_cell(int x, int y, bool over_ff) {
    if (!nav_.in_bounds(x, y)) return false;
    std::uint16_t* c = nav_claim_slot(x, y);
    if (*c == 0) {
        if (nav_.is_blocked_cell(x, y)) return false;
        nav_.set_blocked(x, y, true);
    } else if (over_ff && !(nav_.has_ff() && nav_.is_ff_cell(x, y))) {
        return false;
    } else if (!over_ff && nav_.has_ff() && nav_.is_ff_cell(x, y)) {
        nav_.mark_ff(x, y, false);
    }
    ++*c;
    return true;
}

bool World::release_nav_cell(int x, int y) {
    if (!nav_.in_bounds(x, y)) return false;
    std::uint16_t* c = nav_claim_slot(x, y);
    if (*c > 1) {
        --*c;
        return false;
    }
    *c = 0;
    nav_.set_blocked(x, y, false);
    if (nav_.has_cuts()) nav_.set_corner_cut(x, y, 0, Fixed());
    nav_.set_inset(x, y, 0, Fixed());
    return true;
}

void World::mark_footprint_corners(const std::vector<std::pair<int, int>>& cells, Fixed cut) {
    if (cells.empty()) return;
    int x0 = cells[0].first, x1 = x0, y0 = cells[0].second, y1 = y0;
    for (const auto& [x, y] : cells) {
        x0 = std::min(x0, x);
        x1 = std::max(x1, x);
        y0 = std::min(y0, y);
        y1 = std::max(y1, y);
    }
    if (cells.size() != std::size_t((x1 - x0 + 1) * (y1 - y0 + 1))) return;
    for (int k = 0; k < 4; ++k) {
        const int x = (k & 1) ? x1 : x0, y = (k & 2) ? y1 : y0;
        uint8_t corners = uint8_t(1u << k);
        if (x0 == x1) corners |= uint8_t(1u << (k ^ 1));
        if (y0 == y1) corners |= uint8_t(1u << (k ^ 2));
        if (x0 == x1 && y0 == y1) corners = 15;
        nav_.set_corner_cut(x, y, corners, cut);
    }
    if (cut <= Fixed::from_int(1)) return;
    const int w = x1 - x0 + 1, h = y1 - y0 + 1;
    for (int k = 0; k < 4; ++k) {
        const int sx = (k & 1) ? -1 : 1, sy = (k & 2) ? -1 : 1;
        const int cx0 = (k & 1) ? x1 : x0, cy0 = (k & 2) ? y1 : y0;
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i) {
                if (i + j == 0) continue;
                const Fixed c = cut - Fixed::from_int(i + j);
                if (c.raw() <= 0) continue;
                if (i * 2 >= w || j * 2 >= h) continue;
                nav_.set_corner_cut(cx0 + sx * i, cy0 + sy * j, uint8_t(1u << k), c);
            }
    }
}

void World::register_destructible(uint32_t unit_id, int cx0, int cy0, int cx1, int cy1) {
    Destructible d;
    d.id = unit_id;
    for (int y = cy0; y <= cy1; ++y)
        for (int x = cx0; x <= cx1; ++x)
            if (claim_nav_cell(x, y)) d.cells.emplace_back(x, y);
    map_.destructibles.push_back(std::move(d));
}

void World::register_destructible_cells(uint32_t unit_id, const std::vector<std::pair<int, int>>& cells) {
    Destructible d;
    d.id = unit_id;
    for (const auto& [x, y] : cells)
        if (claim_nav_cell(x, y)) d.cells.emplace_back(x, y);
    map_.destructibles.push_back(std::move(d));
}

void World::register_footprint_block(uint32_t id) {
    if (id >= units_.size() || !nav_.configured()) return;
    const Unit& u = units_[id];
    if (!u.footprint_offsets.empty()) {
        int ocx, ocy;
        nav_.to_cell(u.x, u.y, ocx, ocy);
        std::vector<std::pair<int, int>> cells;
        cells.reserve(u.footprint_offsets.size());
        for (const auto& [dx, dy] : u.footprint_offsets)
            cells.emplace_back(ocx + int(dx), ocy + int(dy));
        register_destructible_cells(id, cells);
        if (u.footprint_cut.raw() > 0 && !wall_corner_old()) {
            mark_footprint_corners(map_.destructibles.back().cells, u.footprint_cut);
        } else if (!wall_corner_old() && rules_.wall_contour && u.footprint_cuts4.size() == u.footprint_offsets.size()) {
            const std::vector<std::pair<int, int>>& mine = map_.destructibles.back().cells;
            for (std::size_t i = 0; i < cells.size(); ++i) {
                if (!u.footprint_cuts4[i] || std::find(mine.begin(), mine.end(), cells[i]) == mine.end()) continue;
                Fixed c4[4];
                for (int k = 0; k < 4; ++k) c4[k] = Fixed::from_raw(int32_t((u.footprint_cuts4[i] >> (8 * k)) & 255u) << 8);
                nav_.set_corner_cuts4(cells[i].first, cells[i].second, c4);
            }
            if (u.footprint_inset.raw() > 0 && (u.attributes & kAttrStructure))
                for (const auto& [x, y] : mine) {
                    auto held = [&](int nx, int ny) { return std::find(mine.begin(), mine.end(), std::pair<int, int>(nx, ny)) != mine.end(); };
                    nav_.set_inset(x, y, uint8_t((held(x - 1, y) ? 0 : 1) | (held(x + 1, y) ? 0 : 2) | (held(x, y - 1) ? 0 : 4) | (held(x, y + 1) ? 0 : 8)),
                                   u.footprint_inset);
                }
        }
    } else if (u.radius.raw() > 0) {
        int cx0, cy0, cx1, cy1;
        nav_.to_cell(u.x - u.radius, u.y - u.radius, cx0, cy0);
        nav_.to_cell(u.x + u.radius, u.y + u.radius, cx1, cy1);
        register_destructible(id, cx0, cy0, cx1, cy1);
    }
}

}
