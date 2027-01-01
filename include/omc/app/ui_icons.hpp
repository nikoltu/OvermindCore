#pragma once

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <functional>
#include <iterator>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "omc/casc/storage.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/formats/dds.hpp"

namespace omc::app {

class IconAtlas {
public:
    struct Icon {
        std::uint32_t w = 0, h = 0;
        std::vector<std::uint8_t> rgba;
        bool ok() const { return w && h && rgba.size() == std::size_t(w) * h * 4; }
    };
    struct Size {
        std::uint32_t w = 0, h = 0;
        bool ok() const { return w && h; }
    };
    struct Own {};

    static constexpr std::uint64_t kHoldFrames = 60;

    IconAtlas() : pool_(shared()) {}
    explicit IconAtlas(Own) : pool_(std::make_shared<Pool>()) {}

    static void next_frame() {
        frame_counter().fetch_add(1, std::memory_order_relaxed);
        frame_thread().store(std::this_thread::get_id(), std::memory_order_relaxed);
    }
    static std::uint64_t frame() { return frame_counter().load(std::memory_order_relaxed); }
    static std::size_t default_limit() {
        static const std::size_t v = [] {
            if (std::getenv("OMC_ICON_LIMIT_OLD")) return std::size_t(0);
            const char* mb = std::getenv("OMC_ICON_LIMIT_MB");
            const long n = mb ? std::atol(mb) : 0;
            return std::size_t(n > 0 ? n : 128) << 20;
        }();
        return v;
    }

    const Icon& get(casc::Storage& store, const std::string& name) {
        Pool& p = *pool_;
        std::lock_guard<std::mutex> lk(p.m);
        const std::uint64_t now = p.start(store);
        const auto it = p.names.find(name);
        Entry* e = it != p.names.end() ? it->second : nullptr;
        if (!e) e = p.names[name] = p.open(store, name);
        else if (e->dropped) p.reload(store, *e);
        e->used = now;
        return e->icon;
    }

    template <class Make>
    const Icon& made(const std::string& name, const Make& make) {
        Pool& p = *pool_;
        std::lock_guard<std::mutex> lk(p.m);
        Entry& e = p.made[name];
        if (e.fresh || e.dropped) {
            if (e.dropped) p.back(e);
            p.fill(e, make());
        }
        e.used = frame();
        return e.icon;
    }

    Size measure(casc::Storage& store, const std::string& name) {
        Pool& p = *pool_;
        std::lock_guard<std::mutex> lk(p.m);
        p.start(store);
        const auto it = p.names.find(name);
        if (it != p.names.end()) return Size{it->second->icon.w, it->second->icon.h};
        Size size;
        first_file(name, [&](const std::string& path) {
            const formats::DdsInfo info = formats::dds_measure(store.read_by_name(path));
            size = Size{info.width, info.height};
        });
        return size;
    }

    void set_limit(std::size_t bytes) { pool_->limit = bytes; }
    std::size_t bytes() const { return pool_->bytes; }
    std::size_t peak_bytes() const { return pool_->peak; }
    std::size_t reloads() const { return pool_->reloads; }

private:
    struct Entry {
        Icon icon;
        std::string path;
        std::uint64_t used = 0, hold = kHoldFrames;
        bool dropped = false, fresh = true, from_map = false;
    };

    struct Pool {
        std::mutex m;
        std::deque<Entry> entries;
        std::unordered_map<std::string, Entry*> names, files;
        std::unordered_map<std::string, Entry> made;
        std::uint64_t opened = 0, overlay = 0, trimmed_at = 0;
        std::size_t limit = default_limit(), bytes = 0, peak = 0, reloads = 0;

        std::uint64_t start(casc::Storage& store) {
            if (store.opened_id() != opened || store.overlay_id() != overlay) rebase(store);
            const std::uint64_t now = frame();
            if (now != trimmed_at && frame_thread().load(std::memory_order_relaxed) == std::this_thread::get_id()) {
                trimmed_at = now;
                if (limit && bytes > limit) trim(now);
            }
            return now;
        }

