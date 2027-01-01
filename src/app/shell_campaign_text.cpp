#include "omc/app/shell_screens.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/app/label_room.hpp"
#include "omc/app/panel_label.hpp"
#include "omc/app/shell_retail.hpp"

namespace omc::app::shell {

bool campaign_layout_old() {
    const char* e = std::getenv("OMC_CAMPAIGN_LAYOUT_OLD");
    return e && *e && *e != '0';
}

Rect frame_rect(const ui::Rect& r) {
    return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))};
}

namespace {

Align h_align(const std::string& j) {
    if (j == "Center" || j == "Centre") return Align::Centre;
    if (j == "Right") return Align::Right;
    return Align::Left;
}

}

ui::FontStyle campaign_style(RetailGlue& rg, const std::string& name) {
    std::string base = name;
    const bool race = base.rfind("@@", 0) == 0;
    while (!base.empty() && (base[0] == '@' || base[0] == '#')) base.erase(0, 1);
    ui::FontStyle st;
    if (race) st = rg.style(base + "_Terr");
    if (!st.ok()) st = rg.style(base);
    return st;
}

int retail_text(Ui& ui, RetailGlue& rg, Rect r, const std::string& s, const std::string& style, bool wrap, const theme::Rgb* ink,
                const Align* align) {
    if (s.empty() || r.w() <= 0) return 0;
    const ui::FontStyle st = campaign_style(rg, style);
    const render::OverlayFont* face = rg.font(st);
    const float k = RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH;
    int em = std::max(8, int(std::lround(float(st.height > 0 ? st.height : 18) * k)));
    ui::FontStyle sized = st;
    sized.height = em;
    int line = int(std::lround(font_line(rg, sized, 1.25f)));
    const Align a = align ? *align : h_align(st.hjustify);
    const theme::Rgb color = ink ? *ink : (st.has_color ? theme::Rgb{st.r, st.g, st.b} : theme::Rgb{255, 255, 255});
    std::string body = plain_text(s);
    if (st.uppercase)
        for (char& c : body) c = char(std::toupper(static_cast<unsigned char>(c)));
    std::vector<std::string> lines;
    const auto split = [&] {
        lines.clear();
        std::size_t p = 0;
        while (p <= body.size()) {
            std::size_t nl = body.find('\n', p);
            if (nl == std::string::npos) nl = body.size();
            const std::string para = body.substr(p, nl - p);
            if (!wrap) {
                lines.push_back(para);
            } else {
                std::string cur;
                std::size_t w = 0;
                while (w < para.size()) {
                    while (w < para.size() && para[w] == ' ') ++w;
                    std::size_t e = para.find(' ', w);
                    if (e == std::string::npos) e = para.size();
                    const std::string word = para.substr(w, e - w);
                    w = e;
                    if (word.empty()) continue;
                    const std::string next = cur.empty() ? word : cur + " " + word;
                    if (!cur.empty() && ui.face_text_width(next, face, em) > r.w()) {
                        lines.push_back(cur);
                        cur = word;
                    } else {
                        cur = next;
                    }
                }
                lines.push_back(cur);
            }
            p = nl + 1;
        }
    };
    split();
    const int least = std::max(8, int(std::ceil(float(em) * kLeastLabelFit)));
    const auto spills = [&] {
        if (wrap && lines.size() > 1 && line * int(lines.size()) > r.h() + line / 4) return true;
        return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return float(ui.face_text_width(l, face, em)) > float(r.w()) * 1.02f + 2.0f; });
    };
    while (!label_fit_old() && em > least && spills()) {
        sized.height = --em;
        line = int(std::lround(font_line(rg, sized, 1.25f)));
        split();
    }
    const int total = line * int(lines.size());
    int y = r.y0;
    if (st.vjustify == "Middle" || st.vjustify == "Center") y = r.y0 + (r.h() - total) / 2;
    else if (st.vjustify == "Bottom") y = r.y1 - total;
    const int y0 = y;
    const int shadow_px = std::max(1, int(std::lround(float(st.shadow_offset > 0 ? st.shadow_offset : 1) * k)));
    for (const std::string& l : lines) {
        if (!l.empty()) {
            Rect lr{r.x0, y, r.x1, y + line};
            const int tw = ui.face_text_width(l, face, em);
            if (!wrap && tw > lr.w()) {
                if (a == Align::Right) lr.x0 = lr.x1 - tw;
                else if (a == Align::Centre) {
                    const int c = (lr.x0 + lr.x1) / 2;
                    lr.x0 = c - tw / 2 - 1;
                    lr.x1 = c + tw / 2 + 1;
                } else lr.x1 = lr.x0 + tw + 1;
            }
            ui.face_text(lr, l, face, em, color, a, st.shadow, shadow_px);
        }
        y += line;
    }
    return y - y0;
}

