#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

#include "omc/core/fixed.hpp"

namespace omc::sim {

struct Waypoint {
    Fixed x, y;
};

struct NavCell {
    int x = 0, y = 0;
};

inline constexpr Fixed kNavContactSlack = Fixed::from_raw(252);

inline constexpr Fixed kNavHalfInvSqrt2 = Fixed::from_ratio_round(35355, 100000);

inline constexpr Fixed kNavGapSlack = Fixed::from_raw(Fixed::kOne >> 4);

class NavGrid {
public:
    void configure(int w, int h, Fixed cell_size, Fixed origin_x, Fixed origin_y) {
        w_ = w;
        h_ = h;
        cell_ = cell_size;
        ox_ = origin_x;
        oy_ = origin_y;
        blocked_.assign(size_t(w) * size_t(h), 0);
        blocked_count_ = 0;
        changed_.clear();
        levels_.clear();
        ramps_.clear();
        level_count_ = 0;
        cuts_.clear();
        cuts4_.clear();
        insets_.clear();
        cut_count_ = 0;
        ++edits_;
        whole_ = true;
        lost_ = true;
    }

    int width() const { return w_; }
    Fixed cell_size() const { return cell_; }
    int height() const { return h_; }
    bool configured() const { return w_ > 0 && h_ > 0; }

    bool has_blocked() const { return blocked_count_ > 0; }

    bool in_bounds(int cx, int cy) const {
        return cx >= 0 && cy >= 0 && cx < w_ && cy < h_;
    }

    void to_cell(Fixed wx, Fixed wy, int& cx, int& cy) const {
        cx = ((wx - ox_) / cell_).floor();
        cy = ((wy - oy_) / cell_).floor();
    }

    void cell_center(int cx, int cy, Fixed& wx, Fixed& wy) const {
        Fixed half = cell_ / Fixed::from_int(2);
        wx = ox_ + Fixed::from_int(cx) * cell_ + half;
        wy = oy_ + Fixed::from_int(cy) * cell_ + half;
    }