        void rebase(casc::Storage& store) {
            const bool other = store.opened_id() != opened;
            opened = store.opened_id();
            overlay = store.overlay_id();
            const auto stale = [&](const std::string& name, const Entry& e) {
                bool now_from_map = false;
                if (!other && !e.from_map) first_file(name, [&](const std::string& path) {
                    now_from_map = store.overlay_holds(path);
                    if (!now_from_map) throw std::runtime_error("next");
                });
                return other || e.from_map || now_from_map;
            };
            std::unordered_set<Entry*> gone;
            for (auto it = names.begin(); it != names.end();) {
                if (!stale(it->first, *it->second)) {
                    ++it;
                    continue;
                }
                gone.insert(it->second);
                it = names.erase(it);
            }
            for (auto it = names.begin(); it != names.end();) it = gone.count(it->second) ? names.erase(it) : std::next(it);
            for (auto it = files.begin(); it != files.end();) it = gone.count(it->second) ? files.erase(it) : std::next(it);
            for (Entry* e : gone) release(*e);
            for (auto& kv : made) {
                release(kv.second);
                kv.second.dropped = !kv.second.fresh;
            }
        }

        Entry* open(casc::Storage& store, const std::string& name) {
            Entry* e = nullptr;
            first_file(name, [&](const std::string& path) {
                std::string key = path;
                for (char& c : key) c = char(std::tolower(static_cast<unsigned char>(c)));
                const bool from_map = store.overlay_holds(path);
                if (from_map) key = "map:" + key.substr(key.rfind("assets/"));
                const auto it = files.find(key);
                if (it != files.end()) {
                    e = it->second;
                    if (e->dropped) reload(store, *e);
                    return;
                }
                Icon icon = read(store, path);
                e = &entries.emplace_back();
                e->path = path;
                e->from_map = from_map;
                fill(*e, std::move(icon));
                files.emplace(std::move(key), e);
            });
            if (!e) {
                e = &entries.emplace_back();
                e->fresh = false;
            }
            return e;
        }

        void reload(casc::Storage& store, Entry& e) {
            Icon icon;
            try {
                icon = read(store, e.path);
            } catch (...) {
            }
            back(e);
            fill(e, std::move(icon));
        }

        void back(Entry& e) {
            e.dropped = false;
            e.hold = std::min<std::uint64_t>(e.hold * 2, 1u << 20);
            ++reloads;
        }

        void fill(Entry& e, Icon icon) {
            e.icon = std::move(icon);
            e.fresh = false;
            render::frame_prof_note("pictures.ready", e.icon.ok() ? 1.0 : 0.0);
            bytes += e.icon.rgba.capacity();
            peak = std::max(peak, bytes);
        }

        void release(Entry& e) {
            bytes -= e.icon.rgba.capacity();
            std::vector<std::uint8_t>().swap(e.icon.rgba);
        }

        void trim(std::uint64_t now) {
            std::vector<Entry*> idle;
            const auto look = [&](Entry& e) {
                if (!e.icon.rgba.empty() && e.used + e.hold < now) idle.push_back(&e);
            };
            for (Entry& e : entries) look(e);
            for (auto& kv : made) look(kv.second);
            std::sort(idle.begin(), idle.end(), [](const Entry* a, const Entry* b) { return a->used < b->used; });
            for (Entry* e : idle) {
                if (bytes <= limit) break;
                release(*e);
                e->dropped = true;
            }
        }
    };

    static std::shared_ptr<Pool> shared() {
        static const bool old = std::getenv("OMC_ICON_SHARED_OLD") != nullptr;
        if (old) return std::make_shared<Pool>();
        static std::mutex m;
        static std::weak_ptr<Pool> last;
        std::lock_guard<std::mutex> lk(m);
        std::shared_ptr<Pool> p = last.lock();
        if (!p) last = p = std::make_shared<Pool>();
        return p;
    }

    static std::atomic<std::uint64_t>& frame_counter() {
        static std::atomic<std::uint64_t> n{0};
        return n;
    }
    static std::atomic<std::thread::id>& frame_thread() {
        static std::atomic<std::thread::id> id{std::thread::id()};
        return id;
    }

