#include "omc/app/graphics_locks.hpp"
#include "omc/app/shell_widgets.hpp"
#include "omc/app/label_room.hpp"
#include "omc/app/ui_repaint.hpp"
#include "omc/platform/text_input.hpp"
#include "omc/platform/touch_input.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/menu_layers.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <list>
#include <unordered_map>

namespace omc::app::shell {

namespace v2 = theme::v2;
using theme::Rgb;

namespace {

constexpr Rgb kSkinAccent{96, 196, 255};
constexpr Rgb kSkinPicked{18, 74, 138};

Rgb mix(Rgb a, Rgb c, float t) {
    t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
    auto ch = [t](std::uint8_t x, std::uint8_t y) { return std::uint8_t(int(x) + int(std::lround(float(int(y) - int(x)) * t))); };
    return Rgb{ch(a.r, c.r), ch(a.g, c.g), ch(a.b, c.b)};
}

struct FaceScope {
    const render::OverlayFont* prev;
    FaceScope(const Faces& f, theme::Face face) : prev(draw::active_font()) {
        const render::OverlayFont* want = f.face[std::size_t(face)];
        if (!want || !want->valid()) want = f.face[0];
        if (want && want->valid()) draw::set_active_font(want);
    }
    ~FaceScope() { draw::set_active_font(prev); }
};

std::uint64_t pixel_hash(const std::uint8_t* p, std::size_t n, std::uint64_t h) {
    std::uint64_t lane[4] = {h, h ^ 0x9E3779B97F4A7C15ull, h + 0xC2B2AE3D27D4EB4Full, ~h};
    std::size_t i = 0;
    for (; i + 32 <= n; i += 32)
        for (std::size_t k = 0; k < 4; ++k) {
            std::uint64_t v;
            std::memcpy(&v, p + i + k * 8, 8);
            lane[k] = (lane[k] ^ v) * 0x9FB21C651E98DF25ull;
            lane[k] ^= lane[k] >> 32;
        }
    for (; i < n; ++i) lane[i & 3] = (lane[i & 3] ^ p[i]) * 0x100000001B3ull;
    std::uint64_t out = n;
    for (std::uint64_t v : lane) {
        out = (out ^ v) * 0xFF51AFD7ED558CCDull;
        out ^= out >> 33;
    }
    return out;
}

class ScaledPictures {
public:
    const std::vector<std::uint8_t>* get(const std::uint8_t* src, int sw, int sh, int dw, int dh) {
        const std::size_t bytes = std::size_t(dw) * std::size_t(dh) * 4;
        if (bytes > kEntryBytes) return nullptr;
        std::uint64_t key = pixel_hash(src, std::size_t(sw) * std::size_t(sh) * 4, (std::uint64_t(std::uint32_t(sw)) << 32) ^ std::uint32_t(sh));
        key = (key ^ ((std::uint64_t(std::uint32_t(dw)) << 32) | std::uint32_t(dh))) * 0xC4CEB9FE1A85EC53ull;
        const auto it = at_.find(key);
        if (it == at_.end()) {
            entries_.push_front(Entry{key, sw, sh, dw, dh, {}});
            at_[key] = entries_.begin();
            trim();
            return nullptr;
        }
        Entry& e = *it->second;
        if (e.sw != sw || e.sh != sh || e.dw != dw || e.dh != dh) return nullptr;
        entries_.splice(entries_.begin(), entries_, it->second);
        if (e.px.empty()) {
            e.px = shrink(src, sw, sh, dw, dh);
            bytes_ += bytes;
            trim();
        }
        return &e.px;
    }
    void on_view(std::uint32_t w, std::uint32_t h) {
        if (w == w_ && h == h_) return;
        w_ = w;
        h_ = h;
        entries_.clear();
        at_.clear();
        bytes_ = 0;
    }

private:
    static constexpr std::size_t kEntryBytes = std::size_t(8) << 20, kBytes = std::size_t(24) << 20, kEntries = 512;
    struct Entry {
        std::uint64_t key;
        int sw, sh, dw, dh;
        std::vector<std::uint8_t> px;
    };
    void trim() {
        while (entries_.size() > 1 && (bytes_ > kBytes || entries_.size() > kEntries)) {
            bytes_ -= entries_.back().px.size();
            at_.erase(entries_.back().key);
            entries_.pop_back();
        }
    }
    static std::vector<std::uint8_t> shrink(const std::uint8_t* src, int sw, int sh, int dw, int dh) {
        std::vector<std::uint8_t> out(std::size_t(dw) * std::size_t(dh) * 4);
        std::uint8_t* p = out.data();
        for (int ty = 0; ty < dh; ++ty) {
            const int sy0 = int(std::int64_t(ty) * sh / dh), sy1 = std::min(sh, std::max(sy0 + 1, int((std::int64_t(ty + 1) * sh + dh - 1) / dh)));
            for (int tx = 0; tx < dw; ++tx, p += 4) {
                const int sx0 = int(std::int64_t(tx) * sw / dw), sx1 = std::min(sw, std::max(sx0 + 1, int((std::int64_t(tx + 1) * sw + dw - 1) / dw)));
                std::uint64_t ar = 0, ag = 0, ab = 0, aa = 0;
                for (int sy = sy0; sy < sy1; ++sy) {
                    const std::uint8_t* q = src + (std::size_t(sy) * std::size_t(sw) + std::size_t(sx0)) * 4;
                    for (int sx = sx0; sx < sx1; ++sx, q += 4) {
                        ar += std::uint32_t(q[0]) * q[3];
                        ag += std::uint32_t(q[1]) * q[3];
                        ab += std::uint32_t(q[2]) * q[3];
                        aa += q[3];
                    }
                }
                if (!aa) continue;
                const std::uint64_t n = std::uint64_t(sx1 - sx0) * std::uint64_t(sy1 - sy0);
                p[0] = std::uint8_t((ar + aa / 2) / aa);
                p[1] = std::uint8_t((ag + aa / 2) / aa);
                p[2] = std::uint8_t((ab + aa / 2) / aa);
                p[3] = std::uint8_t((aa + n / 2) / n);
            }
        }
        return out;
    }
    std::list<Entry> entries_;
    std::unordered_map<std::uint64_t, std::list<Entry>::iterator> at_;
    std::size_t bytes_ = 0;
    std::uint32_t w_ = 0, h_ = 0;
};

ScaledPictures& scaled_pictures() {
    static ScaledPictures s;
    return s;
}

draw::BlitRect blit_kept(std::vector<std::uint8_t>& b, std::uint32_t w, std::uint32_t h, int x0, int y0, int x1, int y1, const std::uint8_t* src,
                         std::uint32_t sw, std::uint32_t sh, draw::Fit fit, float max_scale = 0.0f, std::uint8_t alpha = 255) {
    static const bool old = std::getenv("OMC_UI_PICTURE_CACHE_OLD") != nullptr;
    const auto plain = [&] { return draw::blit_fit(b, w, h, x0, y0, x1, y1, src, sw, sh, fit, max_scale, alpha); };
    const int rw = x1 - x0, rh = y1 - y0;
    if (old || ui::paint_probe().on || !src || !sw || !sh || rw <= 0 || rh <= 0) return plain();
    const double kx = double(rw) / double(sw), ky = double(rh) / double(sh);
    double k = fit == draw::Fit::Contain ? (kx < ky ? kx : ky) : (kx > ky ? kx : ky);
    if (max_scale > 0.0f && k > double(max_scale)) k = double(max_scale);
    int dw = int(std::lround(double(sw) * k)), dh = int(std::lround(double(sh) * k));
    if (fit == draw::Fit::Fill) {
        dw = rw;
        dh = rh;
    }
    dw = std::max(1, dw);
    dh = std::max(1, dh);
    if (dw >= int(sw) && dh >= int(sh)) return plain();
    const int bx0 = x0 + (rw - dw) / 2, by0 = y0 + (rh - dh) / 2;
    const draw::BlitRect out{std::max(bx0, x0), std::max(by0, y0), std::min(bx0 + dw, x1), std::min(by0 + dh, y1)};
    int cx0 = out.x0, cy0 = out.y0, cx1 = out.x1, cy1 = out.y1;
    if (!draw::clip_span(w, h, cx0, cy0, cx1, cy1)) return out;
    const std::vector<std::uint8_t>* px = scaled_pictures().get(src, int(sw), int(sh), dw, dh);
    if (!px) return plain();
    for (int y = cy0; y < cy1; ++y) {
        const std::uint8_t* q = px->data() + (std::size_t(y - by0) * std::size_t(dw) + std::size_t(cx0 - bx0)) * 4;
        std::uint8_t* p = &b[(std::size_t(y) * w + std::size_t(cx0)) * 4];
        for (int x = cx0; x < cx1; ++x, p += 4, q += 4)
            draw::blend_raw(p, q[0], q[1], q[2], alpha != 255 ? std::uint8_t(std::uint32_t(q[3]) * alpha / 255) : q[3]);
    }
    return out;
}

void fill_quick(std::vector<std::uint8_t>& b, std::uint32_t w, std::uint32_t h, int x0, int y0, int x1, int y1, Rgb c, std::uint8_t a) {
    static const bool old = std::getenv("OMC_UI_FILL_OLD") != nullptr;
    if (old || ui::paint_probe().on || a == 0 || (a != 255 && std::int64_t(x1 - x0) * (y1 - y0) < 2048)) {
        draw::fill_a_c(b, w, h, x0, y0, x1, y1, c.r, c.g, c.b, a);
        return;
    }
    if (!draw::clip_span(w, h, x0, y0, x1, y1)) return;
    const std::size_t n = std::size_t(x1 - x0);
    if (a == 255) {
        std::uint8_t* first = &b[(std::size_t(y0) * w + std::size_t(x0)) * 4];
        for (std::size_t i = 0; i < n; ++i) {
            first[i * 4] = c.r;
            first[i * 4 + 1] = c.g;
            first[i * 4 + 2] = c.b;
            first[i * 4 + 3] = 255;
        }
        for (int y = y0 + 1; y < y1; ++y) std::memcpy(&b[(std::size_t(y) * w + std::size_t(x0)) * 4], first, n * 4);
        return;
    }
    const std::uint32_t ia = 255u - a;
    std::uint8_t lut[4][256];
    for (std::uint32_t v = 0; v < 256; ++v) {
        lut[0][v] = std::uint8_t((c.r * a + v * ia) / 255);
        lut[1][v] = std::uint8_t((c.g * a + v * ia) / 255);
        lut[2][v] = std::uint8_t((c.b * a + v * ia) / 255);
        lut[3][v] = std::uint8_t(a + v * ia / 255);
    }
    for (int y = y0; y < y1; ++y) {
        std::uint8_t* p = &b[(std::size_t(y) * w + std::size_t(x0)) * 4];
        for (std::size_t i = 0; i < n; ++i, p += 4) {
            p[0] = lut[0][p[0]];
            p[1] = lut[1][p[1]];
            p[2] = lut[2][p[2]];
            p[3] = lut[3][p[3]];
        }
    }
}

std::string upper(const std::string& s) {
    std::string o = s;
    for (char& c : o)
        if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    return o;
}

}

void UiState::reset_screen() {
    focus.clear();
    pressed.clear();
    open_dropdown.clear();
    edit_field.clear();
    modal.clear();
    hot.clear();
    hint.clear();
    order.clear();
    num.clear();
    str.clear();
    caret = 0;
}

Ui::Ui(Pass pass, std::uint32_t view_w, std::uint32_t view_h, const render::InputState* in, std::vector<std::uint8_t>* out,
       ShellFx& fx, UiState& st, Faces faces, float dt_ms, double double_click_ms)
    : pass_(pass), w_(view_w), h_(view_h), in_(in), out_(out), fx_(fx), st_(st), faces_(faces), double_click_ms_(double_click_ms) {
    static const bool scale_to_width = std::getenv("OMC_SHELL_SCALE_TO_WIDTH") != nullptr;
    const float min_w = scale_to_width ? layout::kCanvasW : kFluidMinW;
    const float s0 = h_ > 0 ? float(h_) / layout::kCanvasH : 1.0f;
    const float virt_w = s0 > 0.0f ? float(w_) / s0 : layout::kCanvasW;
    const float k = virt_w < min_w ? virt_w / min_w : 1.0f;
    scale_ = s0 * k;
    const float block_w = scale_ > 0.0f ? std::min(layout::kCanvasW, std::max(min_w, float(w_) / scale_)) : layout::kCanvasW;
    shrink_ = layout::kCanvasW - block_w;
    spans_ = {FluidSpan{v2::kMargin, layout::kCanvasW - v2::kMargin, 1.0f}};
    ox_ = int(std::lround((float(w_) - block_w * scale_) * 0.5f));
    oy_ = int(std::lround((float(h_) - layout::kCanvasH * scale_) * 0.5f));
    if (painting()) {
        if (ui::paint_probe().on || !render::menu_layers().on) IconAtlas::next_frame();
        scaled_pictures().on_view(w_, h_);
    }
    if (pass_ != Pass::Input || !in_) return;

    keys_ = ShellKeys::read(*in_);
    press_edge_ = in_->left_down && !st_.prev_down;
    release_edge_ = !in_->left_down && st_.prev_down;
    const bool moved = in_->mouse_dx != 0.0f || in_->mouse_dy != 0.0f ||
                       (st_.mouse_x >= 0.0f && (in_->mouse_x != st_.mouse_x || in_->mouse_y != st_.mouse_y));
    pointer_moved_ = moved && !in_->left_down;
    const bool pan[4] = {keys_.left, keys_.right, keys_.up, keys_.down};
    for (int i = 0; i < 4; ++i) arrow_[i] = pan[i] && !st_.prev_pan[i] && keys_.letter == 0 && keys_.text.empty();
    for (int i = 0; i < 4; ++i) st_.prev_pan[i] = pan[i];
    const bool any_arrow = arrow_[0] || arrow_[1] || arrow_[2] || arrow_[3];
    if (keys_.any() || any_arrow) st_.keyboard_mode = true;
    else if (moved || press_edge_) st_.keyboard_mode = false;
    st_.mouse_x = in_->mouse_x;
    st_.mouse_y = in_->mouse_y;
    st_.down = in_->left_down;
    if (in_->left_down) {
        st_.down_x = in_->mouse_x;
        st_.down_y = in_->mouse_y;
    }
    st_.clock_ms += dt_ms;

    if (keys_.escape) {
        if (!st_.open_dropdown.empty()) {
            st_.open_dropdown.clear();
            escape_used_ = true;
        } else if (!st_.edit_field.empty()) {
            st_.edit_field.clear();
            escape_used_ = true;
        }
    }
    if (keys_.enter && !st_.edit_field.empty()) {
        commit_edit_ = true;
        enter_used_ = true;
    }

    if (!st_.order.empty() && st_.open_dropdown.empty() && st_.edit_field.empty()) {
        int cur = -1;
        for (std::size_t i = 0; i < st_.order.size(); ++i)
            if (st_.order[i].id == st_.focus) cur = int(i);
        const int n = int(st_.order.size());
        if (keys_.tab || keys_.shift_tab) {
            const int dir = keys_.shift_tab ? -1 : 1;
            cur = cur < 0 ? (dir > 0 ? 0 : n - 1) : (cur + dir + n) % n;
            st_.focus = st_.order[std::size_t(cur)].id;
        } else if (any_arrow) {
            const int dx = arrow_[1] ? 1 : (arrow_[0] ? -1 : 0), dy = arrow_[3] ? 1 : (arrow_[2] ? -1 : 0);
            if (cur < 0) {
                st_.focus = st_.order[0].id;
                for (bool& a : arrow_) a = false;
            } else {
                const Control& from = st_.order[std::size_t(cur)];
                const bool kept = (dx != 0 && from.takes_lr) || (dy != 0 && from.takes_ud);
                if (!kept) {
                    const float fx0 = float(from.rect.x0 + from.rect.x1) * 0.5f, fy0 = float(from.rect.y0 + from.rect.y1) * 0.5f;
                    int best = -1;
                    float best_d = 0.0f;
                    for (int i = 0; i < n; ++i) {
                        if (i == cur) continue;
                        const Rect& r = st_.order[std::size_t(i)].rect;
                        const float ddx = float(r.x0 + r.x1) * 0.5f - fx0, ddy = float(r.y0 + r.y1) * 0.5f - fy0;
                        const float along = ddx * float(dx) + ddy * float(dy);
                        if (along <= 0.5f) continue;
                        const float across = std::fabs(ddx * float(dy)) + std::fabs(ddy * float(dx));
                        const float d = along + across * 2.0f;
                        if (best < 0 || d < best_d) {
                            best = i;
                            best_d = d;
                        }
                    }
                    if (best >= 0) st_.focus = st_.order[std::size_t(best)].id;
                    for (bool& a : arrow_) a = false;
                }
            }
        }
    }
}

Ui::~Ui() { finish(); }

void Ui::finish() {
    if (finished_) return;
    finished_ = true;
    if (list_.open) list_end();
    for (const std::function<void()>& f : deferred_) f();
    deferred_.clear();
    if (pass_ != Pass::Input || !in_) return;
    if (st_.text_input && st_.edit_field.empty()) {
        omc::platform::text_input_hide();
        st_.text_input = false;
    }
    say(pointer_moved_ && hot_enabled_ && !hot_now_.empty() && hot_now_ != st_.hot, kSoundHover);
    st_.hot = hot_now_;
    st_.hint = !hint_now_.empty() ? hint_now_ : (st_.keyboard_mode ? focus_hint_ : std::string());
    st_.order = order_now_;
    if (release_edge_) st_.pressed.clear();
    if (press_edge_ && hot_now_.empty() && st_.pressed.empty()) st_.focus.clear();
    st_.prev_down = in_->left_down;
    bool found = st_.focus.empty();
    for (const Control& c : order_now_) found = found || c.id == st_.focus;
    if (!found) st_.focus.clear();
}

int Ui::px(float pt) const {
    const int v = int(std::lround(pt * scale_));
    return pt > 0.0f && v < 1 ? 1 : v;
}

float Ui::map_x(float x) const {
    if (shrink_ <= 0.0f) return x;
    float out = x;
    for (const FluidSpan& s : spans_) {
        if (s.b <= s.a) continue;
        const float t = x <= s.a ? 0.0f : (x >= s.b ? 1.0f : (x - s.a) / (s.b - s.a));
        out -= shrink_ * s.share * t;
    }
    return out;
}

void Ui::fluid(std::vector<FluidSpan> spans) { spans_ = std::move(spans); }

void Ui::fluid_centred(float x0, float x1) {
    spans_ = {FluidSpan{0.0f, x0, 0.5f}, FluidSpan{x1, layout::kCanvasW, 0.5f}};
}

int Ui::fluid_columns(int columns, float pitch_pt, float span_pt) const {
    if (shrink_ <= 0.0f || pitch_pt <= 0.0f) return columns;
    const int fit = int((span_pt - shrink_) / pitch_pt);
    return fit < 1 ? 1 : (fit < columns ? fit : columns);
}

Rect Ui::at(float x, float y, float w, float h) const {
    const float cx = x + w * 0.5f, cy = y + h * 0.5f;
    for (const Remap& m : remaps_) {
        if (m.src.w <= 0.0f || m.src.h <= 0.0f || cx < m.src.x || cx > m.src.x + m.src.w || cy < m.src.y || cy > m.src.y + m.src.h) continue;
        float kx = float(m.dst.w()) / m.src.w, ky = float(m.dst.h()) / m.src.h;
        if (m.uniform) kx = ky = std::min(kx, ky);
        return Rect{m.dst.x0 + int(std::lround((x - m.src.x) * kx)), m.dst.y0 + int(std::lround((y - m.src.y) * ky)),
                    m.dst.x0 + int(std::lround((x + w - m.src.x) * kx)), m.dst.y0 + int(std::lround((y + h - m.src.y) * ky))};
    }
    return Rect{ox_ + int(std::lround(map_x(x) * scale_)), oy_ + int(std::lround(y * scale_)), ox_ + int(std::lround(map_x(x + w) * scale_)),
                oy_ + int(std::lround((y + h) * scale_))};
}

Rect Ui::band(float y, float h) const {
    Rect r{0, oy_ + int(std::lround(y * scale_)), int(w_), oy_ + int(std::lround((y + h) * scale_))};
    if (y <= 0.0f) r.y0 = 0;
    if (y + h >= layout::kCanvasH) r.y1 = int(h_);
    return r;
}

bool Ui::live() const {
    if (swallow_) return false;
    if (!st_.modal.empty() && !in_modal_) return false;
    return true;
}

void Ui::publish(const std::string& id, Rect r, const Opts& o, const std::string& label) {
    Control c;
    c.id = id;
    c.label = label;
    c.trigger = o.trigger;
    c.rect = r;
    c.enabled = o.enabled;
    controls_.push_back(std::move(c));
}

void Ui::publish_region(const std::string& id, Rect r, const std::string& label) {
    publish(id, r, Opts{}, label);
    controls_.back().region = true;
}

void Ui::picture(Rect r, const IconAtlas::Icon* img, draw::Fit fit, float max_scale) {
    if (!painting() || r.empty() || !img || !img->ok()) return;
    ui::paint_span().note(r.x0, r.x1);
    blit_kept(*out_, w_, h_, r.x0, r.y0, r.x1, r.y1, img->rgba.data(), img->w, img->h, fit, max_scale);
}

void Ui::add_focus(const std::string& id, Rect r, const Opts& o, bool takes_lr, bool takes_ud) {
    if (pass_ != Pass::Input || !o.enabled || !live() || !st_.open_dropdown.empty()) return;
    Control c;
    c.id = id;
    c.rect = r;
    c.takes_lr = takes_lr;
    c.takes_ud = takes_ud;
    c.hint = o.hint;
    order_now_.push_back(std::move(c));
    if (st_.focus == id) focus_hint_ = o.hint;
}

bool Ui::say(bool acted, const char* sound) {
    if (acted && pass_ == Pass::Input) st_.sounds.push_back(sound);
    return acted;
}

Ui::Hit Ui::interact(const std::string& id, Rect r, const Opts& o, const std::string& label, bool focusable, bool own_layer) {
    Hit h;
    publish(id, r, o, label);
    if (pass_ != Pass::Input || !in_) return h;
    const bool can = live() && (st_.open_dropdown.empty() || own_layer);
    bool inside = r.hit(in_->mouse_x, in_->mouse_y);
    if (list_.open && !own_layer) inside = inside && list_.viewport.hit(in_->mouse_x, in_->mouse_y);
    h.hovered = can && inside;
    if (h.hovered) {
        hot_now_ = id;
        hot_enabled_ = o.enabled;
        hint_now_ = o.enabled ? o.hint : o.why_disabled;
    }
    if (focusable) add_focus(id, r, o, false, false);
    if (!can || !o.enabled) return h;
    if (press_edge_ && h.hovered) {
        st_.pressed = id;
        if (focusable) st_.focus = id;
        h.pressed_now = true;
    }
    h.held = st_.pressed == id && in_->left_down;
    if (release_edge_ && st_.pressed == id && r.hit(st_.down_x, st_.down_y)) {
        h.activated = true;
        double_clicked_ = st_.last_click == id && double(st_.clock_ms - st_.last_click_ms) <= double_click_ms_;
        st_.last_click = double_clicked_ ? std::string() : id;
        st_.last_click_ms = st_.clock_ms;
    }
    if (!h.activated && st_.edit_field.empty()) {
        if (focusable && st_.focus == id && keys_.space && !space_used_) {
            space_used_ = true;
            h.activated = true;
            double_clicked_ = false;
        } else if (o.hotkey && keys_.letter == o.hotkey && !letter_used_ && !in_->key_ctrl && !in_->key_alt) {
            letter_used_ = true;
            h.activated = true;
            double_clicked_ = false;
        } else if (!o.key.empty() && !key_used_ && std::find(in_->key_tokens.begin(), in_->key_tokens.end(), o.key) != in_->key_tokens.end()) {
            key_used_ = true;
            h.activated = true;
            double_clicked_ = false;
        }
    }
    return h;
}

Ui::Look Ui::look(const std::string& id, Rect r, const Opts& o) const {
    Look k;
    k.enabled = o.enabled;
    if (!o.enabled) return k;
    k.hover = fx_.hover(id);
    k.pressed = st_.down && st_.pressed == id && r.hit(st_.mouse_x, st_.mouse_y);
    k.focused = st_.keyboard_mode && st_.focus == id;
    if (o.force & 1) k.hover = 1.0f;
    if (o.force & 2) k.pressed = true;
    if (o.force & 4) k.focused = true;
    return k;
}

void Ui::fill(Rect r, Rgb c, std::uint8_t a) {
    if (!painting() || r.empty()) return;
    ui::paint_span().note(r.x0, r.x1);
    fill_quick(*out_, w_, h_, r.x0, r.y0, r.x1, r.y1, c, a);
}

void Ui::edge(Rect r, Rgb c, float thick_pt, std::uint8_t a) {
    if (!painting() || r.empty()) return;
    ui::paint_span().note(r.x0, r.x1);
    draw::box_a_c(*out_, w_, h_, r.x0, r.y0, r.x1, r.y1, c.r, c.g, c.b, a, std::max(1, px(thick_pt)));
}

void Ui::focus_ring(Rect r, const Look& k) {
    if (!k.focused) return;
    const int d = px(4.0f) + std::max(1, px(v2::kLineW));
    edge(Rect{r.x0 - d, r.y0 - d, r.x1 + d, r.y1 + d}, v2::kFocus);
}

int Ui::text_width(const std::string& s, theme::Type role) const {
    FaceScope fs(faces_, role.face);
    return draw::text_w_em(s, std::max(1, int(std::lround(float(role.px) * scale_))), role.track);
}

int Ui::text_em(Rect r, const std::string& s, theme::Type role) const {
    const int em = std::max(1, int(std::lround(float(role.px) * scale_)));
    static const bool old = std::getenv("OMC_SHELL_TOUCH_TEXT_OLD") != nullptr || std::getenv("OMC_SHELL_TOUCH_FIT_OLD") != nullptr;
    if (old || touch_row_ <= 0 || em * 4 >= touch_row_) return em;
    int big = std::min({touch_row_ / 4, r.h() * 2 / 3, em * 3 / 2});
    if (text_cap_ > 0) big = std::min(big, text_cap_);
    while (big > em && draw::text_w_em(s, big, role.track) > r.w() * 9 / 10) --big;
    return std::max(em, big);
}

void Ui::label_in(Rect r, const std::string& s, theme::Type role, Rgb c, Align a, int dy) {
    if (!painting() || s.empty() || r.empty()) return;
    OMC_PROF_SCOPE("ui.text");
    FaceScope fs(faces_, role.face);
    int em = text_em(r, s, role);
    for (const int least = label_fit_old() ? em : std::max(1, em * 7 / 10); em > least && draw::text_w_em(s, em, role.track) > r.w();) --em;
    const std::string run = draw::text_ellipsis(s, em, role.track, r.w());
    if (run.empty()) return;
    const int tw = draw::text_w_em(run, em, role.track);
    int tx = r.x0;
    if (a == Align::Centre) tx = r.x0 + (r.w() - tw) / 2;
    else if (a == Align::Right) tx = r.x1 - tw;
    ui::paint_span().note(tx, tx + tw, true);
    const int ty = r.y0 + (r.h() - draw::text_h_em(em)) / 2 + dy;
    if (text_marks()) text_marks()->push_back({run, Rect{tx, ty, tx + tw, ty + draw::text_h_em(em)}, r, run != s});
    const draw::ClipRect cl = draw::clip_rect();
    const bool shadow = draw::text_shadow_off();
    draw::text_shadow_off() = true;
    draw::text_em(*out_, w_, h_, tx, ty, run, em, role.track, c.r, c.g, c.b, std::max(cl.x0, r.x0), cl.y0, std::min(cl.x1, r.x1), cl.y1);
    draw::text_shadow_off() = shadow;
}

void Ui::text(Rect r, const std::string& s, theme::Type role, Rgb c, Align a) { label_in(r, s, role, c, a); }

void Ui::badge(Rect r, char hotkey, const Look& k) {
    if (!painting() || !hotkey || !show_badges || !k.enabled) return;
    const int side = px(32.0f), inset = px(24.0f);
    if (r.w() < side * 4) return;
    const Rect b{r.x1 - inset - side, r.y0 + (r.h() - side) / 2, r.x1 - inset, r.y0 + (r.h() - side) / 2 + side};
    fill(b, v2::kSurface1);
    edge(b, v2::kLine2);
    label_in(b, std::string(1, hotkey), v2::kKey, mix(v2::kTextMuted, v2::kTextHi, k.hover), Align::Centre);
}

theme::Rgb Ui::accent() const {
    static const bool old = std::getenv("OMC_SHELL_ACCENT_OLD") != nullptr;
    return skin_ && !old ? kSkinAccent : v2::kAccent;
}

void Ui::paint_button(Rect r, const std::string& label, ButtonKind kind, const Look& k, const Opts& o, theme::Type role) {
    if (!painting() || r.empty()) return;
    const int dy = k.pressed ? 1 : 0;
    Rgb ink = v2::kTextBody;
    const int skinned = skin_ ? skin_->button(*this, r, label, kind, k.hover, k.pressed, k.enabled) : 0;
    if (skinned == 2) {
        if (kind == ButtonKind::Menu && !o.tag.empty()) {
            const int tw = text_width(o.tag, v2::kLabel);
            label_in(Rect{r.x1 - px(24.0f) - tw, r.y0, r.x1 - px(24.0f), r.y1}, o.tag, v2::kLabel, k.enabled ? v2::kTextMuted : v2::kTextDisabled, Align::Right, dy);
        }
        focus_ring(r, k);
        return;
    }
    if (skinned == 1) {
        ink = !k.enabled ? v2::kTextDisabled : mix(v2::kTextBody, v2::kTextHi, k.hover);
    } else if (kind == ButtonKind::Primary) {
        if (!k.enabled) {
            fill(r, v2::kSurface2);
            edge(r, v2::kLine2);
            ink = v2::kTextDisabled;
        } else {
            draw::vgrad_c(*out_, w_, h_, r.x0, r.y0, r.x1, r.y1, v2::kPrimaryTop.r, v2::kPrimaryTop.g, v2::kPrimaryTop.b, v2::kPrimaryBottom.r,
                          v2::kPrimaryBottom.g, v2::kPrimaryBottom.b);
            if (k.hover > 0.0f) fill(r, Rgb{255, 255, 255}, std::uint8_t(20.0f * k.hover));
            if (k.pressed) fill(r, Rgb{0, 0, 0}, 51);
            edge(r, mix(v2::kPrimaryRim, v2::kAccentHot, k.hover));
            const int t = std::max(1, px(v2::kLineW));
            fill(Rect{r.x0 + t, r.y0 + t, r.x1 - t, r.y0 + t + 1}, Rgb{255, 255, 255}, 40);
            ink = v2::kTextHi;
        }
    } else if (skinned) {
    } else if (kind == ButtonKind::Ghost) {
        if (k.pressed) fill(r, v2::kSurface1);
        edge(r, k.enabled ? mix(v2::kLine2, v2::kLine3, k.hover) : v2::kLine1);
        ink = k.enabled ? mix(v2::kTextMuted, v2::kTextBody, k.hover) : v2::kTextDisabled;
    } else {
        if (!k.enabled) {
            fill(r, v2::kSurface1);
            edge(r, v2::kLine1);
            ink = v2::kTextDisabled;
        } else {
            fill(r, k.pressed ? v2::kSurface1 : mix(v2::kSurface2, v2::kSurface3, k.hover));
            const Rgb rest = o.danger ? v2::kErr : v2::kLine3;
            edge(r, k.pressed ? v2::kAccentDeep : mix(rest, v2::kAccentHot, k.hover));
            const int t = std::max(1, px(v2::kLineW));
            if (!k.pressed) fill(Rect{r.x0 + t, r.y0 + t, r.x1 - t, r.y0 + t + 1}, Rgb{255, 255, 255}, 14);
            ink = mix(v2::kTextBody, v2::kTextHi, k.hover);
        }
    }
    if (kind == ButtonKind::Menu) {
        if (k.enabled && k.hover > 0.0f) fill(Rect{r.x0, r.y0, r.x0 + px(4.0f), r.y1}, v2::kAccent, std::uint8_t(255.0f * k.hover));
        const int pad = px(24.0f);
        int right = r.x1 - pad;
        if (!o.tag.empty()) {
            const int tw = text_width(o.tag, v2::kLabel);
            label_in(Rect{right - tw, r.y0, right, r.y1}, o.tag, v2::kLabel, k.enabled ? v2::kTextMuted : v2::kTextDisabled, Align::Right, dy);
            right -= tw + pad;
        } else if (o.hotkey && show_badges && k.enabled) {
            right -= px(32.0f) + pad;
        }
        label_in(Rect{r.x0 + pad, r.y0, right, r.y1}, upper(label), role, ink, Align::Left, dy);
        if (o.tag.empty()) badge(r, o.hotkey, k);
    } else if (!label.empty()) {
        const int pad = px(6.0f);
        label_in(Rect{r.x0 + pad, r.y0, r.x1 - pad, r.y1}, upper(label), role, ink, Align::Centre, dy);
    }
    focus_ring(r, k);
}

bool Ui::button(const std::string& id, Rect r, const std::string& label, ButtonKind kind, const Opts& o) {
    Hit h = interact(id, r, o, label, true);
    if (pass_ == Pass::Input && kind == ButtonKind::Primary && o.enabled && live() && st_.open_dropdown.empty() && keys_.enter && !enter_used_) {
        enter_used_ = true;
        h.activated = true;
        double_clicked_ = false;
    }
    if (painting()) paint_button(r, label, kind, look(id, r, o), o, kind == ButtonKind::Primary ? v2::kButtonLg : v2::kButton);
    return say(h.activated, kSoundButton);
}

bool Ui::hotspot(const std::string& id, Rect r, const std::string& label, const Opts& o) { return say(interact(id, r, o, label, true).activated, kSoundButton); }
bool Ui::bare_button(const std::string& id, Rect r, const std::string& label, const Opts& o, BareLook* out) {
    const Hit h = interact(id, r, o, label, true);
    if (out) {
        const Look k = look(id, r, o);
        out->hover = k.hover;
        out->pressed = k.pressed;
        out->focused = k.focused;
        out->enabled = k.enabled;
    }
    return say(h.activated, kSoundButton);
}

void Ui::focus_outline(Rect r, bool focused) {
    Look k;
    k.focused = focused;
    if (painting()) focus_ring(r, k);
}

bool Ui::segmented(const std::string& id, Rect r, const std::vector<std::string>& cells, int& value, const Opts& o) {
    const int n = int(cells.size());
    if (n <= 0) return false;
    bool changed = false;
    const int gap = px(4.0f);
    add_focus(id, r, o, true, false);
    theme::Type role = v2::kButton;
    if (painting()) {
        const int room = (r.w() + gap) / n - gap - px(12.0f);
        const theme::Type steps[4] = {v2::kButton, theme::Type{20, 0.0f, theme::Face::Standard}, theme::Type{17, 0.0f, theme::Face::Standard},
                                      theme::Type{15, 0.0f, theme::Face::Standard}};
        for (const theme::Type& t : steps) {
            role = t;
            bool fits = true;
            for (const std::string& c : cells) fits = fits && text_width(upper(c), t) <= room;
            if (fits) break;
        }
        int cap = r.h();
        for (const std::string& c : cells) cap = std::min(cap, text_em(Rect{0, 0, room, r.h()}, upper(c), role));
        text_cap_ = cap;
    }
    if (pass_ == Pass::Input && o.enabled && live() && st_.focus == id && st_.edit_field.empty()) {
        const int was = value;
        if (arrow_[0]) value = next_open(o.locked, value, -1, n);
        if (arrow_[1]) value = next_open(o.locked, value, 1, n);
        changed = value != was;
        if (arrow_[0] || arrow_[1]) arrow_[0] = arrow_[1] = false;
    }
    for (int i = 0; i < n; ++i) {
        const Rect c{r.x0 + int(std::int64_t(r.w() + gap) * i / n), r.y0, r.x0 + int(std::int64_t(r.w() + gap) * (i + 1) / n) - gap, r.y1};
        const std::string cid = id + "/" + cells[std::size_t(i)];
        Opts co = o;
        co.hotkey = 0;
        co.enabled = o.enabled && !item_locked(o.locked, i);
        const Hit h = interact(cid, c, co, cells[std::size_t(i)], false);
        if (h.pressed_now) st_.focus = id;
        if (h.activated && value != i) {
            value = i;
            changed = true;
        }
        if (!painting()) continue;
        Look k = look(cid, c, co);
        k.focused = false;
        if (value == i && o.enabled) {
            fill(c, skin_ ? kSkinPicked : v2::kSurfaceSel);
            edge(c, accent());
            label_in(c.inset(px(6.0f)), upper(cells[std::size_t(i)]), role, v2::kTextHi, Align::Centre);
        } else {
            paint_button(c, cells[std::size_t(i)], ButtonKind::Normal, k, co, role);
        }
    }
    text_cap_ = 0;
    if (painting()) {
        Look g;
        g.focused = st_.keyboard_mode && st_.focus == id;
        focus_ring(r, g);
    }
    return say(changed, kSoundButton);
}

bool Ui::stepper(const std::string& id, Rect r, int& value, int lo, int hi, const std::string& text_s, const Opts& o) {
    bool changed = false;
    const int side = std::min(px(64.0f), r.w() / 3), gap = px(8.0f);
    const Rect minus{r.x0, r.y0, r.x0 + side, r.y1}, plus{r.x1 - side, r.y0, r.x1, r.y1};
    const Rect box{minus.x1 + gap, r.y0, plus.x0 - gap, r.y1};
    add_focus(id, r, o, true, false);
    if (pass_ == Pass::Input && o.enabled && live() && st_.focus == id && st_.edit_field.empty()) {
        if (arrow_[0] && value > lo) { --value; changed = true; }
        if (arrow_[1] && value < hi) { ++value; changed = true; }
        if (arrow_[0] || arrow_[1]) arrow_[0] = arrow_[1] = false;
    }
    Opts om = o, op = o;
    om.hotkey = op.hotkey = 0;
    om.enabled = o.enabled && value > lo;
    op.enabled = o.enabled && value < hi;
    const Hit hm = interact(id + "/-", minus, om, "-", false);
    const Hit hp = interact(id + "/+", plus, op, "+", false);
    if (hm.pressed_now || hp.pressed_now) st_.focus = id;
    if (hm.activated && value > lo) { --value; changed = true; }
    if (hp.activated && value < hi) { ++value; changed = true; }
    if (painting()) {
        Look km = look(id + "/-", minus, om), kp = look(id + "/+", plus, op);
        km.focused = kp.focused = false;
        paint_button(minus, "-", ButtonKind::Normal, km, om, v2::kButton);
        paint_button(plus, "+", ButtonKind::Normal, kp, op, v2::kButton);
        fill(box, v2::kSurface1);
        edge(box, v2::kLine2);
        const int pip_h = px(6.0f), pip_gap = px(4.0f), n = hi - lo + 1;
        const bool pips = n > 1 && n <= 12;
        Rect tr = box;
        if (pips) tr.y1 -= pip_h + px(8.0f);
        label_in(tr.inset(px(4.0f)), text_s, v2::kBody, o.enabled ? v2::kTextBody : v2::kTextDisabled, Align::Centre);
        if (pips) {
            const int pw = std::min(px(24.0f), (box.w() - px(16.0f) - pip_gap * (n - 1)) / n);
            const int total = pw * n + pip_gap * (n - 1);
            int x = box.x0 + (box.w() - total) / 2;
            const int y = box.y1 - px(8.0f) - pip_h;
            for (int i = 0; i < n; ++i, x += pw + pip_gap) fill(Rect{x, y, x + pw, y + pip_h}, (lo + i) <= value && o.enabled ? v2::kAccent : v2::kSurface3);
        }
        Look g;
        g.focused = st_.keyboard_mode && st_.focus == id;
        focus_ring(r, g);
    }
    return say(changed, kSoundButton);
}

bool Ui::toggle(const std::string& id, Rect r, bool& value, const Opts& o) {
    const Hit h = interact(id, r, o, value ? "ON" : "OFF", true);
    if (h.activated) value = !value;
    if (painting()) {
        const Look k = look(id, r, o);
        const Rect off{r.x0, r.y0, r.x0 + r.w() / 2, r.y1}, on{r.x0 + r.w() / 2, r.y0, r.x1, r.y1};
        for (int i = 0; i < 2; ++i) {
            const Rect c = i ? on : off;
            const bool sel = (i == 1) == value;
            if (!o.enabled) {
                fill(c, v2::kSurface1);
                edge(c, v2::kLine1);
            } else if (sel) {
                fill(c, i ? v2::kSurfaceSel : v2::kSurface3);
                edge(c, i ? v2::kAccent : v2::kLine3);
            } else {
                fill(c, k.pressed ? v2::kSurface1 : mix(v2::kSurface2, v2::kSurface3, k.hover));
                edge(c, mix(v2::kLine2, v2::kAccentHot, k.hover));
            }
            label_in(c, i ? "ON" : "OFF", v2::kKey, !o.enabled ? v2::kTextDisabled : (sel ? v2::kTextHi : v2::kTextMuted), Align::Centre);
        }
        focus_ring(r, k);
    }
    return say(h.activated, kSoundCheck);
}

bool Ui::slider(const std::string& id, Rect r, float& value01, const std::string& text_s, const Opts& o) {
    bool changed = false;
    const int value_w = text_s.empty() ? 0 : px(112.0f), thumb_w = px(24.0f), thumb_h = std::min(px(40.0f), r.h());
    const Rect track_zone{r.x0, r.y0, r.x1 - value_w, r.y1};
    const int tx0 = track_zone.x0 + thumb_w / 2, tx1 = track_zone.x1 - thumb_w / 2;
    const Hit h = interact(id, track_zone, o, text_s, false);
    add_focus(id, r, o, true, false);
    if (h.pressed_now) st_.focus = id;
    auto clamp01 = [](float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); };
    if (pass_ == Pass::Input && in_ && o.enabled && live()) {
        if (h.held && tx1 > tx0) {
            const float v = clamp01((in_->mouse_x - float(tx0)) / float(tx1 - tx0));
            if (v != value01) { value01 = v; changed = true; }
        }
        if (st_.focus == id && st_.edit_field.empty() && (arrow_[0] || arrow_[1])) {
            const float step = keys_.shift ? 0.01f : 0.05f;
            const float v = clamp01(value01 + (arrow_[1] ? step : -step));
            if (v != value01) { value01 = v; changed = true; }
            arrow_[0] = arrow_[1] = false;
        }
    }
    if (painting() && o.bare) {
        Look g;
        g.focused = st_.keyboard_mode && st_.focus == id;
        focus_ring(r, g);
    } else if (painting()) {
        Look k = look(id, track_zone, o);
        k.pressed = o.enabled && st_.down && st_.pressed == id;
        const int cy = (r.y0 + r.y1) / 2, th = std::max(2, px(8.0f));
        const Rect track{tx0, cy - th / 2, tx1, cy - th / 2 + th};
        fill(track, o.enabled ? v2::kSurface3 : v2::kLine1);
        const int tx = tx0 + int(std::lround(float(tx1 - tx0) * clamp01(value01)));
        if (o.enabled) fill(Rect{tx0, track.y0, tx, track.y1}, accent());
        const Rgb thumb = !o.enabled ? v2::kTextDisabled : (k.pressed ? v2::kAccentHot : mix(v2::kTextBody, v2::kTextHi, k.hover));
        fill(Rect{tx - thumb_w / 2, cy - thumb_h / 2, tx - thumb_w / 2 + thumb_w, cy - thumb_h / 2 + thumb_h}, thumb);
        if (value_w) label_in(Rect{r.x1 - value_w + px(8.0f), r.y0, r.x1, r.y1}, text_s, v2::kBody, o.enabled ? v2::kTextBody : v2::kTextDisabled, Align::Right);
        Look g;
        g.focused = st_.keyboard_mode && st_.focus == id;
        focus_ring(r, g);
    }
    return changed;
}

