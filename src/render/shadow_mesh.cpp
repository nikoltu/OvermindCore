#include "omc/render/shadow_mesh.hpp"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <exception>
#include <limits>
#include <mutex>
#include <numeric>
#include <queue>
#include <thread>
#include <tuple>
#include <utility>

namespace omc::render {

namespace {

constexpr double kLeastTurn = 0.25;
constexpr std::uint32_t kNone = UINT32_MAX;

struct P3 {
    double x = 0.0, y = 0.0, z = 0.0;
};

P3 operator-(const P3& a, const P3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
P3 operator+(const P3& a, const P3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
P3 operator*(const P3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double inner(const P3& a, const P3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
P3 outer(const P3& a, const P3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

using Tri = std::array<std::uint32_t, 3>;

struct Quadric {
    double xx = 0, xy = 0, xz = 0, yy = 0, yz = 0, zz = 0, x = 0, y = 0, z = 0, c = 0;

    void plane(const P3& n, double d, double w) {
        xx += w * n.x * n.x;
        xy += w * n.x * n.y;
        xz += w * n.x * n.z;
        yy += w * n.y * n.y;
        yz += w * n.y * n.z;
        zz += w * n.z * n.z;
        x += w * n.x * d;
        y += w * n.y * d;
        z += w * n.z * d;
        c += w * d * d;
    }
    void add(const Quadric& o) {
        xx += o.xx;
        xy += o.xy;
        xz += o.xz;
        yy += o.yy;
        yz += o.yz;
        zz += o.zz;
        x += o.x;
        y += o.y;
        z += o.z;
        c += o.c;
    }
    double at(const P3& p) const {
        return p.x * (xx * p.x + 2.0 * (xy * p.y + xz * p.z + x)) + p.y * (yy * p.y + 2.0 * (yz * p.z + y)) + p.z * (zz * p.z + 2.0 * z) + c;
    }
};

std::uint32_t bits(float f) {
    f += 0.0f;
    std::uint32_t u = 0;
    std::memcpy(&u, &f, 4);
    return u;
}

std::array<std::uint32_t, 3> place_key(const ShadowVertex& v) { return {bits(v.pos[0]), bits(v.pos[1]), bits(v.pos[2])}; }

std::array<std::uint32_t, 8> skin_key(const ShadowVertex& v) {
    std::array<std::uint32_t, 8> k{};
    for (std::size_t i = 0; i < 4; ++i)
        if (v.weight[i] > 0.0f) {
            k[i * 2] = v.bone[i] + 1;
            k[i * 2 + 1] = bits(v.weight[i]);
        }
    return k;
}

std::uint32_t main_bone(const ShadowVertex& v) {
    std::uint32_t bone = kNone;
    float most = 0.0f;
    for (std::size_t i = 0; i < 4; ++i)
        if (v.weight[i] > most || (v.weight[i] == most && most > 0.0f && v.bone[i] < bone)) {
            most = v.weight[i];
            bone = v.bone[i];
        }
    return bone;
}

double share_of(const ShadowVertex& v, std::uint32_t bone) {
    double w = 0.0;
    for (std::size_t i = 0; i < 4; ++i)
        if (v.weight[i] > 0.0f && v.bone[i] == bone) w += double(v.weight[i]);
    return w;
}

P3 near_point(const P3& p, const P3& a, const P3& b, const P3& c) {
    const P3 ab = b - a, ac = c - a, ap = p - a;
    const double d1 = inner(ab, ap), d2 = inner(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0) return a;
    const P3 bp = p - b;
    const double d3 = inner(ab, bp), d4 = inner(ac, bp);
    if (d3 >= 0.0 && d4 <= d3) return b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) return a + ab * (d1 / (d1 - d3));
    const P3 cp = p - c;
    const double d5 = inner(ab, cp), d6 = inner(ac, cp);
    if (d6 >= 0.0 && d5 <= d6) return c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) return a + ac * (d2 / (d2 - d6));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && d4 - d3 >= 0.0 && d5 - d6 >= 0.0) return b + (c - b) * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const double all = va + vb + vc;
    if (!(all > 0.0)) return a;
    return a + ab * (vb / all) + ac * (vc / all);
}

double corner_share(const P3& p, const P3& b, const P3& c, double all) {
    const P3 n = outer(b - p, c - p);
    return std::sqrt(inner(n, n)) / all;
}

double bend_at(const ShadowVertex& v, const P3& p, const std::array<const ShadowVertex*, 3>& skin, const std::array<P3, 3>& at) {
    const P3 n = outer(at[1] - at[0], at[2] - at[0]);
    const double all = std::sqrt(inner(n, n));
    if (!(all > 0.0)) return 0.0;
    const double part[3] = {corner_share(p, at[1], at[2], all), corner_share(p, at[2], at[0], all), corner_share(p, at[0], at[1], all)};
    std::array<std::uint32_t, 16> bones{};
    std::size_t count = 0;
    const auto note = [&](const ShadowVertex& s) {
        for (std::size_t i = 0; i < 4; ++i)
            if (s.weight[i] > 0.0f && std::find(bones.begin(), bones.begin() + std::ptrdiff_t(count), s.bone[i]) == bones.begin() + std::ptrdiff_t(count)) bones[count++] = s.bone[i];
    };
    note(v);
    for (const ShadowVertex* s : skin) note(*s);
    double sum = 0.0, pulled = 0.0;
    for (std::size_t b = 0; b < count; ++b) {
        double now = 0.0;
        P3 pull;
        for (std::size_t k = 0; k < 3; ++k) {
            const double w = part[k] * share_of(*skin[k], bones[b]);
            now += w;
            pull = pull + (at[k] - p) * w;
        }
        sum += std::fabs(now - share_of(v, bones[b]));
        pulled += std::sqrt(inner(pull, pull));
    }
    double longest = 0.0;
    for (std::size_t k = 0; k < 3; ++k) {
        const P3 d = at[(k + 1) % 3] - at[k];
        longest = std::max(longest, inner(d, d));
    }
    return 0.5 * (sum * std::sqrt(longest) + pulled);
}

struct Hit {
    double away = 1e300;
    std::uint32_t tri = 0;
    P3 at;
};

class Surface {
public:
    Surface(const std::vector<P3>& points, const std::vector<Tri>& tris) : points_(points), tris_(tris) {
        P3 hi{-1e300, -1e300, -1e300};
        lo_ = {1e300, 1e300, 1e300};
        for (const Tri& t : tris_)
            for (const std::uint32_t v : t) grow(lo_, hi, points_[v]);
        const P3 wide = hi - lo_;
        const double longest = std::max({wide.x, wide.y, wide.z, 1e-30});
        const double across = std::clamp(std::sqrt(double(tris_.size())), 1.0, 64.0);
        cell_ = longest / across;
        n_ = {steps(wide.x), steps(wide.y), steps(wide.z)};
        std::vector<std::uint32_t> count(std::size_t(n_[0]) * std::size_t(n_[1]) * std::size_t(n_[2]) + 1, 0);
        for (std::size_t t = 0; t < tris_.size(); ++t) each_cell(t, [&](std::size_t at) { ++count[at + 1]; });
        std::partial_sum(count.begin(), count.end(), count.begin());
        start_ = count;
        held_.resize(count.back());
        for (std::size_t t = 0; t < tris_.size(); ++t) each_cell(t, [&](std::size_t at) { held_[count[at]++] = std::uint32_t(t); });
        met_.assign(tris_.size(), 0);
    }

    Hit nearest(const P3& p) {
        const std::array<int, 3> at = cell_of(p);
        ++round_;
        Hit best;
        const int most = std::max({n_[0], n_[1], n_[2]});
        const P3 mid = lo_ + P3{(at[0] + 0.5) * cell_, (at[1] + 0.5) * cell_, (at[2] + 0.5) * cell_};
        const double off = std::max({std::fabs(p.x - mid.x), std::fabs(p.y - mid.y), std::fabs(p.z - mid.z)});
        for (int ring = 0; ring <= most; ++ring) {
            const double reach = (ring + 0.5) * cell_ - off - cell_;
            if (reach > 0.0 && reach * reach > best.away) break;
            for (int z = std::max(0, at[2] - ring); z <= std::min(n_[2] - 1, at[2] + ring); ++z)
                for (int y = std::max(0, at[1] - ring); y <= std::min(n_[1] - 1, at[1] + ring); ++y) {
                    const bool side = std::abs(z - at[2]) == ring || std::abs(y - at[1]) == ring;
                    for (int x = at[0] - ring; x <= at[0] + ring; x += side || ring == 0 ? 1 : 2 * ring)
                        if (x >= 0 && x < n_[0]) look(slot(x, y, z), p, best);
                }
        }
        best.away = std::sqrt(best.away);
        return best;
    }

private:
    static void grow(P3& lo, P3& hi, const P3& p) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
    }
    int steps(double wide) const { return std::clamp(int(wide / cell_) + 1, 1, 65); }
    std::size_t slot(int x, int y, int z) const { return (std::size_t(z) * std::size_t(n_[1]) + std::size_t(y)) * std::size_t(n_[0]) + std::size_t(x); }
    std::array<int, 3> cell_of(const P3& p) const {
        const auto one = [&](double v, double lo, int n) { return int(std::clamp((v - lo) / cell_, 0.0, double(n - 1))); };
        return {one(p.x, lo_.x, n_[0]), one(p.y, lo_.y, n_[1]), one(p.z, lo_.z, n_[2])};
    }
    template <class F>
    void each_cell(std::size_t t, F f) const {
        P3 lo{1e300, 1e300, 1e300}, hi{-1e300, -1e300, -1e300};
        for (const std::uint32_t v : tris_[t]) grow(lo, hi, points_[v]);
        const std::array<int, 3> a = cell_of(lo), b = cell_of(hi);
        for (int z = a[2]; z <= b[2]; ++z)
            for (int y = a[1]; y <= b[1]; ++y)
                for (int x = a[0]; x <= b[0]; ++x) f(slot(x, y, z));
    }
    void look(std::size_t at, const P3& p, Hit& best) {
        for (std::uint32_t k = start_[at]; k < start_[at + 1]; ++k) {
            const std::uint32_t t = held_[k];
            if (met_[t] == round_) continue;
            met_[t] = round_;
            const P3 at_tri = near_point(p, points_[tris_[t][0]], points_[tris_[t][1]], points_[tris_[t][2]]), d = p - at_tri;
            if (const double away = inner(d, d); away < best.away) best = {away, t, at_tri};
        }
    }

    const std::vector<P3>& points_;
    const std::vector<Tri>& tris_;
    P3 lo_;
    double cell_ = 1.0;
    std::array<int, 3> n_{1, 1, 1};
    std::vector<std::uint32_t> start_, held_, met_;
    std::uint32_t round_ = 0;
};

struct Step {
    double cost = 0.0, length = 0.0;
    std::uint32_t from = 0, to = 0, from_age = 0, to_age = 0;
    bool operator<(const Step& o) const { return std::tie(o.cost, o.length, o.from, o.to) < std::tie(cost, length, from, to); }
};

class Piece {
public:
    Piece(const ShadowSource& in, const ShadowRegion& r, const std::vector<std::uint8_t>& shared) : in_(in) {
        weld(r, shared);
        around_.resize(points_.size());
        for (std::size_t t = 0; t < tris_.size(); ++t)
            for (const std::uint32_t v : tris_[t]) around_[v].push_back(std::uint32_t(t));
        into_.resize(points_.size());
        std::iota(into_.begin(), into_.end(), 0u);
        age_.assign(points_.size(), 0);
        alive_.assign(tris_.size(), 1);
        left_ = tris_.size();
        first_ = tris_;
        find_edges();
    }

    bool empty() const { return first_.empty(); }
    std::size_t left() const { return left_; }

    bool shrink(std::size_t goal, const std::atomic<bool>* stop) {
        bool moved = true;
        while (left_ > goal && moved) {
            moved = false;
            std::priority_queue<Step> next;
            for (std::uint32_t v = 0; v < points_.size(); ++v) offer_from(next, v);
            while (left_ > goal && !next.empty()) {
                if (stop && stop->load(std::memory_order_relaxed)) return false;
                const Step s = next.top();
                next.pop();
                if (age_[s.from] != s.from_age || age_[s.to] != s.to_age || !allowed(s.from, s.to)) continue;
                merge(s.from, s.to);
                moved = true;
                offer_from(next, s.to);
                for (const std::uint32_t n : ring(s.to)) offer(next, n, s.to);
            }
        }
        return true;
    }

    void put(std::vector<std::uint32_t>& out) const {
        for (std::size_t t = 0; t < tris_.size(); ++t)
            if (alive_[t])
                for (const std::uint32_t v : tris_[t]) out.push_back(vertex_[v]);
    }

    float error() const {
        std::vector<Tri> now;
        for (std::size_t t = 0; t < tris_.size(); ++t)
            if (alive_[t]) now.push_back(tris_[t]);
        if (now.empty()) return std::numeric_limits<float>::infinity();
        double most = 0.0;
        Surface small(points_, now);
        for (std::uint32_t v = 0; v < points_.size(); ++v) {
            if (into_[v] == v) continue;
            const Hit h = small.nearest(points_[v]);
            most = std::max({most, h.away, bend_of(v, h.at, now[h.tri])});
        }
        Surface whole(points_, first_);
        for (std::size_t t = 0; t < tris_.size(); ++t) {
            if (!alive_[t] || tris_[t] == first_[t]) continue;
            const P3 &a = points_[tris_[t][0]], &b = points_[tris_[t][1]], &c = points_[tris_[t][2]];
            for (const P3& p : {(a + b) * 0.5, (b + c) * 0.5, (c + a) * 0.5, (a + b + c) * (1.0 / 3.0)}) most = std::max(most, whole.nearest(p).away);
        }
        return std::nextafter(float(most), std::numeric_limits<float>::infinity());
    }

private:
    void weld(const ShadowRegion& r, const std::vector<std::uint8_t>& shared) {
        std::vector<std::uint32_t> used(in_.index.begin() + r.first, in_.index.begin() + r.first + r.count);
        std::sort(used.begin(), used.end());
        used.erase(std::unique(used.begin(), used.end()), used.end());
        using Key = std::tuple<std::array<std::uint32_t, 3>, std::array<std::uint32_t, 8>, std::uint32_t>;
        std::vector<Key> keys;
        keys.reserve(used.size());
        for (const std::uint32_t v : used) keys.emplace_back(place_key(in_.verts[v]), skin_key(in_.verts[v]), v);
        std::sort(keys.begin(), keys.end());
        std::vector<std::uint32_t> name(used.size());
        std::vector<std::array<std::uint32_t, 8>> skins;
        const auto slot = [&](std::uint32_t v) { return std::size_t(std::lower_bound(used.begin(), used.end(), v) - used.begin()); };
        for (std::size_t k = 0; k < keys.size(); ++k) {
            const std::uint32_t v = std::get<2>(keys[k]);
            const bool same_place = k > 0 && std::get<0>(keys[k]) == std::get<0>(keys[k - 1]);
            if (!same_place || std::get<1>(keys[k]) != std::get<1>(keys[k - 1])) {
                const ShadowVertex& s = in_.verts[v];
                vertex_.push_back(v);
                points_.push_back({double(s.pos[0]), double(s.pos[1]), double(s.pos[2])});
                bone_.push_back(main_bone(s));
                skins.push_back(std::get<1>(keys[k]));
                fixed_.push_back(same_place);
                if (same_place) fixed_[fixed_.size() - 2] = 1;
            }
            if (shared[v]) fixed_.back() = 1;
            name[slot(v)] = std::uint32_t(vertex_.size() - 1);
        }
        std::vector<std::array<std::uint32_t, 8>> known = skins;
        std::sort(known.begin(), known.end());
        for (const auto& k : skins) skin_.push_back(std::uint32_t(std::lower_bound(known.begin(), known.end(), k) - known.begin()));
        std::vector<std::pair<Tri, std::uint32_t>> order;
        for (std::uint32_t k = r.first; k + 2 < r.first + r.count; k += 3) {
            Tri t{name[slot(in_.index[k])], name[slot(in_.index[k + 1])], name[slot(in_.index[k + 2])]};
            if (t[0] == t[1] || t[1] == t[2] || t[0] == t[2]) continue;
            tris_.push_back(t);
            std::sort(t.begin(), t.end());
            order.emplace_back(t, std::uint32_t(tris_.size() - 1));
        }
        std::sort(order.begin(), order.end());
        std::vector<std::uint8_t> twice(tris_.size(), 0);
        for (std::size_t k = 1; k < order.size(); ++k) twice[order[k].second] = order[k].first == order[k - 1].first;
        std::size_t kept = 0;
        for (std::size_t t = 0; t < tris_.size(); ++t)
            if (!twice[t]) tris_[kept++] = tris_[t];
        tris_.resize(kept);
    }

    void find_edges() {
        shape_.resize(points_.size());
        area_.assign(points_.size(), 0.0);
        rim_.assign(points_.size(), 0);
        for (const Tri& t : tris_) {
            const P3 n = outer(points_[t[1]] - points_[t[0]], points_[t[2]] - points_[t[0]]);
            const double twice = std::sqrt(inner(n, n));
            if (!(twice > 0.0)) continue;
            const P3 unit = n * (1.0 / twice);
            for (const std::uint32_t v : t) {
                shape_[v].plane(unit, -inner(unit, points_[t[0]]), twice * 0.5);
                area_[v] += twice * 0.5;
            }
        }
        std::vector<std::tuple<std::uint32_t, std::uint32_t, std::uint32_t>> edges;
        for (std::uint32_t t = 0; t < tris_.size(); ++t)
            for (std::size_t k = 0; k < 3; ++k) {
                const std::uint32_t a = tris_[t][k], b = tris_[t][(k + 1) % 3];
                edges.emplace_back(std::min(a, b), std::max(a, b), t);
            }
        std::sort(edges.begin(), edges.end());
        for (std::size_t k = 0; k < edges.size();) {
            const auto [a, b, t] = edges[k];
            std::size_t end = k + 1;
            while (end < edges.size() && std::get<0>(edges[end]) == a && std::get<1>(edges[end]) == b) ++end;
            if (end - k > 2) fixed_[a] = fixed_[b] = 1;
            if (end - k == 1) {
                ++rim_[a];
                ++rim_[b];
                const P3 along = points_[b] - points_[a];
                const P3 n = outer(along, outer(points_[tris_[t][1]] - points_[tris_[t][0]], points_[tris_[t][2]] - points_[tris_[t][0]]));
                const double size = std::sqrt(inner(n, n));
                if (size > 0.0)
                    for (const std::uint32_t v : {a, b}) shape_[v].plane(n * (1.0 / size), -inner(n, points_[a]) / size, inner(along, along));
            }
            k = end;
        }
        for (std::size_t v = 0; v < rim_.size(); ++v)
            if (rim_[v] > 2) fixed_[v] = 1;
    }

    std::vector<std::uint32_t> ring(std::uint32_t v) const {
        std::vector<std::uint32_t> out;
        for (const std::uint32_t t : around_[v])
            for (const std::uint32_t o : tris_[t])
                if (o != v) out.push_back(o);
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }

    void offer(std::priority_queue<Step>& next, std::uint32_t from, std::uint32_t to) const {
        if (fixed_[from] || bone_[from] != bone_[to]) return;
        Quadric q = shape_[from];
        q.add(shape_[to]);
        const P3 d = points_[to] - points_[from];
        const double bend = bend_after(from, to);
        next.push({std::max(0.0, q.at(points_[to])) + bend * bend * area_[from], inner(d, d), from, to, age_[from], age_[to]});
    }

    double bend_of(std::uint32_t v, const P3& at, const Tri& t) const {
        return bend_at(in_.verts[vertex_[v]], at, {&in_.verts[vertex_[t[0]]], &in_.verts[vertex_[t[1]]], &in_.verts[vertex_[t[2]]]}, {points_[t[0]], points_[t[1]], points_[t[2]]});
    }

    double bend_after(std::uint32_t from, std::uint32_t to) const {
        bool rigid = true;
        for (const std::uint32_t t : around_[from])
            for (const std::uint32_t v : tris_[t]) rigid = rigid && skin_[v] == skin_[from];
        if (rigid) return 0.0;
        double away = 1e300, bend = 0.0;
        for (const std::uint32_t t : around_[from]) {
            Tri then = tris_[t];
            if (then[0] == to || then[1] == to || then[2] == to) continue;
            std::replace(then.begin(), then.end(), from, to);
            const P3 at = near_point(points_[from], points_[then[0]], points_[then[1]], points_[then[2]]), d = points_[from] - at;
            const double off = inner(d, d);
            if (off >= away) continue;
            away = off;
            bend = bend_of(from, at, then);
        }
        return bend;
    }

    void offer_from(std::priority_queue<Step>& next, std::uint32_t v) const {
        if (fixed_[v] || into_[v] != v) return;
        for (const std::uint32_t n : ring(v)) offer(next, v, n);
    }

    bool allowed(std::uint32_t from, std::uint32_t to) const {
        std::size_t joined = 0;
        for (const std::uint32_t t : around_[from]) {
            const Tri& now = tris_[t];
            if (now[0] == to || now[1] == to || now[2] == to) {
                ++joined;
                continue;
            }
            std::array<P3, 3> then;
            for (std::size_t k = 0; k < 3; ++k) then[k] = points_[now[k] == from ? to : now[k]];
            const P3 was = outer(points_[now[1]] - points_[now[0]], points_[now[2]] - points_[now[0]]);
            const P3 is = outer(then[1] - then[0], then[2] - then[0]);
            if (!(inner(was, is) > kLeastTurn * std::sqrt(inner(was, was) * inner(is, is)))) return false;
        }
        if (joined == 0 || (rim_[from] && joined != 1)) return false;
        const std::vector<std::uint32_t> a = ring(from), b = ring(to);
        std::vector<std::uint32_t> both;
        std::set_intersection(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(both));
        return both.size() == joined;
    }

    void merge(std::uint32_t from, std::uint32_t to) {
        for (const std::uint32_t t : around_[from]) {
            Tri& now = tris_[t];
            if (now[0] == to || now[1] == to || now[2] == to) {
                alive_[t] = 0;
                --left_;
                for (const std::uint32_t v : now)
                    if (v != from) around_[v].erase(std::find(around_[v].begin(), around_[v].end(), t));
                continue;
            }
            std::replace(now.begin(), now.end(), from, to);
            around_[to].push_back(t);
        }
        around_[from].clear();
        shape_[to].add(shape_[from]);
        area_[to] += area_[from];
        into_[from] = to;
        ++age_[from];
        ++age_[to];
    }

    const ShadowSource& in_;
    std::vector<P3> points_;
    std::vector<std::uint32_t> vertex_, bone_, skin_, into_, age_, rim_;
    std::vector<std::uint8_t> fixed_, alive_;
    std::vector<Tri> tris_, first_;
    std::vector<std::vector<std::uint32_t>> around_;
    std::vector<Quadric> shape_;
    std::vector<double> area_;
    std::size_t left_ = 0;
};

bool sound(const ShadowSource& in, const ShadowRegion& r) {
    if (r.count == 0 || r.count % 3 != 0 || r.first > in.index.size() || r.count > in.index.size() - r.first) return false;
    for (std::size_t k = r.first; k < std::size_t(r.first) + r.count; ++k) {
        if (in.index[k] >= in.verts.size()) return false;
        const ShadowVertex& v = in.verts[in.index[k]];
        for (const float f : v.pos)
            if (!std::isfinite(f)) return false;
        for (const float f : v.weight)
            if (!std::isfinite(f)) return false;
    }
    return true;
}

std::vector<std::uint32_t> twins(const ShadowSource& in) {
    std::vector<std::uint32_t> of(in.regions.size()), order;
    std::iota(of.begin(), of.end(), 0u);
    const auto range = [&](std::uint32_t r) { return in.index.begin() + in.regions[r].first; };
    for (std::uint32_t r = 0; r < of.size(); ++r)
        if (in.regions[r].count && in.regions[r].first <= in.index.size() && in.regions[r].count <= in.index.size() - in.regions[r].first) order.push_back(r);
    std::stable_sort(order.begin(), order.end(), [&](std::uint32_t a, std::uint32_t b) {
        return std::lexicographical_compare(range(a), range(a) + in.regions[a].count, range(b), range(b) + in.regions[b].count);
    });
    for (std::size_t k = 1; k < order.size(); ++k)
        if (std::equal(range(order[k]), range(order[k]) + in.regions[order[k]].count, range(order[k - 1]), range(order[k - 1]) + in.regions[order[k - 1]].count))
            of[order[k]] = of[order[k - 1]];
    return of;
}

std::vector<std::uint8_t> shared_places(const ShadowSource& in, const std::vector<std::uint32_t>& twin) {
    std::vector<std::tuple<std::array<std::uint32_t, 3>, std::uint32_t, std::uint32_t>> uses;
    for (std::uint32_t r = 0; r < in.regions.size(); ++r) {
        if (twin[r] != r) continue;
        const std::size_t end = std::min(in.index.size(), std::size_t(in.regions[r].first) + in.regions[r].count);
        for (std::size_t k = in.regions[r].first; k < end; ++k)
            if (in.index[k] < in.verts.size()) uses.emplace_back(place_key(in.verts[in.index[k]]), r, in.index[k]);
    }
    std::sort(uses.begin(), uses.end());
    std::vector<std::uint8_t> shared(in.verts.size(), 0);
    for (std::size_t k = 0; k < uses.size();) {
        std::size_t end = k + 1;
        while (end < uses.size() && std::get<0>(uses[end]) == std::get<0>(uses[k])) ++end;
        if (std::get<1>(uses[end - 1]) != std::get<1>(uses[k]))
            for (std::size_t j = k; j < end; ++j) shared[std::get<2>(uses[j])] = 1;
        k = end;
    }
    return shared;
}

}

ShadowLists simplify_shadow(const ShadowSource& in, const std::atomic<bool>* stop) {
    ShadowLists out;
    const std::vector<std::uint32_t> twin = twins(in);
    const std::vector<std::uint8_t> shared = shared_places(in, twin);
    std::vector<std::uint8_t> wanted(in.regions.size(), 0);
    for (std::size_t r = 0; r < in.regions.size(); ++r)
        if (!in.regions[r].whole) wanted[twin[r]] = 1;
    for (auto& l : out.level) l.assign(in.regions.size(), ShadowRange{});
    for (std::size_t r = 0; r < in.regions.size(); ++r) {
        if (!wanted[r] || !sound(in, in.regions[r])) continue;
        Piece piece(in, in.regions[r], shared);
        if (piece.empty()) continue;
        std::size_t before = in.regions[r].count / 3;
        for (std::size_t l = 0; l < kShadowLevels; ++l) {
            if (l > 0) out.level[l][r] = out.level[l - 1][r];
            if (!piece.shrink(std::size_t(in.regions[r].count / 3) >> (l + 1), stop)) return {};
            if (piece.left() >= before) continue;
            before = piece.left();
            ShadowRange& now = out.level[l][r];
            now.first = std::uint32_t(out.index.size());
            now.count = std::uint32_t(piece.left() * 3);
            now.full = false;
            piece.put(out.index);
            now.error = piece.error();
        }
    }
    for (std::size_t r = in.regions.size(); r-- > 0;)
        for (auto& l : out.level) l[r] = in.regions[r].whole ? ShadowRange{} : l[twin[r]];
    if (!in.names.empty())
        for (std::uint32_t& i : out.index) i = in.names[i];
    return out;
}

const ShadowRange* shadow_range(const ShadowLists& lists, std::size_t region, float texels_per_unit, float most_texels) {
    for (std::size_t l = kShadowLevels; l-- > 0;) {
        if (region >= lists.level[l].size()) continue;
        const ShadowRange& r = lists.level[l][region];
        if (!r.full && r.error * texels_per_unit <= most_texels) return &r;
    }
    return nullptr;
}

namespace {

std::atomic<std::size_t> held_bytes{0};

std::size_t bytes_for(std::size_t vertices, std::size_t indices) {
    return vertices * (sizeof(ShadowVertex) + sizeof(std::uint32_t)) + indices * 2 * sizeof(std::uint32_t);
}

class ShadowWorker {
public:
    static ShadowWorker& instance() {
        static ShadowWorker worker;
        return worker;
    }
    ~ShadowWorker() {
        {
            const std::lock_guard<std::mutex> hold(lock_);
            stop_.store(true);
        }
        wake_.notify_all();
        if (thread_.joinable()) thread_.join();
    }
    void push(const std::shared_ptr<ShadowJob>& job) {
        {
            const std::lock_guard<std::mutex> hold(lock_);
            jobs_.push_back(job);
            if (!thread_.joinable()) thread_ = std::thread([this] { run(); });
        }
        wake_.notify_one();
    }

private:
    void run() {
        for (;;) {
            std::shared_ptr<ShadowJob> job;
            {
                std::unique_lock<std::mutex> hold(lock_);
                wake_.wait(hold, [this] { return stop_.load() || !jobs_.empty(); });
                if (stop_.load()) return;
                job = jobs_.front().lock();
                jobs_.pop_front();
            }
            if (!job) continue;
            try {
                job->lists = simplify_shadow(job->source, &stop_);
            } catch (const std::exception&) {
                job->lists = {};
            }
            job->source = {};
            const std::size_t now = std::min(job->held, job->lists.bytes());
            held_bytes -= job->held - now;
            job->held = now;
            job->done.store(true, std::memory_order_release);
        }
    }