    template <class Use>
    static void first_file(const std::string& name, const Use& use) {
        static const char* kRoots[] = {
            "mods/liberty.sc2mod/base.sc2assets/", "mods/core.sc2mod/base.sc2assets/",
            "mods/swarm.sc2mod/base.sc2assets/", "mods/void.sc2mod/base.sc2assets/",
            "mods/voidmulti.sc2mod/base.sc2assets/", "campaigns/liberty.sc2campaign/base.sc2assets/",
            "campaigns/swarm.sc2campaign/base.sc2assets/", "campaigns/void.sc2campaign/base.sc2assets/", ""};
        std::string rel = name;
        for (char& c : rel)
            if (c == '\\') c = '/';
        const bool has_dir = rel.find('/') != std::string::npos;
        const bool has_ext = rel.size() > 4 && rel.compare(rel.size() - 4, 4, ".dds") == 0;
        if (!has_dir && !has_ext) rel = "Assets/Textures/" + rel + ".dds";
        else if (!has_ext) rel += ".dds";
        for (const char* r : kRoots) {
            try {
                use(std::string(r) + rel);
                break;
            } catch (...) {   }
        }
    }

    static Icon read(casc::Storage& store, const std::string& path) {
        Icon icon;
        formats::DdsInfo info;
        std::vector<std::uint8_t> rgba = formats::dds_decode_rgba(store.read_by_name(path), info);
        if (info.width && info.height && rgba.size() == std::size_t(info.width) * info.height * 4) {
            icon.w = info.width;
            icon.h = info.height;
            icon.rgba = std::move(rgba);
        }
        return icon;
    }

