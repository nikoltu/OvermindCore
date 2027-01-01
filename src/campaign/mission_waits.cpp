#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

#include "omc/campaign/mission_script.hpp"
#include "omc/data/catalog.hpp"
#include "omc/script/script_math.hpp"
#include "omc/sim/world.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

bool env_on(const char* name) {
    const char* e = std::getenv(name);
    return e && *e && *e != '0';
}

}

std::string MissionScript::order_ability(const sim::Unit& u, const sim::Order& o) const {
    static const bool old = env_on("OMC_SCRIPT_ORDER_NAMES_OLD");
    if (old || rt_.vm().first_run_version()) return {};
    const char* tag = nullptr;
    switch (o.type) {
        case sim::OrderType::Cast: return ability_namer_ ? ability_namer_(o.ability) : std::string();
        case sim::OrderType::Gather: tag = "CAbilHarvest"; break;
        case sim::OrderType::Repair: tag = "CAbilRepair"; break;
        case sim::OrderType::Load:
        case sim::OrderType::Unload: tag = "CAbilTransport"; break;
        default: return {};
    }
    if (!cat_ || !cat_->find("CUnit", u.catalog_id)) return {};
    for (const std::string& ab : cat_->array_links("CUnit", u.catalog_id, "AbilArray"))
        if (const data::Catalog::Entry* e = cat_->find("CAbil", ab); e && e->tag == tag) return ab;
    return {};
}

bool MissionScript::idle_enough(const IdleWait& w) const {
    std::int64_t alive = 0, idle = 0;
    for (const std::int64_t h : w.units) {
        if (h < 1 || std::size_t(h - 1) >= world_.units().size()) continue;
        const sim::Unit& u = world_.units()[std::size_t(h - 1)];
        if (!u.alive) continue;
        ++alive;
        const bool busy = std::any_of(u.orders.begin(), u.orders.end(), [](const sim::Order& o) { return o.type != sim::OrderType::Idle; });
        if (!busy && world_.queue_count(u.id) == 0) ++idle;
    }
    return idle >= (w.need > 0 ? std::min(w.need, alive) : alive);
}

void MissionScript::step_idle_waits() {
    idle_waits_.erase(std::remove_if(idle_waits_.begin(), idle_waits_.end(),
                                     [this](const IdleWait& w) {
                                         const script::Thread* t = rt_.vm().thread(w.thread);
                                         if (t && t->state == script::ThreadState::Blocked && !idle_enough(w)) return false;
                                         rt_.vm().wake(w.thread);
                                         return true;
                                     }),
                      idle_waits_.end());
}

void MissionScript::bind_waits() {
    script::Vm& vm = rt_.vm();
    const script::Program& program = vm.program();
    auto bind = [&](const std::string& name, script::NativeFn fn) {
        if (!vm.bound(name)) vm.bind_since(script::kRunVersion, name, std::move(fn));
    };
    vm.set_guard("TriggerWaitForTrigger", [this](NativeCall& c) {
        return rt_.vm().trigger_rules() && c.i(0) != 0 && c.i(0) == c.trigger();
    });
    if (!env_on("OMC_SCRIPT_IDLE_WAIT_OLD")) {
        auto wait = [this](NativeCall& c, IdleWait w, bool idle, const char* name) {
            if (!idle) {
                note_unsupported(std::string(name) + " until not idle");
                return Value{};
            }
            if (idle_enough(w)) return Value{};
            w.thread = c.th.id;
            idle_waits_.push_back(std::move(w));
            c.block();
            return Value{};
        };
        bind("UnitWaitUntilIdle", [wait](NativeCall& c) {
            return wait(c, {0, {c.i(0)}, 1}, c.argc < 2 || c.b(1), "UnitWaitUntilIdle");
        });
        bind("UnitGroupWaitUntilIdle", [this, wait](NativeCall& c) {
            const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(c.i(0));
            return wait(c, {0, g ? g->units : std::vector<std::int64_t>{}, c.argc > 1 ? c.i(1) : 0}, c.argc < 3 || c.b(2),
                        "UnitGroupWaitUntilIdle");
        });
    }
    if (!env_on("OMC_SCRIPT_SOUND_WAIT_OLD")) {
        auto ticks = [](double seconds) { return script::whole_number(std::ceil(seconds * script::Vm::kTicksPerSecond)); };
        for (const script::NativeInfo& n : program.natives) {
            if (n.name.rfind("SoundPlay", 0) != 0 || n.params.empty()) continue;
            const script::TypeInfo& first = program.type(n.params[0]);
            if (first.kind != script::TypeKind::Handle || first.name != "soundlink") continue;
            bind(n.name, [this, ticks, name = n.name](NativeCall& c) {
                if (!heard_) note_unsupported(name + " is timed but not heard");
                played_sounds_.push_back({rt_.vm().now(), ticks(sound_seconds(c.i(0)))});
                hear_sound(name, c, std::int64_t(played_sounds_.size()));
                return Value{};
            });
        }
        bind("SoundLastPlayed", [this](NativeCall&) { return Value::of_handle(std::int64_t(played_sounds_.size())); });
        bind("SoundWait", [this, ticks](NativeCall& c) {
            const std::int64_t id = c.i(0);
            if (id < 1 || id > std::int64_t(played_sounds_.size())) return Value{};
            note_sound_wait(id);
            const PlayedSound& s = played_sounds_[std::size_t(id - 1)];
            const bool from_end = c.argc > 2 && c.i(2) == script_const("c_soundOffsetEnd", -1);
            const std::int64_t until = s.start_tick + (from_end ? s.length : 0) + ticks(c.f(1));
            if (until > rt_.vm().now()) c.wait_ticks(until - rt_.vm().now());
            return Value{};
        });
    }
}

}
