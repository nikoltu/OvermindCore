#include <cstdio>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/data/environment.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

void MissionScript::bind_unit_natives() {
    script::Vm& vm = rt_.vm();

    vm.bind_since(script::kRunVersion, "UnitGroupIssueOrder", [this](NativeCall& c) {
        const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(c.i(0));
        const OrderObj* o = rt_.vm().as<OrderObj>(c.i(1));
        if (!g || !o) return Value::of_bool(false);
        const std::vector<std::int64_t> units = g->units;
        const OrderObj order = *o;
        const bool relative = order.kind == 3 && !relative_point_old(rt_.vm());
        std::int64_t count = 0, mx = 0, my = 0;
        for (std::int64_t h : units)
            if (const sim::Unit* u = relative ? unit(h) : nullptr; u && u->alive) {
                ++count;
                mx += u->x.raw();
                my += u->y.raw();
            }
        bool all = true;
        std::vector<std::int64_t> targets;
        for (std::int64_t t : order.targets)
            if (const sim::Unit* u = unit(t); u && u->alive) targets.push_back(t);
        std::size_t turn = 0;
        for (std::int64_t h : units) {
            OrderObj own = order;
            const sim::Unit* u = unit(h);
            if (u && u->alive && !targets.empty()) own.target = targets[turn++ % targets.size()];
            if (u && u->alive && count) {
                own.x += sim::Fixed::from_raw(u->x.raw() - mx / count).to_double();
                own.y += sim::Fixed::from_raw(u->y.raw() - my / count).to_double();
            }
            all = issue_unit_order(h, own, int(c.i(2)), units.size() == 1) && all;
        }
        return Value::of_bool(all);
    });
    vm.bind_since(script::kRunVersion, "UnitSetInfoText", [this](NativeCall& c) {
        if (unit(c.i(0))) natives_.info_text[c.i(0)] = {c.s(1), c.s(2), c.s(3)};
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "VisExploreArea", [this](NativeCall& c) {
        if (!c.b(2)) {
            note_unsupported("VisExploreArea unexplore");
            return Value{};
        }
        const std::int64_t id = create_revealer(int(c.i(0)), c.i(1));
        timed_reveals_.emplace_back(id, rt_.vm().now() + script::Vm::kTicksPerSecond / 2);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PlayerSetColorIndex", [this](NativeCall& c) {
        const std::int64_t p = c.i(0), index = c.i(1);
        const std::int64_t count = cat_ ? std::int64_t(data::team_colors(*cat_).size()) : 16;
        if (p < 0 || p >= 16 || index < 0 || index >= count) return Value{};
        natives_.player_color[std::size_t(p)] = int(index);
        ++natives_.color_seq;
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "UnitSetTeamColorIndex", [this](NativeCall& c) {
        if (unit(c.i(0))) natives_.unit_color[c.i(0)] = int(c.i(1));
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "UnitSetScale", [this](NativeCall& c) {
        if (!unit(c.i(0))) return Value{};
        const std::array<double, 3> s{c.f(1) / 100.0, c.f(2) / 100.0, c.f(3) / 100.0};
        natives_.unit_scale[c.i(0)] = s;
        if (actor_message_) {
            char msg[96];
            std::snprintf(msg, sizeof msg, "SetScale %.4f %.4f %.4f", s[0], s[1], s[2]);
            actor_message_(std::uint32_t(c.i(0) - 1), std::string(), msg);
        }
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "PlayerStartLocation", [this](NativeCall& c) {
        const std::int64_t p = c.i(0);
        if (p < 0 || p >= 16) return Value{};
        double x = 0, y = 0;
        start_location(int(p), x, y);
        return Value::of_handle(rt_.make_point(x, y));
    });
}

bool MissionScript::start_location(int player, double& x, double& y) const {
    if (player < 0 || player >= 16) return false;
    const auto it = points_.find(player_start_[std::size_t(player)]);
    if (it == points_.end()) return false;
    x = it->second.x;
    y = it->second.y;
    return true;
}

}
