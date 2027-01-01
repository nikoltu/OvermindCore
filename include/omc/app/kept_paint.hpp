#pragma once

#include <cstdint>
#include <functional>
#include <vector>

#include "omc/ui/paint_probe.hpp"

namespace omc::app {

class KeptPaint {
public:
    using Draw = std::function<void(std::vector<std::uint8_t>&)>;

    static bool old();
    static bool canvas_old();
    static void black(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h);

    void run(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h, const Draw& draw);
    void run_solid(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h, const Draw& draw);
    void run_over(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h, const Draw& draw, bool same_under);
    bool holds(std::uint32_t w, std::uint32_t h) const { return !under_.empty() && under_.size() == std::size_t(w) * h * 4 && kept_.size() == under_.size(); }
    void forget();
    long long painted() const { return painted_; }

private:
    void repaint(std::uint32_t w, std::uint32_t h, const Draw& draw);
    void hand_over(std::vector<std::uint8_t>& out);

    ui::PaintProbe probe_;
    std::vector<std::uint8_t> under_, kept_;
    std::vector<ui::PaintRect> rects_;
    std::uint64_t serial_ = 0;
    long long painted_ = 0;
};

}
