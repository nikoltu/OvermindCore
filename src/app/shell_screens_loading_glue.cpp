#include "omc/app/shell_screens.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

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

bool loading_panels_old() {
    static const bool old = std::getenv("OMC_LOADING_PANELS_OLD") != nullptr;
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

std::string without_size(std::string name) {
    const std::size_t open = name.rfind(" (");
    if (open != std::string::npos && name.back() == ')' && name.find_first_not_of("0123456789x", open + 2) == name.size() - 1) name.resize(open);
    return name;
}

void blit_map(std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h, const Rect& box, const std::vector<std::uint8_t>& rgba, int pw, int ph) {
    int x0 = pw, y0 = ph, x1 = 0, y1 = 0;
    for (int y = 0; y < ph; ++y)
        for (int x = 0; x < pw; ++x) {
            const std::uint8_t* p = &rgba[(std::size_t(y) * std::size_t(pw) + std::size_t(x)) * 4];
            if (p[3] < 8 || std::max({p[0], p[1], p[2]}) < 8) continue;
            x0 = std::min(x0, x);
            y0 = std::min(y0, y);
            x1 = std::max(x1, x + 1);
            y1 = std::max(y1, y + 1);
        }
    if (x1 <= x0 || y1 <= y0) return;
    std::vector<std::uint8_t> cut;
    cut.reserve(std::size_t(x1 - x0) * std::size_t(y1 - y0) * 4);
    for (int y = y0; y < y1; ++y) {
        const auto row = rgba.begin() + std::ptrdiff_t((std::size_t(y) * std::size_t(pw) + std::size_t(x0)) * 4);
        cut.insert(cut.end(), row, row + std::ptrdiff_t(x1 - x0) * 4);
    }
    draw::blit_fit(out, w, h, box.x0, box.y0, box.x1, box.y1, cut.data(), x1 - x0, y1 - y0, draw::Fit::Contain, 0.0f);
}

void player_card(ShellCtx& ctx, RetailGlue& rg, std::vector<std::uint8_t>& out, std::uint32_t w, std::uint32_t h, const MeleeSlot& slot, int index, bool right,
                 float top, float done) {
    const float k = float(h) / RetailGlue::kRefH, centre = float(w) * 0.5f;
    const auto box = [&](float x0, float y0, float x1, float y1) {
        const float a = right ? -x1 : x0, b = right ? -x0 : x1;
        return ui::Rect{centre + a * k, (top + y0) * k, (b - a) * k, (y1 - y0) * k};
    };
    ui::PaintTarget target;
    target.rgba = &out;
    target.w = w;
    target.h = h;
    const auto art = [&](const std::string& ref, const ui::Rect& r, bool mirror, int cr, int cg, int cb) {
        const ui::PaintImage im = rg.image(ref);
        if (!im.ok()) return false;
        std::vector<std::uint8_t> pic(im.rgba->begin(), im.rgba->begin() + std::ptrdiff_t(std::size_t(im.w) * im.h * 4));
        for (std::size_t y = 0; mirror && y < std::size_t(im.h); ++y)
            for (std::size_t x = 0; x < std::size_t(im.w) / 2; ++x)
                for (std::size_t c = 0; c < 4; ++c) std::swap(pic[(y * im.w + x) * 4 + c], pic[(y * im.w + (im.w - 1 - x)) * 4 + c]);
        ui::PaintImage flipped = im;
        flipped.rgba = &pic;
        ui::blit_frame(target, int(std::lround(r.x)), int(std::lround(r.y)), int(std::lround(r.x + r.w)), int(std::lround(r.y + r.h)), flipped,
                       ui::SliceKind::Stretch, false, k, cr, cg, cb, 1.0f, false);
        return true;
    };
    theme::Rgb team{255, 255, 255};
    ctx.player_color(index, team);
    const bool human = slot.controller == MeleeSlot::Controller::Human;
    art("@UI/MultiplayerLoadingPanelPlayerFrameBorderNormal", box(-876.0f, -87.0f, -424.0f, 22.0f), right, 255, 255, 255);
    const ui::Rect track = box(-784.0f, 22.0f, -424.0f, 27.0f);
    draw::fill_a(out, w, h, int(track.x), int(track.y), int(track.x + track.w), int(track.y + track.h), 76, 86, 110, 255);
    const float reach = -784.0f + 360.0f * std::clamp(done, 0.0f, 1.0f);
    const ui::Rect filled = box(-784.0f, 22.0f, reach, 27.0f);
    draw::fill_a(out, w, h, int(filled.x), int(filled.y), int(filled.x + filled.w), int(filled.y + filled.h), human ? 222 : 120, human ? 240 : 135, human ? 255 : 165, 255);
    art("Assets/Textures/sc2_ui_loadingscreen_playercard_detailsbackground.dds", box(-876.0f, 27.0f, -424.0f, 88.0f), right, 255, 255, 255);
    art("Assets/Textures/sc2_ui_loadingscreen_playercard_colorindicator.dds", box(-444.0f, 27.0f, -424.0f, 88.0f), right, team.r, team.g, team.b);
    art("Assets/Textures/sc2_ui_loadingscreen_playercard_colorborder.dds", box(-444.0f, 27.0f, -424.0f, 88.0f), right, 255, 255, 255);
    const char* race = slot.race == Race::Protoss ? "protoss" : (slot.race == Race::Zerg ? "zerg" : "terran");
    art(std::string("Assets/Textures/sc2_ui_loadingscreen_playercard_raceindicator_") + race + ".dds", box(-494.0f, 32.0f, -446.0f, 84.0f), false, 105, 132, 189);
    const ui::Rect face = box(-874.0f, 14.0f, -804.0f, 84.0f);
    bool drawn = false;
    if (const IconAtlas::Icon* pic = human ? ctx.player_portrait() : nullptr; pic && pic->ok()) {
        draw::blit_fit(out, w, h, int(face.x), int(face.y), int(face.x + face.w), int(face.y + face.h), pic->rgba.data(), pic->w, pic->h, draw::Fit::Cover, 0.0f);
        drawn = true;
    }
    if (!drawn && !human) art("Assets/Textures/ai_avatar_loading.dds", face, false, 255, 255, 255);
    art("@UI/MultiplayerLoadingPanelPlayerFrameLeagueBorder_Unranked", box(-882.0f, 6.0f, -796.0f, 92.0f), false, 255, 255, 255);
    const std::string name = human ? ctx.seat_name(index) : std::string("Computer");
    const std::string team_text = "Team " + std::to_string(slot.team >= 0 ? slot.team + 1 : index + 1);
    const ui::Rect name_box = box(-781.0f, 31.0f, -500.0f, 57.0f), team_box = box(-781.0f, 55.0f, -500.0f, 80.0f);
    rg.draw_label(out, w, h, int(name_box.x), int(name_box.y), int(name_box.x + name_box.w), int(name_box.y + name_box.h), name,
                  right ? "LoadingPlayerCardNameRight" : "LoadingPlayerCardName", k, ui::FrameLook{}, 1.0f);
    const float team_w = rg.text_width(team_text, "LoadingPlayerCardTeam", k) * k;
    const int tx = right ? int(team_box.x + team_box.w - team_w) : int(team_box.x);
    rg.draw_label(out, w, h, tx, int(team_box.y), int(tx + team_w) + 2, int(team_box.y + team_box.h), team_text, "LoadingPlayerCardTeam", k, ui::FrameLook{}, 1.0f);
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
        if (!t.empty()) title = loading_panels_old() ? t : without_size(t);
    }
    const RetailGlue::Scene* base = rg->scene("ScreenLoading/ScreenLoading", ui.view_w(), ui.view_h());
    if (!base) return false;
    RetailGlue::Scene s = *base;
    const std::string bar_name = loading_panels_old() ? std::string("LoadingBar_") + skin_of(v.race[0]) : std::string("LoadingBar");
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
        const float dx = (s.canvas_w / 2.0f - (loading_panels_old() ? 28.0f : 0.0f) - cr0.w / 2.0f) - cr0.x, dy = 247.0f - cr0.y;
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
    if (!loading_panels_old()) ui.publish_region("loading/panels", Rect{0, 0, int(ui.view_w()), int(ui.view_h())});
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
        ui::probe_raw_paint();
        std::fill(out->begin(), out->end(), std::uint8_t(0));
        for (std::size_t i = 3; i < out->size(); i += 4) (*out)[i] = 255;
        const ui::PaintImage bg = rg->image("@UI/DefaultLoadingImage");
        if (bg.rgba && bg.w && bg.h)
            draw::blit_fit(*out, ui.view_w(), ui.view_h(), 0, 0, int(ui.view_w()), int(ui.view_h()), bg.rgba->data(), bg.w, bg.h, draw::Fit::Cover,
                           64.0f);
        rg->paint(s, *out, ui.view_w(), ui.view_h(), nullptr, [](const ui::SolvedFrame& f) {
            return f.name == "CampaignPanel" || f.name == "CustomLoadingPanel" || f.name == "LoadingStartupLabel" ||
                   f.name.rfind("LoadingLegal", 0) == 0 || (f.name == "LoadingBar" && loading_panels_old()) || f.name == "LoadingImage" || (f.name == "BackgroundImage" && f.parent == "ScreenLoading") ||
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
            if (pv && pv->ok() && !loading_panels_old())
                blit_map(*out, ui.view_w(), ui.view_h(), mm, pv->rgba, int(pv->w), int(pv->h));
            else if (pv && pv->ok())
                draw::blit_fit(*out, ui.view_w(), ui.view_h(), mm.x0, mm.y0, mm.x1, mm.y1, pv->rgba.data(), pv->w, pv->h, draw::Fit::Contain, 64.0f);
            const float k = s.scale();
            const int ny0 = mm.y1 + int(std::lround(60.0f * k)), ny1 = ny0 + int(std::lround(40.0f * k));
            rg->draw_label(*out, ui.view_w(), ui.view_h(), mm.x0 - mm.w(), ny0, mm.x1 + mm.w(), ny1, title, "MultiplayerLoadingPanelMapName", k, ui::FrameLook{}, 1.0f);
        }
        if (!loading_panels_old()) {
            const float centre_y = mm.x1 > mm.x0 ? float(mm.y0 + mm.y1) * 0.5f / s.scale() : 479.0f;
            int shown = 0;
            for (std::size_t i = 0; i < v.players.size(); ++i) {
                if (v.players[i].controller == MeleeSlot::Controller::Closed) continue;
                const bool right = shown % 2 != 0;
                const float done = v.players[i].controller == MeleeSlot::Controller::Human ? frac : 1.0f;
                player_card(ctx, *rg, *out, ui.view_w(), ui.view_h(), v.players[i], int(i), right, centre_y - 19.0f + 190.0f * float(shown / 2), done);
                ++shown;
            }
        }
    }
    return true;
}

}
