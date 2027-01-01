#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <utility>
#include <vector>

#include "omc/ui/paint_probe.hpp"

namespace omc::render {

struct StaleArea {
    static constexpr std::size_t kMost = 256;
    std::vector<ui::PaintRect> rects;

    static bool holds(const ui::PaintRect& a, const ui::PaintRect& b) { return a.x0 <= b.x0 && a.y0 <= b.y0 && a.x1 >= b.x1 && a.y1 >= b.y1; }
    void add(const ui::PaintRect& r) {
        if (r.empty()) return;
        for (const ui::PaintRect& had : rects)
            if (holds(had, r)) return;
        rects.erase(std::remove_if(rects.begin(), rects.end(), [&r](const ui::PaintRect& had) { return holds(r, had); }), rects.end());
        rects.push_back(r);
        if (rects.size() <= kMost) return;
        ui::PaintRect all = rects.front();
        for (const ui::PaintRect& had : rects)
            all = ui::PaintRect{std::min(all.x0, had.x0), std::min(all.y0, had.y0), std::max(all.x1, had.x1), std::max(all.y1, had.y1)};
        rects.assign(1, all);
    }
    std::uint64_t bytes() const {
        std::uint64_t n = 0;
        for (const ui::PaintRect& r : rects) n += std::uint64_t(r.area()) * 4;
        return n;
    }
    bool clean() const { return rects.empty(); }
    ui::PaintRect take(std::uint64_t most) {
        ui::PaintRect& r = rects.front();
        const std::uint64_t row = std::uint64_t(r.x1 - r.x0) * 4;
        const int rows = int(std::clamp<std::uint64_t>(most / row, 1, std::uint64_t(r.y1 - r.y0)));
        const ui::PaintRect out{r.x0, r.y0, r.x1, r.y0 + rows};
        r.y0 = out.y1;
        if (r.empty()) rects.erase(rects.begin());
        return out;
    }
};

struct UploadPace {
    static constexpr double kMostMs = 2.0;
    static constexpr std::uint64_t kPiece = 128 * 1024;
    static constexpr int kMostWaits = 30;

    double bytes_per_ms = 1048576.0;
    std::uint64_t bytes = 0;
    double ms = 0.0;
    int waits = 0;

    static bool old() {
        static const bool v = std::getenv("OMC_WINDOW_WHOLE_OLD") != nullptr;
        return v;
    }
    static double now() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

    void begin() {
        bytes = 0;
        ms = 0.0;
    }
    bool at_once(std::uint64_t want) const { return old() || waits >= kMostWaits || double(want) <= bytes_per_ms * kMostMs; }
    bool more() const { return ms < kMostMs; }
    void did(std::uint64_t n, double took) {
        bytes += n;
        ms += took;
    }
    void end(bool whole) {
        waits = whole ? 0 : waits + 1;
        if (bytes >= kPiece && ms > 0.0) bytes_per_ms = 0.5 * bytes_per_ms + 0.5 * double(bytes) / ms;
    }
};

struct SliceCanvas {
    StaleArea shown, spare;
    bool has_spare = false, seen = false, valid = false;

    void want(bool wanted, const ui::PaintRect& all) {
        if (wanted && !valid) {
            shown.rects.assign(1, all);
            if (has_spare) spare.rects.assign(1, all);
        }
        valid = wanted;
    }
    void dirty(const ui::PaintRect& r) {
        shown.add(r);
        if (has_spare) spare.add(r);
    }
};

template <class Copy, class MakeSpare, class Swap, class Clock>
bool slice_step(UploadPace& pace, SliceCanvas (&c)[2], const bool (&want)[2], const ui::PaintRect& all, bool live, const Copy& copy, const MakeSpare& make_spare,
                const Swap& swap, const Clock& clock) {
    pace.begin();
    const auto timed = [&](std::uint64_t bytes, const auto& run) {
        const double from = clock();
        run();
        pace.did(bytes, clock() - from);
    };
    std::uint64_t total = 0;
    for (int n = 0; n < 2; ++n) total += want[n] ? c[n].shown.bytes() : 0;
    const bool at_once = !live || pace.at_once(total);
    bool whole = true;
    for (int n = 0; n < 2; ++n) {
        if (!want[n]) continue;
        const bool aside = !at_once && c[n].seen;
        if (aside && !c[n].has_spare) {
            timed(0, [&] { make_spare(n); });
            c[n].has_spare = true;
            c[n].spare.rects.assign(1, all);
        }
        StaleArea& left = aside ? c[n].spare : c[n].shown;
        while (!left.clean() && (at_once || pace.more())) {
            const ui::PaintRect r = left.take(at_once ? ~std::uint64_t(0) : UploadPace::kPiece);
            timed(std::uint64_t(r.area()) * 4, [&] { copy(n, aside, r); });
        }
        whole = whole && left.clean();
    }
    if (whole)
        for (int n = 0; n < 2; ++n) {
            if (want[n] && c[n].seen && !at_once) {
                swap(n);
                std::swap(c[n].shown, c[n].spare);
            }
            c[n].seen = want[n];
        }
    pace.end(whole);
    return whole;
}

}
