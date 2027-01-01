#include <algorithm>
#include <cstdlib>
#include <typeinfo>

#if defined(__GNUC__)
#include <cxxabi.h>
#endif

#include "omc/script/runtime.hpp"

namespace omc::script {

namespace {

std::string readable(const std::type_info& t) {
#if defined(__GNUC__)
    int status = 0;
    const std::unique_ptr<char, void (*)(void*)> name(abi::__cxa_demangle(t.name(), nullptr, nullptr, &status),
                                                      std::free);
    if (status == 0 && name) return name.get();
#endif
    return t.name();
}

void save_point(const PointObj& o, StateWriter& w) {
    w.bits(o.x);
    w.bits(o.y);
    w.bits(o.facing);
    w.bits(o.height);
}

bool load_point(PointObj& o, StateReader& r) {
    o.x = r.bits();
    o.y = r.bits();
    o.facing = r.bits();
    o.height = r.bits();
    return r.ok();
}

void save_players(const PlayerGroupObj& o, StateWriter& w) {
    w.count(o.players.size());
    for (int p : o.players) w.i32(p);
}

bool load_players(PlayerGroupObj& o, StateReader& r) {
    o.players.resize(r.count(4));
    for (int& p : o.players) p = r.i32();
    return r.ok();
}

void save_units(const UnitGroupObj& o, StateWriter& w) {
    w.count(o.units.size());
    for (std::int64_t u : o.units) w.i64(u);
}

bool load_units(UnitGroupObj& o, StateReader& r) {
    o.units.resize(r.count(8));
    for (std::int64_t& u : o.units) u = r.i64();
    return r.ok();
}

void save_command(const AbilCmdObj& o, StateWriter& w) {
    w.text(o.ability);
    w.i32(o.index);
}

bool load_command(AbilCmdObj& o, StateReader& r) {
    o.ability = r.text();
    o.index = r.i32();
    return r.ok();
}

void save_unit_ref(const UnitRefObj& o, StateWriter& w) {
    w.i64(o.unit);
    w.text(o.variable);
}

bool load_unit_ref(UnitRefObj& o, StateReader& r) {
    o.unit = r.i64();
    o.variable = r.text();
    return r.ok();
}

void save_timer(const TimerObj& o, StateWriter& w) {
    w.bits(o.duration);
    w.i64(o.start_tick);
    w.i64(o.paused_at);
    w.flag(o.periodic);
    w.flag(o.running);
    w.i64(o.due_tick);
    w.bits(o.tick_scale);
    w.flag(o.real);
    w.i64(o.raw);
    w.i64(o.rem);
    if (w.version() >= kTriggerRunVersion) w.flag(o.ai);
}

bool load_timer(TimerObj& o, StateReader& r) {
    o.duration = r.bits();
    o.start_tick = r.i64();
    o.paused_at = r.i64();
    o.periodic = r.flag();
    o.running = r.flag();
    o.due_tick = r.i64();
    o.tick_scale = r.bits();
    o.real = r.flag();
    o.raw = r.i64();
    o.rem = r.i64();
    if (r.version() >= kTriggerRunVersion) o.ai = r.flag();
    return r.ok();
}

void save_trigger(const TriggerObj& o, StateWriter& w) {
    w.text(o.function_name);
    w.i32(o.function);
    w.flag(o.enabled);
    w.flag(o.destroyed);
    w.i32(o.exec_count);
    w.i32(o.eval_count);
}

bool load_trigger(TriggerObj& o, StateReader& r) {
    o.function_name = r.text();
    o.function = r.i32();
    o.enabled = r.flag();
    o.destroyed = r.flag();
    o.exec_count = r.i32();
    o.eval_count = r.i32();
    return r.ok();
}

}

void register_script_objects(ObjectTypes& types) {
    types.add<PointObj>("point", save_point, load_point);
    types.add<PlayerGroupObj>("player_group", save_players, load_players);
    types.add<UnitGroupObj>("unit_group", save_units, load_units);
    types.add<AbilCmdObj>("ability_command", save_command, load_command);
    types.add<UnitRefObj>("unit_ref", save_unit_ref, load_unit_ref);
    types.add<TimerObj>("timer", save_timer, load_timer);
    types.add<TriggerObj>("trigger", save_trigger, load_trigger);
}

const ObjectTypes::Entry* ObjectTypes::find(const Object& o) const {
    auto it = by_type_.find(std::type_index(typeid(o)));
    return it == by_type_.end() ? nullptr : &by_name_.at(it->second);
}

const ObjectTypes::Entry* ObjectTypes::find(const std::string& name) const {
    auto it = by_name_.find(name);
    return it == by_name_.end() ? nullptr : &it->second;
}

bool ObjectTypes::transient(const std::string& name) {
    for (const char* n : {"point", "player_group", "unit_group", "unit_ref", "ability_command", "unit_filter", "order",
                          "sound_link", "ai_filter"})
        if (name == n) return true;
    return false;
}

std::size_t Vm::release_unreachable(const std::vector<std::int64_t>& extra_roots) {
    if (current_ || objects_.empty()) return 0;
    std::vector<char> keep(objects_.size(), 0);
    const auto mark = [&](std::int64_t id) {
        if (id < objects_.front().id || id > objects_.back().id) return;
        const auto it = std::lower_bound(objects_.begin(), objects_.end(), id,
                                         [](const Held& h, std::int64_t v) { return h.id < v; });
        if (it->id == id) keep[std::size_t(it - objects_.begin())] = 1;
    };
    for (std::int64_t id : extra_roots) mark(id);
    for (const Value& v : globals_) mark(v.i);
    for (const Value& v : pending_.args) mark(v.i);
    for (const auto& t : threads_) {
        for (const Value& v : t->stack) mark(v.i);
        mark(t->result.i);
        for (std::int64_t id : {t->ev.unit, t->ev.other_unit, t->ev.timer, t->ev.region, t->ev.target, t->ev.order})
            mark(id);
    }
    std::size_t kept = 0;
    for (std::size_t k = 0; k < objects_.size(); ++k) {
        Held& h = objects_[k];
        const ObjectTypes::Entry* e = keep[k] || !h.object ? nullptr : object_types_.find(*h.object);
        if (e && e->transient) continue;
        if (kept != k) objects_[kept] = std::move(h);
        ++kept;
    }
    const std::size_t released = objects_.size() - kept;
    objects_.resize(kept);
    return released;
}

bool Vm::write_objects(StateWriter& w, std::string& error) const {
    const bool dense = first_run_version();
    if (dense && std::int64_t(objects_.size()) + 1 != next_object_) {
        error = "script state cannot be saved in the first version after objects were released";
        return false;
    }
    if (!dense) w.i64(next_object_);
    w.count(objects_.size());
    for (const Held& h : objects_) {
        if (!dense) w.i64(h.id);
        const Object* o = h.object.get();
        if (!o) {
            w.text("");
            continue;
        }
        const ObjectTypes::Entry* e = object_types_.find(*o);
        if (!e) {
            error = "script object " + std::to_string(h.id) + " has the unregistered type " + readable(typeid(*o));
            return false;
        }
        w.text(e->name);
        const std::size_t block = w.open_block();
        e->save(*o, w);
        w.close_block(block);
    }
    return true;
}

bool Vm::read_objects(StateReader& r, State& s, std::string& error) const {
    const bool dense = r.version() == kFirstRunVersion;
    s.next_object = dense ? 0 : r.i64();
    const std::size_t n = r.count(dense ? 4 : 12);
    if (dense) s.next_object = std::int64_t(n) + 1;
    s.objects.clear();
    std::int64_t last = 0;
    for (std::size_t k = 0; k < n && r.ok(); ++k) {
        const std::int64_t id = dense ? last + 1 : r.i64();
        if (id <= last || id >= s.next_object) r.reject();
        last = id;
        const std::string name = r.text();
        if (!r.ok()) break;
        if (name.empty()) {
            s.objects.push_back({id, nullptr});
            continue;
        }
        const ObjectTypes::Entry* e = object_types_.find(name);
        if (!e) {
            error = "script state holds an object of the unregistered type " + name;
            return false;
        }
        const std::size_t size = r.count(1);
        const std::size_t start = r.position();
        std::unique_ptr<Object> o = e->make();
        const std::size_t whole = r.limit(start + size);
        const bool read = e->load(*o, r);
        r.limit(whole);
        if (!read || !r.ok() || r.position() - start != size) {
            error = "script state is damaged: object " + std::to_string(id) + " of type " + name;
            return false;
        }
        s.objects.push_back({id, std::move(o)});
    }
    if (s.next_object < 1) r.reject();
    if (!r.ok()) error = "script state is damaged: object section";
    return r.ok();
}

}
