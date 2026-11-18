#include "omc/app/shell_screens.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/app/overlay_draw.hpp"
#include "omc/app/shell_retail.hpp"

namespace omc::app::shell {

bool loading_glue_old() {
    static const bool old = std::getenv("OMC_LOADING_GLUE_OLD") != nullptr;
    return old;
}

namespace {

bool loading_details_old() {
    static const bool old = std::getenv("OMC_LOADING_DETAILS_OLD") != nullptr;
    return old;
}

const char* skin_of(Race r) { return r == Race::Protoss ? "Prot" : (r == Race::Zerg ? "Zerg" : "Terr"); }

bool under(const RetailGlue::Scene& s, std::size_t j, int root) {
    if (root < 0 || j < std::size_t(root)) return false;
    const int d = s.frames[std::size_t(root)].depth;
    for (std::size_t k = std::size_t(root) + 1; k <= j && k < s.frames.size(); ++k)
        if (s.frames[k].depth <= d) return false;
    return true;
}

Rect to_rect(const ui::Rect& r) {
    return Rect{int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h))};
}

std::string loading_tip(RetailGlue& rg, const std::string& map) {
    unsigned hsh = 2166136261u;
    for (char c : map) hsh = (hsh ^ unsigned(static_cast<unsigned char>(c))) * 16777619u;
    for (int tries = 0; tries < 8; ++tries) {
        const int n = 1 + int((hsh + unsigned(tries) * 7u) % 64u);
        const std::string t = rg.text("@LoadingScreen/Help" + std::to_string(n));
        if (!t.empty() && t[0] != '@') return t;
    }
    return std::string();
}

}

