#include "omc/app/front_end.hpp"

#include <algorithm>
#include <cstdlib>

#include "omc/app/shell_glue_skin.hpp"
#include "omc/app/ui_repaint.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/ui/blur_sheet.hpp"

#include "front_end_internal.hpp"

namespace omc::app {

int FrontEnd::shell_touch_row(std::uint32_t view_h) const {
    const bool touch = omc::platform::touch_mode_on() && omc::platform::touch_source_present();
    return view_h ? shell::touch_list_row(omc::platform::screen_height_mm() / float(view_h), touch) : 0;
}

float FrontEnd::shell_scale_now() const {
    if (shell_v1() || router_.top() == ScreenId::Loading) return 1.0f;
    return shell::shell_scale(omc::platform::screen_height_mm(), shell::shell_scale_option(settings_));
}

float FrontEnd::shell_text_zoom() const {
    static const bool old = std::getenv("OMC_SHELL_SETTINGS_SCALE_OLD") != nullptr;
    const auto authored = host_.ui.num.find("settings/authored");
    const bool own_rows = router_.top() == ScreenId::Options && omc::platform::touch_mode_on() && (authored == host_.ui.num.end() || !authored->second);
    return own_rows && !old ? shell_scale_now() : 1.0f;
}

shell::ShellPage FrontEnd::shell_page_now(std::uint32_t view_w, std::uint32_t view_h) const {
    const bool fit = shell::touch_fit(shell_touch_row(view_h) > 0, shell::shell_scale_option(settings_)) && !shell_v1() && router_.top() != ScreenId::Loading;
    const auto authored = host_.ui.num.find("settings/authored");
    const bool own_rows = router_.top() == ScreenId::Options && (authored == host_.ui.num.end() || !authored->second);
    if (fit) return shell::touch_page(view_w, view_h, omc::platform::screen_height_mm() / float(view_h), own_rows, omc::platform::screen_cover());
    const bool whole = shell::shell_scale_option(settings_) == shell::kShellScaleAuto && !shell::page_tall_old() && !std::getenv("OMC_SHELL_SCALE");
    return shell::shell_page(view_w, view_h, whole ? 1.0f : shell_scale_now() / shell_text_zoom());
}

ui::Rect FrontEnd::replay_panel_place(std::uint32_t view_w, std::uint32_t view_h) const {
    static const bool old = std::getenv("OMC_REPLAY_PANEL_FIT_OLD") != nullptr;
    if (old || !view_h) return replay_panel_rect(view_w, view_h);
    return replay_panel_rect(view_w, view_h, float(shell_page_now(view_w, view_h).h) / float(view_h), omc::platform::screen_cover());
}

bool FrontEnd::run_shell_screen(shell::Pass pass, std::uint32_t view_w, std::uint32_t view_h, const render::InputState* in,
                                std::vector<std::uint8_t>* out, float dt_ms, std::vector<shell::Control>* controls, bool* escape) {
    host_.ui_pager.enter(int(router_.top()) * 2 + int(lobby_.custom_lobby_open));
    const shell::ShellPage page = shell_page_now(view_w, view_h);
    const float mm = view_h ? omc::platform::screen_height_mm() / float(view_h) : 0.0f;
    if (pass == shell::Pass::Input && in) {
        const bool touch = omc::platform::touch_mode_on() && omc::platform::touch_source_present();
        const render::InputState mapped = host_.ui_pager.map(host_.ui_rest.map(*in, touch), page, host_.ui, mm, touch);
        if (!page.zoomed()) {
            std::vector<shell::Control> seen;
            if (!run_shell_page(pass, view_w, view_h, nullptr, &mapped, out, dt_ms, touch ? &seen : controls, escape)) return false;
            if (touch && controls) *controls = seen;
            if (touch) host_.ui_pager.after_input(std::move(seen));
            return true;
        }
        std::vector<shell::Control> seen;
        const shell::Rect win = host_.ui_pager.window(page);
        if (!run_shell_page(pass, page.w, page.h, &win, &mapped, out, dt_ms, &seen, escape)) return false;
        if (controls) *controls = seen;
        host_.ui_pager.after_input(std::move(seen));
        if (host_.ui_pager.wants_rects(host_.ui)) {
            std::vector<shell::Control> now;
            run_shell_page(shell::Pass::Collect, page.w, page.h, &win, nullptr, nullptr, 0.0f, &now, nullptr);
            host_.ui_pager.follow(page, host_.ui, now);
        }
        return true;
    }
    if (!page.zoomed()) return run_shell_page(pass, view_w, view_h, nullptr, in, out, dt_ms, controls, escape);
    shell::Rect win = host_.ui_pager.window(page);
    if (pass != shell::Pass::Paint || !out) {
        std::vector<shell::Control> seen;
        if (!run_shell_page(pass, page.w, page.h, &win, in, out, dt_ms, &seen, escape)) return false;
        for (shell::Control& c : seen) c.rect = shell::Rect{c.rect.x0 - win.x0, c.rect.y0 - win.y0, c.rect.x1 - win.x0, c.rect.y1 - win.y0};
        if (controls) *controls = std::move(seen);
        return true;
    }
    const ui::PaintRegion part = ui::paint_region();
    const UiRepaint before = ui_repaint();
    std::vector<shell::Control> seen;
    bool done = false;
    for (int round = 0; round < 2; ++round) {
        win = host_.ui_pager.window(page);
        host_.ui_pager.load(page, *out, host_.ui_canvas);
        const shell::Rect see{std::max(0, win.x0 + std::max(part.x0, 0)), std::max(0, win.y0 + std::max(part.y0, 0)),
                              std::min(int(page.w), win.x0 + std::min(part.x1, int(view_w))), std::min(int(page.h), win.y0 + std::min(part.y1, int(view_h)))};
        std::vector<draw::ClipRect> clips;
        clips.swap(draw::clip_stack());
        ui::paint_region() = ui::PaintRegion{see.x0, see.y0, see.x1, see.y1};
        draw::clip_push(see.x0, see.y0, see.x1, see.y1);
        ui::PaintSpan& span = ui::paint_span();
        span = ui::PaintSpan{true, int(page.w)};
        const auto restore = [&]() {
            span.on = false;
            clips.swap(draw::clip_stack());
            ui::paint_region() = part;
        };
        try {
            done = run_shell_page(pass, page.w, page.h, &win, in, &host_.ui_canvas, dt_ms, &seen, escape);
        } catch (...) {
            restore();
            throw;
        }
        restore();
        if (!done || !host_.ui_pager.measured(page, host_.ui, seen, span.x0, span.x1) || round) break;
        ui_repaint() = before;
    }
    if (controls) *controls = std::move(seen);
    UiRepaint& rp = ui_repaint();
    rp.anim_x0 -= win.x0;
    rp.anim_x1 -= win.x0;
    rp.anim_y0 -= win.y0;
    rp.anim_y1 -= win.y0;
    if (done) host_.ui_pager.store(page, host_.ui_canvas, *out);
    return done;
}

bool FrontEnd::run_shell_page(shell::Pass pass, std::uint32_t view_w, std::uint32_t view_h, const shell::Rect* window, const render::InputState* in,
                              std::vector<std::uint8_t>* out, float dt_ms, std::vector<shell::Control>* controls, bool* escape) {
    if (shell_v1() || !view_w || !view_h) return false;
    if (lobby_.custom_lobby_open) {
        switch (router_.top()) {
            case ScreenId::Custom:
            case ScreenId::Loading:
            case ScreenId::InGame:
            case ScreenId::PauseMenu:
            case ScreenId::GameResult:
            case ScreenId::Score:
            case ScreenId::Options:
            case ScreenId::MapInfo:
                break;
            default: lobby_.custom_lobby_open = false;
        }
    }
    if (const bool page = router_.top() == ScreenId::Campaign; page != campaign_.page_open) {
        campaign_.page_open = page;
        if (page) campaign_.take_saved_difficulty();
    }
    const shell::ScreenFn fn = shell::screen_fn(router_.top());
    if (!fn) return false;
    const shell::Faces faces = shell_faces();
    shell::ShellCtx ctx{*this, settings_, fx_, router_};
    shell::Ui ui(pass, view_w, view_h, in, out, fx_, host_.ui, faces, dt_ms, double_click_ms_ > 0.0 ? double_click_ms_ : 500.0);
    if (window) ui.set_window(*window);
    if (pass == shell::Pass::Paint) {
        const shell::Rect seen = window ? *window : shell::Rect{0, 0, int(view_w), int(view_h)};
        ui::blur_sheet().open(int(view_w), int(view_h), {float(seen.x0), float(seen.y0), float(seen.w()), float(seen.h())});
    }
    ui.set_zoom(shell_text_zoom());
    ui.set_touch_row(shell_touch_row(window ? std::uint32_t(window->h()) : view_h));
    ui.paste = clipboard_cb_;
    if (!shell::GlueSkin::switched_off() && !RetailGlue::switched_off()) {
        if (!glue_skin_) {
            if (RetailGlue* rg = ctx.retail()) {
                auto skin = std::make_unique<shell::GlueSkin>(*rg);
                skin->set_backdrop([this](std::uint32_t w, std::uint32_t h) -> const GlueBackdrop::Frame* {
                    if (!backdrop_.renderer) return nullptr;
                    RetailGlue::Backdrop b = glue_screen_backdrop(router_.top());
                    const ScreenId top = router_.top();
                    if (top == ScreenId::VersusAI || top == ScreenId::VersusTraining || top == ScreenId::VersusTeams || top == ScreenId::VersusTournaments) {
                        const LobbyRace r = settings_.profile_race();
                        const std::string vp = versus_backdrop_path(r == LobbyRace::Terran ? "Terran" : r == LobbyRace::Zerg ? "Zerg" : r == LobbyRace::Protoss ? "Protoss" : "Random");
                        if (!vp.empty()) {
                            b = RetailGlue::Backdrop{};
                            b.found = true;
                            b.main_model = false;
                            b.cutscene = vp;
                        }
                    }
                    if (top == ScreenId::Campaign) {
                        const std::string cp = campaign_backdrop_path(campaign_.camp_view, campaign_.camp_hover, campaign_.camp_sel);
                        if (!cp.empty()) {
                            b = RetailGlue::Backdrop{};
                            b.found = true;
                            b.main_model = false;
                            b.cutscene = cp;
                        }
                    }
                    return backdrop_.frame(store_, models_, b, w, h, glue_clock_ms_);
                });
                glue_skin_ = std::move(skin);
            }
        }
        ui.set_skin(glue_skin_.get());
    }
    backdrop_.cutscene.clear();
    const bool painting = pass == shell::Pass::Paint;
    {
        render::FrameProfScope sc(painting ? "ui.screen" : "ui.screen_other");
        if (!fn(ui, ctx)) return false;
    }
    {
        render::FrameProfScope sc(painting ? "ui.chrome" : "ui.chrome_other");
        shell::chrome_front(ui, ctx);
        shell::menu_panel(ui, ctx);
        if (shell::load_failed_window(ui, recordings_.load_failure, recordings_.start_log || !recordings_.start_save.empty())) {
            recordings_.load_pending_path = recordings_.start_save;
            recordings_.start_log_wanted = recordings_.start_log.has_value();
        }
        if (shell::load_question_window(ui, recordings_.load_question)) recordings_.load_anyway = true;
    }
    {
        render::FrameProfScope sc(painting ? "ui.finish" : "ui.finish_other");
        ui::paint_span().on = false;
        ui.finish();
    }
    if (controls) *controls = ui.controls();
    if (escape) *escape = ui.escape_pending();
    return true;
}

bool FrontEnd::shell_v2_screen() { return run_shell_screen(shell::Pass::Collect, 1280, 720, nullptr, nullptr, 0.0f, nullptr, nullptr); }

std::vector<shell::Control> FrontEnd::shell_controls(std::uint32_t view_w, std::uint32_t view_h) {
    std::vector<shell::Control> cs;
    run_shell_screen(shell::Pass::Collect, view_w, view_h, nullptr, nullptr, 0.0f, &cs, nullptr);
    return cs;
}

}
