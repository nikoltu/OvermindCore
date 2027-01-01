#include "omc/campaign/screen_marks.hpp"

#include <cmath>

#include "omc/campaign/camera_steps.hpp"
#include "omc/script/state.hpp"
#include "omc/script/vm.hpp"

namespace omc::campaign {

const MessageArea* ScreenMarks::message(std::int64_t alert) const {
    const auto it = messages.find(alert);
    return it == messages.end() ? nullptr : &it->second;
}

double SceneOverlay::shown(double tick) const {
    if (end <= start || tick >= double(end)) return to;
    if (tick <= double(start)) return from;
    return from + (to - from) * (tick - double(start)) / double(end - start);
}

void SceneOverlay::turn(double part, std::int64_t now, std::int64_t ticks) {
    from = shown(double(now));
    to = part;
    start = now;
    end = now + ticks;
}

void TargetGlide::take(const CameraStep& step, double home_x, double home_y) {
    const double at_x = set ? x(step.tick) : home_x, at_y = set ? y(step.tick) : home_y;
    if (step.kind == CameraStepKind::Save) {
        kept = true;
        kept_x = at_x;
        kept_y = at_y;
        return;
    }
    const bool back = step.kind == CameraStepKind::Restore;
    if ((back && !kept) || (!back && !step.aimed && step.kind != CameraStepKind::LookAt)) return;
    from_x = at_x;
    from_y = at_y;
    to_x = back ? kept_x : step.x;
    to_y = back ? kept_y : step.y;
    start = step.tick;
    ticks = std::int64_t(std::llround(step.seconds * double(script::Vm::kTicksPerSecond)));
    slow = step.slow_part;
    set = true;
}

void TargetGlide::look(double x, double y, std::int64_t tick) {
    from_x = to_x = x;
    from_y = to_y = y;
    start = tick;
    ticks = 0;
    slow = 0.0;
    set = true;
}

double TargetGlide::part(std::int64_t tick) const { return ticks > 0 && tick < start + ticks ? glide_part(double(tick - start) / double(ticks), slow) : 1.0; }

void SceneMarks::save(script::StateWriter& w) const {
    w.i64(console_back);
    w.bits(cursor_rest);
    w.text(game_light);
    w.text(planet_light);
    for (const double v : {target.from_x, target.from_y, target.to_x, target.to_y, target.slow, target.kept_x, target.kept_y}) w.bits(v);
    w.i64(target.start);
    w.i64(target.ticks);
    w.flag(target.set);
    w.flag(target.kept);
    if (told.empty() && items.empty() && portrait_waits.empty()) return;
    w.count(told.size());
    for (const auto& [start, mark, name] : told) {
        w.i64(start);
        w.i32(mark);
        w.text(name);
    }
    if (!items.empty() || !portrait_waits.empty()) items.save(w);
    if (!portrait_waits.empty()) portrait_waits.save(w);
}

void SceneMarks::restore(script::StateReader& r) {
    console_back = r.i64();
    cursor_rest = r.bits();
    game_light = r.text();
    planet_light = r.text();
    for (double* v : {&target.from_x, &target.from_y, &target.to_x, &target.to_y, &target.slow, &target.kept_x, &target.kept_y}) *v = r.bits();
    target.start = r.i64();
    target.ticks = r.i64();
    target.set = r.flag();
    target.kept = r.flag();
    for (std::size_t n = r.at_end() ? 0 : r.count(1), k = 0; k < n && r.ok(); ++k) {
        const std::int64_t start = r.i64();
        const std::int32_t mark = r.i32();
        told.insert({start, mark, r.text()});
    }
    if (!r.at_end()) items.restore(r);
    if (!r.at_end()) portrait_waits.restore(r);
}

void ScreenMarks::save(script::StateWriter& w) const {
    w.count(messages.size());
    for (const auto& [seq, m] : messages) {
        w.i64(seq);
        w.i32(m.area);
        w.i64(m.tick);
    }
    w.count(objective_players.size());
    for (const auto& [id, players] : objective_players) {
        w.i64(id);
        w.u32(players);
    }
    w.count(lines.size());
    for (const auto& [line, seat] : lines) {
        w.i64(line);
        w.i32(seat.portrait);
        w.u32(seat.seen ? 1 : 0);
    }
    if (overlay.empty() && scene.empty()) return;
    w.text(overlay.image);
    w.bits(overlay.from);
    w.bits(overlay.to);
    w.i64(overlay.start);
    w.i64(overlay.end);
    if (!scene.empty()) scene.save(w);
}

void ScreenMarks::restore(script::StateReader& r) {
    ScreenMarks s;
    for (std::size_t n = r.count(1), k = 0; k < n && r.ok(); ++k) {
        MessageArea& m = s.messages[r.i64()];
        m.area = r.i32();
        m.tick = r.i64();
    }
    for (std::size_t n = r.count(1), k = 0; k < n && r.ok(); ++k) {
        const std::int64_t id = r.i64();
        s.objective_players[id] = r.u32();
    }
    for (std::size_t n = r.at_end() ? 0 : r.count(1), k = 0; k < n && r.ok(); ++k) {
        LineSeat& seat = s.lines[r.i64()];
        seat.portrait = r.i32();
        seat.seen = r.u32() != 0;
    }
    if (r.ok() && !r.at_end()) {
        s.overlay.image = r.text();
        s.overlay.from = r.bits();
        s.overlay.to = r.bits();
        s.overlay.start = r.i64();
        s.overlay.end = r.i64();
    }
    if (r.ok() && !r.at_end()) s.scene.restore(r);
    *this = s;
}

}
