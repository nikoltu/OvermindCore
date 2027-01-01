#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

namespace omc::ui {

struct PaintHash {
    std::uint64_t h = 0x9E3779B97F4A7C15ull;
    void word(std::uint64_t v) {
        h = (h ^ v) * 0xFF51AFD7ED558CCDull;
        h ^= h >> 32;
    }
    template <class... T>
    void add(T... v) {
        (word(std::uint64_t(v)), ...);
    }
    void real(float v) {
        std::uint32_t u = 0;
        std::memcpy(&u, &v, sizeof u);
        word(u);
    }
    template <class... T>
    void reals(T... v) {
        (real(v), ...);
    }
    void text(const char* p, std::size_t n) {
        word(n);
        while (n) {
            std::uint64_t v = 0;
            const std::size_t k = std::min<std::size_t>(n, 8);
            std::memcpy(&v, p, k);
            word(v);
            p += k;
            n -= k;
        }
    }
    void pixels(const std::uint8_t* p, std::size_t bytes) {
        word(bytes);
        if (!p || bytes < 8) return;
        const std::size_t span = bytes - 8;
        for (std::size_t i = 0; i < 24; ++i) {
            std::uint64_t v = 0;
            std::memcpy(&v, p + span * i / 23, 8);
            word(v);
        }
    }
    void every(const std::uint8_t* p, std::size_t bytes) {
        constexpr std::size_t kStride = 32;
        word(bytes);
        for (std::size_t i = 0; i + 8 <= bytes; i += kStride) {
            std::uint64_t v = 0;
            std::memcpy(&v, p + i, 8);
            word(v);
        }
    }
    void image(const std::uint8_t* p, std::uint32_t w, std::uint32_t hgt) {
        add(reinterpret_cast<std::uintptr_t>(p), w, hgt);
        pixels(p, std::size_t(w) * hgt * 4);
    }
};

struct PaintRect {
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool empty() const { return x1 <= x0 || y1 <= y0; }
    long long area() const { return empty() ? 0 : (long long)(x1 - x0) * (y1 - y0); }
};

struct PaintProbe {
    static constexpr int kTile = 32;
    static constexpr int kLayers = 2;
    bool on = false;
    bool whole = false;
    int layer = 0;
    int w = 0, h = 0, ox = 0, oy = 0, cols = 0, rows = 0;
    std::vector<std::uint64_t> now[kLayers], before[kLayers];
    std::vector<std::uint8_t> late;

    struct Op {
        std::uint64_t key = 0;
        PaintRect box;
        std::size_t up = 0, end = 0;
        int result = 0;
    };
    static constexpr std::size_t kNoOp = std::size_t(-1);
    std::vector<Op> ops;
    std::size_t op_open = kNoOp, op_at = 0;
    bool replay = false;

    void grow(int x0, int y0, int x1, int y1) {
        if (op_open == kNoOp || x1 <= x0 || y1 <= y0) return;
        PaintRect& b = ops[op_open].box;
        b = b.empty() ? PaintRect{x0, y0, x1, y1} : PaintRect{std::min(b.x0, x0), std::min(b.y0, y0), std::max(b.x1, x1), std::max(b.y1, y1)};
    }
    std::size_t op_begin(std::uint64_t key) {
        ops.push_back(Op{key, {}, op_open, 0, 0});
        op_open = ops.size() - 1;
        return op_open;
    }
    void op_end(std::size_t at, int result) {
        ops[at].result = result;
        ops[at].end = ops.size();
        op_open = ops[at].up;
        const PaintRect b = ops[at].box;
        grow(b.x0, b.y0, b.x1, b.y1);
    }
    bool op_skip(std::uint64_t key, const PaintRect& region, int& result) {
        if (!replay) return false;
        if (op_at >= ops.size() || ops[op_at].key != key) {
            replay = false;
            return false;
        }
        const Op& o = ops[op_at];
        const bool hit = o.box.x0 < region.x1 && region.x0 < o.box.x1 && o.box.y0 < region.y1 && region.y0 < o.box.y1;
        op_at = hit ? op_at + 1 : o.end;
        result = o.result;
        return !hit;
    }

    void begin(int view_w, int view_h) {
        if (view_w != w || view_h != h) forget();
        w = view_w;
        h = view_h;
        cols = (w + kTile - 1) / kTile;
        rows = (h + kTile - 1) / kTile;
        for (auto& t : now) t.assign(std::size_t(cols) * std::size_t(rows), 0);
        ox = oy = layer = 0;
        whole = false;
        ops.clear();
        op_open = kNoOp;
    }
    void forget() {
        for (auto& t : before) t.clear();
        late.clear();
    }
    void leave(const std::vector<PaintRect>& rects) {
        late.assign(rects.empty() ? 0 : std::size_t(cols) * std::size_t(rows), 0);
        for (const PaintRect& r : rects)
            for (int y = r.y0 / kTile; y * kTile < r.y1; ++y)
                for (int x = r.x0 / kTile; x * kTile < r.x1; ++x) late[std::size_t(y) * std::size_t(cols) + std::size_t(x)] = 1;
    }
    void note(int x0, int y0, int x1, int y1, std::uint64_t v) {
        x0 = std::max(x0 - ox, 0);
        y0 = std::max(y0 - oy, 0);
        x1 = std::min(x1 - ox, w);
        y1 = std::min(y1 - oy, h);
        if (x1 <= x0 || y1 <= y0) return;
        grow(x0 + ox, y0 + oy, x1 + ox, y1 + oy);
        const int c0 = x0 / kTile, c1 = (x1 - 1) / kTile, r1 = (y1 - 1) / kTile;
        for (int r = y0 / kTile; r <= r1; ++r) {
            std::uint64_t* t = &now[layer][std::size_t(r) * std::size_t(cols)];
            for (int c = c0; c <= c1; ++c) {
                const std::uint64_t k = (t[c] ^ v) * 0xFF51AFD7ED558CCDull;
                t[c] = k ^ (k >> 29);
            }
        }
    }
    std::vector<PaintRect> changed(std::size_t most);
    void keep() {
        for (int i = 0; i < kLayers; ++i) before[i].swap(now[i]);
    }
};

inline PaintProbe& paint_probe() {
    static PaintProbe p;
    return p;
}

inline bool probe_raw_paint() {
    PaintProbe& p = paint_probe();
    if (p.on) {
        p.whole = true;
        constexpr int kFar = 1 << 28;
        p.grow(-kFar, -kFar, kFar, kFar);
    }
    return p.on;
}

struct PaintOpScope {
    int result = 0;
    explicit PaintOpScope(std::uint64_t key) {
        PaintProbe& p = paint_probe();
        if (p.on) at_ = p.op_begin(key);
    }
    ~PaintOpScope() {
        if (at_ != PaintProbe::kNoOp) paint_probe().op_end(at_, result);
    }
    PaintOpScope(const PaintOpScope&) = delete;
    PaintOpScope& operator=(const PaintOpScope&) = delete;

private:
    std::size_t at_ = PaintProbe::kNoOp;
};

inline bool& paint_premultiplied() {
    static bool on = false;
    return on;
}

}
