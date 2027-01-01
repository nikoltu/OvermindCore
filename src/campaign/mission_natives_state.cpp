#include "omc/campaign/mission_natives_state.hpp"

namespace omc::campaign {

static constexpr int kWatchShift = 24;

void NativeState::save(script::StateWriter& w) const {
    w.count(ping_tooltips.size());
    for (const auto& [id, t] : ping_tooltips) {
        w.i64(id);
        w.text(t);
    }
    w.count(alerts.size());
    for (const ScriptAlert& a : alerts) {
        w.i64(a.seq);
        w.i32(a.player);
        w.text(a.alert);
        w.text(a.message);
        w.flag(a.has_point);
        w.bits(a.x);
        w.bits(a.y);
        w.flag(a.cleared);
    }
    w.i64(alert_seq);
    w.count(info_text.size());
    for (const auto& [h, t] : info_text) {
        w.i64(h);
        w.text(t.info);
        w.text(t.tip);
        w.text(t.subtip);
    }
    for (int c : player_color) w.i32(c);
    w.u32(color_seq);
    w.count(unit_color.size());
    for (const auto& [h, c] : unit_color) {
        w.i64(h);
        w.i32(c);
    }
    w.count(unit_scale.size());
    for (const auto& [h, s] : unit_scale) {
        w.i64(h);
        for (double v : s) w.bits(v);
    }
    w.count(camera_locked.size());
    for (int p : camera_locked) w.i32(p);
    w.count(camera_values.size());
    for (const auto& [k, v] : camera_values) {
        w.i32(k.first);
        w.i32(k.second);
        w.bits(v);
    }
    w.count(channels.size());
    for (const auto& [k, v] : channels) {
        w.i32(k.first);
        w.i32(k.second);
        w.bits(v.from);
        w.bits(v.to);
        w.i64(v.start);
        w.i64(v.end);
    }
    w.count(sound_volume.size());
    for (const auto& [h, v] : sound_volume) {
        w.i64(h);
        w.bits(v);
    }
    w.count(sounds_stopped.size());
    for (std::int64_t h : sounds_stopped) w.i64(h);
    w.count(expression_tokens.size());
    for (const auto& [k, v] : expression_tokens) {
        w.text(k.first);
        w.text(k.second);
        w.text(v);
    }
    w.count(script_controlled.size());
    for (std::int64_t h : script_controlled) w.i64(h);
    w.count(suicide.size());
    for (std::int64_t h : suicide) w.i64(h);
    w.flag(ai_time_paused);
    w.flag(watching);
    w.count(watch.size());
    for (const UnitWatch& u : watch) {
        w.flag(u.idle);
        w.flag(u.constructing);
        w.flag(u.alive);
        w.i32((u.cast_ability + 1) + ((std::int32_t(u.unloading) * 2 + std::int32_t(u.aloft)) << kWatchShift));
        w.flag(u.cast_done);
    }
    w.count(attacks.size());
    for (const auto& [id, a] : attacks) {
        w.u32(id);
        w.u32(a.target);
        w.i64(a.tick);
    }
    w.count(queued.size());
    for (const auto& [k, v] : queued) {
        w.u32(k.first);
        w.text(k.second);
        w.i32(v);
    }
    w.count(props.size());
    for (const auto& [k, v] : props) {
        w.i32(k.first);
        w.i32(k.second);
        w.i64(v);
    }
    if (has_more()) save_more(w);
}

bool NativeState::has_more() const {
    return !camera_bounds.empty() || !region_units.empty() || time_paused_at >= 0 || time_paused != 0 || seed_locked || speed_minimum != 0 ||
           !muted_channels.empty() || !stages.empty() || targeting || !forms.empty() || !warps.empty() || !computer_forms.state().empty() || refs.kept();
}

void NativeState::save_more(script::StateWriter& w) const {
    w.count(camera_bounds.size());
    for (const auto& [p, b] : camera_bounds) {
        w.i32(p);
        for (float v : {b.x0, b.y0, b.x1, b.y1}) w.bits(v);
        w.flag(b.minimap);
    }
    w.count(region_units.size());
    for (const auto& [h, a] : region_units) {
        w.i64(h);
        w.i64(a.unit);
        w.bits(a.x);
        w.bits(a.y);
    }
    w.i64(time_paused_at);
    w.i64(time_paused);
    w.flag(seed_locked);
    w.i32(speed_minimum);
    w.count(muted_channels.size());
    for (const auto& [p, channel] : muted_channels) {
        w.i32(p);
        w.i32(channel);
    }
    const bool own_forms = !computer_forms.state().empty() || refs.kept();
    if (stages.empty() && !targeting && forms.empty() && warps.empty() && !own_forms) return;
    w.count(stages.size());
    for (const auto& [id, s] : stages) {
        w.u32(id);
        w.i32(s.waiting);
        w.i32(s.running);
        w.flag(s.walked);
        w.flag(s.channel);
    }
    if (!targeting && forms.empty() && warps.empty() && !own_forms) return;
    w.count(targets.size());
    for (const auto& [id, target] : targets) {
        w.u32(id);
        w.u32(target);
    }
    if (forms.empty() && warps.empty() && !own_forms) return;
    w.flag(targeting);
    w.count(forms.size());
    for (const auto& [id, name] : forms) {
        w.u32(id);
        w.text(name);
    }
    if (warps.empty() && !own_forms) return;
    w.count(warps.size());
    for (const auto& [id, gate] : warps) {
        w.u32(id);
        w.u32(gate);
    }
    if (!own_forms) return;
    for (const std::set<std::uint32_t>* ids : {&computer_forms.state().given, &computer_forms.state().told, &computer_forms.state().depots}) {
        w.count(ids->size());
        for (const std::uint32_t id : *ids) w.u32(id);
    }
    w.count(computer_forms.state().home.size());
    for (const auto& [id, type] : computer_forms.state().home) {
        w.u32(id);
        w.text(type);
    }
    if (refs.kept()) refs.save(w);
}

void NativeState::restore_more(script::StateReader& r) {
    std::size_t n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        CameraBounds& b = camera_bounds[r.i32()];
        for (float* v : {&b.x0, &b.y0, &b.x1, &b.y1}) *v = float(r.bits());
        b.minimap = r.flag();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        RegionUnit& a = region_units[r.i64()];
        a.unit = r.i64();
        a.x = r.bits();
        a.y = r.bits();
    }
    time_paused_at = r.i64();
    time_paused = r.i64();
    seed_locked = r.flag();
    speed_minimum = r.i32();
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const int p = r.i32(), channel = r.i32();
        muted_channels.insert({p, channel});
    }
    if (!r.ok() || r.at_end()) return;
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        StageWatch& s = stages[r.u32()];
        s.waiting = r.i32();
        s.running = r.i32();
        s.walked = r.flag();
        s.channel = r.flag();
    }
    targeting = r.ok() && !r.at_end();
    if (!targeting) return;
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::uint32_t id = r.u32();
        targets[id] = r.u32();
    }
    if (!r.ok() || r.at_end()) return;
    targeting = r.flag();
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::uint32_t id = r.u32();
        forms[id] = r.text();
    }
    if (!r.ok() || r.at_end()) return;
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::uint32_t id = r.u32();
        warps[id] = r.u32();
    }
    if (!r.ok() || r.at_end()) return;
    for (std::set<std::uint32_t>* ids : {&computer_forms.state().given, &computer_forms.state().told, &computer_forms.state().depots}) {
        n = r.count(1);
        for (std::size_t i = 0; i < n && r.ok(); ++i) ids->insert(r.u32());
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::uint32_t id = r.u32();
        computer_forms.state().home[id] = r.text();
    }
    if (r.ok() && !r.at_end()) refs.restore(r);
}