bool Ui::text_field(const std::string& id, Rect r, std::string& value, int max_len, const char* placeholder, const Opts& o) {
    bool changed = false;
    const Hit h = interact(id, r, o, value, true);
    if (pass_ == Pass::Input && in_ && o.enabled && live()) {
        const bool editing = st_.edit_field == id;
        if (h.pressed_now || (h.activated && !editing)) {
            st_.edit_field = id;
            st_.focus = id;
        } else if (editing && press_edge_ && !h.hovered) {
            st_.edit_field.clear();
        } else if (editing && commit_edit_) {
            st_.edit_field.clear();
        } else if (editing) {
            std::string add = keys_.text;
            if (add.empty() && keys_.typed && !in_->key_ctrl) add = std::string(1, keys_.typed);
            if (keys_.ctrl_v) {
                add.clear();
                if (paste)
                    for (char ch : paste())
                        if (ch >= 0x20 && ch < 0x7F) add.push_back(ch);
            }
            for (char ch : add)
                if (int(value.size()) < max_len) {
                    value.push_back(ch);
                    changed = true;
                }
            if (keys_.backspace && !value.empty()) {
                value.pop_back();
                changed = true;
            }
            letter_used_ = true;
            space_used_ = true;
        }
        if (h.pressed_now && omc::platform::touch_mode_on()) {
            omc::platform::text_input_show();
            st_.text_input = true;
            st_.text_dropped = 0;
        } else if (st_.text_input && st_.edit_field == id) {
            for (const char ch : omc::platform::text_input_take()) {
                if (ch == '\n') {
                    st_.edit_field.clear();
                    break;
                }
                const bool letter = ch >= 0x20 && ch < 0x7F;
                if (ch == '\b' && st_.text_dropped > 0) --st_.text_dropped;
                else if (letter && int(value.size()) >= max_len) ++st_.text_dropped;
                else if (ch == '\b' && !value.empty()) value.pop_back();
                else if (letter) value.push_back(ch);
                else continue;
                changed = true;
            }
        }
    }
    if (painting()) {
        const Look k = look(id, r, o);
        const bool editing = st_.edit_field == id;
        fill(r, v2::kBgBase);
        if (editing) edge(r, v2::kAccent);
        else edge(r, !o.enabled ? v2::kLine1 : mix(v2::kLine3, v2::kAccentHot, k.hover));
        const int pad = px(16.0f);
        const Rect tr{r.x0 + pad, r.y0, r.x1 - pad, r.y1};
        if (value.empty() && !editing) label_in(tr, placeholder ? placeholder : "", v2::kBody, v2::kTextFaint, Align::Left);
        else label_in(tr, value, v2::kBody, v2::kTextHi, Align::Left);
        if (editing && std::fmod(st_.clock_ms, 1060.0f) < 530.0f) {
            const FaceScope fs(faces_, v2::kBody.face);
            const int cx = std::min(tr.x1 - px(2.0f), tr.x0 + draw::text_w_em(value, text_em(tr, value, v2::kBody), v2::kBody.track) + px(2.0f));
            const int chh = px(32.0f);
            fill(Rect{cx, (r.y0 + r.y1 - chh) / 2, cx + std::max(1, px(2.0f)), (r.y0 + r.y1 - chh) / 2 + chh}, v2::kAccent);
        }
        if (!editing) focus_ring(r, k);
    }
    return changed;
}

