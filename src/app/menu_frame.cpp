#include "omc/app/menu_frame.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <vector>

#include "omc/app/overlay_draw.hpp"
#include "omc/app/ui_theme.hpp"
#include "omc/casc/storage.hpp"
#include "omc/core/inflate.hpp"
#include "omc/core/xml.hpp"
#include "omc/ui/layout.hpp"
#include "omc/ui/paint_probe.hpp"

namespace omc::app {

namespace {

constexpr float kReplayPanelW = 400.0f, kReplayPanelH = 164.0f;

constexpr float kTitleBand = 86.0f;

bool frame_shown_old() {
    static const bool old = std::getenv("OMC_MENU_FRAME_SHOWN_OLD") != nullptr;
    return old;
}

bool panel_part(const RetailGlue::Scene& s, int root, bool with_buttons, RetailGlue::Scene& out) {
    if (root < 0) return false;
    const int d = s.frames[std::size_t(root)].depth;
    int button = -1;
    out.root = s.root;
    out.canvas_w = s.canvas_w;
    out.canvas_h = s.canvas_h;
    out.view_w = s.view_w;
    out.view_h = s.view_h;
    for (std::size_t j = std::size_t(root); j < s.frames.size(); ++j) {
        const ui::SolvedFrame& f = s.frames[j];
        if (j > std::size_t(root) && f.depth <= d) break;
        if (button >= 0 && f.depth <= button) button = -1;
        if (!with_buttons && button < 0 && f.name.find("Button") != std::string::npos) button = f.depth;
        if (button >= 0) continue;
        out.frames.push_back(f);
        out.props.push_back(s.props[j]);
    }
    if (!out.props.empty() && !frame_shown_old()) out.props[0].hidden = false;
    return !out.frames.empty();
}

void place_part(RetailGlue::Scene& s, const ui::Rect& px) {
    const float k = s.scale();
    const ui::Rect from = s.frames[0].rect, to{px.x / k, px.y / k, px.w / k, px.h / k};
    const auto move = [](float v, float a0, float aw, float b0, float bw) { return v - a0 <= a0 + aw - v ? b0 + v - a0 : b0 + bw - (a0 + aw - v); };
    for (ui::SolvedFrame& f : s.frames) {
        const float x0 = move(f.rect.x, from.x, from.w, to.x, to.w), x1 = move(f.rect.x + f.rect.w, from.x, from.w, to.x, to.w);
        const float y0 = move(f.rect.y, from.y, from.h, to.y, to.h), y1 = move(f.rect.y + f.rect.h, from.y, from.h, to.y, to.h);
        f.rect = {x0, y0, x1 - x0, y1 - y0};
    }
}

const RetailGlue::Scene* menu_scene(RetailGlue* glue, const MenuFrameTarget& t) {
    return glue && glue->ready() ? glue->scene("GameMenuDialog/GameMenuDialogTemplate", t.w, t.h) : nullptr;
}

void flat_box(const MenuFrameTarget& t, const ui::Rect& px, theme::Rgb top, theme::Rgb bottom, theme::Rgb edge) {
    const int x0 = int(std::lround(px.x)), y0 = int(std::lround(px.y)), x1 = int(std::lround(px.x + px.w)), y1 = int(std::lround(px.y + px.h));
    draw::vgrad(t.rgba, t.w, t.h, x0, y0, x1, y1, top.r, top.g, top.b, bottom.r, bottom.g, bottom.b, 255, 255);
    draw::box_a(t.rgba, t.w, t.h, x0, y0, x1, y1, edge.r, edge.g, edge.b, 255);
}

void flat_text(const MenuFrameTarget& t, const ui::Rect& px, const std::string& s, int em, theme::Rgb c) {
    draw::text_em(t.rgba, t.w, t.h, int(px.x + (px.w - float(draw::text_w_em(s, em, 0.0f))) * 0.5f),
                  int(px.y + (px.h - float(draw::text_h_em(em))) * 0.5f), s, em, 0.0f, c.r, c.g, c.b);
}

bool result_art_old() {
    static const bool old = std::getenv("OMC_RESULT_ART_OLD") != nullptr;
    return old;
}

struct Bitmap {
    int w = 0, h = 0;
    std::vector<std::uint8_t> rgba;
    int id = 0;
};

struct MovieSpot {
    float x = 0.0f, y = 0.0f, sx = 1.0f, sy = 1.0f;
};

struct MovieItem {
    int id = 0;
    MovieSpot at;
    std::string name;
};

struct MovieParts {
    std::map<int, int> shapes;
    std::map<int, std::map<int, MovieItem>> sprites;
    std::map<int, MovieItem> root;
    float wide = 0.0f, tall = 0.0f;
};

struct MovieBits {
    const std::uint8_t* b;
    std::size_t size, at = 0;
    int bit = 0;
    std::uint32_t u(int n) {
        std::uint32_t v = 0;
        for (int i = 0; i < n; ++i) {
            v = (v << 1) | (at < size ? (b[at] >> (7 - bit)) & 1u : 0u);
            if (++bit == 8) bit = 0, ++at;
        }
        return v;
    }
    std::int32_t s(int n) {
        const std::uint32_t v = u(n);
        return n > 0 && n < 32 && (v >> (n - 1)) ? std::int32_t(v) - (std::int32_t(1) << n) : std::int32_t(v);
    }
    void align() {
        if (bit) bit = 0, ++at;
    }
    void rect(float out[4]) {
        const int n = int(u(5));
        for (int i = 0; i < 4; ++i) out[i] = float(s(n)) / 20.0f;
        align();
    }
    MovieSpot matrix() {
        MovieSpot m;
        if (u(1)) {
            const int n = int(u(5));
            m.sx = float(s(n)) / 65536.0f;
            m.sy = float(s(n)) / 65536.0f;
        }
        if (u(1)) {
            const int n = int(u(5));
            s(n);
            s(n);
        }
        const int n = int(u(5));
        m.x = float(s(n)) / 20.0f;
        m.y = float(s(n)) / 20.0f;
        align();
        return m;
    }
};

std::uint32_t le(const std::vector<std::uint8_t>& b, std::size_t at, int bytes) {
    std::uint32_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= std::uint32_t(b[at + std::size_t(i)]) << (8 * i);
    return v;
}

void movie_place(const std::uint8_t* t, std::size_t len, std::uint32_t tag, std::map<int, MovieItem>& display) {
    std::size_t p = tag == 70u ? 2u : 1u;
    if (len < p + 2) return;
    const std::uint8_t flags = t[0], more = tag == 70u ? t[1] : 0;
    const int depth = t[p] | (t[p + 1] << 8);
    p += 2;
    const auto word = [&] {
        std::string s;
        while (p < len && t[p]) s += char(t[p++]);
        ++p;
        return s;
    };
    if ((more & 8) || ((more & 16) && (flags & 2))) word();
    MovieItem item = (flags & 1) ? display[depth] : MovieItem{};
    if ((flags & 2) && p + 2 <= len) item.id = t[p] | (t[p + 1] << 8), p += 2;
    if ((flags & 4) && p < len) {
        MovieBits bits{t, len, p, 0};
        item.at = bits.matrix();
        p = bits.at;
    }
    if ((flags & 8) && p < len) {
        MovieBits bits{t, len, p, 0};
        const std::uint32_t add = bits.u(1), mul = bits.u(1);
        const int n = int(bits.u(4));
        for (std::uint32_t i = 0; i < 4u * (add + mul); ++i) bits.s(n);
        bits.align();
        p = bits.at;
    }
    if (flags & 16) p += 2;
    if (flags & 32) item.name = word();
    display[depth] = std::move(item);
}

int movie_shape_bitmap(const std::uint8_t* t, std::size_t len, std::uint32_t tag) {
    MovieBits bits{t, len, 2, 0};
    float box[4];
    bits.rect(box);
    if (tag == 83u) {
        bits.rect(box);
        bits.at += 1;
    }
    std::size_t p = bits.at;
    if (p >= len) return 0;
    std::size_t count = t[p++];
    if (count == 255u && p + 2 <= len) count = std::size_t(t[p] | (t[p + 1] << 8)), p += 2;
    for (std::size_t i = 0; i < count && p + 3 <= len; ++i) {
        if (!(t[p] & 0x40)) break;
        const int id = t[p + 1] | (t[p + 2] << 8);
        MovieBits m{t, len, p + 3, 0};
        m.matrix();
        p = m.at;
        if (id != 65535) return id;
    }
    return 0;
}

void movie_timeline(const std::vector<std::uint8_t>& b, std::size_t p, std::size_t end, MovieParts& parts, std::map<int, MovieItem>& display, int depth) {
    while (p + 2 <= end) {
        const std::uint32_t head = le(b, p, 2);
        p += 2;
        std::size_t len = head & 63u;
        if (len == 63u) {
            if (p + 4 > end) return;
            len = le(b, p, 4);
            p += 4;
        }
        if (len > end - p) return;
        const std::uint32_t tag = head >> 6;
        const std::uint8_t* t = b.data() + p;
        if (tag == 26u || tag == 70u) movie_place(t, len, tag, display);
        else if ((tag == 2u || tag == 22u || tag == 32u || tag == 83u) && len > 3) parts.shapes[t[0] | (t[1] << 8)] = movie_shape_bitmap(t, len, tag);
        else if (tag == 39u && len > 4 && depth == 0) movie_timeline(b, p + 4, p + len, parts, parts.sprites[t[0] | (t[1] << 8)], 1);
        p += len;
    }
}

MovieParts movie_parts(const std::vector<std::uint8_t>& file) {
    MovieParts parts;
    if (file.size() < 9 || file[0] != 'C' || file[1] != 'W' || file[2] != 'S') return parts;
    const std::vector<std::uint8_t> b = core::zlib_inflate(file.data() + 8, file.size() - 8);
    if (b.empty()) return parts;
    MovieBits stage{b.data(), b.size(), 0, 0};
    float box[4];
    stage.rect(box);
    parts.wide = box[1];
    parts.tall = box[3];
    movie_timeline(b, stage.at + 4u, b.size(), parts, parts.root, 0);
    return parts;
}

bool movie_find(const MovieParts& parts, int id, int bitmap, MovieSpot& out, int depth) {
    const auto shape = parts.shapes.find(id);
    if (shape != parts.shapes.end() && shape->second == bitmap) return true;
    const auto sprite = parts.sprites.find(id);
    if (sprite == parts.sprites.end() || depth > 8) return false;
    for (const auto& [layer, item] : sprite->second) {
        MovieSpot inner;
        if (!movie_find(parts, item.id, bitmap, inner, depth + 1)) continue;
        out = {item.at.x + inner.x * item.at.sx, item.at.y + inner.y * item.at.sy, item.at.sx * inner.sx, item.at.sy * inner.sy};
        return true;
    }
    return false;
}

bool movie_emblem(const MovieParts& parts, const char* clip, int bitmap, MovieSpot& out) {
    for (const auto& [layer, item] : parts.root) {
        MovieSpot inner;
        if (item.name != clip || !movie_find(parts, item.id, bitmap, inner, 0)) continue;
        out = {item.at.x + inner.x * item.at.sx - parts.wide * 0.5f, item.at.y + inner.y * item.at.sy - parts.tall * 0.5f, item.at.sx * inner.sx, item.at.sy * inner.sy};
        return true;
    }
    return false;
}

std::vector<Bitmap> movie_bitmaps(const std::vector<std::uint8_t>& file) {
    std::vector<Bitmap> out;
    if (file.size() < 9 || file[0] != 'C' || file[1] != 'W' || file[2] != 'S') return out;
    const std::vector<std::uint8_t> b = core::zlib_inflate(file.data() + 8, file.size() - 8);
    if (b.empty()) return out;
    std::size_t p = (5u + 4u * std::size_t(b[0] >> 3) + 7u) / 8u + 4u;
    while (p + 2 <= b.size()) {
        const std::uint32_t head = le(b, p, 2);
        p += 2;
        std::size_t len = head & 63u;
        if (len == 63u) {
            if (p + 4 > b.size()) break;
            len = le(b, p, 4);
            p += 4;
        }
        if (len > b.size() - p) break;
        const std::uint32_t tag = head >> 6;
        if ((tag == 36u || tag == 20u) && len > 7 && b[p + 2] == 5) {
            Bitmap m;
            m.w = int(le(b, p + 3, 2));
            m.h = int(le(b, p + 5, 2));
            const std::vector<std::uint8_t> raw = core::zlib_inflate(b.data() + p + 7, len - 7);
            const std::size_t n = std::size_t(m.w) * std::size_t(m.h);
            if (n && raw.size() >= n * 4) {
                m.rgba.resize(n * 4);
                for (std::size_t i = 0; i < n; ++i) {
                    m.rgba[i * 4] = raw[i * 4 + 1];
                    m.rgba[i * 4 + 1] = raw[i * 4 + 2];
                    m.rgba[i * 4 + 2] = raw[i * 4 + 3];
                    m.rgba[i * 4 + 3] = tag == 36u ? raw[i * 4] : 255;
                }
                m.id = int(le(b, p, 2));
                out.push_back(std::move(m));
            }
        }
        p += len;
    }
    return out;
}

const std::vector<Bitmap>& victory_bitmaps(RetailGlue& glue, std::uint32_t w, std::uint32_t h, const MovieParts** parts) {
    static std::string movie;
    static std::map<std::string, std::vector<Bitmap>> cache;
    static std::map<std::string, MovieParts> placed;
    glue.scene("GameResultDialog/GameResultDialogTemplate", w, h, "result_movie", [](ui::Frame& root) {
        const ui::Frame* flash = root.find("FlashFrame");
        const core::XmlNode* file = flash ? flash->prop("File") : nullptr;
        if (const std::string* v = file ? file->attr("val") : nullptr) movie = *v;
    });
    const auto [it, fresh] = cache.try_emplace(movie);
    if (fresh && !movie.empty()) {
        const std::vector<std::uint8_t> file = glue.storage().read_by_name("mods/core.sc2mod/base.sc2data/" + movie);
        it->second = movie_bitmaps(file);
        placed[movie] = movie_parts(file);
    }
    if (parts) *parts = &placed[movie];
    return it->second;
}

void blend(const MenuFrameTarget& t, const std::vector<std::uint8_t>& src, int sw, int sh, const ui::Rect& px, bool mirror, bool premultiplied) {
    if (px.w <= 0.0f || px.h <= 0.0f || sw <= 0 || sh <= 0) return;
    int x0 = std::max(0, int(std::floor(px.x))), x1 = std::min(int(t.w), int(std::ceil(px.x + px.w)));
    int y0 = std::max(0, int(std::floor(px.y))), y1 = std::min(int(t.h), int(std::ceil(px.y + px.h)));
    if (!draw::region_span(x0, y0, x1, y1)) return;
    if (ui::PaintProbe& pb = ui::paint_probe(); pb.on) {
        ui::PaintHash k;
        k.add(14, x0, y0, x1, y1, mirror, premultiplied);
        k.reals(px.x, px.y, px.w, px.h);
        k.image(src.data(), std::uint32_t(sw), std::uint32_t(sh));
        pb.note(x0, y0, x1, y1, k.h);
        return;
    }
    const bool layer = ui::paint_premultiplied();
    for (int y = y0; y < y1; ++y) {
        const float v = (float(y) + 0.5f - px.y) / px.h * float(sh) - 0.5f;
        if (v < -0.5f || v > float(sh) - 0.5f) continue;
        const int va = std::clamp(int(std::floor(v)), 0, sh - 1), vb = std::min(va + 1, sh - 1);
        const float fv = std::clamp(v - float(va), 0.0f, 1.0f);
        for (int x = x0; x < x1; ++x) {
            float u = (float(x) + 0.5f - px.x) / px.w;
            if (u < 0.0f || u > 1.0f) continue;
            u = (mirror ? 1.0f - u : u) * float(sw) - 0.5f;
            const int ua = std::clamp(int(std::floor(u)), 0, sw - 1), ub = std::min(ua + 1, sw - 1);
            const float fu = std::clamp(u - float(ua), 0.0f, 1.0f);
            float c[4];
            for (int i = 0; i < 4; ++i) {
                const auto at = [&](int xx, int yy) { return float(src[(std::size_t(yy) * std::size_t(sw) + std::size_t(xx)) * 4 + std::size_t(i)]); };
                c[i] = (at(ua, va) * (1.0f - fu) + at(ub, va) * fu) * (1.0f - fv) + (at(ua, vb) * (1.0f - fu) + at(ub, vb) * fu) * fv;
            }
            const float a = c[3] / 255.0f;
            std::uint8_t* d = &t.rgba[(std::size_t(y) * t.w + std::size_t(x)) * 4];
            for (int i = 0; i < 3; ++i) d[i] = std::uint8_t(std::min(255.0f, c[i] * (premultiplied ? 1.0f : a) + float(d[i]) * (1.0f - a)));
            if (layer) d[3] = std::uint8_t(c[3] + float(d[3]) * (1.0f - a) + 0.5f);
        }
    }
}

void button_connectors(RetailGlue& glue, const MenuFrameTarget& t, const ui::Rect& px) {
    if (result_art_old() || glue.skin() == "Prot") return;
    const ui::PaintImage im = glue.image("@@UI/InGameFrameMenuButtonConnector");
    if (!im.ok()) return;
    const float k = RetailGlue::tall(t.w, t.h) / RetailGlue::kRefH;
    const float w = float(im.w) * k, h = float(im.h) * k, y = px.y + (px.h - h) * 0.5f;
    blend(t, *im.rgba, int(im.w), int(im.h), {px.x - 30.0f * k, y, w, h}, false, false);
    blend(t, *im.rgba, int(im.w), int(im.h), {px.x + px.w + 30.0f * k - w, y, w, h}, true, false);
}

}

void paint_menu_frame(RetailGlue* glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& title) {
    if (!t.w || !t.h || t.rgba.size() < std::size_t(t.w) * t.h * 4) return;
    const float k = RetailGlue::tall(t.w, t.h) / RetailGlue::kRefH;
    bool titled = title.empty();
    RetailGlue::Scene part;
    const RetailGlue::Scene* s = menu_scene(glue, t);
    if (s && panel_part(*s, glue->find(*s, "MainPanel"), false, part)) {
        place_part(part, px);
        for (std::size_t j = 0; j < part.frames.size(); ++j) {
            if (part.frames[j].type != "Label") continue;
            const bool use = !titled;
            part.frames[j].text = use ? title : std::string();
            part.props[j].has_text = use;
            titled = true;
        }
        if (glue->paint(part, t.rgba, t.w, t.h, nullptr, nullptr) == 0) flat_box(t, px, theme::kSurfaceRaised, theme::kSurface, theme::kBorderStrong);
    } else {
        flat_box(t, px, theme::kSurfaceRaised, theme::kSurface, theme::kBorderStrong);
    }
    if (!titled) flat_text(t, {px.x, px.y, px.w, kTitleBand * k}, title, std::max(10, int(std::lround(26.0f * k))), theme::kTextHi);
}

void paint_menu_button(RetailGlue* glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& label, const ui::FrameLook& look, int hot) {
    if (!t.w || !t.h || t.rgba.size() < std::size_t(t.w) * t.h * 4) return;
    RetailGlue::Scene part;
    if (glue) button_connectors(*glue, t, px);
    if (const RetailGlue::Scene* s = menu_scene(glue, t)) {
        const int button = glue->find(*s, "Button", "QuitButton");
        if (panel_part(*s, button >= 0 ? button : glue->find(*s, "QuitButton"), true, part)) {
            place_part(part, px);
            for (std::size_t j = 0; j < part.frames.size(); ++j)
                if (part.frames[j].type == "Label") {
                    part.frames[j].text = label;
                    part.props[j].has_text = true;
                }
            const auto skip = [hot](const ui::SolvedFrame& fr) { return hot >= 0 && fr.type == "Label"; };
            if (glue->paint(part, t.rgba, t.w, t.h, [&look](const std::string&) { return look; }, skip) > 0) {
                for (std::size_t j = 0; hot >= 0 && j < part.frames.size(); ++j) {
                    if (part.frames[j].type != "Label") continue;
                    const ui::Rect box = glue->px_rect(part, int(j));
                    glue->draw_label(t.rgba, t.w, t.h, int(box.x), int(box.y), int(box.x + box.w), int(box.y + box.h), label, part.props[j].style,
                                     part.scale(), look, 1.0f, hot);
                }
                return;
            }
        }
    }
    const bool lit = look.hover > 0.5f || look.pressed;
    flat_box(t, px, theme::kMenuBtnTop, theme::kMenuBtnBottom, lit ? theme::kAccent : theme::kBorderCtl);
    flat_text(t, px, label, std::max(8, int(std::lround(20.0f * RetailGlue::tall(t.w, t.h) / RetailGlue::kRefH))), lit ? theme::kTextHi : theme::kTextBody);
}

ui::Rect replay_panel_rect(std::uint32_t w, std::uint32_t h, float scale, const omc::platform::ScreenCover& cover) {
    const float base = RetailGlue::tall(w, h) / RetailGlue::kRefH, edge = 7.0f * base;
    const float left = cover.left * float(w) + edge, right = (1.0f - cover.right) * float(w) - edge;
    const float top = cover.top * float(h) + edge, bottom = float(h) - 396.0f * base;
    const float k = std::max(base, std::min({base * scale, (right - left) / kReplayPanelW, (bottom - top) / kReplayPanelH}));
    return {right - kReplayPanelW * k, bottom - kReplayPanelH * k, kReplayPanelW * k, kReplayPanelH * k};
}

int replay_panel_button(const ui::Rect& panel, float x, float y) {
    const float k = panel.h / kReplayPanelH;
    if (k <= 0.0f) return 0;
    const float u = (x - panel.x) / k, v = (y - panel.y) / k - kReplayPanelH;
    if (v < -62.0f || v > -11.0f) return 0;
    if (u >= 9.0f && u < 60.0f) return 1;
    if (u >= 149.0f && u < 200.0f) return 2;
    return u >= 200.0f && u < 251.0f ? 3 : 0;
}

bool paint_replay_panel(RetailGlue& glue, const MenuFrameTarget& t, float progress, const std::string& clock, const std::string& note, bool paused,
                        const ui::Rect& px, bool game_panel, bool complete) {
    if (!t.w || !t.h || t.rgba.size() < std::size_t(t.w) * t.h * 4) return false;
    const float k = px.h / kReplayPanelH, bottom = px.y + px.h;
    if (k <= 0.0f) return false;
    const auto skip = [](const ui::SolvedFrame& f) {
        return f.type == "Button" || f.type == "Minimap" || f.name == "PlayFromHerePanel" || f.name == "PreviewMinimapBackgroundImage" ||
               f.name.rfind("ProgressSliderFill", 0) == 0 || f.name == "SliderButton";
    };
    if (k <= RetailGlue::tall(t.w, t.h) / RetailGlue::kRefH * 1.001f) {
        if (glue.paint_template_at("ReplayPanel/ReplayPanelTemplate", px, t.rgba, t.w, t.h, {{"TimeValue", std::string()}, {"SpeedValue", std::string()}}, ui::FrameLook{}, skip) <= 0)
            return false;
    } else {
        const RetailGlue::Scene* base = glue.scene("ReplayPanel/ReplayPanelTemplate", t.w, t.h);
        if (!base || base->frames.empty()) return false;
        RetailGlue::Scene part = *base;
        part.canvas_h = float(part.view_h) / k;
        place_part(part, px);
        for (std::size_t j = 0; j < part.frames.size(); ++j)
            if (part.frames[j].name == "TimeValue" || part.frames[j].name == "SpeedValue") part.props[j].has_text = false;
        const auto hidden = [&skip](const ui::SolvedFrame& f) { return f.type == "BlurFrame" || f.name == "BackgroundBlur" || f.name == "LowImage" || skip(f); };
        if (glue.paint(part, t.rgba, t.w, t.h, nullptr, hidden) <= 0) return false;
    }
    const int ty0 = int(bottom - 130.0f * k), ty1 = int(bottom - 104.0f * k), left = int(px.x + 26.0f * k), edge = int(px.x + px.w - 26.0f * k);
    const int clock_w = int(glue.text_width(clock, "ReplayPanelSpeed", k) * k) + 2, note_w = int(glue.text_width(note, "ReplayPanelDescription", k) * k) + 2;
    glue.draw_label(t.rgba, t.w, t.h, left, ty0, left + clock_w, ty1, clock, "ReplayPanelSpeed", k, ui::FrameLook{}, 1.0f);
    glue.draw_label(t.rgba, t.w, t.h, edge - note_w, ty0, edge, ty1, note, "ReplayPanelDescription", k, ui::FrameLook{}, 1.0f);
    const float x0 = px.x + 26.0f * k, x1 = px.x + px.w - 26.0f * k, y0 = bottom - 98.0f * k, y1 = bottom - 78.0f * k;
    const float at = x0 + (x1 - x0) * std::clamp(progress, 0.0f, 1.0f);
    ui::PaintTarget target;
    target.rgba = &t.rgba;
    target.w = t.w;
    target.h = t.h;
    if (const ui::PaintImage fill = glue.image("@UI/ReplayPanelProgressSlider"); fill.ok() && at - x0 >= 1.0f)
        ui::blit_frame(target, int(x0), int(y0), int(at), int(y1), fill, ui::SliceKind::NineSlice, true, k, 255, 255, 255, 1.0f, false);
    if (const ui::PaintImage knob = glue.image("@UI/ReplayPanelProgressSliderHandleNormal"); knob.ok())
        ui::blit_frame(target, int(at - 9.0f * k), int(bottom - 109.0f * k), int(at + 9.0f * k), int(bottom - 67.0f * k), knob, ui::SliceKind::Stretch, false, k, 255, 255,
                       255, 1.0f, false, 0, 2);
    const auto button = [&](float u, const char* ref, int state) {
        if (const ui::PaintImage im = glue.image(ref); im.ok())
            ui::blit_frame(target, int(px.x + u * k), int(bottom - 62.0f * k), int(px.x + (u + 51.0f) * k), int(bottom - 11.0f * k), im, ui::SliceKind::Stretch, false, k, 255, 255,
                           255, 1.0f, false, state, 3);
    };
    if (game_panel) {
        if (complete) button(60.0f, "@UI/ReplayPanelResumeButtonNormal", 2);
        else button(60.0f, "@UI/ReplayPanelBackwardButtonNormal", 0);
        button(340.0f, "@@UI/HideTimeLineButtonPressedToggledNormal", 0);
    }
    const std::pair<float, const char*> buttons[] = {{9.0f, game_panel && complete ? "@UI/ReplayPanelBackwardButtonNormal" : paused ? "@UI/ReplayPanelPlayButtonNormal" : "@UI/ReplayPanelPauseButtonNormal"},
                                                     {149.0f, "@UI/ReplayPanelDecreaseSpeedButtonNormal"},
                                                     {200.0f, "@UI/ReplayPanelIncreaseSpeedButtonNormal"}};
    for (const auto& [u, ref] : buttons) button(u, ref, 0);
    return true;
}

bool paint_victory_art(RetailGlue& glue, const MenuFrameTarget& t, int race_group, ui::Rect* emblem_at) {
    if (result_art_old() || !t.w || !t.h || t.rgba.size() < std::size_t(t.w) * t.h * 4) return false;
    const MovieParts* parts = nullptr;
    const std::vector<Bitmap>& all = victory_bitmaps(glue, t.w, t.h, &parts);
    if (all.empty()) return false;
    std::vector<const Bitmap*> group;
    int at = -1;
    for (const Bitmap& m : all) {
        if (m.w == all.front().w && m.h == all.front().h) ++at;
        if (at == race_group) group.push_back(&m);
    }
    if (group.empty()) return false;
    const Bitmap* emblem = nullptr;
    std::vector<const Bitmap*> wide;
    for (const Bitmap* m : group) {
        if (m->w >= 1000) wide.push_back(m);
        if (!emblem && m->w < 400 && m->h >= 280 && m->h <= 360) emblem = m;
    }
    std::sort(wide.begin(), wide.end(), [](const Bitmap* a, const Bitmap* b) { return a->w > b->w; });
    if (!emblem || wide.size() < 3) return false;
    const float k = RetailGlue::tall(t.w, t.h) / RetailGlue::kRefH, mid_x = float(t.w) * 0.5f, mid_y = float(t.h) * 0.5f;
    const auto draw_at = [&](const Bitmap& m, float cx, float cy, bool mirror) {
        blend(t, m.rgba, m.w, m.h, {cx - float(m.w) * 0.5f * k, cy - float(m.h) * 0.5f * k, float(m.w) * k, float(m.h) * k}, mirror, true);
    };
    const Bitmap& glow = *wide[2];
    draw_at(glow, mid_x, mid_y - 145.0f * k + (float(glow.h) * 0.5f - 129.0f) * k, false);
    const Bitmap& hex = *group.front();
    const float hex_dx = (240.0f - float(hex.w) * 0.5f) * k, hex_y = mid_y - 134.0f * k - (140.0f - float(hex.h) * 0.5f) * k;
    draw_at(hex, mid_x - 177.0f * k - hex_dx, hex_y, false);
    draw_at(hex, mid_x + 177.0f * k + hex_dx, hex_y, true);
    draw_at(*wide[0], mid_x, mid_y - 394.0f * k, false);
    draw_at(*wide[1], mid_x, mid_y + 147.0f * k, false);
    static const bool place_old = std::getenv("OMC_VICTORY_PLACE_OLD") != nullptr;
    const char* const clip = race_group == 1 ? "mcZerg" : race_group == 2 ? "mcProtoss" : "mcTerran";
    MovieSpot spot;
    ui::Rect at_emblem{mid_x - float(emblem->w) * 0.5f * k, mid_y - 145.0f * k - float(emblem->h) * 0.5f * k, float(emblem->w) * k, float(emblem->h) * k};
    if (!place_old && parts && movie_emblem(*parts, clip, emblem->id, spot)) {
        const float ew = float(emblem->w) * spot.sx * k, eh = float(emblem->h) * spot.sy * k;
        at_emblem = {mid_x + spot.x * k - ew * 0.5f, mid_y + spot.y * k - eh * 0.5f, ew, eh};
    }
    blend(t, emblem->rgba, emblem->w, emblem->h, at_emblem, false, true);
    if (emblem_at) *emblem_at = at_emblem;
    return true;
}

void paint_glow_word(RetailGlue& glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& word, const std::string& style, float px_per_unit, float pale) {
    if (!t.w || !t.h || t.rgba.size() < std::size_t(t.w) * t.h * 4) return;
    const int x0 = std::max(0, int(px.x)), x1 = std::min(int(t.w), int(px.x + px.w)), y0 = std::max(0, int(px.y)), y1 = std::min(int(t.h), int(px.y + px.h));
    if (x1 <= x0 || y1 <= y0 || ui::probe_raw_paint()) return;
    const bool layer = ui::paint_premultiplied();
    std::vector<std::uint8_t> sheet(std::size_t(t.w) * t.h * 4, 0);
    glue.draw_label(sheet, t.w, t.h, x0, y0, x1, y1, word, style, px_per_unit, ui::FrameLook{}, 1.0f);
    const float k = RetailGlue::tall(t.w, t.h) / RetailGlue::kRefH;
    const int reach = std::max(2, int(std::lround(9.0f * k))), bw = x1 - x0 + 4 * reach, bh = y1 - y0 + 4 * reach, ox = x0 - 2 * reach, oy = y0 - 2 * reach;
    std::vector<float> mask(std::size_t(bw) * std::size_t(bh), 0.0f);
    for (int y = y0; y < y1; ++y)
        for (int x = x0; x < x1; ++x) {
            const std::uint8_t* p = &sheet[(std::size_t(y) * t.w + std::size_t(x)) * 4];
            mask[std::size_t(y - oy) * std::size_t(bw) + std::size_t(x - ox)] = float(std::max({p[0], p[1], p[2]})) / 255.0f;
        }
    std::vector<float> soft = mask, pass(mask.size(), 0.0f);
    const auto smear = [&](const std::vector<float>& in, std::vector<float>& out, bool across) {
        const int lines = across ? bh : bw, along = across ? bw : bh;
        const std::size_t step = across ? 1u : std::size_t(bw), line = across ? std::size_t(bw) : 1u;
        for (int l = 0; l < lines; ++l) {
            float sum = 0.0f;
            for (int i = -reach; i < along; ++i) {
                if (i + reach < along) sum += in[std::size_t(l) * line + std::size_t(i + reach) * step];
                if (i - reach - 1 >= 0) sum -= in[std::size_t(l) * line + std::size_t(i - reach - 1) * step];
                if (i >= 0) out[std::size_t(l) * line + std::size_t(i) * step] = sum / float(2 * reach + 1);
            }
        }
    };
    for (int i = 0; i < 2; ++i) {
        smear(soft, pass, true);
        smear(pass, soft, false);
    }
    const std::string race = glue.race_constant("StandardBorder");
    const unsigned long rgb = race.size() == 6 ? std::strtoul(race.c_str(), nullptr, 16) : 0x3dcca3ul;
    const float tone[3] = {float((rgb >> 16) & 255u), float((rgb >> 8) & 255u), float(rgb & 255u)};
    for (int y = std::max(0, oy); y < std::min(int(t.h), oy + bh); ++y)
        for (int x = std::max(0, ox); x < std::min(int(t.w), ox + bw); ++x) {
            const std::size_t m = std::size_t(y - oy) * std::size_t(bw) + std::size_t(x - ox);
            std::uint8_t* d = &t.rgba[(std::size_t(y) * t.w + std::size_t(x)) * 4];
            const float a = mask[m], halo = std::min(1.0f, soft[m] * 1.4f);
            for (int c = 0; c < 3; ++c) {
                const float lit = float(d[c]) + tone[c] * halo, face = tone[c] + (255.0f - tone[c]) * pale;
                d[c] = std::uint8_t(std::min(255.0f, lit * (1.0f - a) + face * a));
            }
            if (layer) d[3] = std::uint8_t(255.0f * a + float(d[3]) * (1.0f - a) + 0.5f);
        }
}

std::string result_emblem_ref(RetailGlue& glue, std::uint32_t w, std::uint32_t h) {
    const RetailGlue::Scene* s = glue.scene("GameResultDialog/GameResultDialogTemplate", w, h);
    if (!s) return {};
    for (const char* word : {"Emblem", "Logo", "Race"})
        for (std::size_t j = 0; j < s->frames.size(); ++j)
            if (s->frames[j].name.find(word) != std::string::npos && !s->props[j].layer[0].texture.empty()) return s->props[j].layer[0].texture;
    return glue.image("@@UI/InGameFrameRaceImage").ok() ? std::string("@@UI/InGameFrameRaceImage") : std::string();
}

bool paint_emblem(RetailGlue& glue, const MenuFrameTarget& t, const ui::Rect& px, const std::string& ref, const float tint[3], std::uint8_t alpha) {
    const ui::PaintImage img = glue.image(ref);
    if (!img.ok()) return false;
    std::vector<std::uint8_t> pic(img.rgba->begin(), img.rgba->begin() + std::ptrdiff_t(std::size_t(img.w) * img.h * 4));
    const bool painted = tint[0] != 1.0f || tint[1] != 1.0f || tint[2] != 1.0f;
    for (std::size_t i = 0; painted && i < pic.size(); i += 4) {
        const float light = 1.25f * float(std::max({pic[i], pic[i + 1], pic[i + 2]}));
        for (std::size_t c = 0; c < 3; ++c) pic[i + c] = std::uint8_t(std::min(light, 255.0f));
    }
    for (std::size_t i = 0; i < pic.size(); i += 4)
        for (std::size_t c = 0; c < 3; ++c) pic[i + c] = std::uint8_t(std::clamp(float(pic[i + c]) * tint[c], 0.0f, 255.0f));
    draw::blit_fit(t.rgba, t.w, t.h, int(px.x), int(px.y), int(px.x + px.w), int(px.y + px.h), pic.data(), img.w, img.h, draw::Fit::Contain, 0.0f,
                   alpha);
    return true;
}

}
