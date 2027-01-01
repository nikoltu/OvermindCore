#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

#include "omc/core/fixed.hpp"

namespace omc::sim {

class CreepGrid {
public:
    void configure(int w, int h, Fixed cell_size, Fixed origin_x, Fixed origin_y) {
        w_ = w;
        h_ = h;
        cell_ = cell_size;
        ox_ = origin_x;
        oy_ = origin_y;
        cover_.assign(size_t(w) * h, 0);
    }

    int width() const { return w_; }
    int height() const { return h_; }
    Fixed cell_size() const { return cell_; }
    Fixed origin_x() const { return ox_; }
    Fixed origin_y() const { return oy_; }

    bool in_bounds(int cx, int cy) const {
        return cx >= 0 && cy >= 0 && cx < w_ && cy < h_;
    }
    void to_cell(Fixed wx, Fixed wy, int& cx, int& cy) const {
        cx = ((wx - ox_) / cell_).floor();
        cy = ((wy - oy_) / cell_).floor();
    }

    bool is_creep_cell(int cx, int cy) const {
        return in_bounds(cx, cy) && cover_[size_t(cy) * w_ + cx] > 0;
    }
    const std::vector<uint8_t>& cells() const { return cover_; }
    std::vector<uint8_t>& cells_mut() { return cover_; }
    bool creep_near(Fixed wx, Fixed wy, Fixed r) const {
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        to_cell(wx - r, wy - r, x0, y0);
        to_cell(wx + r, wy + r, x1, y1);
        for (int cy = y0; cy <= y1; ++cy)
            for (int cx = x0; cx <= x1; ++cx) {
                if (!is_creep_cell(cx, cy)) continue;
                const Fixed lx = ox_ + cell_ * Fixed::from_int(cx), ly = oy_ + cell_ * Fixed::from_int(cy);
                const Fixed nx = wx < lx ? lx : (wx > lx + cell_ ? lx + cell_ : wx);
                const Fixed ny = wy < ly ? ly : (wy > ly + cell_ ? ly + cell_ : wy);
                const Fixed dx = wx - nx, dy = wy - ny;
                if (dx * dx + dy * dy <= r * r) return true;
            }
        return false;
    }
    bool is_creep(Fixed wx, Fixed wy) const {
        int cx, cy;
        to_cell(wx, wy, cx, cy);
        return is_creep_cell(cx, cy);
    }

    void stamp_disc(int cx, int cy, int r, int delta) {
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -r; dx <= r; ++dx) {
                if (dx * dx + dy * dy > r * r) continue;
                int x = cx + dx, y = cy + dy;
                if (!in_bounds(x, y)) continue;
                uint8_t& c = cover_[size_t(y) * w_ + x];
                if (delta > 0)
                    c = uint8_t(c + 1);
                else if (c > 0)
                    c = uint8_t(c - 1);
            }
        }
    }

    void stamp_mask_upto(int cx, int cy, const std::vector<std::pair<int, int>>& mask, int r, int delta) {
        const long r2 = long(r) * r;
        for (const auto& off : mask) {
            const long dx = off.first, dy = off.second;
            if (dx * dx + dy * dy > r2) continue;
            const int x = cx + off.first, y = cy + off.second;
            if (!in_bounds(x, y)) continue;
            uint8_t& c = cover_[size_t(y) * w_ + x];
            if (delta > 0)
                c = uint8_t(c + 1);
            else if (c > 0)
                c = uint8_t(c - 1);
        }
    }

    uint64_t checksum() const {
        uint64_t h = 1469598103934665603ull;
        for (uint8_t c : cover_) {
            h ^= c;
            h *= 1099511628211ull;
        }
        return h;
    }

private:
    friend struct StateBytes;
    int w_ = 0, h_ = 0;
    Fixed cell_ = Fixed::from_int(1);
    Fixed ox_, oy_;
    std::vector<uint8_t> cover_;
};

inline int mask_growth_radius(const std::vector<std::pair<int, int>>& mask) {
    long worst = 0;
    for (const auto& o : mask) {
        const long d = long(o.first) * o.first + long(o.second) * o.second;
        if (d > worst) worst = d;
    }
    int r = 0;
    while (long(r) * r < worst) ++r;
    return r;
}

struct CreepSource {
    int cx = 0, cy = 0;
    int radius = 1;
    int max_radius = 10;
    int period_ticks = 13;
    int timer = 0;
    bool alive = true;
    std::vector<std::pair<int, int>> mask;
    bool cellwise = false;
    int interval_x64 = 0;
    int acc_x64 = 0;
    int cells_per_event = 2;
    std::vector<std::pair<int, int>> base;
    std::vector<std::pair<int, int>> order;
    size_t next = 0;
};