bool Ui::tabs(const std::string& id, Rect r, const std::vector<std::string>& names, int& value) {
    bool changed = false;
    const int n = int(names.size());
    const int tw = px(240.0f), gap = px(8.0f);
    if (painting()) fill(Rect{r.x0, r.y1 - std::max(1, px(2.0f)), r.x1, r.y1}, v2::kLine1);
    for (int i = 0; i < n; ++i) {
        const Rect c{r.x0 + (tw + gap) * i, r.y0, r.x0 + (tw + gap) * i + tw, r.y1};
        const std::string cid = id + "/" + names[std::size_t(i)];
        const Hit h = interact(cid, c, Opts{}, names[std::size_t(i)], true);
        if (h.activated && value != i) {
            value = i;
            changed = true;
        }
        if (!painting()) continue;
        const Look k = look(cid, c, Opts{});
        const bool sel = value == i;
        label_in(c, upper(names[std::size_t(i)]), v2::kButton, sel ? v2::kTextHi : mix(v2::kTextMuted, v2::kTextBody, k.hover), Align::Centre);
        if (sel) fill(Rect{c.x0, c.y1 - px(4.0f), c.x1, c.y1}, v2::kAccent);
        focus_ring(c, k);
    }
    return say(changed, kSoundButton);
}

namespace {
bool dropdown_overlap_old() {
    static const bool old = std::getenv("OMC_DROPDOWN_OVERLAP_OLD") != nullptr;
    return old;
}
}

