#include <algorithm>
#include <utility>

#include "omc/app/front_end.hpp"
#include "omc/app/replay_bar.hpp"
#include "omc/platform/screen_size.hpp"
#include "omc/platform/touch_input.hpp"

namespace omc::app {

ReplayBarView FrontEnd::replay_bar_view() {
    ReplayBarView v;
    const sim::World& w = skirmish_->world();
    v.tick = w.tick();
    v.total = skirmish_->replay_total_ticks();
    v.per_second = sim::World::kTicksPerSecond;
    v.view = skirmish_->replay_view();
    v.target = skirmish_->replay_seek_target();
    v.progress = skirmish_->replay_seek_progress();
    v.paused = skirmish_->paused();
    v.complete = replay_complete();
    v.bars = skirmish_->status_bar_mode() == render::UnitOverlay::StatusBarOptions::Mode::Always;
    shell::ShellCtx ctx{*this, settings_, fx_, router_};
    for (std::size_t p = 0; p < lobby_.slots.size(); ++p) {
        if (lobby_.slots[p].controller == MeleeSlot::Controller::Closed) continue;
        const int seat = int(p);
        ReplaySeatRow r;
        r.seat = seat;
        r.name = seat_name(seat);
        if (r.name == "A.I.") r.name += " " + std::to_string(p + 1);
        const sim::Player& bank = w.player(seat);
        r.minerals = int(bank.minerals);
        r.gas = int(bank.gas);
        r.supply_used = int(w.supply_used(seat).to_double() + 0.5);
        r.supply_max = int(std::min(w.supply_max(seat), w.supply_ceiling(seat)).to_double());
        const sim::PlayerScore& s = skirmish_->score().player(seat);
        r.made = s.units_produced;
        r.lost = s.units_lost;
        theme::Rgb c{255, 255, 255};
        if (ctx.player_color(seat, c)) r.color[0] = c.r, r.color[1] = c.g, r.color[2] = c.b;
        v.seats.push_back(std::move(r));
    }
    return v;
}

ReplayBarPlaces FrontEnd::replay_bar_places(std::uint32_t w, std::uint32_t h, const ReplayBarView& v) const {
    const int finger = omc::platform::touch_mode_on() ? omc::platform::finger_px(float(h)) : 0;
    return recordings_.replay_bar.places(w, h, replay_panel_place(w, h), finger, omc::platform::screen_cover(), v);
}

void FrontEnd::replay_input(render::InputState& in, bool pressed) {
    if (recordings_.replay_again.tick >= 0) {
        const ReplayAgain again = std::exchange(recordings_.replay_again, ReplayAgain{});
        if (again.speed >= 0) skirmish_->set_speed(static_cast<GameClock::Speed>(again.speed));
        if (skirmish_->paused() != again.paused) skirmish_->toggle_pause();
        skirmish_->set_replay_view(again.view);
        skirmish_->replay_seek(again.tick);
    }
    if (const int tick = skirmish_->take_replay_reload(); tick >= 0) {
        watch_again(tick);
        return;
    }
    if (skirmish_->pause_menu_open() || !in.view_w || !in.view_h) return;
    const bool was_busy = recordings_.replay_bar.busy();
    const ReplayBarView v = replay_bar_view();
    const ReplayBarCommand c = recordings_.replay_bar.input(in, pressed, replay_bar_places(in.view_w, in.view_h, v), v);
    skirmish_->hold_touch(was_busy || recordings_.replay_bar.busy());
    const int speed = int(skirmish_->speed());
    switch (c.act) {
        case ReplayAct::Pause: skirmish_->toggle_pause(); break;
        case ReplayAct::Slower:
            if (speed > int(GameClock::Speed::Slower)) skirmish_->request_speed(static_cast<GameClock::Speed>(speed - 1));
            break;
        case ReplayAct::Faster:
            if (speed < int(GameClock::Speed::Faster)) skirmish_->request_speed(static_cast<GameClock::Speed>(speed + 1));
            break;
        case ReplayAct::Restart: skirmish_->replay_seek(0); break;
        case ReplayAct::Seek: skirmish_->replay_seek(c.value); break;
        case ReplayAct::View: skirmish_->set_replay_view(c.value); break;
        case ReplayAct::Bars:
            skirmish_->set_status_bar_mode(v.bars ? render::UnitOverlay::StatusBarOptions::Mode::Normal : render::UnitOverlay::StatusBarOptions::Mode::Always);
            break;
        default: break;
    }
    if (const int tick = skirmish_->take_replay_reload(); tick >= 0) watch_again(tick);
}

void FrontEnd::watch_again(int tick) {
    const ReplayAgain again{tick, skirmish_->replay_view(), int(skirmish_->speed()), skirmish_->paused()};
    OrderLog log = skirmish_->replay_source();
    const std::string name = recordings_.replay_name, path = recordings_.replay_path;
    release_match();
    std::string why;
    if (!prepare_watch(std::move(log), name, why)) {
        fx_.toast(why, true);
        if (!router_.follow("Leave replay")) router_.replace(ScreenId::GlueRoot);
        return;
    }
    recordings_.replay_path = path;
    recordings_.replay_again = again;
    router_.replace(ScreenId::Loading);
}

void FrontEnd::paint_replay_bar(std::uint32_t view_w, std::uint32_t view_h, std::vector<std::uint8_t>& out, bool bar_drawn) {
    if (skirmish_->pause_menu_open()) return;
    const ReplayBarView v = replay_bar_view();
    recordings_.replay_bar.paint(retail_ && retail_->ready() ? retail_.get() : nullptr, {out, view_w, view_h}, replay_bar_places(view_w, view_h, v), v, bar_drawn);
}

}