    bool is_blocked_cell(int cx, int cy) const {
        return in_bounds(cx, cy) && blocked_[idx(cx, cy)] != 0;
    }
    Fixed clearance(int cx, int cy) const {
        if (!in_bounds(cx, cy)) return Fixed();
        ensure_clearance();
        return Fixed::from_raw(int32_t(clearance_[idx(cx, cy)]) * (cell_.raw() / 16));
    }
    bool admits(int cx, int cy, Fixed radius) const {
        return radius.raw() <= 0 || clearance(cx, cy) + gap_slack_ >= radius;
    }
    void set_gap_slack(Fixed s) { gap_slack_ = s; }
    Fixed gap_slack() const { return gap_slack_; }
    Fixed room_at(Fixed px, Fixed py, int reach) const {
        int cx, cy;
        to_cell(px, py, cx, cy);
        Fixed near = Fixed::from_int(4096);
        for (int y = cy - reach; y <= cy + reach; ++y)
            for (int x = cx - reach; x <= cx + reach; ++x) {
                if (!is_blocked_cell(x, y)) continue;
                Fixed nx, ny;
                nearest_solid(x, y, px, py, nx, ny);
                const Fixed d2 = (nx - px) * (nx - px) + (ny - py) * (ny - py);
                if (d2 < near) near = d2;
            }
        return near;
    }
    bool fits_off_centre(int cx, int cy, Fixed radius, Fixed& px, Fixed& py) const {
        static const bool kGapEdgeOld = std::getenv("OMC_GAP_EDGE_OLD") != nullptr;
        const Fixed need = radius - std::min(gap_slack_, kNavContactSlack);
        if (kGapEdgeOld || need.raw() <= 0 || is_blocked_cell(cx, cy) || clearance(cx, cy) + cell_ < need) return false;
        const int reach = (need / cell_).floor() + 2;
        if (!in_bounds(cx - reach, cy - reach) || !in_bounds(cx + reach, cy + reach)) return false;
        const Fixed half = cell_ / Fixed::from_int(2), want = need * need;
        Fixed mx, my;
        cell_center(cx, cy, mx, my);
        Fixed bx = mx, by = my, best = room_at(mx, my, reach);
        Fixed step = half;
        for (int round = 0; round < 4 && best < want; ++round, step = step / Fixed::from_int(2)) {
            const Fixed ox = bx, oy = by;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx) {
                    const Fixed qx = ox + step * Fixed::from_int(dx), qy = oy + step * Fixed::from_int(dy);
                    if ((!dx && !dy) || qx < mx - half || qx > mx + half || qy < my - half || qy > my + half) continue;
                    const Fixed near = room_at(qx, qy, reach);
                    if (near <= best) continue;
                    best = near;
                    bx = qx;
                    by = qy;
                }
        }
        if (best < want) return false;
        px = bx;
        py = by;
        return true;
    }
    bool body_spot(int cx, int cy, Fixed radius, Fixed& px, Fixed& py, bool& aside) const {
        cell_center(cx, cy, px, py);
        aside = !admits(cx, cy, radius) && !corner_flank(cx, cy, radius);
        return !aside || fits_off_centre(cx, cy, radius, px, py);
    }
    bool body_slides(int ax, int ay, int bx, int by, Fixed radius) const {
        Fixed x0, y0, x1, y1;
        bool from_aside = false, to_aside = false;
        const bool from = body_spot(ax, ay, radius, x0, y0, from_aside);
        if (!body_spot(bx, by, radius, x1, y1, to_aside)) return false;
        if (!from || (!from_aside && !to_aside)) return true;
        const Fixed need = radius - std::min(gap_slack_, kNavContactSlack);
        const int reach = (need / cell_).floor() + 2;
        for (int k = 1; k < 4; ++k) {
            const Fixed part = Fixed::from_ratio(k, 4);
            if (room_at(x0 + (x1 - x0) * part, y0 + (y1 - y0) * part, reach) < need * need) return false;
        }
        return true;
    }
    bool is_blocked(Fixed wx, Fixed wy) const {
        int cx, cy;
        to_cell(wx, wy, cx, cy);
        return is_blocked_cell(cx, cy);
    }

    void set_blocked(int cx, int cy, bool b) {
        if (!in_bounds(cx, cy)) return;
        uint8_t& c = blocked_[idx(cx, cy)];
        if (b && !c) {
            c = 1;
            ++blocked_count_;
            ++revision_;
            note(cx, cy);
            if (!whole_) changed_.push_back({cx, cy});
        } else if (!b && c) {
            c = 0;
            --blocked_count_;
            ++revision_;
            note(cx, cy);
            if (!whole_) changed_.push_back({cx, cy});
        }
    }
    uint32_t revision() const { return revision_; }
    uint64_t shape() const { return (uint64_t(edits_) << 32) | revision_; }
    void watch(bool on) {
        watched_ = on;
        lost_ = false;
        noted_.clear();
    }
    const std::vector<NavCell>& noted() const { return noted_; }
    bool lost_count() const { return lost_ || !watched_; }
    void block_cell(int cx, int cy) { set_blocked(cx, cy, true); }

    bool has_levels() const { return level_count_ > 0; }

    void set_level(int cx, int cy, uint8_t level) {
        if (!in_bounds(cx, cy)) return;
        if (levels_.empty()) levels_.assign(size_t(w_) * size_t(h_), 0);
        uint8_t& c = levels_[idx(cx, cy)];
        if (c == level) return;
        if (c == 0 && level != 0) ++level_count_;
        else if (c != 0 && level == 0) --level_count_;
        c = level;
        ++edits_;
        note(cx, cy);
    }
    uint8_t level_cell(int cx, int cy) const {
        return (!levels_.empty() && in_bounds(cx, cy)) ? levels_[idx(cx, cy)] : uint8_t(0);
    }