bool Ui::dropdown(const std::string& id, Rect r, const std::vector<std::string>& items, int& value, const Opts& o) {
    bool changed = false;
    const int n = int(items.size());
    const bool open = st_.open_dropdown == id;
    const std::string cur = value >= 0 && value < n ? items[std::size_t(value)] : std::string();
    const Hit h = interact(id, r, o, cur, true, open || st_.open_dropdown.empty() || dropdown_overlap_old());
    int shown = std::min(n, 8);
    PulldownGeom pg;
    if (!(skin_ && skin_->pulldown_geom(*this, pg)) || pg.item_h <= 0) {
        pg = PulldownGeom{};
        pg.item_h = px(56.0f);
    }
    pg.item_h = std::max(pg.item_h, drop_row_);
    static const bool room_old = std::getenv("OMC_DROPDOWN_ROOM_OLD") != nullptr;
    while (!room_old && shown > 1 && pg.height(shown) > std::max(int(h_) - r.y1, r.y0)) --shown;
    const int list_h = pg.height(shown);
    int first = std::max(0, std::min(int(st_.scroll_px[id]), n - shown));
    Rect lr{r.x0, r.y1, r.x1, r.y1 + list_h};
    if (lr.y1 > int(h_) && r.y0 - list_h >= 0) lr = Rect{r.x0, r.y0 - list_h, r.x1, r.y0};
    if (pass_ == Pass::Input && open) st_.drop = {lr, pg.pitch(), shown, n - shown};
    if (pass_ == Pass::Input && in_ && o.enabled && live()) {
        if (!open) {
            if (h.activated && st_.open_dropdown.empty()) {
                st_.open_dropdown = id;
                say(true, kSoundMenuOpen);
                st_.caret = std::size_t(std::max(0, value));
                st_.scroll_px[id] = std::max(0, std::min(value - 3, n - shown));
            }
        } else {
            int hi = int(st_.caret);
            if (arrow_[2]) hi = next_open(o.locked, hi, -1, n);
            if (arrow_[3]) hi = next_open(o.locked, hi, 1, n);
            arrow_[2] = arrow_[3] = false;
            if (in_->wheel != 0.0f) first = std::max(0, std::min(first + (in_->wheel > 0.0f ? -1 : 1), n - shown));
            if (hi < first) first = hi;
            if (hi >= first + shown) first = hi - shown + 1;
            st_.caret = std::size_t(hi);
            st_.scroll_px[id] = first;
            bool close = false;
            if (keys_.enter && !enter_used_) {
                enter_used_ = true;
                if (value != hi) { value = hi; changed = true; }
                close = true;
            }
            for (int i = 0; i < shown && !close; ++i) {
                const Rect row = pg.row(lr, i);
                if (row.hit(in_->mouse_x, in_->mouse_y) && !item_locked(o.locked, first + i)) {
                    hot_now_ = id + "/" + items[std::size_t(first + i)];
                    if (in_->mouse_dx != 0.0f || in_->mouse_dy != 0.0f) st_.caret = std::size_t(first + i);
                    if (press_edge_) st_.pressed = hot_now_;
                    if (release_edge_ && st_.pressed == hot_now_ && row.hit(st_.down_x, st_.down_y)) {
                        if (value != first + i) { value = first + i; changed = true; }
                        close = true;
                    }
                }
            }
            if (!close && press_edge_ && !lr.hit(in_->mouse_x, in_->mouse_y)) {
                close = true;
                swallow_ = !r.hit(in_->mouse_x, in_->mouse_y);
                if (!swallow_) st_.pressed.clear();
            } else if (!close && h.activated) {
                close = true;
            }
            if (say(close, changed ? kSoundMenuPick : kSoundMenuClose)) st_.open_dropdown.clear();
        }
    }
    if (pass_ != Pass::Input && open)
        for (int i = 0; i < shown; ++i) {
            Opts io = o;
            io.enabled = o.enabled && !item_locked(o.locked, first + i);
            publish(id + "/" + items[std::size_t(first + i)], pg.row(lr, i), io, items[std::size_t(first + i)]);
        }
    if (painting()) {
        const Look k = look(id, r, o);
        const int pad = px(16.0f), caret_w = px(16.0f);
        pulldown_warn_ = o.warn;
        const bool swatched = o.swatches && value >= 0 && value < int(o.swatches->size());
        const bool skinned = skin_ && skin_->pulldown(*this, r, swatched ? std::string() : cur, k.hover, k.enabled);
        pulldown_warn_ = false;
        if (!skinned) {
            Opts po = o;
            po.hotkey = 0;
            paint_button(r, "", ButtonKind::Normal, k, po, v2::kButton);
            label_in(Rect{r.x0 + pad, r.y0, r.x1 - pad * 2 - caret_w, r.y1}, swatched ? std::string() : cur, v2::kBody,
                     o.enabled ? mix(v2::kTextBody, v2::kTextHi, k.hover) : v2::kTextDisabled, Align::Left);
            const int cx = r.x1 - pad - caret_w / 2, cy = (r.y0 + r.y1) / 2, step = std::max(1, px(2.0f));
            const Rgb cc = o.enabled ? v2::kTextMuted : v2::kTextDisabled;
            for (int i = 0; i < 4; ++i) fill(Rect{cx - (4 - i) * step, cy - 2 * step + i * step, cx + (4 - i) * step, cy - step + i * step}, cc);
        }
        const int swatch_h = std::max(4, r.h() * 2 / 5);
        if (swatched) fill(Rect{r.x0 + pad, (r.y0 + r.y1 - swatch_h) / 2, r.x1 - pad - caret_w, (r.y0 + r.y1 + swatch_h) / 2}, (*o.swatches)[std::size_t(value)], o.enabled ? 255 : 90);
        if (open) {
            const int hi = int(st_.caret);
            std::vector<std::string> rows(items.begin() + first, items.begin() + first + shown);
            const int sel = value - first, hot = hi - first;
            std::vector<theme::Rgb> colours;
            if (o.swatches)
                for (int i = first; i < first + shown && i < int(o.swatches->size()); ++i) colours.push_back((*o.swatches)[std::size_t(i)]);
            if (!colours.empty()) rows.assign(rows.size(), std::string());
            deferred_.push_back([this, lr, rows, pg, sel, hot, pad, colours, locked = first < 32 ? o.locked >> first : 0u]() {
                const auto marks = [this, &lr, &pg, &colours, pad]() {
                    for (int i = 0; i < int(colours.size()); ++i) {
                        const Rect row = pg.row(lr, i);
                        const int h = std::max(4, row.h() / 2);
                        fill(Rect{row.x0 + pad, (row.y0 + row.y1 - h) / 2, row.x1 - pad, (row.y0 + row.y1 + h) / 2}, colours[std::size_t(i)]);
                    }
                };
                pulldown_locked_ = locked;
                const bool skin_drew = skin_ && skin_->pulldown_menu(*this, lr, rows, pg, sel, hot);
                pulldown_locked_ = 0;
                if (skin_drew) {
                    marks();
                    return;
                }
                fill(lr, v2::kSurface2);
                for (int i = 0; i < int(rows.size()); ++i) {
                    const Rect row = pg.row(lr, i);
                    if (i == sel) fill(row, v2::kSurfaceSel);
                    else if (i == hot) fill(row, v2::kSurface3);
                    label_in(Rect{row.x0 + pad, row.y0, row.x1 - pad, row.y1}, rows[std::size_t(i)], v2::kBody, item_locked(locked, i) ? v2::kTextDisabled : i == sel || i == hot ? v2::kTextHi : v2::kTextBody,
                             Align::Left);
                }
                edge(lr, v2::kLine3);
                marks();
            });
        }
    }
    return changed;
}

