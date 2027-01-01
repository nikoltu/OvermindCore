#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

constexpr double kFitLookStartSeconds = 0.5;
constexpr double kFitLookStopSeconds = 0.5;
constexpr double kLookMostSeconds = 60.0;

std::int64_t look_ticks(double seconds) {
    return std::int64_t(std::lround(std::clamp(seconds, 0.0, kLookMostSeconds) * script::Vm::kTicksPerSecond));
}

}

void MissionScript::bind_room(const char* name, script::NativeFn fn) {
    room_natives_[name] = fn;
    if (room_rules_) rt_.vm().bind_since(script::kRunVersion, name, std::move(fn));
}

void MissionScript::set_room_rules(bool on) {
    if (on == room_rules_) return;
    room_rules_ = on;
    for (const auto& [name, fn] : room_natives_) rt_.vm().bind_since(script::kRunVersion, name, on ? fn : script::NativeFn{});
}

std::vector<MissionScript::LookPart> MissionScript::look_parts(const std::string& name) const {
    std::vector<LookPart> parts;
    if (cat_) {
        for (const std::string& id : cat_->ids("CActorLookAt")) {
            const std::string own = cat_->scalar("CActorLookAt", id, "Type").value_or("");
            for (const core::XmlNode& n : cat_->resolved("CActorLookAt", id)) {
                if (n.name != "Types") continue;
                const std::string type = n.attr_or("Id", "");
                if (type != name && !(id == name && type == own)) continue;
                LookPart part;
                bool stop = false;
                const std::size_t first = parts.size();
                for (const core::XmlNode& c : n.children) {
                    if (c.name == "Start") {
                        part.group = c.attr_or("Group", "");
                        part.weight = std::atof(c.attr_or("Weight", "1").c_str());
                        part.start_ticks = look_ticks(std::atof(c.attr_or("Time", "0").c_str()) / 1000.0);
                        const auto same = [&part](const LookPart& p) { return p.group == part.group; };
                        if (!part.group.empty() && std::none_of(parts.begin(), parts.end(), same)) parts.push_back(part);
                    } else if (c.name == "Stop") {
                        stop = true;
                        part.stop_ticks = look_ticks(std::atof(c.attr_or("Time", "0").c_str()) / 1000.0);
                    }
                }
                for (std::size_t k = first; k < parts.size(); ++k)
                    parts[k].stop_ticks = stop ? part.stop_ticks : look_ticks(kFitLookStopSeconds);
            }
        }
    }
    if (parts.empty()) parts.push_back({name, 1.0, look_ticks(kFitLookStartSeconds), look_ticks(kFitLookStopSeconds)});
    return parts;
}

bool MissionScript::look_target(std::int64_t actor, LookTarget& out) {
    const ActorObj* a = rt_.vm().as<ActorObj>(actor);
    if (!a) return false;
    if (a->unit > 0) {
        if (!unit(a->unit)) return false;
        out.kind = LookKind::Unit;
        out.id = a->unit;
        return true;
    }
    if (a->point != 0) {
        out.kind = LookKind::Model;
        out.id = std::int64_t(a->point);
        return true;
    }
    const auto stands = natives_.refs.places.find(a->created ? loose_host(a->created) : 0);
    if (stands != natives_.refs.places.end()) {
        out.kind = LookKind::Place;
        out.x = stands->second[0];
        out.y = stands->second[1];
        out.z = stands->second[2] + (height_ ? height_(out.x, out.y) : 0.0);
        return true;
    }
    const auto at = doodad_pos_.find(a->doodad);
    if (a->doodad == 0 || at == doodad_pos_.end()) return false;
    out.kind = LookKind::Place;
    out.x = at->second[0];
    out.y = at->second[1];
    out.z = height_ ? height_(out.x, out.y) : 0.0;
    return true;
}

void MissionScript::start_look(std::int64_t unit, const std::string& name, const LookPart& part, const LookTarget& target) {
    const std::int64_t now = rt_.vm().now();
    const auto same = [&](const ActorLook& l) { return l.unit == unit && l.group == part.group; };
    auto it = std::find_if(room_.looks.begin(), room_.looks.end(), same);
    if (it == room_.looks.end()) {
        room_.looks.emplace_back();
        it = room_.looks.end() - 1;
        it->unit = unit;
        it->group = part.group;
    }
    it->name = name;
    it->weight = part.weight;
    it->stop_ticks = part.stop_ticks;
    it->fade(part.weight > 0.0 ? 1.0 : 0.0, now, part.start_ticks);
    it->turn(target, now, part.start_ticks);
}

void MissionScript::bind_look_natives() {
    if (native_switch("OMC_ACTOR_LOOKS_OLD")) return;
    const auto start = [this](std::int64_t actor, const std::string& name, std::int64_t at, double weight, double seconds) {
        ++wstats_.actor_calls;
        const std::int64_t owner = actor_unit(actor);
        LookTarget target;
        if (!unit(owner) || name.empty() || !look_target(at, target)) {
            rt_.log("look_unresolved", name + (unit(owner) ? " of " + unit_type(owner) + ", the thing to look at is unknown" : std::string(", the one who looks has no unit")));
            return Value{};
        }
        for (LookPart part : look_parts(name)) {
            if (weight >= 0.0) part.weight = weight;
            if (seconds >= 0.0) part.start_ticks = look_ticks(seconds);
            start_look(owner, name, part, target);
        }
        return Value{};
    };
    const auto stop = [this](std::int64_t actor, const std::string& name, double seconds) {
        ++wstats_.actor_calls;
        const std::int64_t owner = actor_unit(actor);
        for (ActorLook& l : room_.looks)
            if (l.unit == owner && l.to > 0.0 && (l.name == name || l.group == name))
                l.fade(0.0, rt_.vm().now(), seconds >= 0.0 ? look_ticks(seconds) : l.stop_ticks);
        return Value{};
    };
    bind_room("ActorLookAtTypeStart", [start](NativeCall& c) { return start(c.i(0), c.s(1), c.i(2), -1.0, -1.0); });
    bind_room("ActorLookAtTypeStop", [stop](NativeCall& c) { return stop(c.i(0), c.s(1), -1.0); });
    bind_room("ActorLookAtStart", [start](NativeCall& c) {
        if (c.argc < 5) return Value{};
        return start(c.i(0), c.s(1), c.i(4), std::max(double(c.i(2)), 0.0), std::max(c.f(3), 0.0));
    });
    bind_room("ActorLookAtStop", [stop](NativeCall& c) { return stop(c.i(0), c.s(1), c.argc > 3 ? std::max(c.f(3), 0.0) : -1.0); });
}

void MissionScript::bind_attach_native() {
    if (native_switch("OMC_UNIT_ATTACH_POINT_OLD")) return;
    bind_room("UnitGetAttachmentPoint", [this](NativeCall& c) {
        const sim::Unit* u = unit(c.i(0));
        if (!u) return Value::of_handle(0);
        double at[3] = {u->x.to_double(), u->y.to_double(), 0.0};
        const double ground = height_ ? height_(at[0], at[1]) : 0.0;
        at[2] = ground;
        const std::string name = c.s(1);
        if (name.empty() || !attach_point_ || !attach_point_(std::uint32_t(c.i(0) - 1), name, at)) {
            rt_.log("attach_unresolved", name + " of " + u->catalog_id);
            return Value::of_handle(rt_.make_point(u->x.to_double(), u->y.to_double()));
        }
        const double below = height_ ? height_(at[0], at[1]) : 0.0;
        return Value::of_handle(rt_.make_point(at[0], at[1], 0.0, at[2] - below));
    });
}

}