    void set_jump_window(Fixed lo, Fixed hi, const std::vector<Fixed>* level_heights) {
        jump_lo_ = lo;
        jump_hi_ = hi;
        level_h_ = level_heights;
    }
    bool jump_allowed(int fx, int fy, int tx, int ty) const {
        if (!level_h_ || jump_hi_.raw() <= 0) return true;
        const size_t a = level_cell(fx, fy), b = level_cell(tx, ty);
        if (a == b || a >= level_h_->size() || b >= level_h_->size()) return true;
        Fixed d = (*level_h_)[b] - (*level_h_)[a];
        if (d.raw() < 0) d = Fixed() - d;
        return d >= jump_lo_ && d <= jump_hi_;
    }

    bool can_traverse(int fx, int fy, int tx, int ty, bool can_jump = false,
                      bool can_walk_cliffs = false) const {
        if (!has_levels()) return true;
        if (level_cell(fx, fy) == level_cell(tx, ty)) return true;
        if (is_ramp_cell(fx, fy) || is_ramp_cell(tx, ty)) return true;
        if (can_walk_cliffs) return true;
        return can_jump && jump_allowed(fx, fy, tx, ty);
    }

    bool is_leap_edge(int fx, int fy, int tx, int ty, bool can_walk_cliffs = false) const {
        if (!has_levels() || can_walk_cliffs) return false;
        if (level_cell(fx, fy) == level_cell(tx, ty)) return false;
        return !(is_ramp_cell(fx, fy) || is_ramp_cell(tx, ty));
    }

    bool has_cliffs() const { return cliff_count_ > 0; }
    void mark_cliff(int cx, int cy, bool c) {
        if (!in_bounds(cx, cy)) return;
        if (cliff_.empty()) {
            if (!c) return;
            cliff_.assign(size_t(w_) * size_t(h_), 0);
        }
        uint8_t& v = cliff_[idx(cx, cy)];
        if (c && !v) { v = 1; ++cliff_count_; ++edits_; note(cx, cy); }
        else if (!c && v) { v = 0; --cliff_count_; ++edits_; note(cx, cy); }
    }
    bool is_cliff_cell(int cx, int cy) const {
        return (!cliff_.empty() && in_bounds(cx, cy)) ? cliff_[idx(cx, cy)] != 0 : false;
    }

    bool has_ff() const { return ff_count_ > 0; }
    void mark_ff(int cx, int cy, bool f) {
        if (!in_bounds(cx, cy)) return;
        if (ff_.empty()) {
            if (!f) return;
            ff_.assign(size_t(w_) * size_t(h_), 0);
        }
        uint8_t& v = ff_[idx(cx, cy)];
        if (f && !v) { v = 1; ++ff_count_; ++edits_; note(cx, cy); }
        else if (!f && v) { v = 0; --ff_count_; ++edits_; note(cx, cy); }
    }
    bool is_ff_cell(int cx, int cy) const {
        return (!ff_.empty() && in_bounds(cx, cy)) ? ff_[idx(cx, cy)] != 0 : false;
    }

