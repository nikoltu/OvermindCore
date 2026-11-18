#include "omc/sim/spatial_grid.hpp"

namespace omc::sim {

void SpatialGrid::reset(Fixed min_x, Fixed min_y, Fixed max_x, Fixed max_y, std::size_t id_capacity) {
    min_x_raw_ = min_x.raw();
    min_y_raw_ = min_y.raw();
    const int64_t sx = ((int64_t(max_x.raw()) - int64_t(min_x.raw())) >> kCellShift) + 1;
    const int64_t sy = ((int64_t(max_y.raw()) - int64_t(min_y.raw())) >> kCellShift) + 1;
    w_ = sx < 1 ? 1 : (sx > kMaxSide ? kMaxSide : int(sx));
    h_ = sy < 1 ? 1 : (sy > kMaxSide ? kMaxSide : int(sy));
    const std::size_t n = std::size_t(w_) * std::size_t(h_);
    if (cells_.size() < n) cells_.resize(n);
    for (std::size_t k = 0; k < n; ++k) cells_[k].clear();
    for (std::size_t k = n; k < cells_.size(); ++k) cells_[k].clear();
    cell_of_.assign(id_capacity, -1);
    slot_of_.assign(id_capacity, 0);
    count_ = 0;
}

void SpatialGrid::insert(uint32_t id, Fixed x, Fixed y) {
    if (id >= cell_of_.size()) {
        cell_of_.resize(std::size_t(id) + 1, -1);
        slot_of_.resize(std::size_t(id) + 1, 0);
    }
    if (cell_of_[id] >= 0) {
        move(id, x, y);
        return;
    }
    const int32_t c = cell_index(x, y);
    std::vector<uint32_t>& cell = cells_[std::size_t(c)];
    cell_of_[id] = c;
    slot_of_[id] = uint32_t(cell.size());
    cell.push_back(id);
    ++count_;
}

void SpatialGrid::move(uint32_t id, Fixed x, Fixed y) {
    if (!contains(id)) return;
    const int32_t c = cell_index(x, y);
    const int32_t old = cell_of_[id];
    if (c == old) return;
    std::vector<uint32_t>& from = cells_[std::size_t(old)];
    const uint32_t slot = slot_of_[id];
    const uint32_t last = from.back();
    from[slot] = last;
    slot_of_[last] = slot;
    from.pop_back();
    std::vector<uint32_t>& to = cells_[std::size_t(c)];
    cell_of_[id] = c;
    slot_of_[id] = uint32_t(to.size());
    to.push_back(id);
}

void SpatialGrid::query(Fixed x0, Fixed y0, Fixed x1, Fixed y1, std::vector<uint32_t>& out) const {
    int cx0, cy0, cx1, cy1;
    span(x0, y0, x1, y1, cx0, cy0, cx1, cy1);
    for (int cy = cy0; cy <= cy1; ++cy)
        for (int cx = cx0; cx <= cx1; ++cx) {
            const std::vector<uint32_t>& cell = cells_[std::size_t(cy) * std::size_t(w_) + std::size_t(cx)];
            out.insert(out.end(), cell.begin(), cell.end());
        }
}

}
