#include "omc/app/front_end/menu_backdrop.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include "omc/app/menu_ahead.hpp"
#include "omc/app/menu_backdrop_worker.hpp"
#include "omc/app/overlay_draw.hpp"
#include "omc/app/ui_repaint.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/menu_layers.hpp"
#include "omc/ui/blur_sheet.hpp"
#include "omc/ui/paint_probe.hpp"

namespace omc::app {

namespace {

constexpr std::size_t kDirtyRects = 4;
constexpr double kStillWalkMs = 100.0;
constexpr long long kSharePx = 1000000;

void wipe(std::vector<std::uint8_t>& px, std::uint32_t w, const ui::PaintRect& r) {
    for (int y = r.y0; y < r.y1; ++y) {
        const std::ptrdiff_t row = std::ptrdiff_t(y) * std::ptrdiff_t(w) * 4;
        std::fill(px.begin() + row + r.x0 * 4, px.begin() + row + r.x1 * 4, std::uint8_t(0));
    }
}

std::vector<ui::PaintRect> take_share(std::vector<ui::PaintRect>& rects) {
    constexpr int kTile = ui::PaintProbe::kTile;
    std::vector<ui::PaintRect> now, later;
    long long left = kSharePx;
    for (const ui::PaintRect& r : rects) {
        if (r.area() <= left) {
            now.push_back(r);
            left -= r.area();
            continue;
        }
        int rows = int(left / (r.x1 - r.x0)) / kTile * kTile;
        if (now.empty()) rows = std::max(rows, kTile);
        left = 0;
        if (rows > 0) now.push_back(ui::PaintRect{r.x0, r.y0, r.x1, std::min(r.y1, r.y0 + rows)});
        if (r.y0 + rows < r.y1) later.push_back(ui::PaintRect{r.x0, r.y0 + rows, r.x1, r.y1});
    }
    rects.swap(now);
    return later;
}

ui::PaintRect page_in_view(const shell::ShellPage& page, const shell::Rect& win) {
    return ui::PaintRect{std::max(0, -win.x0), std::max(0, -win.y0), std::min(int(page.view_w), int(page.w) - win.x0),
                         std::min(int(page.view_h), int(page.h) - win.y0)};
}

void show_page(const shell::ShellPage& page, const shell::Rect& win, const std::vector<std::uint8_t>& from, const ui::PaintRect& r,
               std::vector<std::uint8_t>& to) {
    const ui::PaintRect in = page_in_view(page, win);
    if (in.empty()) return;
    const int x0 = std::clamp(in.x0, r.x0, r.x1), x1 = std::clamp(in.x1, x0, r.x1);
    const auto spread = [&](int y, int a, int b, std::ptrdiff_t src) {
        for (int x = a; x < b; ++x) std::copy_n(from.begin() + src, 4, to.begin() + (std::ptrdiff_t(y) * page.view_w + x) * 4);
    };
    for (int y = r.y0; y < r.y1; ++y) {
        const int at = std::clamp(win.y0 + y, 0, int(page.h) - 1);
        const std::ptrdiff_t row = std::ptrdiff_t(at) * page.w;
        if (at != win.y0 + y) {
            spread(y, r.x0, r.x1, (row + page.w / 2) * 4);
            continue;
        }
        spread(y, r.x0, x0, (row + win.x0 + in.x0) * 4);
        std::copy_n(from.begin() + (row + win.x0 + x0) * 4, std::ptrdiff_t(x1 - x0) * 4, to.begin() + (std::ptrdiff_t(y) * page.view_w + x0) * 4);
        spread(y, x1, r.x1, (row + win.x0 + in.x1 - 1) * 4);
    }
}

void reach_margins(const shell::ShellPage& page, const shell::Rect& win, std::vector<ui::PaintRect>& rects) {
    const ui::PaintRect in = page_in_view(page, win);
    const int w = int(page.view_w), h = int(page.view_h), middle = int(page.w / 2) - win.x0;
    bool above = false, below = false;
    for (ui::PaintRect& r : rects) {
        if (r.x0 <= in.x0) r.x0 = 0;
        if (r.x1 >= in.x1) r.x1 = w;
        if (middle < r.x0 || middle >= r.x1) continue;
        above = above || (r.y0 <= in.y0 && r.y1 > in.y0);
        below = below || (r.y0 < in.y1 && r.y1 >= in.y1);
    }
    if (above && in.y0 > 0) rects.push_back(ui::PaintRect{0, 0, w, in.y0});
    if (below && in.y1 < h) rects.push_back(ui::PaintRect{0, in.y1, w, h});
}

struct LayerPaint {
    ui::PaintRegion region;
    std::vector<draw::ClipRect> clips;
    ui::PaintSpan span;
    LayerPaint(const ui::PaintRect& r, bool probe) : region(ui::paint_region()), span(ui::paint_span()) {
        clips.swap(draw::clip_stack());
        ui::paint_region() = ui::PaintRegion{r.x0, r.y0, r.x1, r.y1};
        draw::clip_push(r.x0, r.y0, r.x1, r.y1);
        ui::paint_probe().on = probe;
        ui::paint_premultiplied() = !probe;
    }
    ~LayerPaint() {
        ui::paint_probe().on = false;
        ui::paint_premultiplied() = false;
        ui::paint_span() = span;
        ui::paint_region() = region;
        clips.swap(draw::clip_stack());
    }
    LayerPaint(const LayerPaint&) = delete;
    LayerPaint& operator=(const LayerPaint&) = delete;
};

}

MenuBackdrop::MenuBackdrop() = default;
MenuBackdrop::~MenuBackdrop() = default;

void MenuBackdrop::stop() {
    worker.reset();
    layer_path.clear();
    layer_sig.clear();
    std::vector<std::uint8_t>().swap(layer_page);
    std::vector<std::uint8_t>().swap(layer_front);
    ui::paint_probe().forget();
    render::menu_layers().clear();
}

void MenuBackdrop::leave() {
    render::MenuLayers& l = render::menu_layers();
    if (l.on) {
        l.clear();
        layer_sig.clear();
        layer_path.clear();
        ui::paint_probe().forget();
    }
    worker.reset();
}

void MenuBackdrop::want(const std::string& path, std::uint32_t w, std::uint32_t h) {
    layer_path = path;
    layer_w = w;
    layer_h = h;
}

const GlueBackdrop::Frame* MenuBackdrop::frame(casc::Storage& store, MeleeModels& models, const RetailGlue::Backdrop& b, std::uint32_t w, std::uint32_t h, double clock_ms) {
    if (!renderer) return nullptr;
    const bool layers = render::menu_layers().on;
    if (!layers && !glue) {
        glue = std::make_unique<GlueBackdrop>(store, models, renderer);
        glue->set_scene_renderer(scene_renderer);
    }
    if (layers) {
        std::string path = !cutscene.empty() && !failed(cutscene) ? cutscene
                           : b.main_model                         ? std::string(GlueBackdrop::kCutscene)
                                                                  : b.cutscene;
        if (failed(path)) path.clear();
        want(path, w, h);
        return nullptr;
    }
    if (!cutscene.empty())
        if (const GlueBackdrop::Frame* f = glue->frame(cutscene, w, h, clock_ms)) return f;
    if (b.main_model) return glue->frame(w, h, clock_ms);
    if (b.cutscene.empty()) return glue->black(w, h);
    if (const GlueBackdrop::Frame* f = glue->frame(b.cutscene, w, h, clock_ms)) return f;
    return glue->black(w, h);
}

void MenuBackdrop::feed(casc::Storage& store, data::Catalog& cat, double clock_ms) {
    render::MenuLayers& l = render::menu_layers();
    if (!next_path.empty() && renderer) {
        layer_idle_frames = 0;
        if (!worker) worker = std::make_unique<MenuBackdropWorker>(store, cat, renderer, scene_renderer);
        worker->want(next_path, layer_w, layer_h, clock_ms);
        if (layer_settle) worker->settle();
        return;
    }
    if (layer_path.empty()) {
        l.back.reset();
        l.over.reset();
        if (worker && ++layer_idle_frames == 120) worker->rest();
        return;
    }
    layer_idle_frames = 0;
    if (!worker) worker = std::make_unique<MenuBackdropWorker>(store, cat, renderer, scene_renderer);
    worker->want(layer_path, layer_w, layer_h, clock_ms);
    if (layer_settle) worker->settle();
    const MenuBackdropWorker::Shown s = worker->shown();
    if (worker->failed(layer_path)) {
        layer_sig.clear();
        l.back.reset();
        l.over.reset();
        return;
    }
    l.back = s.back;
    l.over = s.over;
}

bool MenuBackdrop::failed(const std::string& path) const { return worker && worker->failed(path); }

bool MenuBackdrop::back_missing(const std::string& path) const {
    return renderer && !path.empty() && !failed(path) && !(worker && worker->shown().path == path);
}

bool MenuBackdrop::turns(ScreenId from, ScreenId to) {
    const auto page = [](ScreenId id) {
        switch (id) {
            case ScreenId::GlueRoot:
            case ScreenId::Home:
            case ScreenId::Campaign:
            case ScreenId::VersusAI:
            case ScreenId::VersusTraining:
            case ScreenId::VersusTeams:
            case ScreenId::VersusTournaments:
            case ScreenId::Custom:
            case ScreenId::CustomLobbies:
            case ScreenId::CustomArcade:
            case ScreenId::CustomCampaigns:
            case ScreenId::Collection:
            case ScreenId::Coop:
            case ScreenId::CoopMissions:
            case ScreenId::Help:
            case ScreenId::Tutorial:
            case ScreenId::Friends:
            case ScreenId::Challenges:
            case ScreenId::Archives:
            case ScreenId::Achievements:
            case ScreenId::Ladders:
            case ScreenId::MatchHistory:
            case ScreenId::ReplayBrowse:
            case ScreenId::Credits: return true;
            default: return false;
        }
    };
    const bool dialog = to == ScreenId::Options || to == ScreenId::LoadGame || to == ScreenId::CampaignDifficulty || to == ScreenId::MapInfo ||
                        to == ScreenId::Profile || to == ScreenId::Portraits || to == ScreenId::Hotkeys;
    return from != to && page(from) && (page(to) || dialog);
}

void MenuBackdrop::drop_coming() {
    if (coming && ahead) ahead->let_go(MenuAhead::kComing);
    coming.reset();
}

bool MenuBackdrop::ready(const MenuPainter& menu) {
    const render::MenuLayers& l = render::menu_layers();
    if (!ahead) return true;
    OMC_PROF_SCOPE("ui.probe_next");
    ui::PaintProbe& probe = ui::paint_probe();
    UiRepaint& rp = ui_repaint();
    const UiRepaint seen = rp;
    const ui::BlurSheet blurs = ui::blur_sheet();
    const std::string path = layer_path, film = cutscene;
    const bool moved = layer_moved, front = layer_front_seen;
    std::vector<std::uint8_t> page, page_front;
    page.swap(layer_page);
    page_front.swap(layer_front);
    bool stuck = false;
    {
        const MenuAhead::Pass pass(ahead.get(), true, MenuAhead::kComing);
        probe.begin(int(l.w), int(l.h));
        layer_path.clear();
        try {
            layer_pass(menu, ui::PaintRect{0, 0, int(l.w), int(l.h)}, true);
        } catch (const MenuPending&) {
            stuck = true;
            probe.ox = probe.oy = probe.layer = 0;
            layer_target = layer_front_target = nullptr;
            if (menu.retail) menu.retail->reset_pass();
        }
        stuck = stuck || pass.held();
    }
    if (!stuck && back_missing(layer_path)) {
        next_path = layer_path;
        stuck = true;
    }
    layer_path = path;
    cutscene = film;
    layer_moved = moved;
    layer_front_seen = front;
    layer_page.swap(page);
    layer_front.swap(page_front);
    rp = seen;
    ui::blur_sheet() = blurs;
    return !stuck;
}

bool MenuBackdrop::front_marker() {
    render::MenuLayers& l = render::menu_layers();
    ui::PaintProbe& probe = ui::paint_probe();
    if (layer_path.find('|') == std::string::npos || layer_front_seen) return false;
    layer_front_seen = true;
    if (probe.on) {
        probe.layer = 1;
        return true;
    }
    if (l.over_front && layer_target && layer_front_target) layer_target->swap(*layer_front_target);
    return true;
}

bool MenuBackdrop::layer_pass(const MenuPainter& menu, const ui::PaintRect& rect, bool probe) {
    render::MenuLayers& l = render::menu_layers();
    const shell::ShellPage page = menu.page(l.w, l.h);
    const bool zoomed = page.zoomed();
    const shell::Rect win = zoomed ? menu.pager.window(page) : shell::Rect{0, 0, int(l.w), int(l.h)};
    const std::uint32_t pw = zoomed ? page.w : l.w, ph = zoomed ? page.h : l.h;
    const std::size_t bytes = std::size_t(pw) * ph * 4;
    if (zoomed && layer_page.size() != bytes) layer_page.assign(bytes, 0);
    if (zoomed && l.over_front && layer_front.size() != bytes) layer_front.assign(bytes, 0);
    std::vector<std::uint8_t>& target = zoomed ? layer_page : l.canvas[0];
    std::vector<std::uint8_t>& front = zoomed ? layer_front : l.canvas[1];
    const ui::PaintRect at{std::max(0, rect.x0 + win.x0), std::max(0, rect.y0 + win.y0), std::min(int(pw), rect.x1 + win.x0),
                           std::min(int(ph), rect.y1 + win.y0)};
    const bool outside = !probe && at.empty();
    if (!probe && !outside) {
        wipe(target, pw, at);
        if (l.over_front) wipe(front, pw, at);
    }
    ui::PaintProbe& p = ui::paint_probe();
    p.ox = win.x0;
    p.oy = win.y0;
    p.layer = 0;
    if (!outside) layer_front_seen = false;
    layer_target = &target;
    layer_front_target = &front;
    p.op_at = 0;
    p.replay = !probe;
    bool done = outside;
    std::vector<shell::Control> seen;
    ui::PaintSpan span;
    if (!outside) {
        const LayerPaint scope(at, probe);
        if (zoomed) ui::paint_span() = ui::PaintSpan{true, int(pw)};
        done = menu.paint(pw, ph, zoomed ? &win : nullptr, target, zoomed || (probe && next_top != int(menu.top)) ? &seen : nullptr);
        span = ui::paint_span();
    }
    if (layer_front_seen && l.over_front && !probe && !outside) target.swap(front);
    layer_target = layer_front_target = nullptr;
    p.replay = false;
    if (probe && done && next_top != int(menu.top)) layer_controls = seen;
    if (!zoomed || !done) return done;
    if (probe) {
        if (menu.pager.measured(page, menu.ui, seen, span.x0, span.x1)) layer_moved = true;
    } else {
        for (int n = 0; n < (l.over_front ? 2 : 1); ++n) show_page(page, win, n ? front : target, rect, l.canvas[n]);
    }
    p.ox = p.oy = 0;
    p.layer = l.over_front ? 1 : 0;
    const LayerPaint scope(rect, probe);
    menu.pager.bars(page, l.canvas[l.over_front ? 1 : 0]);
    return true;
}

bool MenuBackdrop::paint(std::uint32_t view_w, std::uint32_t view_h, const MenuPainter& menu) {
    render::MenuLayers& l = render::menu_layers();
    ui::PaintProbe& probe = ui::paint_probe();
    UiRepaint& rp = ui_repaint();
    const std::size_t bytes = std::size_t(view_w) * view_h * 4;
    if (!l.on || l.w != view_w || l.h != view_h || l.canvas[0].size() != bytes) {
        l.on = true;
        l.w = view_w;
        l.h = view_h;
        l.canvas[0].assign(bytes, 0);
        std::vector<std::uint8_t>().swap(l.canvas[1]);
        l.over_front = false;
        l.dirty.clear();
        probe.forget();
        layer_sig.clear();
        layer_wait.clear();
        layer_shown = false;
    }
    const std::string sig = menu.signature();
    const long long step = (long long)std::floor(menu.clock_ms / GlueBackdrop::kFrameStepMs);
    const bool live = menu.clock_ms - menu.act_ms < 600.0 || !menu.fx.settled() || !menu.ui.edit_field.empty();
    const bool moves = rp.anim_any || rp.timed;
    const bool due = moves ? step != layer_step : menu.clock_ms - layer_walk_ms >= kStillWalkMs;
    if (sig == layer_sig && !live && !due) {
        ++l.skips;
        feed(menu.store, menu.cat, menu.clock_ms);
        return true;
    }
    layer_step = step;
    layer_walk_ms = menu.clock_ms;
    rp.partial = rp.abort = rp.bd_noted = rp.anim_any = rp.timed = false;
    const ui::PaintRect all{0, 0, int(view_w), int(view_h)};
    bool done = false, stuck = false;
    const std::string shown_path = layer_path;
    {
        const MenuAhead::Pass pass(ahead.get(), ahead_open(menu.clock_ms), MenuAhead::kPaint);
        OMC_PROF_SCOPE("ui.probe");
        ++l.walks;
        for (int round = 0; round < 2; ++round) {
            probe.begin(int(view_w), int(view_h));
            layer_moved = false;
            layer_path.clear();
            try {
                done = layer_pass(menu, all, true);
            } catch (const MenuPending&) {
                stuck = true;
                probe.ox = probe.oy = probe.layer = 0;
                layer_target = layer_front_target = nullptr;
                if (menu.retail) menu.retail->reset_pass();
                break;
            }
            if (!done || !layer_moved) break;
        }
        stuck = stuck || pass.held();
    }
    const bool whole = !window_whole_old() && l.window && layer_shown && done;
    if (!stuck && whole && layer_top != int(menu.top)) {
        turning = true;
        layer_shown_ms = menu.clock_ms;
        if (ahead_open(menu.clock_ms) && back_missing(layer_path)) {
            next_path = layer_path;
            stuck = true;
        }
    }
    if (stuck) {
        if (!held) held_ms = menu.clock_ms;
        held = true;
        ++l.holds;
        layer_path = shown_path;
        layer_sig.clear();
        feed(menu.store, menu.cat, menu.clock_ms);
        return true;
    }
    held = false;
    bool spread = l.window && layer_shown;
    if (!layer_shown) layer_shown_ms = menu.clock_ms;
    layer_shown = done;
    if (!done) {
        l.clear();
        layer_sig.clear();
        probe.forget();
        return false;
    }
    if (l.over_front != layer_front_seen) {
        spread = false;
        layer_wait.clear();
        l.over_front = layer_front_seen;
        if (l.over_front) l.canvas[1].assign(bytes, 0);
        else {
            std::vector<std::uint8_t>().swap(l.canvas[1]);
            std::vector<std::uint8_t>().swap(layer_front);
        }
        probe.forget();
    }
    const shell::ShellPage page = menu.page(view_w, view_h);
    const shell::Rect win = page.zoomed() ? menu.pager.window(page) : shell::Rect{0, 0, int(view_w), int(view_h)};
    const ui::PaintRect inside = page_in_view(page, win);
    if (inside.x0 != layer_page_at.x0 || inside.y0 != layer_page_at.y0 || inside.x1 != layer_page_at.x1 || inside.y1 != layer_page_at.y1) probe.forget();
    layer_page_at = inside;
    const std::string scroll = page.zoomed() ? menu.pager.signature() : std::string();
    const bool scrolled = layer_top == int(menu.top) && scroll != layer_scroll;
    layer_scroll = scroll;
    layer_top = int(menu.top);
    if (probe.whole || scrolled || layer_share_run > int(all.area() / kSharePx) + 2) spread = false;
    std::vector<ui::PaintRect> rects = probe.changed(kDirtyRects);
    const std::vector<ui::PaintRect> later = spread ? take_share(rects) : std::vector<ui::PaintRect>{};
    if (page.zoomed()) reach_margins(page, win, rects);
    {
        OMC_PROF_SCOPE("ui.layer_paint");
        const UiRepaint seen = rp;
        for (const ui::PaintRect& r : rects) {
            layer_pass(menu, r, false);
            ++l.rasters;
            l.raster_px += std::uint64_t(r.area());
            layer_wait.push_back(r);
        }
        rp = seen;
    }
    probe.keep();
    probe.leave(later);
    render::frame_prof_count("ui.dirty_rects", double(rects.size()));
    if (ui_repaint_verify() && later.empty()) verify_layers(menu, all);
    if (!later.empty()) {
        ++l.shares;
        ++layer_share_run;
        layer_sig.clear();
        if (turning && whole) next_path = layer_path;
        layer_path = shown_path;
        feed(menu.store, menu.cat, menu.clock_ms);
        return true;
    }
    layer_share_run = 0;
    turning = false;
    for (const ui::PaintRect& r : layer_wait) {
        l.dirty.push_back({0, r});
        if (l.over_front) l.dirty.push_back({1, r});
    }
    layer_wait.clear();
    layer_sig = menu.signature();
    feed(menu.store, menu.cat, menu.clock_ms);
    return true;
}

bool MenuBackdrop::ahead_open(double clock_ms) const {
    const render::MenuLayers& l = render::menu_layers();
    return ahead && l.window && l.on && layer_shown && !(held && clock_ms - held_ms > kLongestHoldMs);
}

bool MenuBackdrop::open_ahead(casc::Storage& store, RetailGlue* retail) {
    if (!render::menu_layers().window || !retail) return false;
    if (!ahead) {
        ahead = std::make_unique<MenuAhead>(store);
        ahead->set_glue(retail->helper_maker());
        retail->set_ahead(ahead.get());
    }
    return true;
}

std::vector<ScreenId> MenuBackdrop::targets(ScreenId from, std::vector<shell::Control> controls) {
    std::stable_sort(controls.begin(), controls.end(), [](const shell::Control& a, const shell::Control& b) {
        return a.rect.y0 != b.rect.y0 ? a.rect.y0 < b.rect.y0 : a.rect.x0 < b.rect.x0;
    });
    std::vector<ScreenId> out;
    for (const shell::Control& c : controls) {
        if (!c.enabled || c.region || c.trigger.empty()) continue;
        for (const FlowEdge& e : screen_flow_edges())
            if (e.from == from && c.trigger == e.trigger && e.to != from) {
                if (std::find(out.begin(), out.end(), e.to) == out.end()) out.push_back(e.to);
                break;
            }
    }
    return out;
}

bool MenuBackdrop::warm_due(casc::Storage& store, RetailGlue* retail, double clock_ms) {
    const render::MenuLayers& l = render::menu_layers();
    if (!l.on) {
        held = layer_shown = turning = false;
        next_top = -1;
        shown.reset();
        drop_coming();
    }
    if (ahead) ahead->collect();
    if (!l.window || !l.on || !layer_shown || !retail) return false;
    open_ahead(store, retail);
    constexpr double kWarmAfterMs = 300.0;
    if (!window_whole_old()) {
        if (next_top == layer_top || held || turning || coming || clock_ms - layer_shown_ms < kWarmAfterMs) return false;
        next_top = layer_top;
        ahead->forget_next();
        warmed = true;
        return true;
    }
    if (warmed || clock_ms - layer_shown_ms < kWarmAfterMs) return false;
    warmed = true;
    return true;
}

void MenuBackdrop::verify_layers(const MenuPainter& menu, const ui::PaintRect& all) {
    render::MenuLayers& l = render::menu_layers();
    UiRepaint& rp = ui_repaint();
    const UiRepaint seen = rp;
    const std::vector<std::uint8_t> had[2] = {l.canvas[0], l.canvas[1]};
    layer_pass(menu, all, false);
    rp = seen;
    ++rp.verify_frames;
    for (int n = 0; n < 2; ++n)
        for (std::size_t i = 0; i < had[n].size() && had[n].size() == l.canvas[n].size(); i += 4)
            if (!std::equal(had[n].begin() + std::ptrdiff_t(i), had[n].begin() + std::ptrdiff_t(i + 4), l.canvas[n].begin() + std::ptrdiff_t(i))) ++rp.verify_px;
    l.canvas[0] = had[0];
    l.canvas[1] = had[1];
}

}
