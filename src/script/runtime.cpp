#include "omc/script/runtime.hpp"

#include "omc/script/script_math.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace omc::script {

namespace {

std::int64_t seconds_to_ticks(std::int64_t fixed_raw) {
    if (fixed_raw <= 0) return 0;
    return (fixed_raw * Vm::kTicksPerSecond + kFixedOne - 1) / kFixedOne;
}

bool wait_time_type_old() {
    static const bool v = [] {
        const char* e = std::getenv("OMC_WAIT_TIME_TYPE_OLD");
        return e && *e && *e != '0';
    }();
    return v;
}

bool trigger_count_old() {
    static const bool v = [] {
        const char* e = std::getenv("OMC_TRIGGER_COUNT_OLD");
        return e && *e && *e != '0';
    }();
    return v;
}

constexpr std::int64_t kTimeReal = 1;
constexpr std::int64_t kTimeAi = 2;
constexpr std::int64_t kReleaseTicks = 10 * Vm::kTicksPerSecond;

Value fx(double v) { return Value::of_fixed(v); }

std::string lower(std::string s) {
    for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

}

bool script_lifetime_old() {
    static const bool v = [] {
        const char* e = std::getenv("OMC_SCRIPT_LIFETIME_OLD");
        return e && *e && *e != '0';
    }();
    return v;
}

bool trigger_rules_old() {
    static const bool v = [] {
        const char* e = std::getenv("OMC_TRIGGER_RULES_OLD");
        return e && *e && *e != '0';
    }();
    return v;
}

double ScriptRuntime::speed_multiplier() const {
    static const double table[5] = {0.6, 0.8, 1.0, 1.2, 1.4};
    return table[speed_index_ < 0 ? 0 : speed_index_ > 4 ? 4 : speed_index_];
}

std::int64_t ScriptRuntime::time_to_ticks(std::int64_t fixed_raw, std::int64_t time_type) const {
    if (wait_time_type_old() || time_type != kTimeReal) return seconds_to_ticks(fixed_raw);
    if (fixed_raw <= 0) return 0;
    const std::int64_t num = fixed_raw * Vm::kTicksPerSecond * (speed_index_ + 3);
    const std::int64_t den = 5 * kFixedOne;
    return std::max<std::int64_t>(1, (num + den - 1) / den);
}

void ScriptRuntime::set_game_speed(int index) {
    index = index < 0 ? 0 : index > 4 ? 4 : index;
    if (index == speed_index_) return;
    const int old_index = speed_index_;
    speed_index_ = index;
    if (!wait_time_type_old()) rescale_real_time(old_index, index);
}

void ScriptRuntime::request_game_speed(int index) {
    if (wait_time_type_old() || index < 0 || index > 4) return;
    speed_request_ = index;
    log("game_speed", std::to_string(index));
}

void ScriptRuntime::rescale_real_time(int old_index, int new_index) {
    const std::int64_t now = vm_.now();
    const std::int64_t num = new_index + 3, den = old_index + 3;
    auto scaled = [&](std::int64_t remaining) { return remaining <= 0 ? remaining : (remaining * num + den - 1) / den; };
    for (auto it = real_waits_.begin(); it != real_waits_.end();) {
        Thread* t = vm_.thread(it->first);
        if (!t || t->state != ThreadState::Waiting || t->wake_tick <= now || t->wake_tick != it->second) {
            it = real_waits_.erase(it);
            continue;
        }
        t->wake_tick = now + scaled(t->wake_tick - now);
        it->second = t->wake_tick;
        ++it;
    }
    for (EventReg& r : regs_) {
        if (r.done || r.due_tick < 0 || r.args.size() < 3 || r.args[2].i != kTimeReal) continue;
        if (r.event != "TimeElapsed" && r.event != "TimePeriodic") continue;
        if (r.due_tick > now) {
            r.due_tick = now + scaled(r.due_tick - now);
            if (r.event == "TimePeriodic") r.rem = r.due_tick * 5 * kFixedOne;
        }
    }
    for (std::int64_t tid : timers_) {
        TimerObj* t = vm_.as<TimerObj>(tid);
        if (!t || !t->running || !t->real) continue;
        const std::int64_t at = t->paused_at >= 0 ? t->paused_at : now;
        if (t->due_tick > at) {
            t->due_tick = at + scaled(t->due_tick - at);
            t->rem = t->due_tick * 5 * kFixedOne;
        }
        t->tick_scale = speed_multiplier();
    }
}

void ScriptRuntime::hold_ai_time() {
    const std::int64_t now = vm_.now();
    ++ai_held_;
    for (const std::unique_ptr<Thread>& t : vm_.threads_)
        if (t->state == ThreadState::Waiting && t->ai_time && t->wake_tick >= now) ++t->wake_tick;
    for (EventReg& r : regs_) {
        if (r.done || r.due_tick < now || r.args.size() < 3 || r.args[2].i != kTimeAi) continue;
        if (r.event == "TimeElapsed" || r.event == "TimePeriodic") ++r.due_tick;
    }
    for (std::int64_t id : timers_) {
        TimerObj* t = vm_.as<TimerObj>(id);
        if (!t || !t->ai || !t->running || t->paused_at >= 0) continue;
        ++t->due_tick;
        ++t->start_tick;
    }
}

ScriptRuntime::ScriptRuntime(std::shared_ptr<const Program> program, std::uint64_t seed)
    : vm_(std::move(program)), rng_(seed ? seed : 1) {
    vm_.set_begin_hook([this](Thread& t) { return on_thread_begin(t); });
    vm_.set_done_hook([this](Thread& t) { on_thread_done(t); });
    vm_.set_end_hook([this](Thread& t) { on_thread_end(t); });
    if (!trigger_count_old()) vm_.set_actions_hook([this](Thread& t) { count_run(t.id); });
    register_script_objects(vm_.object_types());
    bind_core();
}

std::uint64_t ScriptRuntime::random_next() {
    rng_ ^= rng_ << 13;
    rng_ ^= rng_ >> 7;
    rng_ ^= rng_ << 17;
    return rng_;
}

void ScriptRuntime::log(const std::string& kind, const std::string& detail) {
    timeline_.push_back({vm_.now(), kind, detail});
}

std::int64_t ScriptRuntime::make_point(double x, double y, double facing, double height) {
    auto p = std::make_unique<PointObj>();
    p->x = x;
    p->y = y;
    p->facing = facing;
    p->height = height;
    return vm_.add_object(std::move(p));
}

std::int64_t ScriptRuntime::resolve_unitref(std::int64_t ref) const {
    const UnitRefObj* r = vm_.as<UnitRefObj>(ref);
    if (!r) return 0;
    if (!r->variable.empty()) {
        const Value* v = vm_.global(r->variable);
        return v ? v->i : 0;
    }
    return r->unit;
}

bool ScriptRuntime::counts_at_start() const { return vm_.trigger_rules() && !trigger_count_old(); }

bool ScriptRuntime::on_thread_begin(Thread& t) {
    if (!vm_.trigger_rules()) return true;
    const Frame& f = t.frames.front();
    TriggerObj* tr = trigger(f.trigger);
    if (!tr || tr->function != f.fn) return true;
    if (vm_.begun_threads() >= kMostLiveThreads) {
        if (!threads_logged_) log("limit", "too many live threads, not started: " + tr->function_name);
        threads_logged_ = true;
        return false;
    }
    if (trigger_count_old()) return true;
    thread_trigger_[t.id] = f.trigger;
    if (f.base < t.stack.size() && t.stack[f.base].i != 0) ++tr->eval_count;
    return true;
}

bool ScriptRuntime::nesting_left() {
    if (!vm_.trigger_rules() || nested_ < kMostNestedStarts) return true;
    if (!nesting_logged_) log("limit", "too many nested trigger starts");
    nesting_logged_ = true;
    return false;
}

void ScriptRuntime::on_thread_done(Thread& t) {
    local_tables_.erase(t.id);
    if (t.result.i != 0) count_run(t.id);
    thread_trigger_.erase(t.id);
}

void ScriptRuntime::on_thread_end(Thread& t) {
    if (!vm_.trigger_rules()) return;
    local_tables_.erase(t.id);
    thread_trigger_.erase(t.id);
}

void ScriptRuntime::count_run(std::uint32_t thread) {
    auto it = thread_trigger_.find(thread);
    if (it == thread_trigger_.end()) return;
    if (TriggerObj* tr = trigger(it->second)) ++tr->exec_count;
    thread_trigger_.erase(it);
}

std::vector<std::uint32_t> ScriptRuntime::trigger_threads(std::int64_t trig) const {
    static const bool old = [] {
        const char* e = std::getenv("OMC_TRIGGER_THREADS_OLD");
        return e && *e && *e != '0';
    }();
    std::vector<std::uint32_t> ids;
    if (old) {
        for (const auto& [tid, of] : thread_trigger_)
            if (of == trig) ids.push_back(tid);
        return ids;
    }
    if (trig == 0) return ids;
    for (const std::unique_ptr<Thread>& t : vm_.threads_)
        if (t->state != ThreadState::Done && t->state != ThreadState::Failed && !t->frames.empty() && t->frames.front().trigger == trig)
            ids.push_back(t->id);
    return ids;
}

void ScriptRuntime::run_trigger_thread(std::int64_t trig, const EventContext& ev, bool test_conds) {
    TriggerObj* tr = trigger(trig);
    if (!tr || tr->function < 0) return;
    if (!counts_at_start()) ++tr->eval_count;
    const std::uint32_t id =
        vm_.spawn(tr->function, {Value::of_bool(test_conds), Value::of_bool(true)}, ev, trig);
    thread_trigger_[id] = trig;
    log("run", tr->function_name);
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
    for (std::size_t i = 0; i < count; ++i) {
        const EventReg& listed = regs_[order_[i]];
        if (listed.done || listed.event != event || (listed.repeat && vm_.trigger_rules())) continue;
        const EventReg reg = listed;
        TriggerObj* tr = trigger(reg.trigger);
        if (!tr || tr->destroyed || !tr->enabled) continue;
        if (match && !match(reg)) continue;
        run_trigger_thread(reg.trigger, ev, true);
        ++n;
    }
    return n;
}

bool ScriptRuntime::fire_registration(std::size_t index, const EventContext& ev) {
    if (index >= regs_.size() || regs_[index].done) return false;
    if (regs_[index].repeat && vm_.trigger_rules()) return false;
    const std::int64_t trig = regs_[index].trigger;
    TriggerObj* tr = trigger(trig);
    if (!tr || tr->destroyed || !tr->enabled) return false;
    run_trigger_thread(trig, ev, true);
    return true;
}

bool ScriptRuntime::start(const std::string& entry) {
    if (started_) return false;
    started_ = true;
    const Program& p = vm_.program();
    if (p.init_function >= 0) vm_.run_now(p.init_function, {});
    const int f = p.find_function(entry);
    if (f < 0) {
        vm_.note_error("entry function not found: " + entry);
        return false;
    }
    log("entry", entry);
    const bool done = vm_.run_now(f, {});
    log("event", "MapInit");
    fire("MapInit", nullptr, EventContext{});
    vm_.run_ready();
    return done;
}

void ScriptRuntime::step_to(std::int64_t tick) {
    for (std::int64_t k = vm_.now() + 1; k <= tick; ++k) {
        vm_.set_now(k);
        if (ai_paused_ && vm_.trigger_rules()) hold_ai_time();
        for (std::size_t i = 0; i < order_.size(); ++i) {
            EventReg& r = regs_[order_[i]];
            if (r.done || r.due_tick < 0 || r.due_tick > k) continue;
            const std::string ev = r.event;
            const std::int64_t trig = r.trigger;
            if (ev == "TimeElapsed") {
                r.done = true;
            } else if (ev == "TimePeriodic") {
                const bool real = !wait_time_type_old() && r.args.size() > 2 && r.args[2].i == kTimeReal;
                if (!real) {
                    r.due_tick += std::max<std::int64_t>(1, seconds_to_ticks(r.args[1].i));
                } else {
                    const std::int64_t den = 5 * kFixedOne;
                    r.rem += r.args[1].i * Vm::kTicksPerSecond * (speed_index_ + 3);
                    r.due_tick = std::max<std::int64_t>(r.due_tick + 1, (r.rem + den - 1) / den);
                }
            }
            TriggerObj* tr = trigger(trig);
            if (tr && !tr->destroyed && tr->enabled) run_trigger_thread(trig, EventContext{}, true);
        }
        for (std::int64_t tid : timers_) {
            TimerObj* t = vm_.as<TimerObj>(tid);
            if (!t || !t->running || t->paused_at >= 0 || t->due_tick > k) continue;
            if (t->periodic) {
                if (!t->real) {
                    t->due_tick += std::max<std::int64_t>(1, whole_number(t->duration * Vm::kTicksPerSecond));
                } else {
                    const std::int64_t den = 5 * kFixedOne;
                    t->rem += t->raw * Vm::kTicksPerSecond * (speed_index_ + 3);
                    t->due_tick = std::max<std::int64_t>(t->due_tick + 1, (t->rem + den - 1) / den);
                }
                t->start_tick = k;
            } else {
                t->running = false;
            }
            EventContext ev;
            ev.timer = tid;
            log("timer", std::to_string(tid));
            fire("Timer", [tid](const EventReg& r) { return r.args.size() > 1 && r.args[1].i == tid; }, ev);
        }
        if (!queue_paused_ && !queue_.empty() && !queue_owner_live()) {
            queue_owner_ = 0;
            advance_queue();
        }
        vm_.run_ready();
        if (k % kReleaseTicks == 0 && !vm_.first_run_version()) release_objects();
    }
}

void ScriptRuntime::release_objects() {
    if (vm_.current()) return;
    for (auto it = local_tables_.begin(); it != local_tables_.end();) {
        if (it->first != 0 && !vm_.thread(it->first)) it = local_tables_.erase(it);
        else ++it;
    }
    std::vector<std::int64_t> roots;
    if (object_roots_) object_roots_(roots);
    for (const EventReg& r : regs_)
        for (const Value& v : r.args) roots.push_back(v.i);
    for (const auto& e : global_table_) roots.push_back(e.second.i);
    for (const auto& t : local_tables_)
        for (const auto& e : t.second) roots.push_back(e.second.i);
    vm_.release_unreachable(roots);
}

bool ScriptRuntime::queue_owner_live() {
    const Thread* t = queue_owner_ ? vm_.thread(queue_owner_) : nullptr;
    return t && t->state != ThreadState::Done && t->state != ThreadState::Failed;
}

bool ScriptRuntime::holds_queue(const Thread& thread) {
    if (queue_owner_ == 0) return false;
    if (queue_owner_ == thread.id) return true;
    if (!vm_.trigger_rules() || !queue_owner_live()) return false;
    for (const Thread* t = thread.waited_by ? vm_.thread(thread.waited_by) : nullptr; t; t = t->waited_by ? vm_.thread(t->waited_by) : nullptr)
        if (t->id == queue_owner_) return true;
    return false;
}

bool ScriptRuntime::unwind(std::uint32_t thread, std::size_t depth) {
    if (!vm_.unwind(thread, depth)) return false;
    queue_.erase(std::remove(queue_.begin(), queue_.end(), thread), queue_.end());
    if (queue_owner_ == thread && queue_owner_frames_ > depth) queue_owner_ = 0;
    return true;
}

void ScriptRuntime::advance_queue() {
    while (!queue_.empty()) {
        const std::uint32_t next = queue_.front();
        queue_.pop_front();
        Thread* t = vm_.thread(next);
        if (!t || t->state != ThreadState::Blocked) continue;
        queue_owner_ = next;
        queue_owner_frames_ = t->frames.size();
        vm_.wake(next);
        break;
    }
}

std::vector<std::pair<std::string, Value>>& ScriptRuntime::data_table(NativeCall& c) {
    if (c.b(0)) return global_table_;
    return local_tables_[c.th.id];
}

bool ScriptRuntime::old_math() const { return script_math_old() || vm_.first_run_version(); }

void ScriptRuntime::bind_event_adders() {
    Vm& vm = vm_;
    for (const NativeInfo& n : vm.program().natives) {
        if (n.name.rfind("TriggerAddEvent", 0) != 0) continue;
        const std::string ev = n.name.substr(15);
        vm.bind(n.name, [this, ev](NativeCall& c) {
            EventReg r;
            r.trigger = c.argc > 0 ? c.i(0) : 0;
            r.event = ev;
            r.args.assign(c.args, c.args + c.argc);
            if (ev == "Generic" && c.argc > 1) r.name = c.s(1);
            const std::int64_t tt = c.argc > 2 ? c.i(2) : 0;
            if ((ev == "TimeElapsed" || ev == "TimePeriodic") && !wait_time_type_old() && (tt < 0 || tt > 2)) {
                vm_.note_error(std::string("TriggerAddEvent") + ev + ": invalid time type " + std::to_string(tt));
                return Value{};
            }
            if (ev == "TimeElapsed" && c.argc > 1) r.due_tick = time_to_ticks(c.i(1), tt) + (tt == kTimeAi ? ai_held_ : 0);
            if (ev == "TimePeriodic" && c.argc > 1) {
                r.due_tick = vm_.now() + std::max<std::int64_t>(1, time_to_ticks(c.i(1), tt));
                if (tt == kTimeReal && !wait_time_type_old())
                    r.rem = vm_.now() * 5 * kFixedOne + c.i(1) * Vm::kTicksPerSecond * (speed_index_ + 3);
            }
            order_.push_back(std::uint32_t(regs_.size()));
            regs_.push_back(std::move(r));
            regs_.back().repeat = repeats_earlier(regs_.size() - 1);
            return Value{};
        });
    }
}

void ScriptRuntime::bind_data_tables() {
    Vm& vm = vm_;
    for (const NativeInfo& n : vm.program().natives) {
        const bool set = n.name.rfind("DataTableSet", 0) == 0;
        const bool get = n.name.rfind("DataTableGet", 0) == 0;
        if (!set && !get) continue;
        if (set)
            vm.bind(n.name, [this](NativeCall& c) {
                auto& tbl = data_table(c);
                auto it = std::find_if(tbl.begin(), tbl.end(), [&](const auto& e) { return e.first == c.s(1); });
                if (it == tbl.end()) tbl.emplace_back(c.s(1), c.args[2]);
                else it->second = c.args[2];
                return Value{};
            });
        else
            vm.bind(n.name, [this](NativeCall& c) {
                auto& tbl = data_table(c);
                for (const auto& [k, v] : tbl)
                    if (k == c.s(1)) return v;
                return Value{};
            });
    }
    vm.bind("DataTableClear", [this](NativeCall& c) {
        data_table(c).clear();
        return Value{};
    });
    vm.bind("DataTableValueCount", [this](NativeCall& c) { return Value::of_int(std::int64_t(data_table(c).size())); });
    vm.bind("DataTableValueName", [this](NativeCall& c) {
        auto& tbl = data_table(c);
        const std::int64_t k = c.i(1);
        if (k < 1 || k > std::int64_t(tbl.size())) return Value::of_string("");
        return Value::of_string(tbl[std::size_t(k - 1)].first);
    });
    vm.bind("DataTableValueExists", [this](NativeCall& c) {
        for (const auto& e : data_table(c))
            if (e.first == c.s(1)) return Value::of_bool(true);
        return Value::of_bool(false);
    });
    vm.bind("DataTableValueRemove", [this](NativeCall& c) {
        auto& tbl = data_table(c);
        tbl.erase(std::remove_if(tbl.begin(), tbl.end(), [&](const auto& e) { return e.first == c.s(1); }), tbl.end());
        return Value{};
    });
}

void ScriptRuntime::bind_triggers() {
    Vm& vm = vm_;
    vm.bind("TriggerCreate", [this](NativeCall& c) {
        auto t = std::make_unique<TriggerObj>();
        t->function_name = c.s(0);
        t->function = vm_.program().find_function(c.s(0));
        if (t->function < 0) vm_.note_error("TriggerCreate: no function " + c.s(0));
        const std::int64_t id = vm_.add_object(std::move(t));
        triggers_.push_back(id);
        return Value::of_handle(id);
    });
    vm.bind("TriggerFind", [this](NativeCall& c) {
        for (std::int64_t id : triggers_)
            if (TriggerObj* t = trigger(id); t && t->function_name == c.s(0)) return Value::of_handle(id);
        return Value{};
    });
    vm.bind("TriggerDestroy", [this](NativeCall& c) {
        if (TriggerObj* t = trigger(c.i(0))) t->destroyed = true;
        return Value{};
    });
    vm.bind("TriggerEnable", [this](NativeCall& c) {
        if (TriggerObj* t = trigger(c.i(0))) {
            if (t->enabled != c.b(1)) log(c.b(1) ? "enable" : "disable", t->function_name);
            if (!t->enabled && c.b(1)) move_to_end(c.i(0));
            t->enabled = c.b(1);
        }
        return Value{};
    });
    vm.bind("TriggerIsEnabled", [this](NativeCall& c) {
        TriggerObj* t = trigger(c.i(0));
        return Value::of_bool(t && t->enabled);
    });
    vm.bind("TriggerResetCounts", [this](NativeCall& c) {
        if (TriggerObj* t = trigger(c.i(0))) t->exec_count = t->eval_count = 0;
        return Value{};
    });
    vm.bind("TriggerGetExecCount", [this](NativeCall& c) {
        TriggerObj* t = trigger(c.i(0));
        return Value::of_int(t ? t->exec_count : 0);
    });
    vm.bind("TriggerGetEvalCount", [this](NativeCall& c) {
        TriggerObj* t = trigger(c.i(0));
        return Value::of_int(t ? t->eval_count : 0);
    });
    vm.bind("TriggerGetFunction", [this](NativeCall& c) {
        TriggerObj* t = trigger(c.i(0));
        return t ? Value::of_string(t->function_name) : Value{};
    });
    vm.bind("TriggerGetCurrent", [](NativeCall& c) { return Value::of_handle(c.trigger()); });
    vm.bind("TriggerActiveCount", [this](NativeCall& c) {
        return Value::of_int(std::int64_t(trigger_threads(c.i(0)).size()));
    });
    vm.bind("TriggerStop", [this](NativeCall& c) {
        for (std::uint32_t id : trigger_threads(c.i(0))) vm_.kill(id);
        return Value{};
    });
    auto child_event = [this](const NativeCall& c) {
        static const bool old = [] {
            const char* e = std::getenv("OMC_SCRIPT_CHILD_EVENT_OLD");
            return e && *e && *e != '0';
        }();
        return old || vm_.first_run_version() ? EventContext{} : c.th.ev;
    };
    vm.bind("TriggerExecute", [this, child_event](NativeCall& c) {
        TriggerObj* t = trigger(c.i(0));
        if (!t || t->function < 0 || !nesting_left()) return Value{};
        const bool own_thread = !c.b(2) || vm_.trigger_rules();
        const bool at_start = !trigger_count_old() && own_thread;
        if (!at_start) ++t->exec_count;
        if (!trigger_count_old() && !counts_at_start() && c.b(1)) ++t->eval_count;
        log("execute", t->function_name);
        if (!own_thread) {
            c.call_function(t->function, {Value::of_bool(c.b(1)), Value::of_bool(true)}, c.i(0), true);
        } else {
            const std::uint32_t id = vm_.spawn(t->function, {Value::of_bool(c.b(1)), Value::of_bool(true)},
                                               child_event(c), c.i(0));
            if (at_start) thread_trigger_[id] = c.i(0);
            if (Thread* inner = c.b(2) ? vm_.thread(id) : nullptr) inner->waited_by = c.th.id;
            static const bool defer_old = [] {
                const char* e = std::getenv("OMC_TRIGGER_EXECUTE_DEFER_OLD");
                return e && *e && *e != '0';
            }();
            ++nested_;
            if (!defer_old || c.b(2)) vm_.run_thread_now(id);
            --nested_;
            if (c.b(2)) vm_.wait_for(c.th, id);
        }
        return Value{};
    });
    vm.bind("TriggerEvaluate", [this, child_event](NativeCall& c) {
        TriggerObj* t = trigger(c.i(0));
        if (!t || t->function < 0 || !nesting_left()) return Value::of_bool(false);
        ++t->eval_count;
        ++nested_;
        Value r;
        vm_.run_now(t->function, {Value::of_bool(true), Value::of_bool(false)}, &r, child_event(c));
        --nested_;
        return Value::of_bool(r.i != 0);
    });
}

void ScriptRuntime::bind_trigger_queue() {
    Vm& vm = vm_;
    vm.bind("TriggerQueueEnter", [this](NativeCall& c) {
        const std::uint32_t self = c.th.id;
        const bool owner_live = queue_owner_live();
        if (holds_queue(c.th)) return Value{};
        if (!owner_live && queue_.empty() && !queue_paused_) {
            queue_owner_ = self;
            queue_owner_frames_ = c.th.frames.size();
            return Value{};
        }
        if (!owner_live) queue_owner_ = 0;
        queue_.push_back(self);
        c.block();
        log("queue_wait", std::to_string(self));
        if (!owner_live && !queue_paused_) advance_queue();
        return Value{};
    });
    vm.bind("TriggerQueueExit", [this](NativeCall& c) {
        if (!holds_queue(c.th)) return Value{};
        queue_owner_ = 0;
        if (!queue_paused_) advance_queue();
        return Value{};
    });
    vm.bind("TriggerQueuePause", [this](NativeCall& c) {
        queue_paused_ = c.b(0);
        log(queue_paused_ ? "queue_pause" : "queue_resume", "");
        if (!queue_paused_ && queue_owner_ == 0) advance_queue();
        return Value{};
    });
    vm.bind("TriggerQueueClear", [this](NativeCall& c) {
        const std::int64_t opt = c.i(0);
        std::size_t dropped = 0;
        for (std::uint32_t id : queue_) {
            Thread* t = vm_.thread(id);
            if (t && t->state == ThreadState::Blocked) {
                vm_.kill(id);
                ++dropped;
            }
        }
        queue_.clear();
        if (queue_owner_ && opt != 0) {
            const std::uint32_t owner = queue_owner_;
            queue_owner_ = 0;
            if (opt == 2) vm_.kill(owner);
        }
        log("queue_clear", std::to_string(dropped) + " dropped, option " + std::to_string(opt));
        return Value{};
    });
    {
        static const bool send_event_old = [] {
            const char* e = std::getenv("OMC_TRIGGER_SEND_EVENT_OLD");
            return e && *e && *e != '0';
        }();
        if (!send_event_old)
            vm.bind("TriggerSendEvent", [this](NativeCall& c) {
                const std::string name = c.s(0);
                fire("Generic", [&name](const EventReg& r) { return r.name == name; }, EventContext{});
                return Value{};
            });
    }
    vm.bind("TriggerQueueIsEmpty", [this](NativeCall&) {
        return Value::of_bool(!queue_owner_live() && queue_.empty());
    });
}

void ScriptRuntime::bind_waits() {
    Vm& vm = vm_;
    vm.bind("Wait", [this](NativeCall& c) {
        const std::int64_t tt = c.argc > 1 ? c.i(1) : 0;
        if (!wait_time_type_old() && (tt < 0 || tt > 2)) {
            vm_.note_error("Wait: invalid time type " + std::to_string(tt));
            return Value{};
        }
        const std::int64_t n = time_to_ticks(c.i(0), tt);
        c.wait_ticks(n);
        c.th.ai_time = tt == kTimeAi && vm_.trigger_rules();
        if (tt == kTimeReal && n > 0 && !wait_time_type_old()) {
            if (real_waits_.size() > 32)
                for (auto it = real_waits_.begin(); it != real_waits_.end();) {
                    Thread* w = vm_.thread(it->first);
                    if (!w || w->state != ThreadState::Waiting || w->wake_tick != it->second) it = real_waits_.erase(it);
                    else ++it;
                }
            real_waits_[c.th.id] = c.th.wake_tick;
        }
        return Value{};
    });
    if (!wait_time_type_old()) {
        vm.bind("GameGetSpeedValue", [this](NativeCall&) { return Value::of_int(speed_index_); });
        vm.bind("GameSetSpeedValue", [this](NativeCall& c) {
            request_game_speed(int(c.i(0)));
            return Value{};
        });
        vm.bind("GameSetSpeedLocked", [this](NativeCall& c) {
            speed_locked_ = c.b(0);
            return Value{};
        });
        vm.bind("GameIsSpeedLocked", [this](NativeCall&) { return Value::of_bool(speed_locked_); });
    }
}

void ScriptRuntime::bind_timers() {
    Vm& vm = vm_;
    vm.bind("TimerCreate", [this](NativeCall&) {
        const std::int64_t id = vm_.add_object(std::make_unique<TimerObj>());
        timers_.push_back(id);
        return Value::of_handle(id);
    });
    vm.bind("TimerStart", [this](NativeCall& c) {
        TimerObj* t = vm_.as<TimerObj>(c.i(0));
        if (!t) return Value{};
        t->duration = c.f(1);
        t->periodic = c.b(2);
        t->running = true;
        t->paused_at = -1;
        t->start_tick = vm_.now();
        const std::int64_t tt = c.argc > 3 ? c.i(3) : 0;
        if (!wait_time_type_old() && (tt < 0 || tt > 2)) {
            vm_.note_error("TimerStart: invalid time type " + std::to_string(tt));
            t->running = false;
            return Value{};
        }
        t->raw = c.i(1);
        t->real = tt == kTimeReal && !wait_time_type_old();
        t->ai = tt == kTimeAi && !wait_time_type_old();
        t->due_tick = vm_.now() + std::max<std::int64_t>(1, time_to_ticks(c.i(1), tt));
        t->rem = t->real ? vm_.now() * 5 * kFixedOne + t->raw * Vm::kTicksPerSecond * (speed_index_ + 3) : 0;
        t->tick_scale = t->real ? speed_multiplier() : 1.0;
        last_timer_ = c.i(0);
        return Value{};
    });
    vm.bind("TimerRestart", [this](NativeCall& c) {
        TimerObj* t = vm_.as<TimerObj>(c.i(0));
        if (!t) return Value{};
        t->running = true;
        t->paused_at = -1;
        t->start_tick = vm_.now();
        t->tick_scale = t->real ? speed_multiplier() : 1.0;
        t->due_tick = vm_.now() + std::max<std::int64_t>(1, wait_time_type_old() ? whole_number(t->duration * Vm::kTicksPerSecond) : time_to_ticks(t->raw, t->real ? kTimeReal : 0));
        t->rem = t->real ? vm_.now() * 5 * kFixedOne + t->raw * Vm::kTicksPerSecond * (speed_index_ + 3) : 0;
        return Value{};
    });
    vm.bind("TimerLastStarted", [this](NativeCall&) { return Value::of_handle(last_timer_); });
    vm.bind("TimerPause", [this](NativeCall& c) {
        TimerObj* t = vm_.as<TimerObj>(c.i(0));
        if (!t) return Value{};
        if (c.b(1) && t->paused_at < 0) {
            t->paused_at = vm_.now();
        } else if (!c.b(1) && t->paused_at >= 0) {
            const std::int64_t d = vm_.now() - t->paused_at;
            t->due_tick += d;
            t->start_tick += d;
            t->paused_at = -1;
        }
        return Value{};
    });
    vm.bind("TimerIsPaused", [this](NativeCall& c) {
        TimerObj* t = vm_.as<TimerObj>(c.i(0));
        return Value::of_bool(t && t->paused_at >= 0);
    });
    vm.bind("TimerGetElapsed", [this](NativeCall& c) {
        TimerObj* t = vm_.as<TimerObj>(c.i(0));
        if (!t || !t->running) return Value{};
        const std::int64_t at = t->paused_at >= 0 ? t->paused_at : vm_.now();
        return fx(double(at - t->start_tick) / (Vm::kTicksPerSecond * t->tick_scale));
    });
    vm.bind("TimerGetRemaining", [this](NativeCall& c) {
        TimerObj* t = vm_.as<TimerObj>(c.i(0));
        if (!t || !t->running) return Value{};
        const std::int64_t at = t->paused_at >= 0 ? t->paused_at : vm_.now();
        return fx(double(std::max<std::int64_t>(0, t->due_tick - at)) / (Vm::kTicksPerSecond * t->tick_scale));
    });
    vm.bind("TimerGetDuration", [this](NativeCall& c) {
        TimerObj* t = vm_.as<TimerObj>(c.i(0));
        return t ? fx(t->duration) : Value{};
    });
    vm.bind("EventTimer", [](NativeCall& c) { return Value::of_handle(c.th.ev.timer); });
    vm.bind("EventUnit", [](NativeCall& c) { return Value::of_handle(c.th.ev.unit); });
    vm.bind("EventPlayer", [](NativeCall& c) { return Value::of_int(c.th.ev.player); });
    vm.bind("GameGetMissionTime", [this](NativeCall&) { return fx(double(vm_.now()) / Vm::kTicksPerSecond); });
}

void ScriptRuntime::bind_conversions() {
    Vm& vm = vm_;
    vm.bind("IntToFixed", [](NativeCall& c) { return Value::of_int(c.i(0) * kFixedOne); });
    vm.bind("FixedToInt", [](NativeCall& c) { return Value::of_int(c.i(0) / kFixedOne); });
    vm.bind("IntToString", [](NativeCall& c) { return Value::of_string(std::to_string(c.i(0))); });
    vm.bind("IntToText", [](NativeCall& c) { return Value::of_string(std::to_string(c.i(0))); });
    auto fixed_str = [](NativeCall& c) {
        char buf[64];
        int prec = int(c.i(1));
        if (prec < 0) prec = 0;
        if (prec > 8) prec = 8;
        std::snprintf(buf, sizeof buf, "%.*f", prec, c.f(0));
        return Value::of_string(buf);
    };
    vm.bind("FixedToString", fixed_str);
    vm.bind("FixedToText", fixed_str);
    vm.bind("StringToInt", [](NativeCall& c) { return Value::of_int(std::strtoll(c.s(0).c_str(), nullptr, 10)); });
    vm.bind("StringToFixed", [](NativeCall& c) { return fx(std::strtod(c.s(0).c_str(), nullptr)); });
    vm.bind("StringToText", [](NativeCall& c) { return c.args[0]; });
    vm.bind("StringExternal", [this](NativeCall& c) {
        auto it = external_.find(c.s(0));
        ++(it == external_.end() ? external_misses_ : external_hits_);
        return Value::of_string(it == external_.end() ? c.s(0) : it->second);
    });
    vm.bind("StringLength", [](NativeCall& c) { return Value::of_int(std::int64_t(c.s(0).size())); });
    vm.bind("BoolToInt", [](NativeCall& c) { return Value::of_int(c.b(0) ? 1 : 0); });
}

void ScriptRuntime::bind_strings() {
    Vm& vm = vm_;
    vm.bind("StringCase", [](NativeCall& c) {
        std::string s = c.s(0);
        for (char& ch : s)
            ch = char(c.b(1) ? std::toupper(static_cast<unsigned char>(ch)) : std::tolower(static_cast<unsigned char>(ch)));
        return Value::of_string(s);
    });
    vm.bind("TextCase", [](NativeCall& c) {
        std::string s = c.s(0);
        for (char& ch : s)
            ch = char(c.b(1) ? std::toupper(static_cast<unsigned char>(ch)) : std::tolower(static_cast<unsigned char>(ch)));
        return Value::of_string(s);
    });
    vm.bind("StringFind", [](NativeCall& c) {
        const std::string a = c.b(2) ? c.s(0) : lower(c.s(0));
        const std::string b = c.b(2) ? c.s(1) : lower(c.s(1));
        const std::size_t at = a.find(b);
        return Value::of_int(at == std::string::npos ? -1 : std::int64_t(at) + 1);
    });
    vm.bind("StringContains", [](NativeCall& c) {
        const std::string a = c.b(3) ? c.s(0) : lower(c.s(0));
        const std::string b = c.b(3) ? c.s(1) : lower(c.s(1));
        if (b.size() > a.size()) return Value::of_bool(false);
        switch (c.i(2)) {
            case 0: return Value::of_bool(a.compare(0, b.size(), b) == 0);
            case 1: return Value::of_bool(a.compare(a.size() - b.size(), b.size(), b) == 0);
            default: return Value::of_bool(a.find(b) != std::string::npos);
        }
    });
    vm.bind("StringWord", [](NativeCall& c) {
        const std::string& s = c.s(0);
        std::int64_t k = 0;
        std::size_t i = 0;
        while (i < s.size()) {
            while (i < s.size() && s[i] == ' ') ++i;
            const std::size_t start = i;
            while (i < s.size() && s[i] != ' ') ++i;
            if (i > start && ++k == c.i(1)) return Value::of_string(s.substr(start, i - start));
        }
        return Value::of_string("");
    });
    vm.bind("StringReplace", [](NativeCall& c) {
        std::string s = c.s(0);
        std::int64_t a = std::max<std::int64_t>(1, c.i(2)), b = std::min<std::int64_t>(std::int64_t(s.size()), c.i(3));
        if (b < a) return Value::of_string(s);
        s.replace(std::size_t(a - 1), std::size_t(b - a + 1), c.s(1));
        return Value::of_string(s);
    });
    vm.bind("StringReplaceWord", [](NativeCall& c) {
        const std::string& s = c.s(0);
        const std::string& w = c.s(1);
        if (w.empty()) return Value::of_string(s);
        const std::string hay = c.b(4) ? s : lower(s);
        const std::string needle = c.b(4) ? w : lower(w);
        std::string out;
        std::size_t i = 0;
        std::int64_t done = 0;
        while (i < s.size()) {
            const std::size_t at = hay.find(needle, i);
            if (at == std::string::npos || (c.i(3) > 0 && done >= c.i(3))) break;
            out.append(s, i, at - i);
            out += c.s(2);
            i = at + w.size();
            ++done;
        }
        out.append(s, i, std::string::npos);
        return Value::of_string(out);
    });
    vm.bind("TextWithColor", [](NativeCall& c) { return c.args[0]; });
    vm.bind("StringSub", [](NativeCall& c) {
        const std::string& s = c.s(0);
        std::int64_t a = c.i(1), b = c.i(2);
        if (a < 1) a = 1;
        if (b > std::int64_t(s.size())) b = std::int64_t(s.size());
        if (b < a) return Value::of_string("");
        return Value::of_string(s.substr(std::size_t(a - 1), std::size_t(b - a + 1)));
    });
    vm.bind("StringEqual", [](NativeCall& c) {
        if (c.b(2)) return Value::of_bool(c.s(0) == c.s(1));
        const std::string& a = c.s(0);
        const std::string& b = c.s(1);
        if (a.size() != b.size()) return Value::of_bool(false);
        for (std::size_t k = 0; k < a.size(); ++k)
            if (std::tolower((unsigned char)a[k]) != std::tolower((unsigned char)b[k])) return Value::of_bool(false);
        return Value::of_bool(true);
    });
}

void ScriptRuntime::bind_math() {
    Vm& vm = vm_;
    vm.bind("AbsI", [](NativeCall& c) { return Value::of_int(c.i(0) < 0 ? -c.i(0) : c.i(0)); });
    vm.bind("AbsF", [](NativeCall& c) { return Value::of_int(c.i(0) < 0 ? -c.i(0) : c.i(0)); });
    vm.bind("MinI", [](NativeCall& c) { return Value::of_int(std::min(c.i(0), c.i(1))); });
    vm.bind("MaxI", [](NativeCall& c) { return Value::of_int(std::max(c.i(0), c.i(1))); });
    vm.bind("MinF", [](NativeCall& c) { return Value::of_int(std::min(c.i(0), c.i(1))); });
    vm.bind("MaxF", [](NativeCall& c) { return Value::of_int(std::max(c.i(0), c.i(1))); });
    vm.bind("ModI", [](NativeCall& c) {
        if (c.i(1) == 0) {
            c.fail("divide by zero");
            return Value{};
        }
        return Value::of_int(c.i(0) % c.i(1));
    });
    vm.bind("ModF", [](NativeCall& c) {
        if (c.i(1) == 0) {
            c.fail("divide by zero");
            return Value{};
        }
        return Value::of_int(c.i(0) % c.i(1));
    });
    vm.bind("SquareRoot", [](NativeCall& c) { return fx(c.f(0) > 0 ? std::sqrt(c.f(0)) : 0.0); });
    vm.bind("Pow", [this](NativeCall& c) { return fx(power(c.i(0), c.i(1), old_math())); });
    vm.bind("Sin", [this](NativeCall& c) { return fx(sine_degrees(c.i(0), old_math())); });
    vm.bind("Cos", [this](NativeCall& c) { return fx(cosine_degrees(c.i(0), old_math())); });
    vm.bind("ATan2", [this](NativeCall& c) { return fx(angle_degrees(c.f(0), c.f(1), old_math())); });
    vm.bind("RandomInt", [this](NativeCall& c) {
        std::int64_t lo = c.i(0), hi = c.i(1);
        if (hi < lo) std::swap(lo, hi);
        const std::uint64_t span = std::uint64_t(hi - lo) + 1;
        return Value::of_int(lo + std::int64_t(random_next() % span));
    });
    vm.bind("RandomFixed", [this](NativeCall& c) {
        std::int64_t lo = c.i(0), hi = c.i(1);
        if (hi < lo) std::swap(lo, hi);
        const std::uint64_t span = std::uint64_t(hi - lo) + 1;
        return Value::of_int(lo + std::int64_t(random_next() % span));
    });
}

void ScriptRuntime::bind_points() {
    Vm& vm = vm_;
    vm.bind("Point", [this](NativeCall& c) { return Value::of_handle(make_point(c.f(0), c.f(1))); });
    vm.bind("PointFromId", [this](NativeCall& c) {
        PointObj p;
        if (!point_lookup_ || !point_lookup_(int(c.i(0)), p)) {
            vm_.note_error("PointFromId: unknown point " + std::to_string(c.i(0)));
            return Value{};
        }
        return Value::of_handle(make_point(p.x, p.y, p.facing, p.height));
    });
    vm.bind("PointWithOffset", [this](NativeCall& c) {
        const PointObj* p = vm_.as<PointObj>(c.i(0));
        if (!p) return Value{};
        return Value::of_handle(make_point(p->x + c.f(1), p->y + c.f(2), p->facing, p->height));
    });
    vm.bind("PointWithOffsetPolar", [this](NativeCall& c) {
        const PointObj* p = vm_.as<PointObj>(c.i(0));
        if (!p) return Value{};
        return Value::of_handle(make_point(p->x + c.f(1) * cosine_degrees(c.i(2), old_math()), p->y + c.f(1) * sine_degrees(c.i(2), old_math()), p->facing, p->height));
    });
    vm.bind("PointGetX", [this](NativeCall& c) {
        const PointObj* p = vm_.as<PointObj>(c.i(0));
        return p ? fx(p->x) : Value{};
    });
    vm.bind("PointGetY", [this](NativeCall& c) {
        const PointObj* p = vm_.as<PointObj>(c.i(0));
        return p ? fx(p->y) : Value{};
    });
    vm.bind("PointGetFacing", [this](NativeCall& c) {
        const PointObj* p = vm_.as<PointObj>(c.i(0));
        return p ? fx(p->facing) : Value{};
    });
    vm.bind("PointGetHeight", [this](NativeCall& c) {
        const PointObj* p = vm_.as<PointObj>(c.i(0));
        return p ? fx(p->height) : Value{};
    });
    vm.bind("PointSetFacing", [this](NativeCall& c) {
        if (PointObj* p = vm_.as<PointObj>(c.i(0))) p->facing = c.f(1);
        return Value{};
    });
    vm.bind("PointSetHeight", [this](NativeCall& c) {
        if (PointObj* p = vm_.as<PointObj>(c.i(0))) p->height = c.f(1);
        return Value{};
    });
    vm.bind("PointSet", [this](NativeCall& c) {
        PointObj* a = vm_.as<PointObj>(c.i(0));
        const PointObj* b = vm_.as<PointObj>(c.i(1));
        if (a && b) *a = *b;
        return Value{};
    });
    vm.bind("DistanceBetweenPoints", [this](NativeCall& c) {
        const PointObj* a = vm_.as<PointObj>(c.i(0));
        const PointObj* b = vm_.as<PointObj>(c.i(1));
        if (!a || !b) return Value{};
        return fx(plane_length(a->x - b->x, a->y - b->y, old_math()));
    });
    vm.bind("DistanceSquaredBetweenPoints", [this](NativeCall& c) {
        const PointObj* a = vm_.as<PointObj>(c.i(0));
        const PointObj* b = vm_.as<PointObj>(c.i(1));
        if (!a || !b) return Value{};
        const double dx = a->x - b->x, dy = a->y - b->y;
        return fx(dx * dx + dy * dy);
    });
    vm.bind("AngleBetweenPoints", [this](NativeCall& c) {
        const PointObj* a = vm_.as<PointObj>(c.i(0));
        const PointObj* b = vm_.as<PointObj>(c.i(1));
        if (!a || !b) return Value{};
        return fx(angle_degrees(b->y - a->y, b->x - a->x, old_math()));
    });
    vm.bind("PointsInRange", [this](NativeCall& c) {
        const PointObj* a = vm_.as<PointObj>(c.i(0));
        const PointObj* b = vm_.as<PointObj>(c.i(1));
        if (!a || !b) return Value::of_bool(false);
        return Value::of_bool(plane_length(a->x - b->x, a->y - b->y, old_math()) <= c.f(2));
    });
    vm.bind("PointInterpolate", [this](NativeCall& c) {
        const PointObj* a = vm_.as<PointObj>(c.i(0));
        const PointObj* b = vm_.as<PointObj>(c.i(1));
        if (!a || !b) return Value{};
        const double t = c.f(2);
        return Value::of_handle(make_point(a->x + (b->x - a->x) * t, a->y + (b->y - a->y) * t));
    });
}

void ScriptRuntime::bind_player_groups() {
    Vm& vm = vm_;
    auto new_pg = [this](std::vector<int> players) {
        auto g = std::make_unique<PlayerGroupObj>();
        g->players = std::move(players);
        return Value::of_handle(vm_.add_object(std::move(g)));
    };
    vm.bind("PlayerGroupEmpty", [new_pg](NativeCall&) { return new_pg({}); });
    vm.bind("PlayerGroupAll", [new_pg](NativeCall&) {
        std::vector<int> all;
        for (int k = 0; k <= 15; ++k) all.push_back(k);
        return new_pg(all);
    });
    vm.bind("PlayerGroupSingle", [new_pg](NativeCall& c) { return new_pg({int(c.i(0))}); });
    vm.bind("PlayerGroupCopy", [this, new_pg](NativeCall& c) {
        const PlayerGroupObj* g = vm_.as<PlayerGroupObj>(c.i(0));
        return new_pg(g ? g->players : std::vector<int>{});
    });
    vm.bind("PlayerGroupClear", [this](NativeCall& c) {
        if (PlayerGroupObj* g = vm_.as<PlayerGroupObj>(c.i(0))) g->players.clear();
        return Value{};
    });
    vm.bind("PlayerGroupAdd", [this](NativeCall& c) {
        PlayerGroupObj* g = vm_.as<PlayerGroupObj>(c.i(0));
        if (g && std::find(g->players.begin(), g->players.end(), int(c.i(1))) == g->players.end()) {
            g->players.push_back(int(c.i(1)));
            std::sort(g->players.begin(), g->players.end());
        }
        return Value{};
    });
    vm.bind("PlayerGroupRemove", [this](NativeCall& c) {
        if (PlayerGroupObj* g = vm_.as<PlayerGroupObj>(c.i(0)))
            g->players.erase(std::remove(g->players.begin(), g->players.end(), int(c.i(1))), g->players.end());
        return Value{};
    });
    vm.bind("PlayerGroupCount", [this](NativeCall& c) {
        const PlayerGroupObj* g = vm_.as<PlayerGroupObj>(c.i(0));
        return Value::of_int(g ? std::int64_t(g->players.size()) : 0);
    });
    vm.bind("PlayerGroupPlayer", [this](NativeCall& c) {
        const PlayerGroupObj* g = vm_.as<PlayerGroupObj>(c.i(0));
        const std::int64_t k = c.i(1);
        if (!g || k < 1 || k > std::int64_t(g->players.size())) return Value::of_int(-1);
        return Value::of_int(g->players[std::size_t(k - 1)]);
    });
    vm.bind("PlayerGroupNextPlayer", [this](NativeCall& c) {
        const PlayerGroupObj* g = vm_.as<PlayerGroupObj>(c.i(0));
        if (!g) return Value::of_int(-1);
        for (int p : g->players)
            if (p > c.i(1)) return Value::of_int(p);
        return Value::of_int(-1);
    });
    vm.bind("PlayerGroupHasPlayer", [this](NativeCall& c) {
        const PlayerGroupObj* g = vm_.as<PlayerGroupObj>(c.i(0));
        return Value::of_bool(g && std::find(g->players.begin(), g->players.end(), int(c.i(1))) != g->players.end());
    });
}

void ScriptRuntime::bind_commands() {
    Vm& vm = vm_;
    vm.bind("AbilityCommand", [this](NativeCall& c) {
        auto a = std::make_unique<AbilCmdObj>();
        a->ability = c.s(0);
        a->index = int(c.i(1));
        return Value::of_handle(vm_.add_object(std::move(a)));
    });
    vm.bind("AbilityCommandGetAbility", [this](NativeCall& c) {
        const AbilCmdObj* a = vm_.as<AbilCmdObj>(c.i(0));
        return a ? Value::of_string(a->ability) : Value{};
    });
    vm.bind("AbilityCommandGetCommand", [this](NativeCall& c) {
        const AbilCmdObj* a = vm_.as<AbilCmdObj>(c.i(0));
        return Value::of_int(a ? a->index : 0);
    });
    vm.bind("UnitRefFromUnit", [this](NativeCall& c) {
        auto r = std::make_unique<UnitRefObj>();
        r->unit = c.i(0);
        return Value::of_handle(vm_.add_object(std::move(r)));
    });
    vm.bind("UnitRefFromVariable", [this](NativeCall& c) {
        auto r = std::make_unique<UnitRefObj>();
        r->variable = c.s(0);
        return Value::of_handle(vm_.add_object(std::move(r)));
    });
    vm.bind("UnitRefToUnit", [this](NativeCall& c) { return Value::of_handle(resolve_unitref(c.i(0))); });
}

void ScriptRuntime::bind_core() {
    bind_event_adders();
    bind_data_tables();
    bind_triggers();
    bind_trigger_queue();
    bind_waits();
    bind_timers();
    bind_conversions();
    bind_strings();
    bind_math();
    bind_points();
    bind_player_groups();
    bind_commands();
}

}