    std::shared_ptr<Pool> pool_;
};

inline void icon_box4_texel(const IconAtlas::Icon& ic, int dw, int dh, int x, int y, bool nearest, float rgb[3], float& a) {
    a = 0.0f;
    rgb[0] = rgb[1] = rgb[2] = 0.0f;
    if (nearest || (int(ic.w) <= dw && int(ic.h) <= dh)) {
        const int sx = x * int(ic.w) / dw, sy = y * int(ic.h) / dh;
        const std::size_t si = (std::size_t(sy) * ic.w + sx) * 4;
        a = ic.rgba[si + 3] / 255.0f;
        for (int c = 0; c < 3; ++c) rgb[c] = float(ic.rgba[si + c]);
    } else {
        float wa = 0.0f;
        for (int j = 0; j < 4; ++j)
            for (int k = 0; k < 4; ++k) {
                const int sx = std::min(int(ic.w) - 1, int((float(x) + (float(k) + 0.5f) * 0.25f) * float(ic.w) / float(dw)));
                const int sy = std::min(int(ic.h) - 1, int((float(y) + (float(j) + 0.5f) * 0.25f) * float(ic.h) / float(dh)));
                const std::size_t si = (std::size_t(sy) * ic.w + std::size_t(sx)) * 4;
                const float sa = ic.rgba[si + 3] / 255.0f;
                wa += sa;
                for (int c = 0; c < 3; ++c) rgb[c] += float(ic.rgba[si + c]) * sa;
            }
        a = wa / 16.0f;
        if (wa > 0.0f) for (int c = 0; c < 3; ++c) rgb[c] /= wa;
    }
}

inline void icon_area_texel(const IconAtlas::Icon& ic, int dw, int dh, int x, int y, double col[3], float& a) {
    const double fx0 = double(x) * ic.w / dw, fx1 = double(x + 1) * ic.w / dw;
    const double fy0 = double(y) * ic.h / dh, fy1 = double(y + 1) * ic.h / dh;
    double acc[3] = {0, 0, 0}, wa = 0.0, wsum = 0.0;
    for (int sy = int(fy0); sy < int(ic.h) && double(sy) < fy1; ++sy) {
        const double wy = std::min(fy1, double(sy + 1)) - std::max(fy0, double(sy));
        for (int sx = int(fx0); sx < int(ic.w) && double(sx) < fx1; ++sx) {
            const double w = wy * (std::min(fx1, double(sx + 1)) - std::max(fx0, double(sx)));
            if (w <= 0.0) continue;
            const std::size_t si = (std::size_t(sy) * ic.w + std::size_t(sx)) * 4;
            const double ta = ic.rgba[si + 3] / 255.0;
            for (int c = 0; c < 3; ++c) acc[c] += ic.rgba[si + c] * ta * w;
            wa += ta * w;
            wsum += w;
        }
    }
    if (wsum <= 0.0 || wa <= 0.0) { a = -1.0f; col[0] = col[1] = col[2] = 0.0; return; }
    a = float(wa / wsum);
    for (int c = 0; c < 3; ++c) col[c] = acc[c] / wa;
}

inline void icon_nine_texel(const IconAtlas::Icon& ic, const double box[5], int x, int y, float out[4]) {
    const double w = box[2] - box[0], h = box[3] - box[1], hw = double(ic.w) * 0.5, hh = double(ic.h) * 0.5;
    const double cw = std::min(box[4], w * 0.5), ch = std::min(box[4], h * 0.5);
    const auto src = [](double d, double len, double c, double half) {
        if (d < c) return d * half / c;
        if (d >= len - c) return 2.0 * half - (len - d) * half / c;
        return half;
    };
    float rgb[3] = {0.0f, 0.0f, 0.0f}, a = 0.0f;
    for (int sy = 0; sy < 6; ++sy)
        for (int sx = 0; sx < 6; ++sx) {
            const double dx = double(x) + (sx + 0.5) / 6.0 - box[0], dy = double(y) + (sy + 0.5) / 6.0 - box[1];
            if (dx < 0.0 || dy < 0.0 || dx >= w || dy >= h) continue;
            const int u = std::max(0, std::min(int(ic.w) - 1, int(src(dx, w, cw, hw))));
            const int v = std::max(0, std::min(int(ic.h) - 1, int(src(dy, h, ch, hh))));
            const std::size_t si = (std::size_t(v) * ic.w + std::size_t(u)) * 4;
            const float ta = ic.rgba[si + 3] / 255.0f;
            for (int c = 0; c < 3; ++c) rgb[c] += float(ic.rgba[si + c]) * ta;
            a += ta;
        }
    if (a > 0.0f)
        for (float& c : rgb) c /= a;
    out[0] = rgb[0];
    out[1] = rgb[1];
    out[2] = rgb[2];
    out[3] = a / 36.0f;
}

class IconResampleCache {
public:
    const std::vector<float>& box4(const IconAtlas::Icon& ic, int dw, int dh, bool nearest) {
        Layer& l = slot(ic, dw, dh, nearest ? 1 : 0);
        if (l.f.empty() && dw > 0 && dh > 0) {
            ++misses_;
            l.f.resize(std::size_t(dw) * std::size_t(dh) * 4);
            bytes_ += l.f.size() * sizeof(float);
            for (int y = 0; y < dh; ++y)
                for (int x = 0; x < dw; ++x) {
                    float* p = &l.f[(std::size_t(y) * std::size_t(dw) + std::size_t(x)) * 4];
                    icon_box4_texel(ic, dw, dh, x, y, nearest, p, p[3]);
                }
        } else {
            ++hits_;
        }
        return l.f;
    }
    const std::vector<double>& area(const IconAtlas::Icon& ic, int dw, int dh) {
        Layer& l = slot(ic, dw, dh, 2);
        if (l.d.empty() && dw > 0 && dh > 0) {
            ++misses_;
            l.d.resize(std::size_t(dw) * std::size_t(dh) * 4);
            bytes_ += l.d.size() * sizeof(double);
            for (int y = 0; y < dh; ++y)
                for (int x = 0; x < dw; ++x) {
                    double* p = &l.d[(std::size_t(y) * std::size_t(dw) + std::size_t(x)) * 4];
                    float a = 0.0f;
                    icon_area_texel(ic, dw, dh, x, y, p, a);
                    p[3] = double(a);
                }
        } else {
            ++hits_;
        }
        return l.d;
    }
    const std::vector<float>& nine(const IconAtlas::Icon& ic, double fx0, double fy0, double fx1, double fy1, double corner) {
        const int x0 = int(std::floor(fx0)), y0 = int(std::floor(fy0)), dw = int(std::ceil(fx1)) - x0, dh = int(std::ceil(fy1)) - y0;
        const double box[5] = {fx0, fy0, fx1, fy1, corner};
        Layer& l = slot(ic, dw, dh, 3, box);
        if (l.f.empty() && dw > 0 && dh > 0) {
            ++misses_;
            l.f.resize(std::size_t(dw) * std::size_t(dh) * 4);
            bytes_ += l.f.size() * sizeof(float);
            for (int y = 0; y < dh; ++y)
                for (int x = 0; x < dw; ++x) icon_nine_texel(ic, box, x0 + x, y0 + y, &l.f[(std::size_t(y) * std::size_t(dw) + std::size_t(x)) * 4]);
        } else {
            ++hits_;
        }
        return l.f;
    }
    void clear() {
        layers_.clear();
        bytes_ = 0;
    }
    std::size_t bytes() const { return bytes_; }
    void set_limit(std::size_t bytes) { limit_ = bytes; }
    std::size_t size() const { return layers_.size(); }
    std::size_t hits() const { return hits_; }
    std::size_t misses() const { return misses_; }

private:
    struct Layer {
        std::vector<float> f;
        std::vector<double> d;
        std::uint64_t used = 0;
    };
    struct Key {
        const void* icon;
        const void* pixels;
        std::uint32_t w, h;
        int dw, dh, mode;
        double box[5];
        bool operator==(const Key& o) const {
            return icon == o.icon && pixels == o.pixels && w == o.w && h == o.h && dw == o.dw && dh == o.dh && mode == o.mode && std::equal(box, box + 5, o.box);
        }
    };
    struct KeyHash {
        std::size_t operator()(const Key& k) const {
            std::size_t h = std::hash<const void*>()(k.icon) ^ (std::hash<const void*>()(k.pixels) << 1);
            h = h * 1000003u ^ (std::size_t(k.w) << 20 ^ std::size_t(k.h) << 8);
            h = h * 1000003u ^ (std::size_t(std::uint32_t(k.dw)) << 16 ^ std::size_t(std::uint32_t(k.dh)) << 2 ^ std::size_t(k.mode));
            if (k.mode == 3)
                for (double v : k.box) h = h * 1000003u ^ std::hash<double>()(v);
            return h;
        }
    };
    Layer& slot(const IconAtlas::Icon& ic, int dw, int dh, int mode, const double* box = nullptr) {
        const std::uint64_t now = IconAtlas::frame();
        if (!limit_) {
            if (layers_.size() >= 1024) clear();
        } else if (now != trimmed_at_) {
            trimmed_at_ = now;
            if (bytes_ > limit_ || layers_.size() >= 1024) trim(now);
        }
        Key key{&ic, ic.rgba.data(), ic.w, ic.h, dw, dh, mode, {}};
        if (box) std::copy_n(box, 5, key.box);
        Layer& l = layers_[key];
        l.used = now;
        return l;
    }
    void trim(std::uint64_t now) {
        std::vector<std::pair<std::uint64_t, const Key*>> idle;
        for (const auto& kv : layers_)
            if (kv.second.used + IconAtlas::kHoldFrames < now) idle.push_back({kv.second.used, &kv.first});
        std::sort(idle.begin(), idle.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& i : idle) {
            if (bytes_ <= limit_ / 2 && layers_.size() < 768) break;
            const auto it = layers_.find(*i.second);
            bytes_ -= it->second.f.size() * sizeof(float) + it->second.d.size() * sizeof(double);
            layers_.erase(it);
        }
    }
    std::unordered_map<Key, Layer, KeyHash> layers_;
    std::size_t hits_ = 0, misses_ = 0, bytes_ = 0;
    std::size_t limit_ = IconAtlas::default_limit() ? std::size_t(32) << 20 : 0;
    std::uint64_t trimmed_at_ = 0;
};

}