Ui::Range Ui::list(const std::string& id, Rect viewport, int item_count, int pitch_px, int item_h_px, int columns, int& selected) {
    if (list_.open) list_end();
    columns = std::max(1, columns);
    pitch_px = std::max(1, pitch_px);
    const int rows = (item_count + columns - 1) / columns;
    const int content = rows > 0 ? (rows - 1) * pitch_px + item_h_px : 0;
    const int max_scroll = std::max(0, content - viewport.h());
    int scroll = st_.scroll_px[id];
    static const bool keep_old = std::getenv("OMC_LIST_KEEP_OLD") != nullptr;
    if (int& was = st_.list_pitch[id]; !keep_old && was != pitch_px && item_count > 0) {
        const int top = selected >= 0 && selected < item_count ? selected / columns * pitch_px : -1;
        const auto view = st_.list_metrics.find(id);
        const int old_top = was > 0 && top >= 0 ? selected / columns * was : 0;
        const bool seen = was <= 0 || view == st_.list_metrics.end() || (old_top + was > scroll && old_top < scroll + view->second.second);
        if (was > 0) scroll = int(std::lround(double(scroll) * pitch_px / was));
        if (top >= 0 && seen) scroll = std::max(std::min(scroll, top), top + item_h_px - viewport.h());
        was = pitch_px;
    }
    Opts o;
    add_focus(id, viewport, o, false, true);
    if (pass_ == Pass::Input && in_ && live() && st_.open_dropdown.empty()) {
        const bool over = viewport.hit(in_->mouse_x, in_->mouse_y);
        if (over && in_->wheel != 0.0f) scroll -= (in_->wheel > 0.0f ? 1 : -1) * 3 * pitch_px;
        if (over && press_edge_) st_.focus = id;
        if (st_.focus == id && st_.edit_field.empty() && item_count > 0) {
            const int page = std::max(1, viewport.h() / pitch_px) * columns;
            int s = selected;
            if (arrow_[2]) s -= columns;
            if (arrow_[3]) s += columns;
            if (columns > 1 && arrow_[0]) s -= 1;
            if (columns > 1 && arrow_[1]) s += 1;
            if (keys_.page_up) s -= page;
            if (keys_.page_down) s += page;
            if (keys_.home) s = 0;
            if (keys_.end) s = item_count - 1;
            const bool nav = arrow_[2] || arrow_[3] || (columns > 1 && (arrow_[0] || arrow_[1])) || keys_.page_up || keys_.page_down || keys_.home || keys_.end;
            arrow_[2] = arrow_[3] = false;
            if (columns > 1) arrow_[0] = arrow_[1] = false;
            if (nav) {
                s = std::max(0, std::min(s, item_count - 1));
                selected = s;
                const int top = (s / columns) * pitch_px;
                if (top < scroll) scroll = top;
                if (top + item_h_px > scroll + viewport.h()) scroll = top + item_h_px - viewport.h();
            }
        }
    }
    scroll = std::max(0, std::min(scroll, max_scroll));
    st_.scroll_px[id] = scroll;
    st_.list_metrics[id] = {content, viewport.h()};
    list_.id = id;
    list_.viewport = viewport;
    list_.pitch = pitch_px;
    list_.item_h = item_h_px;
    list_.columns = columns;
    list_.count = item_count;
    list_.scroll = scroll;
    list_.open = true;
    draw::clip_push(viewport.x0, viewport.y0, viewport.x1, viewport.y1);
    if (painting()) {
        Look g;
        g.focused = st_.keyboard_mode && st_.focus == id;
        if (g.focused) deferred_.push_back([this, viewport, g]() { focus_ring(viewport, g); });
    }
    Range rg;
    const int first_row = scroll / pitch_px;
    const int last_row = std::min(rows, (scroll + viewport.h() + pitch_px - 1) / pitch_px);
    rg.first = first_row * columns;
    rg.count = std::max(0, std::min(item_count, last_row * columns) - rg.first);
    return rg;
}