    std::mutex lock_;
    std::condition_variable wake_;
    std::deque<std::weak_ptr<ShadowJob>> jobs_;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

}

const ShadowSwitches& shadow_switches() {
#if defined(__ANDROID__)
    constexpr bool phone = true;
#else
    constexpr bool phone = false;
#endif
    static const ShadowSwitches s{std::getenv("OMC_SHADOW_LOD_OLD") != nullptr, std::getenv("OMC_SHADOW_LOD_ON") != nullptr, phone};
    return s;
}

ShadowJob::~ShadowJob() { held_bytes -= held; }

std::size_t shadow_list_cap() {
    static const std::size_t cap = [] {
        const char* e = std::getenv("OMC_SHADOW_LOD_MB");
        return e ? std::size_t(std::clamp(std::atoi(e), 0, 1024)) << 20 : kShadowListCap;
    }();
    return cap;
}

std::size_t shadow_list_bytes() { return held_bytes.load(); }

bool shadow_list_room(std::size_t vertices, std::size_t indices) { return held_bytes.load() + bytes_for(vertices, indices) <= shadow_list_cap(); }

std::shared_ptr<ShadowJob> ask_shadow_lists(ShadowSource&& source) {
    const std::size_t want = std::max(bytes_for(source.verts.size(), source.index.size()), source.bytes()) + source.regions.size() * kShadowLevels * sizeof(ShadowRange);
    if (held_bytes.load() + want > shadow_list_cap()) return nullptr;
    auto job = std::make_shared<ShadowJob>();
    job->source = std::move(source);
    job->held = want;
    held_bytes += want;
    ShadowWorker::instance().push(job);
    return job;
}

}
