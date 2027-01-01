#include "omc/app/kept_paint.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <utility>

#include "omc/app/overlay_draw.hpp"
#include "omc/render/menu_layers.hpp"
#include "omc/ui/layout_paint.hpp"

namespace omc::app {

namespace {

constexpr std::size_t kMostRects = 8;

struct ProbeScope {
    ui::PaintProbe& mine;
    explicit ProbeScope(ui::PaintProbe& p) : mine(p) { std::swap(ui::paint_probe(), mine); }
    ~ProbeScope() {
        ui::paint_probe().on = false;
        std::swap(ui::paint_probe(), mine);
    }
    ProbeScope(const ProbeScope&) = delete;
    ProbeScope& operator=(const ProbeScope&) = delete;
};

struct PartScope {
    ui::PaintRegion region = ui::paint_region();
    std::vector<draw::ClipRect> clips;
    explicit PartScope(const ui::PaintRect& r) {
        clips.swap(draw::clip_stack());
        ui::paint_region() = ui::PaintRegion{r.x0, r.y0, r.x1, r.y1};
        draw::clip_push(r.x0, r.y0, r.x1, r.y1);
    }
    ~PartScope() {
        ui::paint_region() = region;
        clips.swap(draw::clip_stack());
    }
    PartScope(const PartScope&) = delete;
    PartScope& operator=(const PartScope&) = delete;
};

}

bool KeptPaint::old() {
    static const bool v = [] {
        const char* e = std::getenv("OMC_KEPT_PAINT_OLD");
        return e && *e && *e != '0';
    }();
    return v;
}

void KeptPaint::forget() {
    probe_.forget();
    std::vector<std::uint8_t>().swap(under_);
    std::vector<std::uint8_t>().swap(kept_);
    serial_ = 0;
}

bool KeptPaint::canvas_old() {
    static const bool v = [] {
        const char* e = std::getenv("OMC_KEPT_CANVAS_OLD");
        return e && *e && *e != '0';
    }();
    return v || old();
}

void KeptPaint::black(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h) {
    out.assign(std::size_t(w) * h * 4, 0);
    for (std::size_t i = 3; i < out.size(); i += 4) out[i] = 255;
}

void KeptPaint::repaint(std::uint32_t w, std::uint32_t h, const Draw& draw) {
    const ProbeScope scope(probe_);
    ui::PaintProbe& probe = ui::paint_probe();
    probe.begin(int(w), int(h));
    probe.on = true;
    {
        const PartScope part({0, 0, int(w), int(h)});
        draw(kept_);
    }
    probe.on = false;
    rects_ = probe.changed(kMostRects);
    painted_ = 0;
    for (const ui::PaintRect& r : rects_) {
        for (int y = r.y0; y < r.y1; ++y) {
            const std::ptrdiff_t row = (std::ptrdiff_t(y) * std::ptrdiff_t(w) + r.x0) * 4, bytes = std::ptrdiff_t(r.x1 - r.x0) * 4;
            if (!under_.empty()) {
                std::copy_n(under_.begin() + row, bytes, kept_.begin() + row);
                continue;
            }
            std::fill_n(kept_.begin() + row, bytes, std::uint8_t(0));
            for (std::ptrdiff_t i = 3; i < bytes; i += 4) kept_[std::size_t(row + i)] = 255;
        }
        const PartScope part(r);
        draw(kept_);
        painted_ += r.area();
    }
    probe.keep();
}

void KeptPaint::hand_over(std::vector<std::uint8_t>& out) {
    render::CanvasNews& news = render::menu_layers().news;
    const std::uint64_t from = serial_;
    if (!rects_.empty() || !serial_) serial_ = ++news.last;
    if (!news.wanted) {
        out = kept_;
        return;
    }
    out.clear();
    news.picture = &kept_;
    news.from = from;
    news.serial = serial_;
    news.rects = rects_;
    ++news.handed;
    news.still += from == serial_;
}

void KeptPaint::run_solid(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h, const Draw& draw) {
    if (canvas_old() || ui::paint_probe().on) {
        black(out, w, h);
        return run(out, w, h, draw);
    }
    if (!under_.empty() || kept_.size() != std::size_t(w) * h * 4) {
        forget();
        black(kept_, w, h);
    }
    try {
        repaint(w, h, draw);
    } catch (...) {
        forget();
        throw;
    }
    hand_over(out);
}

void KeptPaint::run_over(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h, const Draw& draw, bool same_under) {
    if (!same_under && (!holds(w, h) || under_ != out)) {
        under_ = kept_ = out;
        probe_.forget();
    }
    try {
        repaint(w, h, draw);
    } catch (...) {
        forget();
        throw;
    }
    hand_over(out);
}

void KeptPaint::run(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h, const Draw& draw) {
    serial_ = 0;
    if (old() || ui::paint_probe().on || out.size() != std::size_t(w) * h * 4) {
        painted_ = (long long)(w)*h;
        draw(out);
        return;
    }
    const ProbeScope scope(probe_);
    ui::PaintProbe& probe = ui::paint_probe();
    if (kept_.size() != out.size() || under_ != out) {
        under_ = kept_ = out;
        probe.forget();
    }
    const ui::PaintRect all{0, 0, int(w), int(h)};
    probe.begin(int(w), int(h));
    probe.on = true;
    {
        const PartScope part(all);
        draw(out);
    }
    probe.on = false;
    painted_ = 0;
    for (const ui::PaintRect& r : probe.changed(kMostRects)) {
        for (int y = r.y0; y < r.y1; ++y) {
            const std::ptrdiff_t row = (std::ptrdiff_t(y) * std::ptrdiff_t(w) + r.x0) * 4;
            std::copy_n(under_.begin() + row, std::ptrdiff_t(r.x1 - r.x0) * 4, kept_.begin() + row);
        }
        const PartScope part(r);
        draw(kept_);
        painted_ += r.area();
    }
    probe.keep();
    out = kept_;
}

}
