#include "match_internal.hpp"

namespace omc::app {

namespace {

void trace_portrait(const MeleeModels::Portrait* p, const std::vector<std::uint8_t>& img, std::uint32_t pw, std::uint32_t ph) {
    std::size_t covered = 0;
    for (std::size_t q = 3; q < img.size(); q += 4) covered += img[q] != 0;
    std::fprintf(stderr, "portrait: %s %ux%u -> %zu bytes, %zu covered, fov %.3f cam bone %d near %.3f far %.3f verts %u\n", p->path.c_str(), pw, ph,
                 img.size(), covered, double(p->fov_rad), p->cam_bone, double(p->znear), double(p->zfar), unsigned(p->model.vertex_count));
    std::fprintf(stderr, "portrait: light '%s' found %d exposure %.3f white %.3f ambient %.3f %.3f %.3f key %d (%.3f %.3f %.3f x %.3f) fill %d back %d materials %zu regions %zu\n",
                 p->light.light_id.c_str(), int(p->light.found), double(p->light.hdr_exposure), double(p->light.hdr_white_point),
                 double(p->light.ambient_color[0]), double(p->light.ambient_color[1]), double(p->light.ambient_color[2]), int(p->light.key.present),
                     double(p->light.key.color[0]), double(p->light.key.color[1]), double(p->light.key.color[2]), double(p->light.key.color_multiplier),
                     int(p->light.fill.present), int(p->light.back.present), p->model.materials.size(), p->model.regions.size());
}

void trace_console_well(const ConsoleTexture& console, const HudGroupButton::Rect& at, std::uint32_t view_w, std::uint32_t view_h,
                        int ccx, int ccy, bool well_open) {
    const int coy = int(view_h) - int(console.h);
    std::size_t clear = 0, total = 0;
    for (int dy = std::max(coy, at.y0); dy < std::min(int(view_h), at.y1); ++dy)
        for (int dx = std::max(0, at.x0); dx < std::min(int(view_w), at.x1); ++dx) {
            ++total;
            clear += console.rgba[(std::size_t(dy - coy) * view_w + std::size_t(dx)) * 4 + 3] < 128;
        }
    const std::size_t cc = (std::size_t(std::max(0, ccy)) * view_w + std::size_t(std::max(0, ccx))) * 4;
    std::fprintf(stderr, "portrait: console over it, well open %d, clear %zu of %zu, centre rgba %u %u %u %u\n", int(well_open), clear, total,
                 unsigned(console.rgba[cc]), unsigned(console.rgba[cc + 1]), unsigned(console.rgba[cc + 2]), unsigned(console.rgba[cc + 3]));
}

}

std::vector<std::uint8_t> HudView::portrait_image(const MatchContext& ctx, HudPass& pass, const MeleeModels::Portrait& face, std::uint32_t pw,
                                                  std::uint32_t ph) {
    const MeleeModels::Portrait* const p = &face;
    std::vector<std::uint8_t> img;
    const std::uint32_t lead_now = ctx.selection.empty() ? 0xffffffffu : ctx.selection[0];
    if (lead_now != portrait_lead_) {
        portrait_lead_ = lead_now;
        portrait_start_ms_ = double(ctx.clock_ms);
    }
    static const bool match_clock = std::getenv("OMC_PORTRAIT_FROM_SELECTION") == nullptr;
    const bool still = render::portrait_still();
    const float hz = still ? 1.0f : portrait_hz;
    portrait_time_ms() = still ? 0.0f
                         : match_clock ? float(ctx.clock_ms) : float(std::max(1.0, double(ctx.clock_ms) - portrait_start_ms_));
    {
        const MeleeModels::Focus focus = MeleeModels::portrait_focus(*p, portrait_sequence(), portrait_time_ms());
        PortraitDof& pd = portrait_dof();
        pd.focus = focus.focus;
        pd.start = focus.start;
        pd.end = focus.end;
        pd.amount = focus.amount;
    }
    const double pnow = double(ctx.clock_ms);
    const bool preuse = hz > 0.0f && !pass.warming && portrait_cache_.path == p->path && portrait_cache_.w == pw &&
                        portrait_cache_.h == ph && !portrait_cache_.img.empty() && pnow >= portrait_cache_.at_ms &&
                        pnow - portrait_cache_.at_ms < 1000.0 / double(hz) - 0.5;
    last_portrait_w = pw;
    last_portrait_h = ph;
    if (OMC_ENV_ONCE("OMC_MEM_TRACE") && (pw != told_w_ || ph != told_h_)) {
        told_w_ = pw;
        told_h_ = ph;
        std::printf("overmindcore: portrait pane %ux%u px at a %ux%u view\n", pw, ph, pass.pen.view_w, pass.pen.view_h);
    }
    if (preuse) {
        img = portrait_cache_.img;
    } else {
        portrait_load_mode() = portrait_async && !pass.warming ? 1 : 0;
        try { img = portrait_renderer(*ctx.store, p->model, p->fov_rad, p->cam_bone, p->znear, p->zfar, pw, ph, p->light.found ? &p->light : nullptr); } catch (const std::exception& e) {
            if (OMC_ENV_ONCE("OMC_PORTRAIT_TRACE")) std::fprintf(stderr, "portrait: render threw %s\n", e.what());
        }
        portrait_load_mode() = 0;
        if (hz > 0.0f && !pass.warming) {
            portrait_cache_.path = p->path;
            portrait_cache_.w = pw;
            portrait_cache_.h = ph;
            portrait_cache_.at_ms = pnow;
            portrait_cache_.img = img;
        }
    }
    render::frame_prof_count("portrait.reused", preuse ? 1.0 : 0.0);
    pass.lap.lap("ov.portrait_render");
    if (OMC_ENV_ONCE("OMC_PORTRAIT_TRACE")) trace_portrait(p, img, pw, ph);
    return img;
}

void HudView::console_over_portrait(HudPass& pass, const HudGroupButton::Rect& at) const {
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    std::vector<std::uint8_t>& out = pass.pen.out;
    if (OMC_ENV_ONCE("OMC_PORTRAIT_TRACE"))
        std::fprintf(stderr, "portrait: console picture ok %d %ux%u view %ux%u\n", int(console_tex.ok()), unsigned(console_tex.w), unsigned(console_tex.h), view_w, view_h);
    if (!console_tex.ok() || console_tex.w != view_w || console_tex.h > view_h || OMC_ENV_ONCE("OMC_PORTRAIT_OVER_CONSOLE")) return;
    const int coy = int(view_h) - int(console_tex.h);
    const int ccx = (at.x0 + at.x1) / 2, ccy = (at.y0 + at.y1) / 2 - coy;
    const bool well_open = ccx >= 0 && ccy >= 0 && ccx < int(view_w) && ccy < int(console_tex.h);
    const std::size_t wc = well_open ? (std::size_t(ccy) * view_w + std::size_t(ccx)) * 4 : 0;
    const int well_rgb[3] = {well_open ? int(console_tex.rgba[wc]) : 0, well_open ? int(console_tex.rgba[wc + 1]) : 0,
                             well_open ? int(console_tex.rgba[wc + 2]) : 0};
    if (OMC_ENV_ONCE("OMC_PORTRAIT_TRACE")) trace_console_well(console_tex, at, view_w, view_h, ccx, ccy, well_open);
    if (!well_open) return;
    for (int dy = std::max(coy, at.y0); dy < std::min(int(view_h), at.y1); ++dy)
        for (int dx = std::max(0, at.x0); dx < std::min(int(view_w), at.x1); ++dx) {
            const std::size_t ci = (std::size_t(dy - coy) * view_w + std::size_t(dx)) * 4;
            const std::size_t oi = (std::size_t(dy) * view_w + std::size_t(dx)) * 4;
            const unsigned ca = console_tex.rgba[ci + 3];
            if (!ca) continue;
            int far = 0;
            for (int k = 0; k < 3; ++k) far = std::max(far, std::abs(int(console_tex.rgba[ci + k]) - well_rgb[k]));
            if (far <= 10) continue;
            for (int k = 0; k < 3; ++k) out[oi + k] = std::uint8_t((console_tex.rgba[ci + k] * ca + out[oi + k] * (255 - ca)) / 255);
        }
}

void HudView::draw_portrait(const MatchContext& ctx, HudPass& pass, const std::string& type) {
    if (render::render_quality().portraits == render::PortraitView::Off) return;
    if (!ctx.models || !ctx.store || !pass.console.authored || !pass.console.authored->portrait.ok()) return;
    const std::uint32_t view_w = pass.pen.view_w, view_h = pass.pen.view_h;
    std::vector<std::uint8_t>& out = pass.pen.out;
    const double sc = pass.scale();
    const HudAuthoredRects::R& pr = pass.console.authored->portrait;
    const MeleeModels::Portrait* const p =
        portrait_async && !pass.warming && !ctx.models->prefetch_portrait(*ctx.store, type) ? nullptr : ctx.models->portrait(*ctx.store, type);
    pass.lap.lap("ov.portrait_load");
    if (!p) return;
    HudPortrait req;
    req.unit = type;
    req.path = p->path;
    req.fov_deg = p->fov_rad * 180.0f / 3.14159265f;
    req.rect = {int(pr.x0 * sc + 0.5), int(pr.y0 * sc + 0.5), int(pr.x1 * sc + 0.5), int(pr.y1 * sc + 0.5)};
    const std::uint32_t pw = std::uint32_t(std::max(1, req.rect.w())), ph = std::uint32_t(std::max(1, req.rect.h()));
    if (portrait_renderer) {
        const std::vector<std::uint8_t> img = portrait_image(ctx, pass, *p, pw, ph);
        if (img.size() == std::size_t(pw) * ph * 4) {
            for (std::uint32_t y = 0; y < ph; ++y)
                for (std::uint32_t x = 0; x < pw; ++x) {
                    const int dx = req.rect.x0 + int(x), dy = req.rect.y0 + int(y);
                    if (dx < 0 || dy < 0 || dx >= int(view_w) || dy >= int(view_h)) continue;
                    const std::size_t si = (std::size_t(y) * pw + x) * 4, di = (std::size_t(dy) * view_w + std::size_t(dx)) * 4;
                    const unsigned a = img[si + 3];
                    if (!a) continue;
                    for (int k = 0; k < 3; ++k) out[di + k] = std::uint8_t((img[si + k] * a + out[di + k] * (255 - a)) / 255);
                    out[di + 3] = std::uint8_t(a + (out[di + 3] * (255 - a)) / 255);
                }
            req.drawn = true;
            console_over_portrait(pass, req.rect);
        }
    }
    portrait = std::move(req);
}

void HudView::draw_group_portrait(const MatchContext& ctx, HudPass& pass) {
    const std::vector<std::uint32_t>& sel = ctx.selection;
    if (!pass.unit_pane && ctx.cfg.human_player >= 0 && sel.size() > 1 && sel[0] < ctx.world.units().size() &&
        ctx.world.unit(sel[0]).alive && ctx.world.unit(sel[0]).player == ctx.cfg.human_player && !pass.banner() &&
        !OMC_ENV_ONCE("OMC_NO_GROUP_PORTRAIT"))
        draw_portrait(ctx, pass, ctx.world.unit(sel[0]).catalog_id);
    if (pass.info_off && ctx.cfg.human_player >= 0 && pass.own_single != sim::kNoTarget && !pass.banner())
        draw_portrait(ctx, pass, ctx.world.unit(pass.own_single).catalog_id);
    pass.lap.lap("ov.portrait");
}

}
