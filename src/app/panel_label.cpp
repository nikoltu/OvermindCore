#include "omc/app/panel_label.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

#include "omc/app/hud_message_log.hpp"
#include "omc/app/label_room.hpp"
#include "omc/app/mission_overlay.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/core/xml.hpp"

namespace omc::app {

namespace {

constexpr float kLineStep = 1.22f;
constexpr const char* kGrey = "@grey|";

std::uint8_t grey_of(const std::uint8_t* p) { return std::uint8_t((p[0] * 77 + p[1] * 151 + p[2] * 28) >> 8); }

void replace_prop(ui::Frame& f, core::XmlNode node) {
    f.props.erase(std::remove_if(f.props.begin(), f.props.end(), [&](const core::XmlNode& n) { return n.name == node.name; }), f.props.end());
    f.props.push_back(std::move(node));
}

}

std::string panel_text(const std::string& marked) {
    std::string out;
    std::size_t from = 0;
    for (std::size_t at; (at = marked.find("<n/>", from)) != std::string::npos; from = at + 4) out += strip_text_markup(marked.substr(from, at - from)) + '\n';
    return out + strip_text_markup(marked.substr(from));
}

std::vector<std::string> panel_lines(RetailGlue& glue, const std::string& text, const std::string& style, float k, float room) {
    return wrap_text(text, int(room), [&](const std::string& s) { return int(glue.text_width(s, style, k)); });
}

std::vector<PanelRun> panel_runs(const std::string& marked, const std::string& style) {
    static const std::string head = "<s val=\"", tail = "</s>";
    std::vector<PanelRun> out;
    const auto add = [&](const std::string& with, const std::string& part) {
        if (std::string text = panel_text(part); !text.empty()) out.push_back({with, std::move(text)});
    };
    std::size_t from = 0;
    while (from < marked.size()) {
        const std::size_t at = marked.find(head, from), named = at == std::string::npos ? at : marked.find('"', at + head.size());
        const std::size_t open = named == std::string::npos ? named : marked.find('>', named), end = open == std::string::npos ? open : marked.find(tail, open);
        if (end == std::string::npos) break;
        add(style, marked.substr(from, at - from));
        add(marked.substr(at + head.size(), named - at - head.size()), marked.substr(open + 1, end - open - 1));
        from = end + tail.size();
    }
    add(style, marked.substr(from));
    return out;
}

float panel_flow(RetailGlue& glue, const PanelCanvas* canvas, const std::vector<PanelRun>& runs, const ui::Rect& box, float k) {
    float x = 0.0f, y = 0.0f, tall = 0.0f;
    const auto down = [&](float least) {
        y += std::max(tall, least);
        x = tall = 0.0f;
    };
    for (const PanelRun& run : runs) {
        const float step = font_line(glue, glue.style(run.style), kLineStep) * k;
        std::string line;
        const auto put = [&] {
            if (line.empty()) return;
            const float wide = glue.text_width(line, run.style, k) * k;
            if (canvas) {
                const int left = int(box.x + x), top = int(box.y + y);
                glue.draw_label(canvas->out, canvas->w, canvas->h, left, top, left + int(std::ceil(wide)), top + int(step), line, run.style, k, {}, 1.0f, -1);
            }
            x += wide;
            tall = std::max(tall, step);
            line.clear();
        };
        for (std::size_t i = 0; i < run.text.size();) {
            if (run.text[i] == '\n') {
                put();
                down(step);
                ++i;
                continue;
            }
            std::size_t end = i;
            while (end < run.text.size() && run.text[end] == ' ') ++end;
            while (end < run.text.size() && run.text[end] != ' ' && run.text[end] != '\n') ++end;
            std::string word = run.text.substr(i, end - i);
            if (x + glue.text_width(line + word, run.style, k) * k > box.w + 1.0f && (x > 0.0f || !line.empty())) {
                put();
                down(step);
                word.erase(0, word.find_first_not_of(' ') == std::string::npos ? word.size() : word.find_first_not_of(' '));
            }
            line += word;
            i = end;
        }
        put();
    }
    return y + tall;
}

float panel_flow_fit(RetailGlue& glue, const std::vector<PanelRun>& runs, const ui::SolvedFrame& f, const ui::Rect& box, float k) {
    if (label_fit_old() || runs.empty()) return k;
    const float free = label_height(f, glue.style(runs.front().style), k, box.h) + 1.0f;
    float fit = 1.0f;
    while (fit > kLeastLabelFit && panel_flow(glue, nullptr, runs, box, k * fit) > free) fit -= 0.05f;
    return k * fit;
}

void panel_need(RetailGlue& glue, const std::vector<PanelRun>& runs) {
    for (const PanelRun& run : runs) glue.need_font(run.style);
}

float panel_line_units(RetailGlue& glue, const std::string& style) {
    return glue.line_units(glue.style(style));
}

bool font_line_old() {
    static const bool old = std::getenv("OMC_FONT_LINE_OLD") != nullptr;
    return old;
}

float font_line(RetailGlue& glue, const ui::FontStyle& st, float old_factor) {
    return font_line_old() || !glue.font(st) ? old_factor * float(st.height) : glue.line_units(st);
}

ui::SolveOptions panel_solve_options(RetailGlue* glue, const ui::SolveOptions& own, float px_per_unit) {
    static const bool old = std::getenv("OMC_VIEW_LABEL_LINE_OLD") != nullptr;
    ui::SolveOptions out = own;
    if (!glue || old) return out;
    if (!out.style_height) out.style_height = [glue](const std::string& name) { return glue->label_units(glue->style(name)); };
    if (!out.text_width) out.text_width = [glue, px_per_unit](const std::string& text, const std::string& style) { return glue->text_width(text, style, px_per_unit); };
    return out;
}

void panel_label(RetailGlue& glue, const PanelCanvas& canvas, const ui::SolvedFrame& f, const ui::PaintProps& p, const ui::Rect& box,
                 const ui::FrameLook& look, float alpha, int hot, const std::uint32_t* ink, float line) {
    static thread_local std::vector<std::uint8_t> under;
    std::vector<std::uint8_t>& out = canvas.out;
    const std::uint32_t w = canvas.w, h = canvas.h;
    float k = canvas.k;
    const ui::FontStyle& st = glue.style(p.style);
    float step = (line > 0.0f ? line : font_line(glue, st, kLineStep)) * k;
    const float seen = std::clamp(alpha * float(st.has_color ? st.a : 255) / 255.0f, 0.0f, 1.0f);
    std::vector<std::string> lines = hot >= 0 ? std::vector<std::string>{f.text} : panel_lines(glue, f.text, p.style, k, box.w / k + 1.0f);
    int x0 = int(box.x), x1 = int(box.x + box.w);
    if (!label_fit_old()) {
        if (hot >= 0 || lines.size() < 2) label_span(f, st, k, x0, x1);
        const float free = label_height(f, st, k, box.h) + 1.0f, whole = k, line_px = step;
        const auto split = [&] {
            const std::size_t all = std::size_t(std::count(f.text.begin(), f.text.end(), ' '));
            std::size_t gaps = lines.empty() ? 0 : lines.size() - 1;
            for (const std::string& l : lines) gaps += std::size_t(std::count(l.begin(), l.end(), ' '));
            return gaps > all;
        };
        float fit = 1.0f;
        while (lines.size() > 1 && fit > kLeastLabelFit && (step * float(lines.size()) > free || split())) {
            fit -= 0.05f;
            k = whole * fit;
            step = line_px * fit;
            lines = panel_lines(glue, f.text, p.style, k, box.w / k + 1.0f);
        }
        if (const std::size_t most = std::size_t(std::max(1.0f, free / step)); lines.size() > most) {
            lines.resize(most);
            lines.back() += "...";
        }
    }
    const float tall = step * float(lines.size() > 1 ? lines.size() - 1 : 0);
    const float up = line > 0.0f ? 0.0f : st.vjustify == "Middle" ? tall * 0.5f : st.vjustify == "Bottom" ? tall : 0.0f;
    const float body = line > 0.0f ? float(st.height) * k : box.h;
    const int pad = std::max(4, int(8.0f * k));
    const int top = std::clamp(int(box.y - up) - pad, 0, int(h)), low = std::clamp(int(box.y + box.h + tall) + pad, top, int(h));
    ui::PaintProbe& probe = ui::paint_probe();
    if (probe.on) {
        ui::PaintHash id;
        id.add(look.disabled);
        id.reals(seen, step, up);
        probe.note(x0 - pad, top, x1 + pad, low, id.h);
    } else if (low <= ui::paint_region().y0 || top >= ui::paint_region().y1) {
        return;
    }
    const std::size_t from = std::size_t(top) * w * 4, count = std::size_t(low - top) * w * 4;
    under.assign(out.begin() + std::ptrdiff_t(from), out.begin() + std::ptrdiff_t(from + count));
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const int dy = int(std::lround(step * float(i) - up));
        glue.draw_label(out, w, h, x0, int(box.y) + dy, x1, int(box.y + body) + dy, lines[i], p.style, k, look, 1.0f, hot, ink);
    }
    if (look.disabled)
        for (std::size_t i = 0; i + 3 < count; i += 4) {
            std::uint8_t* c = out.data() + from + i;
            if (std::equal(c, c + 3, under.data() + i)) continue;
            c[0] = c[1] = c[2] = grey_of(c);
        }
    if (seen < 1.0f)
        for (std::size_t i = 0; i < count; ++i)
            if (out[from + i] != under[i]) out[from + i] = std::uint8_t(std::lround(float(under[i]) + (float(out[from + i]) - float(under[i])) * seen));
}