    bool has_cuts() const { return cut_count_ > 0; }
    void set_corner_cut(int cx, int cy, uint8_t corners, Fixed cut) {
        if (!in_bounds(cx, cy)) return;
        const uint16_t v = corners ? uint16_t((corners & 15) | (uint16_t(cut.raw() >> 8) << 4)) : uint16_t(0);
        if (cuts_.empty()) {
            if (!v) return;
            cuts_.assign(size_t(w_) * size_t(h_), 0);
        }
        if (!cuts4_.empty()) cuts4_[idx(cx, cy)] = 0;
        uint16_t& c = cuts_[idx(cx, cy)];
        if (c == v) return;
        if (!c) ++cut_count_;
        else if (!v) --cut_count_;
        c = v;
        ++revision_;
        note(cx, cy);
    }
    void set_inset(int cx, int cy, uint8_t sides, Fixed amount) {
        if (!in_bounds(cx, cy) || (insets_.empty() && !sides)) return;
        if (insets_.empty()) insets_.assign(size_t(w_) * size_t(h_), 0);
        const uint8_t v = sides ? uint8_t((sides & 15) | ((amount.raw() >> 8) << 4)) : uint8_t(0);
        if (insets_[idx(cx, cy)] == v) return;
        insets_[idx(cx, cy)] = v;
        ++revision_;
        note(cx, cy);
    }
    Fixed inset(int cx, int cy, int side) const {
        if (insets_.empty() || !in_bounds(cx, cy) || !(insets_[idx(cx, cy)] & (1u << side))) return Fixed();
        return Fixed::from_raw(int32_t(insets_[idx(cx, cy)] >> 4) << 8);
    }
    void set_corner_cuts4(int cx, int cy, const Fixed cut[4]) {
        if (!in_bounds(cx, cy)) return;
        uint8_t corners = 0;
        uint32_t packed = 0;
        Fixed most;
        for (int k = 0; k < 4; ++k) {
            int32_t q = cut[k].raw() >> 8;
            if (q > 255) q = 255;
            if (q <= 0) continue;
            corners = uint8_t(corners | (1u << k));
            packed |= uint32_t(q) << (8 * k);
            if (cut[k] > most) most = cut[k];
        }
        set_corner_cut(cx, cy, corners, most);
        if (!corners) return;
        if (cuts4_.empty()) cuts4_.assign(size_t(w_) * size_t(h_), 0);
        if (cuts4_[idx(cx, cy)] != packed) {
            cuts4_[idx(cx, cy)] = packed;
            ++revision_;
            note(cx, cy);
        }
    }
    Fixed corner_cut(int cx, int cy, bool right, bool top) const {
        if (cuts_.empty() || !in_bounds(cx, cy)) return Fixed();
        const uint16_t c = cuts_[idx(cx, cy)];
        const int k = (right ? 1 : 0) | (top ? 2 : 0);
        if (!(c & (1u << k))) return Fixed();
        if (!cuts4_.empty() && cuts4_[idx(cx, cy)]) return Fixed::from_raw(int32_t((cuts4_[idx(cx, cy)] >> (8 * k)) & 255u) << 8);
        return Fixed::from_raw(int32_t(c >> 4) << 8);
    }
    bool corner_open(int cx, int cy, int dx, int dy, Fixed radius) const {
        if (radius.raw() <= 0 || cuts_.empty()) return false;
        const int ax = cx + dx, ay = cy, bx = cx, by = cy + dy;
        if (!is_blocked_cell(ax, ay) || !is_blocked_cell(bx, by)) return false;
        const Fixed ca = corner_cut(ax, ay, dx < 0, dy > 0);
        const Fixed cb = corner_cut(bx, by, dx > 0, dy < 0);
        if (ca.raw() <= 0 || cb.raw() <= 0) return false;
        return radius <= (ca + cb) * kNavHalfInvSqrt2 + kNavContactSlack;
    }
    bool corner_flank(int cx, int cy, Fixed radius) const {
        static const bool kFlankOld = std::getenv("OMC_CORNER_FLANK_OLD") != nullptr;
        if (kFlankOld || cuts_.empty() || is_blocked_cell(cx, cy)) return false;
        for (int k = 0; k < 4; ++k) {
            const int dx = (k & 1) ? -1 : 1, dy = (k & 2) ? -1 : 1;
            if (!is_blocked_cell(cx + dx, cy + dy) && corner_open(cx, cy, dx, dy, radius)) return true;
        }
        return false;
    }
    bool in_wide_cut_open(int cx, int cy, Fixed px, Fixed py) const {
        if (cuts_.empty() || !in_bounds(cx, cy)) return false;
        const uint16_t v = cuts_[idx(cx, cy)];
        if (!(v & 15)) return false;
        if (Fixed::from_raw(int32_t(v >> 4) << 8) <= cell_) return false;
        const Fixed x0 = ox_ + Fixed::from_int(cx) * cell_, y0 = oy_ + Fixed::from_int(cy) * cell_;
        for (int k = 0; k < 4; ++k) {
            if (!(v & (1u << k))) continue;
            const Fixed c = corner_cut(cx, cy, (k & 1) != 0, (k & 2) != 0);
            if (c <= cell_) continue;
            const Fixed a = (k & 1) ? x0 + cell_ - px : px - x0;
            const Fixed b = (k & 2) ? y0 + cell_ - py : py - y0;
            if (a + b < c) return true;
        }
        return false;
    }
    void corner_point(int cx, int cy, int dx, int dy, Fixed& px, Fixed& py) const {
        px = ox_ + Fixed::from_int(dx > 0 ? cx + 1 : cx) * cell_;
        py = oy_ + Fixed::from_int(dy > 0 ? cy + 1 : cy) * cell_;
    }
    bool nearest_solid(int cx, int cy, Fixed px, Fixed py, Fixed& nx, Fixed& ny) const {
        const Fixed x0 = ox_ + Fixed::from_int(cx) * cell_, y0 = oy_ + Fixed::from_int(cy) * cell_;
        const Fixed x1 = x0 + cell_, y1 = y0 + cell_;
        const Fixed bx0 = x0 + inset(cx, cy, 0), bx1 = x1 - inset(cx, cy, 1), by0 = y0 + inset(cx, cy, 2), by1 = y1 - inset(cx, cy, 3);
        nx = px < bx0 ? bx0 : (px > bx1 ? bx1 : px);
        ny = py < by0 ? by0 : (py > by1 ? by1 : py);
        if (cuts_.empty() || !in_bounds(cx, cy)) return false;
        const uint16_t v = cuts_[idx(cx, cy)];
        if (!(v & 15)) return false;
        for (int k = 0; k < 4; ++k) {
            if (!(v & (1u << k))) continue;
            const bool right = (k & 1) != 0, top = (k & 2) != 0;
            const Fixed c = corner_cut(cx, cy, right, top);
            const Fixed kx = right ? x1 : x0, ky = top ? y1 : y0;
            const Fixed a = right ? kx - nx : nx - kx, b = top ? ky - ny : ny - ky;
            if (a + b >= c) continue;
            const Fixed qa = right ? kx - px : px - kx, qb = top ? ky - py : py - ky;
            Fixed t = Fixed::from_raw((qa - qb + c).raw() / 2);
            const Fixed one = cell_;
            Fixed t_lo = c > one ? c - one : Fixed(), t_hi = c > one ? one : c;
            const Fixed in_x = right ? bx1 : bx0, in_y = top ? by1 : by0;
            t_lo = std::max(t_lo, right ? kx - in_x : in_x - kx);
            t_hi = std::min(t_hi, c - (top ? ky - in_y : in_y - ky));
            if (t < t_lo) t = t_lo;
            if (t > t_hi) t = t_hi;
            nx = right ? kx - t : kx + t;
            ny = top ? ky - (c - t) : ky + (c - t);
            return true;
        }
        return false;
    }

