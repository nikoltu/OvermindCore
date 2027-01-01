#include "omc/script/runtime.hpp"

#include <algorithm>
#include <cstdlib>

namespace omc::script {

namespace {

bool dispatch_old() {
    static const bool v = [] {
        const char* e = std::getenv("OMC_EVENT_DISPATCH_OLD");
        return e && *e && *e != '0';
    }();
    return v;
}

bool one_start_old() {
    static const bool v = [] {
        const char* e = std::getenv("OMC_EVENT_ONE_START_OLD");
        return e && *e && *e != '0';
    }();
    return v;
}

bool count_all_events() {
    static const bool v = std::getenv("OMC_EVENT_COUNT_OLD") != nullptr;
    return v;
}

}

bool ScriptRuntime::waits_for_dispatch() const { return vm_.trigger_rules() && !dispatch_old(); }

std::uint32_t ScriptRuntime::next_batch() {
    if (!waits_for_dispatch()) return 0;
    if (++last_batch_ == 0) ++last_batch_;
    return last_batch_;
}

void ScriptRuntime::open_batch(std::uint32_t batch) {
    opened_batch_ = batch;
    for (const std::unique_ptr<Thread>& t : vm_.threads_) {
        if (t->event_batch != batch || t->begun || !t->live()) continue;
        const TriggerObj* tr = trigger(t->frames.front().trigger);
        t->listed = tr && !tr->destroyed && tr->enabled;
    }
}

bool ScriptRuntime::any_filter(const EventReg& reg) { return reg.args.size() > 1 && reg.args[1].i <= 0; }

ScriptRuntime::Raised& ScriptRuntime::raised(const EventReg& reg, const EventContext& ev) {
    if (raised_tick_ != vm_.now()) raised_.clear();
    raised_tick_ = vm_.now();
    const std::int64_t where = reg.args.size() > 2 ? reg.args[2].i : 0, extent = reg.args.size() > 3 ? reg.args[3].i : 0;
    for (Raised& r : raised_)
        if (r.event == reg.event && r.unit == ev.unit && r.where == where && r.extent == extent) return r;
    raised_.push_back({reg.event, ev.unit, where, extent, next_batch(), {}});
    return raised_.back();
}

void ScriptRuntime::run_trigger_thread(std::int64_t trig, const EventContext& ev, bool test_conds, std::uint32_t batch) {
    TriggerObj* tr = trigger(trig);
    if (!tr || tr->function < 0) return;
    if (!counts_at_start()) ++tr->eval_count;
    const std::uint32_t id =
        vm_.spawn(tr->function, {Value::of_bool(test_conds), Value::of_bool(true)}, ev, trig);
    thread_trigger_[id] = trig;
    if (!vm_.current() || batch != 0)
        if (Thread* t = vm_.thread(id)) {
            t->by_event = true;
            t->event_batch = batch;
        }
    if (tr->enabled) log("run", tr->function_name);
}

bool ScriptRuntime::same_filter(const EventReg& a, const EventReg& b) const {
    if (a.trigger != b.trigger || a.event != b.event || a.args.size() != b.args.size()) return false;
    const Program& p = vm_.program();
    const auto it = p.native_index.find("TriggerAddEvent" + a.event);
    if (it == p.native_index.end()) return false;
    const std::vector<int>& params = p.natives[std::size_t(it->second)].params;
    for (std::size_t k = 1; k < a.args.size(); ++k) {
        const Value &x = a.args[k], &y = b.args[k];
        if (x.str() != y.str()) return false;
        if (x.i == y.i) continue;
        if (k >= params.size() || p.type(params[k]).kind != TypeKind::Handle) return false;
        const UnitRefObj *ru = vm_.as<UnitRefObj>(x.i), *su = vm_.as<UnitRefObj>(y.i);
        if (ru && su && ru->unit == su->unit && ru->variable == su->variable) continue;
        const AbilCmdObj *rc = vm_.as<AbilCmdObj>(x.i), *sc = vm_.as<AbilCmdObj>(y.i);
        if (rc && sc && rc->ability == sc->ability && rc->index == sc->index) continue;
        return false;
    }
    return true;
}

bool ScriptRuntime::repeats_earlier(std::size_t index) const {
    for (std::size_t k = 0; k < index; ++k)
        if (same_filter(regs_[k], regs_[index])) return true;
    return false;
}

void ScriptRuntime::move_to_end(std::int64_t trig) {
    if (!vm_.trigger_rules()) return;
    std::stable_partition(order_.begin(), order_.end(), [&](std::uint32_t k) { return regs_[k].trigger != trig; });
}

std::size_t ScriptRuntime::fire(const std::string& event, const std::function<bool(const EventReg&)>& match,
                                const EventContext& ev) {
    std::size_t n = 0;
    const std::size_t count = order_.size();
    const bool waits = waits_for_dispatch();
    std::uint32_t batch = count_all_events() ? next_batch() : 0;
    const bool once = vm_.trigger_rules() && !one_start_old();
    std::vector<std::pair<std::int64_t, bool>> started;
    for (std::size_t i = 0; i < count; ++i) {
        const EventReg& listed = regs_[order_[i]];
        if (listed.done || listed.event != event || (listed.repeat && vm_.trigger_rules())) continue;
        const EventReg reg = listed;
        TriggerObj* tr = trigger(reg.trigger);
        if (!tr || tr->destroyed || (!tr->enabled && !waits)) continue;
        if (match && !match(reg)) continue;
        if (once) {
            const std::pair<std::int64_t, bool> entry{reg.trigger, any_filter(reg)};
            if (std::find(started.begin(), started.end(), entry) != started.end()) continue;
            started.push_back(entry);
        }
        if (batch == 0) batch = next_batch();
        run_trigger_thread(reg.trigger, ev, true, batch);
        if (tr->enabled) ++n;
    }
    return n;
}

bool ScriptRuntime::fire_registration(std::size_t index, const EventContext& ev) {
    if (index >= regs_.size() || regs_[index].done) return false;
    if (regs_[index].repeat && vm_.trigger_rules()) return false;
    const std::int64_t trig = regs_[index].trigger;
    TriggerObj* tr = trigger(trig);
    if (!tr || tr->destroyed || (!tr->enabled && !waits_for_dispatch())) return false;
    Raised& event = raised(regs_[index], ev);
    if (vm_.trigger_rules() && !one_start_old()) {
        const std::pair<std::int64_t, bool> entry{trig, any_filter(regs_[index])};
        if (std::find(event.started.begin(), event.started.end(), entry) != event.started.end()) return false;
        event.started.push_back(entry);
    }
    run_trigger_thread(trig, ev, true, event.batch);
    return tr->enabled;
}

}
