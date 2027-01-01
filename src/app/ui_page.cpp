#include "omc/app/ui_page.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

#include "omc/app/overlay_draw.hpp"
#include "omc/render/font_ttf.hpp"

namespace omc::app {

using namespace campaign;
using ui::Rect;

namespace {

constexpr int kPlainHeight = 22;

bool window_text_old() {
    static const bool old = std::getenv("OMC_WINDOW_TEXT_OLD") != nullptr;
    return old;
}

const char* shape_name(DialogImageShape s) {
    switch (s) {
        case DialogImageShape::NineSlice: return "NineSlice";
        case DialogImageShape::EndCap: return "EndCap";
        case DialogImageShape::Border: return "Border";
        case DialogImageShape::Across: return "HorizontalBorder";
        default: return "";
    }
}

struct Letter {
    char c;
    std::uint8_t r, g, b;
};

int hex_digit(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }

bool tag_color(const std::string& tag, std::uint8_t* rgb) {
    std::size_t at = tag.find("val=\"");
    if (at == std::string::npos) return false;
    at += 5;
    if (at < tag.size() && tag[at] == '#') ++at;
    if (at + 6 > tag.size()) return false;
    for (int i = 0; i < 3; ++i) {
        const int hi = hex_digit(tag[at + std::size_t(i) * 2]), lo = hex_digit(tag[at + std::size_t(i) * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        rgb[i] = std::uint8_t(hi * 16 + lo);
    }
    return true;
}

std::vector<Letter> letters_of(const std::string& text, const std::uint8_t* base, const ui::StyleSet* styles, bool capitals) {
    std::vector<Letter> out;
    std::vector<bool> upper{capitals && !window_text_old()};
    std::vector<std::array<std::uint8_t, 3>> colors{{base[0], base[1], base[2]}};
    for (std::size_t i = 0; i < text.size(); ++i) {
        const std::size_t end = text[i] == '<' ? text.find('>', i) : std::string::npos;
        if (end != std::string::npos) {
            const std::string tag = text.substr(i, end - i + 1);
            std::array<std::uint8_t, 3> rgb = colors.back();
            if (tag == "<n/>" || tag == "<n />" || tag == "<N/>") out.push_back({'\n', 0, 0, 0});
            else if (tag.rfind("<c ", 0) == 0) tag_color(tag, rgb.data()), colors.push_back(rgb), upper.push_back(upper.back());
            else if (tag.rfind("<s val=\"", 0) == 0) {
                const std::size_t from = tag.find('"') + 1, to = tag.find('"', from);
                const ui::FontStyle named = styles && to != std::string::npos ? styles->resolve(tag.substr(from, to - from)) : ui::FontStyle{};
                if (named.ok() && named.has_color) rgb = {named.r, named.g, named.b};
                colors.push_back(rgb);
                upper.push_back(named.ok() ? named.uppercase && !window_text_old() : upper.back());
            } else if ((tag == "</c>" || tag == "</s>") && colors.size() > 1) colors.pop_back(), upper.pop_back();
            i = end;
            continue;
        }
        const auto& c = colors.back();
        const bool small = upper.back() && text[i] >= 'a' && text[i] <= 'z';
        out.push_back({small ? char(text[i] - 'a' + 'A') : text[i], c[0], c[1], c[2]});
    }
    return out;
}

struct FontUse {
    const render::OverlayFont* old_face = draw::active_font();
    int old_px = draw::forced_font_px();
    bool old_off = draw::text_shadow_off();
    int old_shadow = draw::text_shadow_px();
    ~FontUse() {
        draw::set_active_font(old_face);
        draw::set_forced_font_px(old_px);
        draw::text_shadow_off() = old_off;
        draw::text_shadow_px() = old_shadow;
    }
};

int width_of(const std::vector<Letter>& line, int sc) {
    std::string s;
    for (const Letter& l : line) s += l.c;
    return draw::text_w(s, sc);
}

std::string style_of_all(const std::string& text) {
    static const bool old = std::getenv("OMC_TEXT_STYLE_SIZE_OLD") != nullptr;
    const std::string open = "<s val=\"", close = "</s>";
    if (old || text.rfind(open, 0) != 0) return {};
    const std::size_t to = text.find('"', open.size()), end = text.find(close);
    if (to == std::string::npos || (end != std::string::npos && end + close.size() != text.size())) return {};
    return text.substr(open.size(), to - open.size());
}

struct Pen {
    ui::FontStyle style;
    FontUse restore;
    int sc = 1, step = 1;
    Pen(const UiPageHost& host, const UiWords& words, float scale) {
        style = host.styles ? host.styles->resolve(words.style.empty() ? host.text_style : words.style) : ui::FontStyle{};
        const std::string all = host.styles ? style_of_all(words.text) : std::string{};
        if (const ui::FontStyle named = all.empty() ? ui::FontStyle{} : host.styles->resolve(all); named.ok()) {
            style.font = named.font;
            style.height = named.height;
        }
        const int em = std::max(6, int(std::lround(float(words.height > 0 ? words.height : style.ok() ? style.height : kPlainHeight) * scale)));
        if (host.font) draw::set_active_font(host.font(style.font));
        draw::set_forced_font_px(em);
        draw::text_shadow_off() = words.shadow >= 0 ? words.shadow == 0 : style.ok() && !style.shadow;
        draw::text_shadow_px() = std::max(1, int(std::lround(float(style.shadow_offset) * scale)));
        sc = draw::bitmap_scale_for_px(em);
        const render::OverlayFont* face = draw::active_font();
        step = face && face->valid() ? std::max(em, face->line_height_px(em)) : ui::kFontH * sc + 3 * sc;
    }
};

std::vector<std::vector<Letter>> lines_of(const std::string& text, const std::uint8_t* base, const ui::StyleSet* styles, bool capitals, int sc, bool wrap, int wide) {
    std::vector<std::vector<Letter>> lines(1);
    for (const Letter& c : letters_of(text, base, styles, capitals)) {
        if (c.c == '\n') {
            lines.emplace_back();
            continue;
        }
        std::vector<Letter>* line = &lines.back();
        line->push_back(c);
        if (!wrap || c.c == ' ' || width_of(*line, sc) <= wide) continue;
        std::size_t cut = line->size() - 1;
        while (cut > 0 && (*line)[cut - 1].c != ' ') --cut;
        if (cut == 0) cut = line->size() - 1;
        if (cut == 0) continue;
        std::vector<Letter> rest(line->begin() + std::ptrdiff_t(cut), line->end());
        line->resize(cut);
        while (!line->empty() && line->back().c == ' ') line->pop_back();
        lines.push_back(std::move(rest));
    }
    return lines;
}

void write(const UiPageHost& host, const UiWords& words, float scale, std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h, int x0, int y0,
           int x1, int y1, float alpha) {
    const int bx0 = std::max(x0, 0), by0 = std::max(y0, 0), bx1 = std::min(x1, int(w));
    if (bx1 <= bx0 || std::min(y1, int(h)) <= by0) return;
    const Pen pen(host, words, scale);
    const ui::FontStyle& style = pen.style;
    const int sc = pen.sc, step = pen.step;
    std::uint8_t base[3] = {230, 235, 242};
    if (style.ok() && style.has_color) base[0] = style.r, base[1] = style.g, base[2] = style.b;
    if (words.color.set) base[0] = words.color.r, base[1] = words.color.g, base[2] = words.color.b;
    if (words.off && style.has_disabled) base[0] = style.dr, base[1] = style.dg, base[2] = style.db;
    else if (words.off && !words.dull) alpha *= 0.5f;

    std::vector<std::vector<Letter>> lines = lines_of(words.text, base, host.styles, style.uppercase, sc, words.wrap, x1 - x0);
    const int tall = int(lines.size()) * step;
    const bool label = words.wrap && !words.tail && std::string(words.down) == "Top";
    if (label && lines.size() > 1 && !window_text_old()) y1 = std::max(y1, y0 + tall);
    const int by1 = std::min(y1, int(h));
    if (words.off && words.dull)
        for (std::vector<Letter>& line : lines)
            for (Letter& l : line) l.r = l.g = l.b = std::uint8_t(0.75f * (0.3f * float(l.r) + 0.59f * float(l.g) + 0.11f * float(l.b)));
    std::vector<std::uint8_t> before;
    const std::size_t row = std::size_t(bx1 - bx0) * 4;
    if (alpha < 1.0f)
        for (int y = by0; y < by1; ++y) {
            const auto from = rgba.begin() + std::ptrdiff_t((std::size_t(y) * w + std::size_t(bx0)) * 4);
            before.insert(before.end(), from, from + std::ptrdiff_t(row));
        }
    const std::string hj = style.hjustify.empty() ? words.across : style.hjustify, vj = style.vjustify.empty() ? words.down : style.vjustify;
    int y = vj == "Middle" ? y0 + (y1 - y0 - tall) / 2 : vj == "Bottom" ? y1 - tall : y0;
    for (const std::vector<Letter>& line : lines) {
        const int wide = width_of(line, sc);
        int x = hj == "Center" ? x0 + (x1 - x0 - wide) / 2 : hj == "Right" ? x1 - wide : x0;
        if (words.tail && wide > x1 - x0) x = x1 - wide;
        for (std::size_t i = 0; i < line.size();) {
            std::size_t end = i;
            std::string s;
            while (end < line.size() && line[end].r == line[i].r && line[end].g == line[i].g && line[end].b == line[i].b) s += line[end++].c;
            x = draw::text(rgba, w, h, x, y, s, sc, line[i].r, line[i].g, line[i].b, bx0, by0, bx1, by1);
            i = end;
        }
        y += step;
    }
    if (alpha < 1.0f)
        for (int yy = by0; yy < by1; ++yy) {
            std::uint8_t* to = rgba.data() + (std::size_t(yy) * w + std::size_t(bx0)) * 4;
            const std::uint8_t* old = before.data() + std::size_t(yy - by0) * row;
            for (std::size_t i = 0; i < row; ++i) to[i] = std::uint8_t(std::lround(float(old[i]) + (float(to[i]) - float(old[i])) * alpha));
        }
}

}

Rect place_rect(const Rect& in, DialogAnchor at, DialogAnchor own, float x, float y, float w, float h) {
    const auto across = [](DialogAnchor a) { return float(int(a) % 3) * 0.5f; };
    const auto down = [](DialogAnchor a) { return float(int(a) / 3) * 0.5f; };
    return {in.x + across(at) * in.w + x - across(own) * w, in.y + down(at) * in.h + y - down(own) * h, w, h};
}

Rect place_inside(const Rect& in, DialogAnchor at, float x, float y, float w, float h) {
    static const bool old = std::getenv("OMC_ANCHOR_INSIDE_OLD") != nullptr;
    const bool right = !old && int(at) % 3 == 2, low = !old && int(at) / 3 == 2;
    return place_rect(in, at, at, right ? -x : x, low ? -y : y, w, h);
}

float script_canvas_scale(std::uint32_t view_w, std::uint32_t view_h) {
    constexpr float kTall = 1200.0f, kWide = 1600.0f;
    static const bool old = std::getenv("OMC_SCRIPT_CANVAS_OLD") != nullptr;
    const float tall = std::max(1.0f, float(view_h)) / kTall;
    return old || !view_w ? tall : std::min(tall, float(view_w) / kWide);
}

UiSize measure_words(const UiPageHost& host, const UiWords& words, float scale, float most_width) {
    const Pen pen(host, words, scale);
    const std::uint8_t base[3] = {};
    int wide = 0;
    const auto lines = lines_of(words.text, base, host.styles, pen.style.uppercase, pen.sc, words.wrap, int(most_width * scale));
    for (const auto& line : lines) wide = std::max(wide, width_of(line, pen.sc));
    return {float(wide + 2) / scale, float(int(lines.size()) * pen.step) / scale};
}

void UiPage::image(const Rect& r, const DialogImage& image, float alpha, const DialogColor& tint, bool grey) {
    ui::SolvedFrame f;
    f.rect = r;
    f.type = "Image";
    ui::PaintProps p;
    p.layer[0].texture = grey ? "grey:" + image.ref : image.ref;
    p.layer[0].type = shape_name(image.shape);
    p.tiled = image.tiled;
    p.alpha = alpha;
    p.has_color = tint.set;
    p.r = tint.r;
    p.g = tint.g;
    p.b = tint.b;
    frames_.push_back(std::move(f));
    props_.push_back(std::move(p));
}

void UiPage::fill(const Rect& r, std::uint8_t red, std::uint8_t green, std::uint8_t blue, float alpha) {
    image(r, {}, alpha, {red, green, blue, true}, false);
}

void UiPage::box(const Rect& r, const DialogImage& image, float alpha, const DialogColor& tint, bool grey, int shade) {
    if (!image.ref.empty()) return this->image(r, image, alpha, tint, grey);
    const auto part = [&](int v, int c) { return std::uint8_t(std::min(255, v) * (tint.set ? c : 255) / 255); };
    fill(r, part(shade, tint.r), part(shade + 6, tint.g), part(shade + 14, tint.b), alpha * 0.9f);
    const float t = 2.0f;
    const std::uint8_t e = std::uint8_t(std::min(255, shade + 60));
    fill({r.x, r.y, r.w, t}, e, e, e, alpha);
    fill({r.x, r.y + r.h - t, r.w, t}, e, e, e, alpha);
    fill({r.x, r.y, t, r.h}, e, e, e, alpha);
    fill({r.x + r.w - t, r.y, t, r.h}, e, e, e, alpha);
}

void UiPage::words(const Rect& r, UiWords words, float alpha) {
    if (words.text.empty()) return;
    ui::SolvedFrame f;
    f.rect = r;
    f.type = "Label";
    f.name = std::to_string(words_.size());
    ui::PaintProps p;
    p.has_text = true;
    p.alpha = alpha;
    frames_.push_back(std::move(f));
    props_.push_back(std::move(p));
    words_.push_back(std::move(words));
}

void UiPage::paint(const UiPageHost& host, float scale, std::vector<std::uint8_t>& rgba, std::uint32_t w, std::uint32_t h) const {
    ui::PaintTarget t;
    t.rgba = &rgba;
    t.w = w;
    t.h = h;
    ui::PaintEnv env;
    env.sx = env.sy = env.tex_scale = scale;
    env.image = [&host](const std::string& ref) { return host.image ? host.image(ref) : ui::PaintImage{}; };
    env.label = [&](const ui::SolvedFrame& f, const ui::PaintProps&, int x0, int y0, int x1, int y1, const ui::FrameLook&, float alpha) {
        write(host, words_[std::size_t(std::atoi(f.name.c_str()))], scale, rgba, w, h, x0, y0, x1, y1, alpha);
    };
    ui::paint_layout(t, frames_, props_, env);
}

}