Rect Ui::list_item_rect(int index) const {
    const int col = index % list_.columns, row = index / list_.columns;
    const int cw = list_.viewport.w() / list_.columns;
    const int x0 = list_.viewport.x0 + col * cw, y0 = list_.viewport.y0 + row * list_.pitch - list_.scroll;
    const int gap = list_.columns > 1 ? list_.pitch - list_.item_h : 0;
    return Rect{x0, y0, x0 + cw - gap, y0 + list_.item_h};
}

void Ui::list_end() {
    if (!list_.open) return;
    list_.open = false;
    draw::clip_pop();
}

void Ui::scrollbar(const std::string& list_id, Rect r) {
    if (list_.open) list_end();
    const auto it = st_.list_metrics.find(list_id);
    if (it == st_.list_metrics.end()) return;
    const int content = it->second.first, viewh = it->second.second;
    if (content <= viewh || r.empty()) return;
    const int max_scroll = content - viewh;
    const int thumb_h = std::max(px(48.0f), int(std::int64_t(r.h()) * viewh / content));
    int& scroll = st_.scroll_px[list_id];
    const int travel = std::max(1, r.h() - thumb_h);
    const int ty = r.y0 + int(std::int64_t(travel) * scroll / max_scroll);
    const std::string id = list_id + "/scroll";
    const Rect grab{r.x0 - px(8.0f), r.y0, r.x1 + px(8.0f), r.y1};
    const Hit h = interact(id, grab, Opts{}, "", false);
    if (pass_ == Pass::Input && in_) {
        if (h.pressed_now) st_.drag_grab = (in_->mouse_y >= float(ty) && in_->mouse_y < float(ty + thumb_h)) ? in_->mouse_y - float(ty) : float(thumb_h) * 0.5f;
        if (h.held) {
            const float top = in_->mouse_y - st_.drag_grab - float(r.y0);
            scroll = std::max(0, std::min(max_scroll, int(std::lround(top * float(max_scroll) / float(travel)))));
        }
    }
    if (painting()) {
        const Look k = look(id, grab, Opts{});
        fill(r, v2::kSurface2);
        fill(Rect{r.x0, ty, r.x1, ty + thumb_h}, mix(v2::kLine3, v2::kTextMuted, std::max(k.hover, st_.pressed == id ? 1.0f : 0.0f)));
    }
}