bool NativeState::restore(script::StateReader& r) {
    NativeState s;
    std::size_t n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::int64_t id = r.i64();
        s.ping_tooltips[id] = r.text();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        ScriptAlert a;
        a.seq = r.i64();
        a.player = r.i32();
        a.alert = r.text();
        a.message = r.text();
        a.has_point = r.flag();
        a.x = r.bits();
        a.y = r.bits();
        a.cleared = r.flag();
        s.alerts.push_back(std::move(a));
    }
    s.alert_seq = r.i64();
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::int64_t h = r.i64();
        UnitInfoText& t = s.info_text[h];
        t.info = r.text();
        t.tip = r.text();
        t.subtip = r.text();
    }
    for (int& c : s.player_color) c = r.i32();
    s.color_seq = r.u32();
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::int64_t h = r.i64();
        s.unit_color[h] = r.i32();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::int64_t h = r.i64();
        for (double& v : s.unit_scale[h]) v = r.bits();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) s.camera_locked.insert(r.i32());
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const int a = r.i32(), b = r.i32();
        s.camera_values[{a, b}] = r.bits();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const int a = r.i32(), b = r.i32();
        ChannelVolume& v = s.channels[{a, b}];
        v.from = r.bits();
        v.to = r.bits();
        v.start = r.i64();
        v.end = r.i64();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::int64_t h = r.i64();
        s.sound_volume[h] = r.bits();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) s.sounds_stopped.insert(r.i64());
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        std::string a = r.text(), b = r.text();
        s.expression_tokens[{a, b}] = r.text();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) s.script_controlled.insert(r.i64());
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) s.suicide.insert(r.i64());
    s.ai_time_paused = r.flag();
    s.watching = r.flag();
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        UnitWatch& u = s.watch.emplace_back();
        u.idle = r.flag();
        u.constructing = r.flag();
        u.alive = r.flag();
        const std::int32_t packed = r.i32();
        u.cast_ability = packed < 0 ? packed : (packed & ((1 << kWatchShift) - 1)) - 1;
        u.aloft = packed > 0 && ((packed >> kWatchShift) & 1) != 0;
        u.unloading = std::uint8_t(packed > 0 ? packed >> (kWatchShift + 1) : 0);
        u.cast_done = r.flag();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::uint32_t id = r.u32();
        AttackSeen& a = s.attacks[id];
        a.target = r.u32();
        a.tick = r.i64();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const std::uint32_t id = r.u32();
        std::string t = r.text();
        s.queued[{id, t}] = r.i32();
    }
    n = r.count(1);
    for (std::size_t i = 0; i < n && r.ok(); ++i) {
        const int a = r.i32(), b = r.i32();
        s.props[{a, b}] = r.i64();
    }
    if (r.ok() && !r.at_end()) s.restore_more(r);
    if (!r.ok()) return false;
    *this = std::move(s);
    return true;
}

}
