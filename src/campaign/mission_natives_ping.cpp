#include <algorithm>
#include <cmath>

#include "omc/campaign/mission_script.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

std::uint8_t colour_byte(std::int64_t packed, int shift) {
    const double pct = double((packed >> shift) & 0x3FFF) / 100.0;
    return std::uint8_t(std::clamp(std::lround(pct * 2.55), 0L, 255L));
}

}

void MissionScript::bind_ping_natives() {
    script::Vm& vm = rt_.vm();
    auto ticks = [](double seconds) {
        return seconds <= 0 ? std::int64_t(0) : std::int64_t(std::ceil(seconds * script::Vm::kTicksPerSecond));
    };
    auto point_of = [this](std::int64_t h, sim::Fixed& x, sim::Fixed& y) {
        const script::PointObj* p = rt_.vm().as<script::PointObj>(h);
        if (!p) return false;
        x = sim::Fixed::from_double(p->x);
        y = sim::Fixed::from_double(p->y);
        return true;
    };

    vm.bind_since(script::kRunVersion, "PingCreate", [this, ticks, point_of](NativeCall& c) {
        const script::PlayerGroupObj* g = rt_.vm().as<script::PlayerGroupObj>(c.i(0));
        sim::Fixed x{}, y{};
        point_of(c.i(2), x, y);
        const std::int64_t id = pings_.create(g ? g->players : std::vector<int>{}, c.s(1), x, y, rt_.vm().now(), ticks(c.f(4)));
        const std::int64_t col = c.i(3);
        if (col > 0) pings_.set_colour(id, colour_byte(col, 42), colour_byte(col, 28), colour_byte(col, 14));
        return Value::of_int(id);
    });
    vm.bind_since(script::kRunVersion, "PingLastCreated", [this](NativeCall&) { return Value::of_int(pings_.last_created()); });
    vm.bind_since(script::kRunVersion, "PingDestroy", [this](NativeCall& c) {
        pings_.destroy(c.i(0));
        natives_.ping_tooltips.erase(c.i(0));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PingDestroyAll", [this](NativeCall&) {
        std::vector<std::int64_t> ids;
        for (const auto& [id, p] : pings_.all()) ids.push_back(id);
        for (std::int64_t id : ids) pings_.destroy(id);
        natives_.ping_tooltips.clear();
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PingSetScale", [this](NativeCall& c) {
        pings_.set_scale(c.i(0), sim::Fixed::from_double(c.f(1)));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PingGetScale", [this](NativeCall& c) {
        const MissionPing* p = pings_.find(c.i(0));
        return Value::of_fixed(p ? p->scale.to_double() : 1.0);
    });
    vm.bind_since(script::kRunVersion, "PingSetColor", [this](NativeCall& c) {
        const std::int64_t col = c.i(1);
        pings_.set_colour(c.i(0), colour_byte(col, 42), colour_byte(col, 28), colour_byte(col, 14));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PingSetPosition", [this, point_of](NativeCall& c) {
        sim::Fixed x{}, y{};
        if (point_of(c.i(1), x, y)) pings_.move(c.i(0), x, y);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PingSetVisible", [this](NativeCall& c) {
        pings_.set_visible(c.i(0), c.b(1));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PingSetUnit", [this](NativeCall& c) {
        pings_.follow(c.i(0), c.i(1), world_);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PingSetTooltip", [this](NativeCall& c) {
        if (pings_.find(c.i(0))) natives_.ping_tooltips[c.i(0)] = c.s(1);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PingSetDuration", [this, ticks](NativeCall& c) {
        if (MissionPing* p = pings_.get(c.i(0))) {
            const std::int64_t n = ticks(c.f(1));
            p->end_tick = n > 0 ? rt_.vm().now() + n : 0;
        }
        return Value{};
    });

    auto alert = [this, point_of](NativeCall& c) {
        ScriptAlert a;
        a.seq = ++natives_.alert_seq;
        a.alert = c.s(0);
        a.player = int(c.i(1));
        a.message = c.s(2);
        if (c.argc > 4) {
            const script::Program& prog = rt_.vm().program();
            const std::vector<int>& params = prog.natives[std::size_t(c.native)].params;
            if (params.size() > 4 && prog.type(params[4]).name == "unit") {
                if (const sim::Unit* u = unit(c.i(4))) {
                    a.has_point = true;
                    a.x = u->x.to_double();
                    a.y = u->y.to_double();
                }
            } else {
                sim::Fixed x{}, y{};
                if (point_of(c.i(4), x, y)) {
                    a.has_point = true;
                    a.x = x.to_double();
                    a.y = y.to_double();
                }
            }
        }
        rt_.log("alert", a.alert + " p" + std::to_string(a.player) + " " + a.message);
        natives_.alerts.push_back(std::move(a));
        if (natives_.alerts.size() > 64) natives_.alerts.erase(natives_.alerts.begin());
        return Value{};
    };
    vm.bind_since(script::kRunVersion, "UIAlert", alert);
    vm.bind_since(script::kRunVersion, "UIAlertPoint", alert);
    vm.bind_since(script::kRunVersion, "UIAlertUnit", alert);
    vm.bind_since(script::kRunVersion, "UIAlertClear", [this](NativeCall& c) {
        const std::int64_t p = c.i(0);
        if (p > 16) {
            rt_.vm().note_error("UIAlertClear: invalid player " + std::to_string(p));
            return Value{};
        }
        for (ScriptAlert& a : natives_.alerts)
            if (p == 16 || a.player == p) a.cleared = true;
        return Value{};
    });
}

}