    void set_ramp(int cx, int cy, bool r) {
        if (!in_bounds(cx, cy)) return;
        if (ramps_.empty()) {
            if (!r) return;
            ramps_.assign(size_t(w_) * size_t(h_), 0);
        }
        ramps_[idx(cx, cy)] = r ? 1 : 0;
        ++edits_;
        note(cx, cy);
    }
    bool is_ramp_cell(int cx, int cy) const {
        return (!ramps_.empty() && in_bounds(cx, cy)) ? ramps_[idx(cx, cy)] != 0 : false;
    }

    void mark_ramps_from_levels() {
        if (!has_levels()) return;
        static const int dx[4] = {-1, 1, 0, 0}, dy[4] = {0, 0, -1, 1};
        for (int y = 0; y < h_; ++y)
            for (int x = 0; x < w_; ++x) {
                if (is_blocked_cell(x, y)) continue;
                const uint8_t lv = level_cell(x, y);
                for (int k = 0; k < 4; ++k) {
                    const int nx = x + dx[k], ny = y + dy[k];
                    if (in_bounds(nx, ny) && level_cell(nx, ny) != lv) {
                        set_ramp(x, y, true);
                        break;
                    }
                }
            }
    }

    bool segment_walkable(Fixed ax, Fixed ay, Fixed bx, Fixed by, bool can_walk_cliffs = false, Fixed radius = Fixed()) const {
        int cx, cy, ex, ey;
        to_cell(ax, ay, cx, cy);
        to_cell(bx, by, ex, ey);
        const int64_t dx = int64_t(bx.raw()) - ax.raw(), dy = int64_t(by.raw()) - ay.raw();
        const int sx = dx > 0 ? 1 : (dx < 0 ? -1 : 0), sy = dy > 0 ? 1 : (dy < 0 ? -1 : 0);
        const int64_t adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
        auto enter = [&](int fx, int fy, int tx, int ty) {
            return in_bounds(tx, ty) && !is_blocked_cell(tx, ty) &&
                   can_traverse(fx, fy, tx, ty, false, can_walk_cliffs) &&
                   (radius.raw() <= 0 || (tx == ex && ty == ey) || admits(tx, ty, radius));
        };
        const int limit = (ex > cx ? ex - cx : cx - ex) + (ey > cy ? ey - cy : cy - ey) + 2;
        for (int it = 0; it < limit && (cx != ex || cy != ey); ++it) {
            const int64_t nbx = int64_t(ox_.raw()) + int64_t(cell_.raw()) * (sx > 0 ? cx + 1 : cx);
            const int64_t nby = int64_t(oy_.raw()) + int64_t(cell_.raw()) * (sy > 0 ? cy + 1 : cy);
            const int64_t distx = sx == 0 ? 0 : (sx > 0 ? nbx - ax.raw() : ax.raw() - nbx);
            const int64_t disty = sy == 0 ? 0 : (sy > 0 ? nby - ay.raw() : ay.raw() - nby);
            int cmp;
            if (sx == 0) cmp = 1;
            else if (sy == 0) cmp = -1;
            else {
                const int64_t lx = distx * ady, ly = disty * adx;
                cmp = lx < ly ? -1 : (lx > ly ? 1 : 0);
            }
            if (cmp < 0) {
                if (!enter(cx, cy, cx + sx, cy)) return false;
                cx += sx;
            } else if (cmp > 0) {
                if (!enter(cx, cy, cx, cy + sy)) return false;
                cy += sy;
            } else {
                if (!enter(cx, cy, cx + sx, cy) || !enter(cx, cy, cx, cy + sy) ||
                    !enter(cx, cy, cx + sx, cy + sy))
                    return false;
                cx += sx;
                cy += sy;
            }
        }
        return cx == ex && cy == ey;
    }

