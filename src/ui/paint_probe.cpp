#include "omc/ui/paint_probe.hpp"

namespace omc::ui {

namespace {

PaintRect joined(const PaintRect& a, const PaintRect& b) {
    return PaintRect{std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)};
}

}

std::vector<PaintRect> PaintProbe::changed(std::size_t most) {
    std::vector<PaintRect> out;
    const std::size_t n = std::size_t(cols) * std::size_t(rows);
    if (!n) return out;
    if (whole || before[0].size() != n || before[1].size() != n) {
        out.push_back(PaintRect{0, 0, w, h});
        return out;
    }
    std::vector<PaintRect> open;
    for (int r = 0; r < rows; ++r) {
        std::vector<PaintRect> runs;
        for (int c = 0; c < cols; ++c) {
            const std::size_t i = std::size_t(r) * std::size_t(cols) + std::size_t(c);
            if (now[0][i] == before[0][i] && now[1][i] == before[1][i] && (late.empty() || !late[i])) continue;
            if (!runs.empty() && runs.back().x1 >= c) runs.back().x1 = c + 1;
            else runs.push_back(PaintRect{c, r, c + 1, r + 1});
        }
        std::vector<PaintRect> next;
        for (PaintRect run : runs) {
            for (auto it = open.begin(); it != open.end();) {
                if (it->x0 < run.x1 && run.x0 < it->x1) {
                    run = joined(run, *it);
                    it = open.erase(it);
                } else {
                    ++it;
                }
            }
            next.push_back(run);
        }
        out.insert(out.end(), open.begin(), open.end());
        open = std::move(next);
    }
    out.insert(out.end(), open.begin(), open.end());
    const long long cheap = (long long)(cols) * rows / 24 + 1;
    while (out.size() > 1) {
        std::size_t bi = 0, bj = 1;
        long long best = -1;
        for (std::size_t i = 0; i < out.size(); ++i)
            for (std::size_t j = i + 1; j < out.size(); ++j) {
                const long long cost = joined(out[i], out[j]).area() - out[i].area() - out[j].area();
                if (best < 0 || cost < best) best = std::max(0ll, cost), bi = i, bj = j;
            }
        if (out.size() <= most && best > cheap) break;
        out[bi] = joined(out[bi], out[bj]);
        out.erase(out.begin() + std::ptrdiff_t(bj));
    }
    for (PaintRect& q : out) q = PaintRect{q.x0 * kTile, q.y0 * kTile, std::min(w, q.x1 * kTile), std::min(h, q.y1 * kTile)};
    return out;
}

}