struct CreepGrowthFit {
    int jitter_x256 = 768;
    int cells_per_event = 2;
};

inline int64_t creep_isqrt_x256(int64_t d2) {
    int64_t v = d2 << 16;
    int64_t r = 0;
    int64_t bit = int64_t(1) << 40;
    while (bit > v) bit >>= 2;
    while (bit != 0) {
        if (v >= r + bit) {
            v -= r + bit;
            r = (r >> 1) + bit;
        } else {
            r >>= 1;
        }
        bit >>= 2;
    }
    return r;
}

inline uint32_t creep_cell_hash(int dx, int dy, int cx, int cy) {
    uint32_t h = 2166136261u;
    for (int v : {dx, dy, cx, cy}) {
        h ^= uint32_t(v + 4096);
        h *= 16777619u;
        h ^= h >> 15;
    }
    return h;
}

class CreepSystem {
public:
    void configure(int w, int h, Fixed cell_size, Fixed origin_x, Fixed origin_y) {
        grid_.configure(w, h, cell_size, origin_x, origin_y);
    }

    int add_source(Fixed wx, Fixed wy, int max_radius, int period_ticks) {
        return add_source(wx, wy, max_radius, period_ticks, {});
    }

    int add_source(Fixed wx, Fixed wy, int max_radius, int period_ticks,
                   std::vector<std::pair<int, int>> mask, int start_radius, int interval_x64) {
        const int idx = add_source(wx, wy, max_radius, period_ticks, std::move(mask), start_radius);
        CreepSource& s = sources_[idx];
        if (interval_x64 > 0 && !s.mask.empty() && s.radius < s.max_radius) {
            s.cellwise = true;
            s.interval_x64 = interval_x64;
            s.acc_x64 = 0;
            s.cells_per_event = fit_.cells_per_event > 0 ? fit_.cells_per_event : 1;
            const long r2 = long(s.radius) * s.radius;
            struct Keyed {
                int64_t key;
                std::pair<int, int> off;
            };
            std::vector<Keyed> keyed;
            for (const auto& o : s.mask) {
                const long d2 = long(o.first) * o.first + long(o.second) * o.second;
                if (d2 <= r2) {
                    s.base.push_back(o);
                    continue;
                }
                int64_t key = creep_isqrt_x256(d2);
                if (fit_.jitter_x256 > 0) {
                    const long span = 2L * fit_.jitter_x256 + 1;
                    key += int64_t(creep_cell_hash(o.first, o.second, s.cx, s.cy) % uint32_t(span)) - int64_t(fit_.jitter_x256);
                }
                keyed.push_back({key, o});
            }
            std::sort(keyed.begin(), keyed.end(), [](const Keyed& a, const Keyed& b) {
                if (a.key != b.key) return a.key < b.key;
                if (a.off.first != b.off.first) return a.off.first < b.off.first;
                return a.off.second < b.off.second;
            });
            s.order.reserve(keyed.size());
            for (const Keyed& k : keyed) s.order.push_back(k.off);
        }
        return idx;
    }

    int add_source(Fixed wx, Fixed wy, int max_radius, int period_ticks,
                   std::vector<std::pair<int, int>> mask, int start_radius = 1) {
        CreepSource s;
        grid_.to_cell(wx, wy, s.cx, s.cy);
        s.max_radius = mask.empty() ? max_radius : mask_growth_radius(mask);
        s.period_ticks = period_ticks;
        s.timer = period_ticks;
        s.radius = start_radius < 1 ? 1 : (start_radius > s.max_radius ? s.max_radius : start_radius);
        s.mask = std::move(mask);
        stamp(s, s.radius, +1);
        sources_.push_back(std::move(s));
        return int(sources_.size()) - 1;
    }

    void tick() {
        growth_left_ += growth_percent_;
        decay_left_ += decay_percent_;
        const int growth = growth_left_ / 100, decay = decay_left_ / 100;
        growth_left_ %= 100;
        decay_left_ %= 100;
        for (CreepSource& s : sources_)
            for (int k = s.alive ? growth : decay; k > 0; --k) step(s);
    }

    void set_speed(bool growth, int percent) {
        percent = percent < 0 ? 0 : percent > 10000 ? 10000 : percent;
        (growth ? growth_percent_ : decay_percent_) = percent;
    }

