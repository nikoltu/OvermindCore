#include <cctype>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "omc/ai/assess.hpp"
#include "omc/campaign/mission_script.hpp"
#include "omc/campaign/unit_filter.hpp"
#include "omc/core/xml.hpp"
#include "omc/data/catalog.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::StateReader;
using script::StateWriter;
using script::Value;

namespace {

enum Relation : int { kSelf = 0, kPlayer = 1, kAlly = 2, kNeutral = 3, kEnemy = 4 };

struct Span {
    std::int64_t min = 0, max = 0;
    bool holds(std::int64_t v) const { return v >= min && v <= max; }
};

struct Near {
    std::int64_t unit = 0, radius = 0;
};

struct StackSpan {
    Span count;
    std::string behavior;
};

struct Marker {
    std::string link;
    std::int64_t caster = 0;
    int player = 0;
};

struct MarkerObj : script::Object {
    Marker m;
};

struct LifeEach {
    std::int64_t life = 0;
    Marker mark;
};

struct AiFilterObj : script::Object {
    int player = 0;
    std::optional<int> alliance;
    std::optional<UnitFilterObj> bits;
    std::optional<Near> range;
    std::optional<Span> life;
    std::optional<bool> air;
    std::optional<StackSpan> stacks;
    std::optional<Span> marks;
    std::optional<LifeEach> each;
    bool hits_ground = false, hits_air = false;
    bool foe_ground = false, foe_air = false;
};

template <typename T, typename F>
void put(StateWriter& w, const std::optional<T>& v, F&& body) {
    w.flag(v.has_value());
    if (v) body(*v);
}

template <typename T, typename F>
void get(StateReader& r, std::optional<T>& v, F&& body) {
    v.reset();
    if (r.flag()) body(v.emplace());
}

void put_span(StateWriter& w, const Span& s) {
    w.i64(s.min);
    w.i64(s.max);
}

void get_span(StateReader& r, Span& s) {
    s.min = r.i64();
    s.max = r.i64();
}

void put_marker(StateWriter& w, const Marker& m) {
    w.text(m.link);
    w.i64(m.caster);
    w.i32(m.player);
}

void get_marker(StateReader& r, Marker& m) {
    m.link = r.text();
    m.caster = r.i64();
    m.player = r.i32();
}

void save_marker(const MarkerObj& o, StateWriter& w) { put_marker(w, o.m); }

bool load_marker(MarkerObj& o, StateReader& r) {
    get_marker(r, o.m);
    return r.ok();
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string marker_link(const data::Catalog* cat, const std::string& ability) {
    std::string link = "Abil/##id##";
    if (cat)
        for (const core::XmlNode& n : cat->resolved("CAbil", ability)) {
            if (n.name != "Marker") continue;
            if (const std::string* v = n.attr("Link")) link = *v;
            for (const core::XmlNode& c : n.children)
                if (c.name == "Link" && c.attr("value")) link = *c.attr("value");
        }
    if (const std::size_t at = link.find("##id##"); at != std::string::npos) link.replace(at, 6, ability);
    return lower(link);
}

void save_ai_filter(const AiFilterObj& o, StateWriter& w) {
    w.i32(o.player);
    put(w, o.alliance, [&](int v) { w.i32(v); });
    put(w, o.bits, [&](const UnitFilterObj& f) {
        for (std::uint32_t v : {f.req[0], f.req[1], f.exc[0], f.exc[1]}) w.u32(v);
    });
    put(w, o.range, [&](const Near& n) {
        w.i64(n.unit);
        w.i64(n.radius);
    });
    put(w, o.life, [&](const Span& s) { put_span(w, s); });
    put(w, o.air, [&](bool v) { w.flag(v); });
    put(w, o.stacks, [&](const StackSpan& s) {
        put_span(w, s.count);
        w.text(s.behavior);
    });
    put(w, o.marks, [&](const Span& s) { put_span(w, s); });
    for (bool v : {o.hits_ground, o.hits_air, o.foe_ground, o.foe_air}) w.flag(v);
    if (!o.each) return;
    w.flag(true);
    w.i64(o.each->life);
    put_marker(w, o.each->mark);
}

bool load_ai_filter(AiFilterObj& o, StateReader& r) {
    o.player = r.i32();
    get(r, o.alliance, [&](int& v) { v = r.i32(); });
    get(r, o.bits, [&](UnitFilterObj& f) {
        for (std::uint32_t* v : {&f.req[0], &f.req[1], &f.exc[0], &f.exc[1]}) *v = r.u32();
    });
    get(r, o.range, [&](Near& n) {
        n.unit = r.i64();
        n.radius = r.i64();
    });
    get(r, o.life, [&](Span& s) { get_span(r, s); });
    get(r, o.air, [&](bool& v) { v = r.flag(); });
    get(r, o.stacks, [&](StackSpan& s) {
        get_span(r, s.count);
        s.behavior = r.text();
    });
    get(r, o.marks, [&](Span& s) { get_span(r, s); });
    for (bool* v : {&o.hits_ground, &o.hits_air, &o.foe_ground, &o.foe_air}) *v = r.flag();
    o.each.reset();
    if (r.at_end() || !r.flag()) return r.ok();
    LifeEach each;
    each.life = r.i64();
    get_marker(r, each.mark);
    o.each = std::move(each);
    return r.ok();
}

bool within(const sim::Unit& u, const sim::Unit& from, std::int64_t radius) {
    if (radius < 0) return false;
    const std::int64_t dx = std::int64_t(u.x.raw()) - from.x.raw(), dy = std::int64_t(u.y.raw()) - from.y.raw();
    if (dx > radius || dx < -radius || dy > radius || dy < -radius) return false;
    return dx * dx + dy * dy <= radius * radius;
}

}

void MissionScript::bind_ai_filter_natives() {
    script::Vm& vm = rt_.vm();
    vm.object_types().add<AiFilterObj>("ai_filter", save_ai_filter, load_ai_filter);
    vm.object_types().add<MarkerObj>("marker", save_marker, load_marker);
    if (native_switch("OMC_AI_CAST_OLD")) return;

    if (!native_switch("OMC_AI_MARKER_OLD")) {
        const auto marker = [this](const char* name, void (*set)(Marker&, NativeCall&)) {
            rt_.vm().bind_since(script::kRunVersion, name, [this, set](NativeCall& c) {
                auto o = std::make_unique<MarkerObj>();
                o->m.link = c.s(0);
                set(o->m, c);
                return Value::of_handle(rt_.vm().add_object(std::move(o)));
            });
        };
        marker("Marker", [](Marker&, NativeCall&) {});
        marker("MarkerCastingPlayer", [](Marker& m, NativeCall& c) { m.player = int(c.i(1)); });
        marker("MarkerCastingUnit", [](Marker& m, NativeCall& c) { m.caster = c.i(1); });
        vm.bind_since(script::kRunVersion, "AISetFilterLifePerMarker", [this](NativeCall& c) {
            auto* f = rt_.vm().as<AiFilterObj>(c.i(0));
            const auto* m = rt_.vm().as<MarkerObj>(c.i(2));
            if (f && m) f->each = LifeEach{c.i(1), m->m};
            return Value{};
        });
    }
    const auto marked = [this](std::uint32_t target, const Marker& m, int player) {
        std::int64_t n = 0;
        const std::string link = lower(m.link);
        for (const sim::Unit& u : world_.units()) {
            if (!u.alive || unit_handle(u.id) == m.caster || script_player(u.player) != (m.player ? m.player : player)) continue;
            for (const sim::Order& o : u.orders)
                if (o.type == sim::OrderType::Cast && o.target == target && marker_link(cat_, order_ability(u, o)) == link) ++n;
        }
        return n;
    };
    const auto related = [this](const sim::Unit& u, int player, int relation) {
        const int owner = script_player(u.player);
        if (owner == player) return relation == kSelf || relation == kPlayer;
        if (owner <= 0) return relation == kNeutral;
        return relation == (world_.are_allied(u.player, world_player(player)) ? kAlly : kEnemy);
    };
    const auto passes = [this, related, marked](std::int64_t h, const AiFilterObj& f) {
        const sim::Unit* u = unit(h);
        if (!u || !u->alive) return false;
        if (f.alliance && !related(*u, f.player, *f.alliance)) return false;
        if (f.bits && !passes_filter(*u, &*f.bits, cat_)) return false;
        if (f.range) {
            const sim::Unit* from = unit(f.range->unit);
            if (!from || !within(*u, *from, f.range->radius)) return false;
        }
        const std::int64_t left = f.each ? u->hp.raw() - f.each->life * marked(u->id, f.each->mark, f.player) : u->hp.raw();
        if (f.life && !f.life->holds(left)) return false;
        if (f.each && left <= 0) return false;
        if (f.air && *f.air != u->flying) return false;
        if (f.stacks && !f.stacks->count.holds(held_behavior(h, f.stacks->behavior))) return false;
        if (f.marks && !f.marks->holds(0)) return false;
        if ((f.hits_ground || f.foe_ground) && !ai::can_hit(*u, false)) return false;
        return !(f.hits_air || f.foe_air) || ai::can_hit(*u, true);
    };
    const auto setter = [this](const char* name, void (*set)(AiFilterObj&, NativeCall&)) {
        rt_.vm().bind_since(script::kRunVersion, name, [this, set](NativeCall& c) {
            if (auto* f = rt_.vm().as<AiFilterObj>(c.i(0))) set(*f, c);
            return Value{};
        });
    };

    vm.bind_since(script::kRunVersion, "AIFilter", [this](NativeCall& c) {
        auto f = std::make_unique<AiFilterObj>();
        f->player = int(c.i(0));
        return Value::of_handle(rt_.vm().add_object(std::move(f)));
    });
    setter("AISetFilterAlliance", [](AiFilterObj& f, NativeCall& c) { f.alliance = int(c.i(1)); });
    setter("AISetFilterRange", [](AiFilterObj& f, NativeCall& c) { f.range = Near{c.i(1), c.i(2)}; });
    setter("AISetFilterLife", [](AiFilterObj& f, NativeCall& c) { f.life = Span{c.i(1), c.i(2)}; });
    setter("AISetFilterLifeSortReference", [](AiFilterObj&, NativeCall&) {});
    setter("AISetFilterBehaviorCount", [](AiFilterObj& f, NativeCall& c) { f.stacks = StackSpan{{c.i(1), c.i(2)}, c.s(3)}; });
    setter("AISetFilterMarker", [](AiFilterObj& f, NativeCall& c) { f.marks = Span{c.i(1), c.i(2)}; });
    setter("AISetFilterCanAttackAlly", [](AiFilterObj& f, NativeCall& c) {
        f.hits_ground = c.b(1);
        f.hits_air = c.b(2);
    });
    setter("AISetFilterCanAttackEnemy", [](AiFilterObj& f, NativeCall& c) {
        f.foe_ground = c.i(1) != 0;
        f.foe_air = c.i(2) != 0;
    });
    vm.bind_since(script::kRunVersion, "AISetFilterBits", [this](NativeCall& c) {
        auto* f = rt_.vm().as<AiFilterObj>(c.i(0));
        const auto* bits = rt_.vm().as<UnitFilterObj>(c.i(1));
        if (f && bits) f->bits = *bits;
        else if (f) f->bits.reset();
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AISetFilterPlane", [this](NativeCall& c) {
        const Value* air = rt_.vm().global("c_planeAir");
        if (auto* f = rt_.vm().as<AiFilterObj>(c.i(0))) f->air = c.i(1) == (air ? air->i : 1);
        return Value{};
    });
    vm.bind_since(script::kRunVersion, "AIGetFilterGroup", [this, passes](NativeCall& c) {
        std::vector<std::int64_t> out;
        const auto* f = rt_.vm().as<AiFilterObj>(c.i(0));
        const auto* g = rt_.vm().as<script::UnitGroupObj>(c.i(1));
        if (f && g)
            for (std::int64_t h : g->units)
                if (passes(h, *f)) out.push_back(h);
        return Value::of_handle(new_group(std::move(out)));
    });
}

}