bool Ui::item(const std::string& id, Rect r, bool selected, const std::string& label, const Opts& o) {
    const Hit h = interact(id, r, o, label, false);
    if (painting()) {
        const Look k = look(id, r, o);
        if (skin_ && skin_->item(*this, r, selected, k.hover)) {
        } else if (selected) {
            fill(r, v2::kSurfaceSel);
            fill(Rect{r.x0, r.y0, r.x0 + px(4.0f), r.y1}, v2::kAccent);
        } else {
            fill(r, k.pressed ? v2::kSurface1 : mix(v2::kSurface1, v2::kSurface2, k.hover));
        }
        const int pad = px(16.0f);
        int right = r.x1 - pad;
        if (!o.tag.empty()) {
            const int tw = text_width(o.tag, v2::kLabel);
            label_in(Rect{right - tw, r.y0, right, r.y1}, o.tag, v2::kLabel, o.danger ? v2::kErr : v2::kTextMuted, Align::Right);
            right -= tw + pad;
        }
        if (!label.empty())
            label_in(Rect{r.x0 + pad, r.y0, right, r.y1}, label, v2::kBody, !o.enabled ? v2::kTextDisabled : (selected ? v2::kTextHi : v2::kTextBody), Align::Left);
    }
    return say(h.activated, kSoundRow);
}

void Ui::panel(Rect r, const std::string& title) {
    if (!painting()) return;
    ui::paint_span().note(r.x0, r.x1);
    if (!(skin_ && skin_->panel(*this, r))) {
        fill(r, v2::kSurface1);
        edge(r, v2::kLine2);
    }
    if (!title.empty()) label_in(Rect{r.x0 + px(24.0f), r.y0 + px(20.0f), r.x1 - px(24.0f), r.y0 + px(44.0f)}, upper(title), v2::kLabel, v2::kTextMuted, Align::Left);
}

void Ui::banner(Rect r, State s, const std::string& word, const std::string& sentence) {
    if (!painting()) return;
    const Rgb c = s == State::Ok ? v2::kOk : (s == State::Warn ? v2::kWarn : v2::kErr);
    fill(r, v2::kSurface1);
    edge(r, v2::kLine2);
    fill(Rect{r.x0, r.y0, r.x0 + px(6.0f), r.y1}, c);
    int x = r.x0 + px(24.0f);
    if (!word.empty()) {
        const int ww = text_width(upper(word), v2::kLabel);
        label_in(Rect{x, r.y0, x + ww, r.y1}, upper(word), v2::kLabel, c, Align::Left);
        x += ww + px(16.0f);
    }
    label_in(Rect{x, r.y0, r.x1 - px(16.0f), r.y1}, sentence, v2::kBody, v2::kTextBody, Align::Left);
}

void Ui::image(Rect r, const IconAtlas::Icon* img, draw::Fit fit, const char* missing_text, float max_scale) {
    if (!painting() || r.empty()) return;
    ui::paint_span().note(r.x0, r.x1);
    fill(r, v2::kBgBase);
    const int t = std::max(1, px(v2::kLineW));
    if (img && img->ok()) {
        blit_kept(*out_, w_, h_, r.x0 + t, r.y0 + t, r.x1 - t, r.y1 - t, img->rgba.data(), img->w, img->h, fit, max_scale);
    } else if (missing_text && missing_text[0]) {
        label_in(r.inset(px(8.0f)), missing_text, v2::kSmall, v2::kTextFaint, Align::Centre);
    }
    edge(r, v2::kLine3);
}

