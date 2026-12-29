#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <type_traits>
#include <vector>

#include "omc/app/hud_render.hpp"

namespace omc::app {

inline float hud_message_fade(const HudMessageLine& m, float fade_s) {
    if (fade_s <= 0.0f || m.ttl0 <= 0.0f || m.ttl <= 0.0f) return 1.0f;
    if (m.ttl >= fade_s) return 1.0f;
    const float f = m.ttl / fade_s;
    return f < 0.0f ? 0.0f : f;
}

class HudFrameKey {
public:
    std::vector<std::uint8_t> bytes;
    std::size_t base_end = 0, minimap_end = 0;

    template <class T>
    void put(T v) {
        static_assert(std::is_arithmetic_v<T>);
        raw(&v, sizeof(v));
    }
    void raw(const void* p, std::size_t n);
    void text(const std::string& s) {
        put(s.size());
        raw(s.data(), s.size());
    }
    void sampled(const std::vector<std::uint8_t>& v, std::size_t step);

    bool same_base(const HudFrameKey& o) const;
    bool same_minimap(const HudFrameKey& o) const;
    bool same(const HudFrameKey& o) const;
    void clear() {
        bytes.clear();
        base_end = minimap_end = 0;
    }
};

struct HudSpan {
    int x0 = 0, x1 = 0;
    bool empty() const { return x1 <= x0; }
    void add(int a, int b) {
        if (b <= a) return;
        if (empty()) {
            x0 = a;
            x1 = b;
            return;
        }
        x0 = std::min(x0, a);
        x1 = std::max(x1, b);
    }
};

class HudFrame {
public:
    const std::vector<std::uint8_t>& pixels() const { return pixels_; }
    const std::vector<HudSpan>& spans() const { return spans_; }
    std::size_t paints() const { return paints_; }
    std::size_t base_builds() const { return base_builds_; }
    std::size_t minimap_builds() const { return minimap_builds_; }

private:
    friend class HudRender;
    friend struct HudFrameMarks;
    friend struct HudPainter;

    bool base_ready() const { return base_ready_; }
    void restore_base();
    void keep_base(std::uint32_t out_w, std::uint32_t out_h);
    bool paste_minimap(const HudRect& mm);
    void keep_minimap(const HudRect& mm);
    void mark(int x0, int y0, int x1, int y1);
    void join_spans();

    std::vector<std::uint8_t> pixels_, base_, minimap_;
    std::vector<HudSpan> spans_, base_spans_, dirty_;
    HudFrameKey key_, next_;
    int w_ = 0, h_ = 0;
    bool base_ready_ = false, minimap_ready_ = false;
    std::size_t paints_ = 0, base_builds_ = 0, minimap_builds_ = 0;
};

void hud_frame_key(HudFrameKey& key, const HudContent& content, const sim::World& world, float map_w,
                   float map_h, std::uint32_t out_w, std::uint32_t out_h, const CameraFootprint* cam,
                   const MinimapBackdrop* backdrop, const ConsolePanel* console);

}