void placed_text(Ui& ui, RetailGlue& rg, Rect r, const std::string& text) {
    constexpr int kPlainHeight = 20;
    constexpr float kLine = 1.2f;
    const float k = RetailGlue::tall(ui.view_w(), ui.view_h()) / RetailGlue::kRefH;
    std::string style, line;
    float y = float(r.y0);
    const auto flush = [&](bool blank_ends) {
        if (line.empty() && !blank_ends) return;
        const ui::FontStyle st = style.empty() ? ui::FontStyle{} : campaign_style(rg, style);
        const bool plain = line.empty() && style.empty();
        const float tall = (!plain && st.height > 0 ? font_line(rg, st, kLine) : float(kPlainHeight) * kLine) * k;
        if (!line.empty()) retail_text(ui, rg, Rect{r.x0, int(std::lround(y)), r.x1, int(std::lround(y + tall))}, line, style, false);
        y += tall;
        line.clear();
    };
    for (std::size_t at = 0; at < text.size();) {
        if (text.compare(at, 4, "<n/>") == 0) {
            flush(true);
            at += 4;
        } else if (text.compare(at, 8, "<s val=\"") == 0) {
            const std::size_t end = text.find('"', at + 8), close = text.find('>', at);
            if (end == std::string::npos || close == std::string::npos) break;
            style = text.substr(at + 8, end - at - 8);
            at = close + 1;
        } else if (text.compare(at, 4, "</s>") == 0) {
            at += 4;
            const bool breaks = text.compare(at, 4, "<n/>") == 0;
            flush(false);
            style.clear();
            if (breaks) at += 4;
        } else {
            line.push_back(text[at++]);
        }
    }
    flush(false);
}

void paint_campaign_scene(Ui& ui, RetailGlue& rg, const RetailGlue::Scene& sc, const std::vector<std::string>& skip,
                          const std::map<std::string, ui::FrameLook>& looks, int only_subtree) {
    std::vector<std::uint8_t>* out = ui.canvas();
    if (!out) return;
    const std::string prev_race = rg.skin();
    rg.set_skin("Terr");
    rg.paint(
        sc, *out, ui.view_w(), ui.view_h(),
        [&looks](const std::string& owner) {
            auto it = looks.find(owner);
            return it != looks.end() ? it->second : ui::FrameLook{};
        },
        [&skip](const ui::SolvedFrame& f) {
            if (f.type == "FlashFrame" || f.type == "Portrait" || f.type == "Model" || f.type == "CutsceneFrame") return true;
            return std::find(skip.begin(), skip.end(), f.name) != skip.end();
        },
        only_subtree);
    rg.set_skin(prev_race);
}

void campaign_labels(Ui& ui, RetailGlue& rg, const RetailGlue::Scene& sc, const std::map<std::string, std::string>& text) {
    for (const auto& [name, s] : text) {
        const int i = rg.find(sc, name);
        if (i < 0) continue;
        const Rect r = frame_rect(rg.px_rect(sc, i));
        if (r.empty()) continue;
        if (!s.empty()) retail_text(ui, rg, r, s, sc.props[std::size_t(i)].style, r.h() > int(float(ui.view_h()) * 0.06f));
        ui.publish_region("layout/" + name, r, s);
    }
}

}