    void kill_source(int i) {
        if (i < 0 || i >= int(sources_.size())) return;
        CreepSource& s = sources_[i];
        s.alive = false;
        s.timer = s.period_ticks;
        if (s.cellwise) {
            s.order.resize(s.next);
            s.radius = reach_radius(s);
        }
    }

    bool is_creep(Fixed wx, Fixed wy) const { return grid_.is_creep(wx, wy); }
    bool has_sources() const { return grid_.width() > 0 && !sources_.empty(); }
    bool creep_near(Fixed wx, Fixed wy, Fixed r) const { return grid_.creep_near(wx, wy, r); }
    const CreepGrid& grid() const { return grid_; }
    void stamp_disc_world(Fixed wx, Fixed wy, int radius, bool add) {
        int cx = 0, cy = 0;
        grid_.to_cell(wx, wy, cx, cy);
        grid_.stamp_disc(cx, cy, radius, add ? 1 : -1);
    }
    uint64_t checksum() const { return grid_.checksum(); }

private:
    friend struct StateBytes;
    void step(CreepSource& s) {
        if (s.cellwise) return tick_cellwise(s);
        if (!s.alive) {
            if (s.radius > 0 && --s.timer <= 0) {
                s.timer = s.period_ticks;
                stamp(s, s.radius, -1);
                stamp(s, --s.radius, +1);
                if (s.radius == 0) stamp(s, 0, -1);
            }
            return;
        }
        if (s.radius >= s.max_radius) return;
        if (--s.timer > 0) return;
        s.timer = s.period_ticks;
        stamp(s, s.radius, -1);
        stamp(s, ++s.radius, +1);
    }

    void stamp_cell(const CreepSource& s, const std::pair<int, int>& o, int delta) {
        const int x = s.cx + o.first, y = s.cy + o.second;
        if (!grid_.in_bounds(x, y)) return;
        uint8_t& c = grid_.cells_mut()[size_t(y) * grid_.width() + x];
        if (delta > 0)
            c = uint8_t(c + 1);
        else if (c > 0)
            c = uint8_t(c - 1);
    }

    static int reach_radius(const CreepSource& s) {
        long worst = 0;
        for (const auto& o : s.base) worst = std::max(worst, long(o.first) * o.first + long(o.second) * o.second);
        for (size_t i = 0; i < s.next; ++i)
            worst = std::max(worst, long(s.order[i].first) * s.order[i].first + long(s.order[i].second) * s.order[i].second);
        int r = 0;
        while (long(r) * r < worst) ++r;
        return r;
    }

    void tick_cellwise(CreepSource& s) {
        if (s.alive) {
            if (s.next >= s.order.size()) return;
            s.acc_x64 += 64;
            while (s.acc_x64 >= s.interval_x64 && s.next < s.order.size()) {
                s.acc_x64 -= s.interval_x64;
                for (int k = 0; k < s.cells_per_event && s.next < s.order.size(); ++k) stamp_cell(s, s.order[s.next++], +1);
            }
            return;
        }
        if (s.radius <= 0) return;
        if (--s.timer > 0) return;
        s.timer = s.period_ticks;
        const long keep = long(s.radius - 1) * (s.radius - 1);
        std::vector<std::pair<int, int>> kept_base;
        for (const auto& o : s.base) {
            if (s.radius - 1 <= 0 || long(o.first) * o.first + long(o.second) * o.second > keep)
                stamp_cell(s, o, -1);
            else
                kept_base.push_back(o);
        }
        s.base.swap(kept_base);
        std::vector<std::pair<int, int>> kept;
        for (size_t i = 0; i < s.next; ++i) {
            const auto& o = s.order[i];
            if (s.radius - 1 <= 0 || long(o.first) * o.first + long(o.second) * o.second > keep)
                stamp_cell(s, o, -1);
            else
                kept.push_back(o);
        }
        s.order.swap(kept);
        s.next = s.order.size();
        --s.radius;
    }

    void stamp(const CreepSource& s, int r, int delta) {
        if (s.mask.empty())
            grid_.stamp_disc(s.cx, s.cy, r, delta);
        else
            grid_.stamp_mask_upto(s.cx, s.cy, s.mask, r, delta);
    }

    CreepGrid grid_;
    CreepGrowthFit fit_;
    std::vector<CreepSource> sources_;
    int growth_percent_ = 100, decay_percent_ = 100;
    int growth_left_ = 0, decay_left_ = 0;
};

}