std::string panel_grey(const std::string& ref) { return kGrey + ref; }

ui::PaintImage panel_image(RetailGlue& glue, const std::string& ref) {
    static thread_local std::map<std::string, std::vector<std::uint8_t>> made;
    const std::string head = kGrey;
    if (ref.compare(0, head.size(), head) != 0) return glue.image(ref);
    ui::PaintImage im = glue.image(ref.substr(head.size()));
    if (!im.ok()) return im;
    std::vector<std::uint8_t>& grey = made[ref];
    if (grey.size() != im.rgba->size()) {
        grey = *im.rgba;
        for (std::size_t i = 0; i + 3 < grey.size(); i += 4) grey[i] = grey[i + 1] = grey[i + 2] = grey_of(grey.data() + i);
    }
    im.rgba = &grey;
    return im;
}

void panel_grey_buttons(RetailGlue::Scene& scene, const std::function<bool(const std::string&)>& disabled) {
    int depth = -1;
    for (std::size_t i = 0; i < scene.frames.size(); ++i) {
        const ui::SolvedFrame& f = scene.frames[i];
        if (depth >= 0 && f.depth <= depth) depth = -1;
        if (f.type == "Button" && disabled(f.name)) depth = f.depth;
        std::string& ref = scene.props[i].layer[0].texture;
        if (depth >= 0 && f.type == "Image" && !ref.empty()) ref = kGrey + ref;
    }
}

ui::Frame* panel_child(ui::Frame& f, const std::string& name) {
    for (ui::Frame& c : f.children)
        if (c.name == name) return &c;
    return nullptr;
}

void panel_drop(ui::Frame& f, const std::string& name) {
    f.children.erase(std::remove_if(f.children.begin(), f.children.end(), [&](const ui::Frame& c) { return c.name == name; }), f.children.end());
}

void panel_put(ui::Frame& f, const char* name, const std::string& value) { replace_prop(f, core::XmlNode{name, {{"val", value}}, {}, {}}); }

void panel_put_layer(ui::Frame& f, const char* name, const std::string& value) {
    replace_prop(f, core::XmlNode{name, {{"val", value}, {"layer", "0"}}, {}, {}});
}

void panel_native_size(RetailGlue& glue, ui::Frame& f, const std::string& ref, int states) {
    const auto [w, h] = glue.natural_size(ref);
    if (!w || !h) return;
    panel_put(f, "Width", std::to_string(w));
    panel_put(f, "Height", std::to_string(h / std::uint32_t(std::max(1, states))));
}

void panel_say(ui::Frame& root, const char* name, const std::string& text) {
    if (ui::Frame* f = panel_child(root, name)) panel_put(*f, "Text", text);
}

}