bool screen_loading_glue(Ui& ui, ShellCtx& ctx) {
    RetailGlue* rg = ctx.retail();
    if (!rg) return false;
    const ShellCtx::LoadView v = ctx.loading();
    const RetailGlue::SkinScope race_skin(*rg, skin_of(v.race[0]));
    std::string title = v.map;
    if (v.map_index > 0 && !loading_details_old()) {
        const std::string t = ctx.map_display_name(v.map_index);
        if (!t.empty()) title = t;
    }
    const RetailGlue::Scene* base = rg->scene("ScreenLoading/ScreenLoading", ui.view_w(), ui.view_h());
    if (!base) return false;
    RetailGlue::Scene s = *base;
    const std::string bar_name = std::string("LoadingBar_") + skin_of(v.race[0]);
    const int bar = rg->find(s, bar_name, "ScreenLoading");
    const int help = rg->find(s, "LoadingHelpLabel", "ScreenLoading");
    const int mm_bg = [&] {
        const int c = rg->find(s, "MinimapContainer");
        if (c < 0) return -1;
        for (std::size_t j = std::size_t(c) + 1; j < s.frames.size() && under(s, j, c); ++j)
            if (s.frames[j].name == "BackgroundImage") return int(j);
        return -1;
    }();
    const int map_name = rg->find(s, "MapNameLabel", "MultiplayerLoadingPanel");
    const float frac = v.total ? std::clamp(float(v.done) / float(v.total), 0.0f, 1.0f) : 0.0f;
    int bar_frame = -1, bar_fill = -1;
    for (std::size_t j = 0; j < s.frames.size(); ++j) {
        ui::SolvedFrame& f = s.frames[j];
        ui::PaintProps& p = s.props[j];
        if (bar >= 0 && int(j) == bar) p.hidden = false;
        if (under(s, j, bar) && f.name == "LoadingBarFrameImage") bar_frame = int(j);
        if (under(s, j, bar) && f.name == "LoadingBarImage") bar_fill = int(j);
        if (under(s, j, bar) && (f.name == "LoadingBarCancelButton" || f.name == "LoadingBarDownloadingFrame")) p.hidden = true;
        if (under(s, j, bar) && f.name == "LoadingBarLabel") {
            f.text.clear();
            p.has_text = false;
        }
        if (int(j) == help && loading_details_old()) {
            f.text = loading_tip(*rg, v.map);
            p.has_text = !f.text.empty();
        } else if (int(j) == help) {
            f.text.clear();
            p.has_text = false;
        }
        if (int(j) == map_name) p.hidden = true;
        if (f.name == "MinimapVertical" || f.name == "MinimapHorizontal") p.hidden = true;
    }
    std::vector<std::string> tip_lines;
    ui::Rect tip_rect{};
    if (help >= 0 && !loading_details_old()) {
        const std::string tip = loading_tip(*rg, v.map);
        ui::Rect& lr = s.frames[std::size_t(help)].rect;
        const float width = lr.w > 0.0f ? lr.w : 800.0f;
        std::string line, word;
        auto flush_word = [&] {
            if (word.empty()) return;
            const std::string cand = line.empty() ? word : line + " " + word;
            if (!line.empty() && rg->text_width(cand, "LoadingHelpLabel", s.scale()) > width) {
                tip_lines.push_back(line);
                line = word;
            } else {
                line = cand;
            }
            word.clear();
        };
        for (char c : tip) {
            if (c == ' ') flush_word();
            else word += c;
        }
        flush_word();
        if (!line.empty()) tip_lines.push_back(line);
        const float lh = 20.0f, bottom = lr.y + lr.h;
        lr.h = lh * float(std::max<std::size_t>(1, tip_lines.size()));
        lr.y = bottom - lr.h;
        tip_rect = lr;
        if (const int bg = rg->find(s, "LoadingHelpBackgroundImage", "ScreenLoading"); bg >= 0) {
            ui::Rect& br = s.frames[std::size_t(bg)].rect;
            const float bb = br.y + br.h;
            br = ui::Rect{lr.x - 15.0f, lr.y - 13.0f, lr.w + 30.0f, bb - (lr.y - 13.0f)};
        }
    }
    if (const int c = rg->find(s, "MinimapContainer"); c >= 0) {
        const ui::Rect cr0 = s.frames[std::size_t(c)].rect;
        const float dx = (s.canvas_w / 2.0f - 28.0f - cr0.w / 2.0f) - cr0.x, dy = 247.0f - cr0.y;
        for (std::size_t j = std::size_t(c); j < s.frames.size() && (int(j) == c || under(s, j, c)); ++j) {
            s.frames[j].rect.x += dx;
            s.frames[j].rect.y += dy;
        }
        if (map_name >= 0) {
            const ui::Rect cr = s.frames[std::size_t(c)].rect;
            ui::Rect& r = s.frames[std::size_t(map_name)].rect;
            r = ui::Rect{cr.x, cr.y + cr.h + 60.0f, cr.w, r.h > 0.0f ? r.h : 40.0f};
        }
    }
    Rect fill_px{0, 0, 0, 0};
    if (bar_frame >= 0 && bar_fill >= 0) {
        const ui::Rect fr = s.frames[std::size_t(bar_frame)].rect;
        ui::Rect& r = s.frames[std::size_t(bar_fill)].rect;
        r.x = fr.x - 21.0f;
        r.y = fr.y - 23.0f;
        r.h = fr.h + 46.0f;
        r.w = frac > 0.0f ? fr.w * frac + 42.0f : 0.0f;
        s.props[std::size_t(bar_fill)].hidden = frac <= 0.0f;
        const ui::Rect fp = rg->px_rect(s, bar_frame);
        fill_px = Rect{int(std::lround(fp.x)), int(std::lround(fp.y)), int(std::lround(fp.x + fp.w * frac)), int(std::lround(fp.y + fp.h))};
        ui.publish_region("loading/bar", to_rect(fp));
        ui.publish_region("loading/bar_fill", fill_px);
    }
    Rect mm{0, 0, 0, 0};
    if (mm_bg >= 0) {
        mm = to_rect(rg->px_rect(s, mm_bg));
        ui.publish_region("loading/map", mm, v.map);
    }
    if (mm.x1 > mm.x0) {
        const int ny0 = mm.y1 + int(std::lround(60.0f * s.scale()));
        ui.publish_region("loading/map_name", Rect{mm.x0, ny0, mm.x1, ny0 + int(std::lround(40.0f * s.scale()))}, title);
    }
    ui.publish_region("loading/glue", Rect{0, 0, int(ui.view_w()), int(ui.view_h())}, v.map);
    if (!loading_details_old()) {
        ui.publish_region("loading/darken", Rect{0, 0, int(ui.view_w()), int(ui.view_h())});
        if (!tip_lines.empty()) {
            const float k = s.scale();
            ui.publish_region("loading/tip", to_rect(ui::Rect{tip_rect.x * k, tip_rect.y * k, tip_rect.w * k, tip_rect.h * k}),
                              std::to_string(tip_lines.size()));
        }
    }
    if (std::vector<std::uint8_t>* out = ui.canvas()) {
        std::fill(out->begin(), out->end(), std::uint8_t(0));
        for (std::size_t i = 3; i < out->size(); i += 4) (*out)[i] = 255;
        const ui::PaintImage bg = rg->image("@UI/DefaultLoadingImage");
        if (bg.rgba && bg.w && bg.h)
            draw::blit_fit(*out, ui.view_w(), ui.view_h(), 0, 0, int(ui.view_w()), int(ui.view_h()), bg.rgba->data(), bg.w, bg.h, draw::Fit::Cover,
                           64.0f);
        rg->paint(s, *out, ui.view_w(), ui.view_h(), nullptr, [](const ui::SolvedFrame& f) {
            return f.name == "CampaignPanel" || f.name == "CustomLoadingPanel" || f.name == "LoadingStartupLabel" ||
                   f.name.rfind("LoadingLegal", 0) == 0 || f.name == "LoadingBar" || f.name == "LoadingImage" || (f.name == "BackgroundImage" && f.parent == "ScreenLoading") ||
                   (f.name == "ScreenDarken" && loading_details_old());
        });
        for (std::size_t i = 0; i < tip_lines.size(); ++i) {
            const float k = s.scale();
            const int y0 = int(std::lround((tip_rect.y + 20.0f * float(i)) * k)), y1 = int(std::lround((tip_rect.y + 20.0f * float(i + 1)) * k));
            rg->draw_label(*out, ui.view_w(), ui.view_h(), int(std::lround(tip_rect.x * k)), y0, int(std::lround((tip_rect.x + tip_rect.w) * k)), y1, tip_lines[i],
                           "LoadingHelpLabel", k, ui::FrameLook{}, 1.0f);
        }
        if (mm.x1 > mm.x0) {
            const IconAtlas::Icon* pv = v.map_index > 0 ? ctx.map_preview(v.map_index) : nullptr;
            if (pv && pv->ok())
                draw::blit_fit(*out, ui.view_w(), ui.view_h(), mm.x0, mm.y0, mm.x1, mm.y1, pv->rgba.data(), pv->w, pv->h, draw::Fit::Contain, 64.0f);
            const float k = s.scale();
            const int ny0 = mm.y1 + int(std::lround(60.0f * k)), ny1 = ny0 + int(std::lround(40.0f * k));
            rg->draw_label(*out, ui.view_w(), ui.view_h(), mm.x0 - mm.w(), ny0, mm.x1 + mm.w(), ny1, title, "MultiplayerLoadingPanelMapName", k, ui::FrameLook{}, 1.0f);
        }
    }
    return true;
}

}
