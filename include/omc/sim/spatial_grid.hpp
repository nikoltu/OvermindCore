#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "omc/core/fixed.hpp"

namespace omc::sim {

class SpatialGrid {
public:
    static constexpr int kCellShift = Fixed::kShift + 2;
    static constexpr int kMaxSide = 256;

    void reset(Fixed min_x, Fixed min_y, Fixed max_x, Fixed max_y, std::size_t id_capacity);
    void insert(uint32_t id, Fixed x, Fixed y);
    void move(uint32_t id, Fixed x, Fixed y);
    bool contains(uint32_t id) const { return id < cell_of_.size() && cell_of_[id] >= 0; }
    bool placed_at(uint32_t id, Fixed x, Fixed y) const {
        return contains(id) && cell_of_[id] == cell_index(x, y);
    }
    std::size_t size() const { return count_; }

    void query(Fixed x0, Fixed y0, Fixed x1, Fixed y1, std::vector<uint32_t>& out) const;
    void query_sorted(Fixed x0, Fixed y0, Fixed x1, Fixed y1, std::vector<uint32_t>& out) const {
        out.clear();
        query(x0, y0, x1, y1, out);
        std::sort(out.begin(), out.end());
    }

    template <class F>
    bool any_in(Fixed x0, Fixed y0, Fixed x1, Fixed y1, F&& pred) const {
        int cx0, cy0, cx1, cy1;
        span(x0, y0, x1, y1, cx0, cy0, cx1, cy1);
        for (int cy = cy0; cy <= cy1; ++cy)
            for (int cx = cx0; cx <= cx1; ++cx)
                for (uint32_t id : cells_[std::size_t(cy) * std::size_t(w_) + std::size_t(cx)])
                    if (pred(id)) return true;
        return false;
    }

private:
    int col(Fixed x) const {
        const int64_t c = (int64_t(x.raw()) - int64_t(min_x_raw_)) >> kCellShift;
        return c < 0 ? 0 : (c >= w_ ? w_ - 1 : int(c));
    }
    int row(Fixed y) const {
        const int64_t c = (int64_t(y.raw()) - int64_t(min_y_raw_)) >> kCellShift;
        return c < 0 ? 0 : (c >= h_ ? h_ - 1 : int(c));
    }
    int32_t cell_index(Fixed x, Fixed y) const { return int32_t(row(y) * w_ + col(x)); }
    void span(Fixed x0, Fixed y0, Fixed x1, Fixed y1, int& cx0, int& cy0, int& cx1, int& cy1) const {
        cx0 = col(x0);
        cy0 = row(y0);
        cx1 = col(x1);
        cy1 = row(y1);
    }

    int w_ = 1, h_ = 1;
    int32_t min_x_raw_ = 0, min_y_raw_ = 0;
    std::size_t count_ = 0;
    std::vector<std::vector<uint32_t>> cells_;
    std::vector<int32_t> cell_of_;
    std::vector<uint32_t> slot_of_;
};

}
