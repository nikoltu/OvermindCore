#include "omc/render/surface_pictures.hpp"

#include <algorithm>

namespace omc::render {

std::vector<std::uint8_t> fit_picture(const SurfacePicture& in, std::uint32_t w, std::uint32_t h) {
    if (in.w == w && in.h == h) return *in.rgba;
    struct Step {
        std::uint32_t lo = 0, hi = 0, part = 0;
    };
    const auto steps = [](std::uint32_t from, std::uint32_t to) {
        std::vector<Step> out(to);
        const float scale = float(from) / float(to);
        for (std::uint32_t i = 0; i < to; ++i) {
            const float at = std::max(0.0f, (float(i) + 0.5f) * scale - 0.5f);
            Step& s = out[i];
            s.lo = std::min(std::uint32_t(at), from - 1);
            s.hi = std::min(s.lo + 1, from - 1);
            s.part = std::uint32_t(std::clamp((at - float(s.lo)) * 256.0f + 0.5f, 0.0f, 256.0f));
        }
        return out;
    };
    const std::vector<Step> across = steps(in.w, w), down = steps(in.h, h);
    std::vector<std::uint8_t> out(std::size_t(w) * h * 4);
    const std::size_t n = std::size_t(w) * 4;
    std::vector<std::uint32_t> above(n), below(n);
    std::uint32_t above_at = in.h, below_at = in.h;
    const auto widen = [&](std::uint32_t y, std::vector<std::uint32_t>& row) {
        const std::uint8_t* src = in.rgba->data() + std::size_t(y) * in.w * 4;
        std::uint32_t* to = row.data();
        for (const Step& s : across) {
            const std::uint8_t *a = src + std::size_t(s.lo) * 4, *b = src + std::size_t(s.hi) * 4;
            for (int c = 0; c < 4; ++c) to[c] = a[c] * (256 - s.part) + b[c] * s.part;
            to += 4;
        }
    };
    for (std::uint32_t y = 0; y < h; ++y) {
        const Step& s = down[y];
        if (s.lo == below_at) {
            above.swap(below);
            std::swap(above_at, below_at);
        }
        if (s.lo != above_at) widen(above_at = s.lo, above);
        if (s.hi != below_at) widen(below_at = s.hi, below);
        const std::uint32_t *a = above.data(), *b = below.data();
        std::uint8_t* to = out.data() + std::size_t(y) * n;
        const std::uint32_t wb = s.part, wa = 256 - wb;
        for (std::size_t i = 0; i < n; ++i) to[i] = std::uint8_t((a[i] * wa + b[i] * wb + 32768) >> 16);
    }
    return out;
}

}