    uint64_t checksum() const {
        uint64_t h = 1469598103934665603ull;
        for (uint8_t c : blocked_) {
            h ^= c;
            h *= 1099511628211ull;
        }
        for (uint8_t c : levels_) {
            h ^= c;
            h *= 1099511628211ull;
        }
        for (uint8_t c : ramps_) {
            h ^= c;
            h *= 1099511628211ull;
        }
        for (uint8_t c : cliff_) {
            h ^= c;
            h *= 1099511628211ull;
        }
        for (uint8_t c : ff_) {
            h ^= c;
            h *= 1099511628211ull;
        }
        for (uint16_t c : cuts_) {
            h ^= c;
            h *= 1099511628211ull;
        }
        for (uint8_t c : insets_) {
            h ^= c;
            h *= 1099511628211ull;
        }
        for (uint32_t c : cuts4_) {
            h ^= c;
            h *= 1099511628211ull;
        }
        return h;
    }

private:
    friend struct StateBytes;
    size_t idx(int cx, int cy) const {
        return size_t(cy) * size_t(w_) + size_t(cx);
    }

    int w_ = 0, h_ = 0;
    Fixed cell_ = Fixed::from_int(1);
    Fixed ox_, oy_;
    std::vector<uint8_t> blocked_;
    mutable std::vector<uint8_t> clearance_;
    mutable uint32_t clearance_rev_ = 0xFFFFFFFFu;
    mutable std::vector<NavCell> changed_;
    mutable bool whole_ = true;
    inline static const bool kClearanceWholeOld = std::getenv("OMC_CLEARANCE_WHOLE_OLD") != nullptr;
    static constexpr int kClearWin = 4;
    void ensure_clearance() const {
        if (clearance_rev_ == revision_ && clearance_.size() == blocked_.size()) return;
        constexpr std::size_t kSide = 2 * kClearWin + 1;
        if (whole_ || kClearanceWholeOld || clearance_.size() != blocked_.size() || changed_.size() * kSide * kSide > blocked_.size()) {
            clearance_.assign(blocked_.size(), 0);
            clear_cells(0, 0, w_ - 1, h_ - 1);
        } else {
            for (const NavCell& c : changed_)
                clear_cells(std::max(0, c.x - kClearWin), std::max(0, c.y - kClearWin), std::min(w_ - 1, c.x + kClearWin), std::min(h_ - 1, c.y + kClearWin));
        }
        whole_ = false;
        changed_.clear();
        clearance_rev_ = revision_;
    }
    void clear_cells(int x0, int y0, int x1, int y1) const {
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) clearance_[idx(x, y)] = blocked_[idx(x, y)] ? uint8_t(0) : clearance_at(x, y);
    }
    uint8_t clearance_at(int x, int y) const {
        int best = (kClearWin + 1) * (kClearWin + 1) * 2;
        for (int dy = -kClearWin; dy <= kClearWin; ++dy)
            for (int dx = -kClearWin; dx <= kClearWin; ++dx) {
                const int nx = x + dx, ny = y + dy;
                const bool wall = !in_bounds(nx, ny) || blocked_[idx(nx, ny)];
                if (!wall) continue;
                const int d2 = dx * dx + dy * dy;
                if (d2 < best) best = d2;
            }
        const int64_t v = int64_t(best) * 256;
        int64_t lo = 0, hi = 4096;
        while (lo < hi) { const int64_t mid = (lo + hi + 1) / 2; if (mid * mid <= v) lo = mid; else hi = mid - 1; }
        const int32_t c = int32_t(lo) - 8;
        return uint8_t(c < 0 ? 0 : c > 63 ? 63 : c);
    }
    static constexpr std::size_t kMostNoted = 4096;
    void note(int cx, int cy) {
        if (!watched_ || lost_) return;
        if (noted_.size() == kMostNoted) lost_ = true;
        else noted_.push_back({cx, cy});
    }
    bool watched_ = false, lost_ = false;
    std::vector<NavCell> noted_;
    int blocked_count_ = 0;
    uint32_t revision_ = 0;
    uint32_t edits_ = 0;
    std::vector<uint8_t> levels_;
    std::vector<uint8_t> ramps_;
    std::vector<uint8_t> cliff_;
    std::vector<uint8_t> ff_;
    std::vector<uint16_t> cuts_;
    std::vector<uint8_t> insets_;
    std::vector<uint32_t> cuts4_;
    int cut_count_ = 0;
    Fixed gap_slack_;
    Fixed jump_lo_, jump_hi_;
    const std::vector<Fixed>* level_h_ = nullptr;
    int level_count_ = 0;
    int cliff_count_ = 0;
    int ff_count_ = 0;
};

}