Rect Ui::portrait(Rect frame, const IconAtlas::Icon* img, const Rgb* team) {
    Rect drawn{0, 0, 0, 0};
    if (!painting() || frame.empty()) return drawn;
    fill(frame, v2::kBgBase);
    const int t = std::max(1, px(v2::kLineW));
    if (img && img->ok()) {
        const draw::BlitRect b = blit_kept(*out_, w_, h_, frame.x0, frame.y0, frame.x1, frame.y1, img->rgba.data(), img->w, img->h,
                                                draw::Fit::Contain, 1.0f);
        drawn = Rect{b.x0, b.y0, b.x1, b.y1};
    }
    edge(Rect{frame.x0 - t, frame.y0 - t, frame.x1 + t, frame.y1 + t}, v2::kLine3);
    if (team) fill(Rect{frame.x0, frame.y1, frame.x1, frame.y1 + px(6.0f)}, *team);
    return drawn;
}

void Ui::progress(Rect r, float frac) {
    if (!painting() || r.empty()) return;
    fill(r, v2::kSurface3);
    if (frac < 0.0f) {
        ui_repaint().timed = true;
        const float t = std::fmod(fx_.clock_ms, 1400.0f) / 1400.0f;
        const int seg = r.w() / 5;
        const int x = r.x0 + int(std::lround(float(r.w() - seg) * t));
        fill(Rect{x, r.y0, x + seg, r.y1}, v2::kAccentHot);
        return;
    }
    if (frac > 1.0f) frac = 1.0f;
    fill(Rect{r.x0, r.y0, r.x0 + int(std::lround(float(r.w()) * frac)), r.y1}, v2::kAccent);
}

void Ui::background(bool motion) {
    if (!painting()) return;
    if (skin_ && skin_->background(*this)) return;
    draw::fill_a_c(*out_, w_, h_, 0, 0, int(w_), int(h_), v2::kBgBase.r, v2::kBgBase.g, v2::kBgBase.b, 255);
    const int gh = px(v2::kGlowH);
    draw::vgrad_c(*out_, w_, h_, 0, 0, int(w_), gh, v2::kBgGlow.r, v2::kBgGlow.g, v2::kBgGlow.b, v2::kBgBase.r, v2::kBgBase.g, v2::kBgBase.b);
    const float pitch = v2::kBandPitch * scale_, bh = v2::kBandH * scale_;
    if (pitch < 2.0f || bh < 2.0f) return;
    if (motion) ui_repaint().timed = true;
    const float drift = motion ? std::fmod(fx_.clock_ms * 0.001f * v2::kBandDrift * scale_, pitch) : 0.0f;
    for (float y = drift - pitch; y < float(h_); y += pitch) {
        const int y0 = int(std::lround(y)), y1 = int(std::lround(y + bh)), mid = (y0 + y1) / 2;
        draw::vgrad_c(*out_, w_, h_, 0, y0, int(w_), mid, v2::kAccent.r, v2::kAccent.g, v2::kAccent.b, v2::kAccent.r, v2::kAccent.g, v2::kAccent.b, 0,
                      v2::kBandAlpha);
        draw::vgrad_c(*out_, w_, h_, 0, mid, int(w_), y1, v2::kAccent.r, v2::kAccent.g, v2::kAccent.b, v2::kAccent.r, v2::kAccent.g, v2::kAccent.b,
                      v2::kBandAlpha, 0);
    }
}

bool Ui::modal_begin_bare(const std::string& id, Rect r, const std::string& title) {
    if (st_.modal != id) return false;
    if (pass_ == Pass::Input && keys_.escape && !escape_used_) {
        escape_used_ = true;
        close_modal();
        return false;
    }
    in_modal_ = true;
    publish_region(id, r, title);
    return true;
}

bool Ui::modal_begin(const std::string& id, Rect r, const std::string& title) {
    if (!modal_begin_bare(id, r, title)) return false;
    if (painting()) {
        fill_quick(*out_, w_, h_, 0, 0, int(w_), int(h_), Rgb{0, 0, 0}, v2::kAlphaScrim);
        fill(r, v2::kSurface1);
        edge(r, v2::kLine3);
        fill(Rect{r.x0, r.y0, r.x1, r.y0 + px(4.0f)}, accent());
        label_in(Rect{r.x0 + px(24.0f), r.y0 + px(40.0f), r.x1 - px(24.0f), r.y0 + px(72.0f)}, title, v2::kH3, v2::kTextHi, Align::Centre);
    }
    return true;
}

void Ui::modal_end() { in_modal_ = false; }

}

namespace omc::app::shell {

void Ui::stretch(Rect r, const IconAtlas::Icon* img, std::uint8_t alpha) {
    if (!painting() || r.empty() || !img || !img->ok()) return;
    ui::paint_span().note(r.x0, r.x1);
    blit_kept(*out_, w_, h_, r.x0, r.y0, r.x1, r.y1, img->rgba.data(), img->w, img->h, draw::Fit::Fill, 0.0f, alpha);
}

void Ui::border(Rect r, const IconAtlas::Icon* img, int corner_px, bool rotated_edges, std::uint8_t alpha) {
    if (!painting() || r.empty() || !img || !img->ok()) return;
    ui::paint_span().note(r.x0, r.x1);
    const int s = int(img->h), tiles = int(img->w) / std::max(1, s);
    if (s < 1 || tiles < 8) {
        stretch(r, img, alpha);
        return;
    }
    if (ui::PaintProbe& pb = ui::paint_probe(); pb.on) {
        const draw::ClipRect cl = draw::clip_rect();
        ui::PaintHash k;
        k.add(13, r.x0, r.y0, r.x1, r.y1, cl.x0, cl.y0, cl.x1, cl.y1, alpha, corner_px, rotated_edges);
        k.image(img->rgba.data(), img->w, img->h);
        pb.note(std::max(r.x0, cl.x0), std::max(r.y0, cl.y0), std::min(r.x1, cl.x1), std::min(r.y1, cl.y1), k.h);
        return;
    }
    const int d = std::max(1, std::min(corner_px, std::min(r.w(), r.h()) / 2));
    std::vector<std::uint8_t> t;
    auto tile = [&](int i, bool transpose) {
        t.assign(std::size_t(s) * std::size_t(s) * 4, 0);
        for (int y = 0; y < s; ++y)
            for (int x = 0; x < s; ++x) {
                const int sx = transpose ? y : x, sy = transpose ? x : y;
                std::copy_n(&img->rgba[(std::size_t(sy) * img->w + std::size_t(i * s + sx)) * 4], 4, &t[(std::size_t(y) * std::size_t(s) + std::size_t(x)) * 4]);
            }
    };
    auto put = [&](int x0, int y0, int x1, int y1) {
        if (x1 > x0 && y1 > y0)
            blit_kept(*out_, w_, h_, x0, y0, x1, y1, t.data(), std::uint32_t(s), std::uint32_t(s), draw::Fit::Fill, 0.0f, alpha);
    };
    if (tiles > 8) {
        tile(8, false);
        put(r.x0 + d, r.y0 + d, r.x1 - d, r.y1 - d);
    }
    tile(4, false);
    put(r.x0, r.y0 + d, r.x0 + d, r.y1 - d);
    tile(5, false);
    put(r.x1 - d, r.y0 + d, r.x1, r.y1 - d);
    tile(6, rotated_edges);
    put(r.x0 + d, r.y0, r.x1 - d, r.y0 + d);
    tile(7, rotated_edges);
    put(r.x0 + d, r.y1 - d, r.x1 - d, r.y1);
    tile(0, false);
    put(r.x0, r.y0, r.x0 + d, r.y0 + d);
    tile(1, false);
    put(r.x1 - d, r.y0, r.x1, r.y0 + d);
    tile(2, false);
    put(r.x0, r.y1 - d, r.x0 + d, r.y1);
    tile(3, false);
    put(r.x1 - d, r.y1 - d, r.x1, r.y1);
}

int Ui::face_text_width(const std::string& s, const render::OverlayFont* face, int em) const {
    const render::OverlayFont* prev = draw::active_font();
    if (face && face->valid()) draw::set_active_font(face);
    const int w = draw::text_w_em(s, std::max(1, em), 0.0f);
    draw::set_active_font(prev);
    return w;
}

void Ui::face_text(Rect r, const std::string& s, const render::OverlayFont* face, int em, theme::Rgb c, Align a, bool shadow, int shadow_px) {
    if (!painting() || s.empty() || r.empty()) return;
    const render::OverlayFont* prev = draw::active_font();
    if (face && face->valid()) draw::set_active_font(face);
    em = std::max(1, em);
    const std::string run = draw::text_ellipsis(s, em, 0.0f, r.w());
    const int tw = draw::text_w_em(run, em, 0.0f);
    int tx = r.x0;
    if (a == Align::Centre) tx = r.x0 + (r.w() - tw) / 2;
    else if (a == Align::Right) tx = r.x1 - tw;
    ui::paint_span().note(tx, tx + tw, true);
    const int ty = r.y0;
    const draw::ClipRect cl = draw::clip_rect();
    const bool was = draw::text_shadow_off();
    draw::text_shadow_off() = true;
    if (shadow) {
        const int d = std::max(1, shadow_px);
        draw::text_em(*out_, w_, h_, tx + d, ty + d, run, em, 0.0f, 0, 0, 0, std::max(cl.x0, r.x0), cl.y0, std::min(cl.x1, r.x1 + d), cl.y1);
    }
    draw::text_em(*out_, w_, h_, tx, ty, run, em, 0.0f, c.r, c.g, c.b, std::max(cl.x0, r.x0), cl.y0, std::min(cl.x1, r.x1), cl.y1);
    draw::text_shadow_off() = was;
    draw::set_active_font(prev);
}

}
