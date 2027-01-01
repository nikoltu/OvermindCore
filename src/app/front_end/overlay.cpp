#include "omc/app/front_end.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "omc/app/player_options.hpp"
#include "omc/app/ui_repaint.hpp"
#include "omc/core/frame_prof.hpp"
#include "omc/render/menu_layers.hpp"
#include "omc/ui/blur_sheet.hpp"

#include "front_end_internal.hpp"
#include "page_kit.hpp"
#include "pages.hpp"

namespace omc::app {

using namespace front_page;

void FrontEnd::release_menu_caches() {
    static const bool keep_old = std::getenv("OMC_MENU_CACHE_RELEASE_OLD") != nullptr;
    if (retail_) {
        retail_->end_frame();
        render::frame_prof_count("ui.tmpl_entries", double(retail_->mapped_count()));
    }
    if (keep_old) return;
    const UiRepaint& rp = ui_repaint();
    host_.count_scenes(rp.scene_renders);
    const ScreenId top = router_.top();
    const bool left_menu = top == ScreenId::Loading || top == ScreenId::InGame || top == ScreenId::PauseMenu || top == ScreenId::ReplayControls;
    if (left_menu && backdrop_.worker) backdrop_.stop();
    if (host_.ui_scenes_live && (left_menu || host_.ui_no_scene_frames > 120)) {
        if (backdrop_.release) backdrop_.release();
        host_.ui_scenes_live = false;
        host_.ui_menu_left = left_menu;
        render::frame_prof_count("ui.scene_release", 1.0);
    }
    if (left_menu && !host_.ui_menu_left) {
        if (backdrop_.release) backdrop_.release();
        render::frame_prof_count("ui.ahead_drop", 1.0);
    }
    if (left_menu && !host_.ui_tmpl_left && retail_) retail_->release_mapped();
    host_.ui_tmpl_left = left_menu;
    host_.ui_menu_left = left_menu;
    if (left_menu) host_.drop_pictures();
}

std::string FrontEnd::ui_signature(std::uint32_t view_w, std::uint32_t view_h, bool pointer) const {
    std::string s;
    char buf[200];
    std::snprintf(buf, sizeof buf, "%u|%u|%d|%zu|%d|%d|%d|%d|%d|%d|%zu|%d|%.3f|%.3f|%lld|", view_w, view_h, int(router_.top()), router_.depth(), fx_.focus,
                  int(fx_.tip_due()), int(host_.ui.keyboard_mode), int(host_.ui.down), campaign_.camp_view * 1000 + campaign_.camp_hover, campaign_.camp_sel, host_.ui.caret, options_panel_,
                  pointer ? host_.ui.mouse_x : 0.0f, pointer ? host_.ui.mouse_y : 0.0f, (long long)(wall_time() / 60));
    s += buf;
    for (const std::string* p : {&host_.ui.focus, &host_.ui.pressed, &host_.ui.open_dropdown, &host_.ui.edit_field, &host_.ui.modal, &host_.ui.hot, &host_.ui.hint, &fx_.hovered, &fx_.tip_key,
                                 &backdrop_.cutscene})
        s += *p + '|';
    const shell::ShellPage page = shell_page_now(view_w, view_h);
    if (const int row = shell_touch_row(view_h)) s += std::to_string(row) + '^';
    s += std::to_string(shell_text_zoom()) + '*';
    if (page.zoomed()) s += std::to_string(page.w) + 'x' + std::to_string(page.h) + '@' + host_.ui_pager.signature();
    for (const auto& kv : host_.ui.scroll_px) s += kv.first + '=' + std::to_string(kv.second) + ';';
    for (const auto& kv : host_.ui.num) s += kv.first + '=' + std::to_string(kv.second) + ';';
    for (const auto& kv : host_.ui.str) s += kv.first + '=' + kv.second + ';';
    return s;
}

bool FrontEnd::paint_shell_part(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    UiRepaint& rp = ui_repaint();
    if (ui_repaint_old() || !view_w || !view_h || host_.ui_sig.empty() || host_.ui_full_step < 0) return false;
    const std::size_t bytes = std::size_t(view_w) * view_h * 4;
    if (host_.ui_prev.size() != bytes || router_.top() == ScreenId::Loading) return false;
    if ((long long)std::floor(glue_clock_ms_ / GlueBackdrop::kFrameStepMs) != host_.ui_full_step) return false;
    if (glue_clock_ms_ - host_.ui_input_ms < 600.0 || !fx_.settled() || !host_.ui.edit_field.empty()) return false;
    if (ui_signature(view_w, view_h) != host_.ui_sig) return false;
    OMC_PROF_SCOPE("ui.part");
    const bool had = rp.anim_any;
    const int x0 = had ? std::max(0, rp.anim_x0) : 0, y0 = had ? std::max(0, rp.anim_y0) : 0;
    const int x1 = had ? std::min(int(view_w), rp.anim_x1) : 0, y1 = had ? std::min(int(view_h), rp.anim_y1) : 0;
    std::vector<std::uint8_t>& dst = ui_repaint_verify() ? host_.ui_check : out;
    dst = host_.ui_prev;
    if (x1 > x0 && y1 > y0) {
        for (int y = y0; y < y1; ++y) std::fill(dst.begin() + std::ptrdiff_t((std::size_t(y) * view_w + std::size_t(x0)) * 4),
                                                dst.begin() + std::ptrdiff_t((std::size_t(y) * view_w + std::size_t(x1)) * 4), std::uint8_t(0));
        rp.abort = false;
        rp.bd_noted = false;
        rp.anim_any = false;
        rp.timed = false;
        bool done = false;
        {
            struct PartialScope {
                UiRepaint& rp;
                ui::PaintRegion saved;
                std::size_t clips;
                PartialScope(UiRepaint& r, int ax0, int ay0, int ax1, int ay1) : rp(r), saved(ui::paint_region()), clips(draw::clip_stack().size()) {
                    rp.partial = true;
                    ui::paint_region() = ui::PaintRegion{ax0, ay0, ax1, ay1};
                    draw::clip_push(ax0, ay0, ax1, ay1);
                }
                ~PartialScope() {
                    draw::clip_stack().resize(clips);
                    ui::paint_region() = saved;
                    rp.partial = false;
                }
                PartialScope(const PartialScope&) = delete;
                PartialScope& operator=(const PartialScope&) = delete;
            } scope(rp, x0, y0, x1, y1);
            done = run_shell_screen(shell::Pass::Paint, view_w, view_h, nullptr, &dst, 0.0f, nullptr, nullptr);
        }
        const bool inside = rp.anim_any && std::max(0, rp.anim_x0) >= x0 && std::max(0, rp.anim_y0) >= y0 && std::min(int(view_w), rp.anim_x1) <= x1 &&
                            std::min(int(view_h), rp.anim_y1) <= y1;
        if (!done || rp.abort || rp.timed || !rp.bd_noted || !inside) {
            host_.forget_frame();
            return false;
        }
        host_.copy_around(dst, view_w, view_h, x0, y0, x1, y1);
        ++rp.part_count;
        render::frame_prof_count("ui.raster_part", 1.0);
    } else {
        render::frame_prof_count("ui.raster_skip", 1.0);
    }
    if (ui_repaint_verify()) {
        rp.check_pending = true;
        return false;
    }
    host_.keep_part(out, view_w, x0, y0, x1, y1);
    return true;
}

bool CampaignFlow::picture_stays(std::chrono::steady_clock::time_point waits_since) const {
    constexpr auto kLoadingLongest = std::chrono::seconds(6);
    if (painted == Painted::Room || ModelHold::canvas_any_old()) return true;
    return painted == Painted::Loading && std::chrono::steady_clock::now() - waits_since < kLoadingLongest;
}

void FrontEnd::build_overlay(std::uint32_t view_w, std::uint32_t view_h,
                             std::vector<std::uint8_t>& out) {
    render::frame_prof_count("view.w", double(view_w));
    render::frame_prof_count("view.h", double(view_h));
    render::MenuLayers& layers = render::menu_layers();
    const ScreenId top = router_.top();
    const bool held = !load_.worker.busy() && skirmish_ && skirmish_->mission_hooks().hold.on && layers.view_w == view_w && layers.view_h == view_h;
    const bool menu = held && skirmish_->pause_menu_open() && !ModelHold::menu_old();
    if (held && !menu && (top == ScreenId::InGame || top == ScreenId::ReplayControls)) {
        const bool given = !campaign_.held_picture.empty();
        if (given) out = std::exchange(campaign_.held_picture, {});
        layers.news.stays = !given && !ModelHold::canvas_old() && campaign_.picture_stays(skirmish_->mission_hooks().hold.since);
        if (given || layers.news.stays || ModelHold::canvas_old()) return;
    }
    if (menu && campaign_.held_picture.empty()) campaign_.held_picture = out;
    if (!held) campaign_.held_picture.clear();
    layers.cursor.on = false;
    layers.canvas_covers = false;
    layers.news.picture = nullptr;
    layers.news.wanted = false;
    layers.news.stays = false;
    const bool room = (top == ScreenId::InGame || top == ScreenId::ReplayControls) && skirmish_ && !skirmish_->pause_menu_open();
    campaign_.painted = top == ScreenId::Loading ? CampaignFlow::Painted::Loading : room ? CampaignFlow::Painted::Room : CampaignFlow::Painted::Other;
    layers.view_w = view_w;
    layers.view_h = view_h;
    ui::blur_sheet().tick(glue_clock_ms_);
    if (paint_layers(view_w, view_h)) out.clear();
    else {
        build_overlay_body(view_w, view_h, out);
        if (!out.empty()) layers.news.picture = nullptr;
        paint_display_question(view_w, view_h, out);
    }
    if (top_layer_) top_layer_(view_w, view_h, out);
    OMC_PROF_SCOPE("ui.cursor");
    host_.cursor_drawn = false;
    if (!host_.wants_cursor(view_w, view_h)) return;
    const bool in_match = (router_.top() == ScreenId::InGame || router_.top() == ScreenId::ReplayControls) && skirmish_;
    const bool asks = router_.top() != ScreenId::Loading && skirmish_ && (skirmish_->pause_menu_open() || (campaign_.mission_match && campaign_.mission_match->script().question_open()));
    if (router_.top() == ScreenId::InGame && skirmish_ && (skirmish_->mission_hooks().cursor_hidden || skirmish_->mission_hooks().cursor_rest.hidden) && !asks && !campaign::native_switch("OMC_SCRIPT_CURSOR_OLD")) {
        host_.cursor_drawn = true;
        return;
    }
    std::string id = in_match ? skirmish_->cursor_id(skirmish_->cursor_state()) : std::string();
    if (in_match && !skirmish_->mission_hooks().pointer_cursor.empty() && cat_.cursor_look(skirmish_->mission_hooks().pointer_cursor)) id = skirmish_->mission_hooks().pointer_cursor;
    if (id.empty()) id = "Arrow";
    if (!layers.supported || render::menu_gpu_layers_old()) layers.news.ground(out);
    host_.paint_cursor(store_, load_.worker.busy() ? host_.arrow : cat_.cursor_look(id), layers, view_w, view_h, out);
}

void FrontEnd::paint_replay_screen(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    static const bool panel_old = std::getenv("OMC_REPLAY_PANEL_OLD") != nullptr;
    skirmish_->set_shell_cover(false, !panel_old && !RetailGlue::switched_off());
    skirmish_->build_overlay(view_w, view_h, out);
    if (!panel_old && !RetailGlue::switched_off()) {
        if (!retail_) retail_ = std::make_unique<RetailGlue>(store_);
        if (retail_->ready()) {
            const bool seek_old = MeleeGame::replay_seek_old();
            const long long tick = seek_old ? static_cast<long long>(skirmish_->world().tick()) : recordings_.replay_bar.shown_tick(replay_bar_view()), total = static_cast<long long>(skirmish_->replay_total_ticks());
            const long long secs = tick / sim::World::kTicksPerSecond;
            const std::string clock = std::to_string(secs / 60) + (secs % 60 < 10 ? ":0" : ":") + std::to_string(secs % 60);
            const Race watched = race_of(std::size_t(!seek_old && skirmish_->replay_view() >= 0 ? skirmish_->replay_view() : own_seat()));
            const RetailGlue::SkinScope skin(*retail_, watched == Race::Protoss ? "Prot" : (watched == Race::Zerg ? "Zerg" : "Terr"));
            const MenuFrameTarget target{out, view_w, view_h};
            if (paint_replay_panel(*retail_, target, total > 0 ? float(double(tick) / double(total)) : 0.0f, clock,
                                   replay_complete() ? replay_complete_text() : std::string(), skirmish_->paused(),
                                   replay_panel_place(view_w, view_h), !seek_old && !ReplayBar::own_row_old() && !omc::platform::touch_mode_on(), replay_complete())) {
                if (!seek_old) paint_replay_bar(view_w, view_h, out, true);
                return;
            }
        }
    }
    if (!MeleeGame::replay_seek_old()) paint_replay_bar(view_w, view_h, out, false);
    Board b{out, view_w, view_h};
    host_.dress(b);
    const std::string cap = "REPLAY  " + recordings_.replay_name + "  " + std::to_string(skirmish_->world().tick()) + " / " +
                            std::to_string(skirmish_->replay_total_ticks()) +
                            (replay_complete() ? "   " + replay_complete_text() : std::string()) + "   Esc leaves";
    text_at(b, b.s(theme::kScreenPad), b.s(theme::kPagePad), cap, theme::kTypeScreenTitle, theme::kTextHi);
}

bool FrontEnd::canvas_alone(std::uint32_t view_w, std::uint32_t view_h) const {
    if (!campaign_.held_picture.empty() || !render::menu_layers().news.taken || KeptPaint::canvas_old() || ui::layout_blur_on() || !view_w || !view_h || !skirmish_ || skirmish_->replay_active()) return false;
    const HudMenuUi& menu = skirmish_->hud_ui().menu;
    if (menu.help_open || menu.social_open || menu.chat_panel_open || menu.message_log_open) return false;
    if (!fx_.toasts().empty() || lobby_.net_match || lobby_.countdown_ms > 0.0f) return false;
    if (omc::platform::display_control().trial_left_ms(omc::platform::display_clock_ms()) > 0) return false;
    if (!campaign_.mission_match) return true;
    const campaign::MissionScript& script = campaign_.mission_match->script();
    return !script.credits_shown() && !script.ending_film_shown();
}

bool FrontEnd::over_standing(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, const std::function<void()>& under, const KeptPaint::Draw& draw) {
    constexpr double kLookAgainMs = 250.0;
    std::uint64_t key = canvas_alone(view_w, view_h) && !open_layers().is_open(ScreenLayer::Window) ? skirmish_->standing_hud(view_w, view_h) : 0;
    if (!key) return false;
    if (!campaign::native_switch("OMC_SUBTITLE_LATE_OLD") && player_options().subtitles) key ^= 0x9e3779b97f4a7c15ull;
    const bool same = key == under_key_ && over_match_.holds(view_w, view_h) && glue_clock_ms_ >= under_ms_ && glue_clock_ms_ - under_ms_ < kLookAgainMs;
    if (!same) {
        under();
        under_key_ = key;
        under_ms_ = glue_clock_ms_;
    }
    render::CanvasNews& news = render::menu_layers().news;
    news.wanted = true;
    over_match_.run_over(out, view_w, view_h, draw, same);
    news.wanted = false;
    return true;
}

void FrontEnd::paint_match_screen(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    ui::blur_sheet().open(int(view_w), int(view_h), {0.0f, 0.0f, float(view_w), float(view_h)});
    const bool held = !campaign_.held_picture.empty();
    if (!held && story_window_alone(view_w, view_h, out)) return;
    const bool menu_last = !open_layers().hears(ScreenLayer::Film) && !menu_under_old() && view_w && view_h;
    const auto under = [&] {
        if (held) {
            out = campaign_.held_picture;
            return;
        }
        skirmish_->set_shell_cover(menu_last, false);
        skirmish_->build_overlay(view_w, view_h, out);
        story_paint(view_w, view_h, out);
        ending_paint(view_w, view_h, out);
        skirmish_->set_shell_cover(false, false);
    };
    if (menu_last && skirmish_->pause_menu_open() &&
        over_standing(view_w, view_h, out, under, [&](std::vector<std::uint8_t>& to) { skirmish_->menu_layers_draw(view_w, view_h, to); }))
        return;
    over_match_.forget();
    under_key_ = 0;
    under();
    if (menu_last || held) {
        skirmish_->menu_layers_draw(view_w, view_h, out);
    }
    if (!fx_.toasts().empty() && view_w && view_h && out.size() == std::size_t(view_w) * view_h * 4) {
        Board b{out, view_w, view_h};
        host_.dress(b);
        draw_toasts(b, fx_.toasts());
    }
    net_window_paint(view_w, view_h, out);
    if (lobby_.countdown_ms > 0.0f) paint_match_countdown(view_w, view_h, out);
}

void FrontEnd::keep_shell_frame(bool shell_done, ScreenId screen, std::uint32_t view_w, std::uint32_t view_h, const std::vector<std::uint8_t>& out) {
    UiRepaint& rp = ui_repaint();
    if (rp.check_pending) {
        rp.check_pending = false;
        ++rp.verify_frames;
        rp.verify_px += host_.check_misses(out);
    }
    if (shell_done && !ui_repaint_old() && screen != ScreenId::Loading) {
        OMC_PROF_SCOPE("ui.keep");
        ++rp.full_count;
        render::frame_prof_count("ui.raster_full", 1.0);
        rp.keep_backdrop();
        host_.ui_prev = out;
        host_.ui_sig = ui_signature(view_w, view_h);
        host_.ui_full_step = rp.bd_noted && !rp.timed ? (long long)std::floor(glue_clock_ms_ / GlueBackdrop::kFrameStepMs) : -1;
    } else {
        host_.forget_frame();
    }
}

bool FrontEnd::paint_shell_screen(ScreenId screen, std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out) {
    if ((settings_over_match() || result_over_match()) && view_w && view_h && skirmish_) {
        static const bool menu_under_old = std::getenv("OMC_OPTIONS_MENU_UNDER_OLD") != nullptr;
        const auto under = [&] {
            skirmish_->set_shell_cover(!menu_under_old, false);
            const bool held = !campaign_.held_picture.empty();
            if (held) out = campaign_.held_picture;
            else skirmish_->build_overlay(view_w, view_h, out);
            out.resize(std::size_t(view_w) * view_h * 4, 0);
            if (!held && settings_over_match() && skirmish_->pause_menu_open() && !app::menu_under_old()) {
                story_paint(view_w, view_h, out);
                ending_paint(view_w, view_h, out);
            }
        };
        bool done = false;
        const auto page = [&](std::vector<std::uint8_t>& to) { done = run_shell_screen(shell::Pass::Paint, view_w, view_h, nullptr, &to, 0.0f, nullptr, nullptr); };
        if (!over_standing(view_w, view_h, out, under, page)) {
            under_key_ = 0;
            under();
            over_match_.run(out, view_w, view_h, page);
        }
        if (done) return true;
    } else {
        over_match_.forget();
    }
    if (paint_shell_part(view_w, view_h, out)) return true;
    {
        OMC_PROF_SCOPE("ui.clear");
        out.assign(std::size_t(view_w) * view_h * 4, 0);
    }
    if (!view_w || !view_h) return true;
    UiRepaint& rp = ui_repaint();
    rp.partial = false;
    rp.abort = false;
    rp.bd_noted = false;
    rp.anim_any = false;
    rp.timed = false;
    const bool shell_done = run_shell_screen(shell::Pass::Paint, view_w, view_h, nullptr, &out, 0.0f, nullptr, nullptr);
    keep_shell_frame(shell_done, screen, view_w, view_h, out);
    return shell_done;
}

void FrontEnd::build_overlay_body(std::uint32_t view_w, std::uint32_t view_h,
                                  std::vector<std::uint8_t>& out) {
    ensure_overlay_font();
    const ScreenId screen = router_.top();
    if (screen == ScreenId::ReplayControls && skirmish_) return paint_replay_screen(view_w, view_h, out);
    if ((screen == ScreenId::InGame || screen == ScreenId::PauseMenu) && skirmish_) return paint_match_screen(view_w, view_h, out);
    if (paint_shell_screen(screen, view_w, view_h, out)) return;
    Board b{out, view_w, view_h};
    host_.dress(b);
    paint_board(screen, b);
}

}
