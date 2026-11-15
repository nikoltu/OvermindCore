#include "omc/script/runtime.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace omc::script {

namespace {

constexpr double kPi = 3.14159265358979323846;

std::int64_t seconds_to_ticks(std::int64_t fixed_raw) {
    if (fixed_raw <= 0) return 0;
    return (fixed_raw * Vm::kTicksPerSecond + kFixedOne - 1) / kFixedOne;
}

}

ScriptRuntime::ScriptRuntime(std::shared_ptr<const Program> program, std::uint64_t seed)
    : vm_(std::move(program)), rng_(seed ? seed : 1) {
    vm_.set_done_hook([this](Thread& t) { on_thread_done(t); });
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

void ScriptRuntime::on_thread_done(Thread& t) {
    local_tables_.erase(t.id);
    auto it = thread_trigger_.find(t.id);
    if (it == thread_trigger_.end()) return;
    if (t.result.i != 0)
        if (TriggerObj* tr = trigger(it->second)) ++tr->exec_count;
    thread_trigger_.erase(it);
}

void ScriptRuntime::run_trigger_thread(std::int64_t trig, const EventContext& ev, bool test_conds) {
    TriggerObj* tr = trigger(trig);
    if (!tr || tr->function < 0) return;
    ++tr->eval_count;
    const std::uint32_t id =
        vm_.spawn(tr->function, {Value::of_bool(test_conds), Value::of_bool(true)}, ev, trig);
    thread_trigger_[id] = trig;
    log("run", tr->function_name);
}

std::size_t ScriptRuntime::fire(const std::string& event, const std::function<bool(const EventReg&)>& match,
                                const EventContext& ev) {
    std::size_t n = 0;
    const std::size_t count = regs_.size();
    for (std::size_t i = 0; i < count; ++i) {
        const EventReg reg = regs_[i];
        if (reg.event != event || reg.done) continue;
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
        for (std::size_t i = 0; i < regs_.size(); ++i) {
            EventReg& r = regs_[i];
            if (r.done || r.due_tick < 0 || r.due_tick > k) continue;
            const std::string ev = r.event;
            const std::int64_t trig = r.trigger;
            if (ev == "TimeElapsed") {
                r.done = true;
            } else if (ev == "TimePeriodic") {
                const std::int64_t period = std::max<std::int64_t>(1, seconds_to_ticks(r.args[1].i));
                r.due_tick += period;
            }
            TriggerObj* tr = trigger(trig);
            if (tr && !tr->destroyed && tr->enabled) run_trigger_thread(trig, EventContext{}, true);
        }
        for (std::int64_t tid : timers_) {
            TimerObj* t = vm_.as<TimerObj>(tid);
            if (!t || !t->running || t->paused_at >= 0 || t->due_tick > k) continue;
            if (t->periodic) {
                t->due_tick += std::max<std::int64_t>(1, std::llround(t->duration * Vm::kTicksPerSecond));
                t->start_tick = k;
            } else {
                t->running = false;
            }
            EventContext ev;
            ev.timer = tid;
            log("timer", std::to_string(tid));
            fire("Timer", [tid](const EventReg& r) { return r.args.size() > 1 && r.args[1].i == tid; }, ev);
        }
        vm_.run_ready();
    }
}

void ScriptRuntime::advance_queue() {
    while (!queue_.empty()) {
        const std::uint32_t next = queue_.front();
        queue_.pop_front();
        Thread* t = vm_.thread(next);
        if (!t || t->state != ThreadState::Blocked) continue;
        queue_owner_ = next;
        vm_.wake(next);
        break;
    }
}

std::vector<std::pair<std::string, Value>>& ScriptRuntime::data_table(NativeCall& c) {
    if (c.b(0)) return global_table_;
    return local_tables_[c.th.id];
}

void ScriptRuntime::bind_core() {
    Vm& vm = vm_;
    auto fx = [](double v) { return Value::of_fixed(v); };

    for (const NativeInfo& n : vm.program().natives) {
        if (n.name.rfind("TriggerAddEvent", 0) != 0) continue;
        const std::string ev = n.name.substr(15);
        vm.bind(n.name, [this, ev](NativeCall& c) {
            EventReg r;
            r.trigger = c.argc > 0 ? c.i(0) : 0;
            r.event = ev;
            r.args.assign(c.args, c.args + c.argc);
            if (ev == "TimeElapsed" && c.argc > 1) r.due_tick = seconds_to_ticks(c.i(1));
            if (ev == "TimePeriodic" && c.argc > 1)
                r.due_tick = vm_.now() + std::max<std::int64_t>(1, seconds_to_ticks(c.i(1)));
            regs_.push_back(std::move(r));
            return Value{};
        });
    }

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
        int n = 0;
        for (const auto& [tid, trig] : thread_trigger_)
            if (trig == c.i(0)) ++n;
        return Value::of_int(n);
    });
    vm.bind("TriggerStop", [this](NativeCall& c) {
        std::vector<std::uint32_t> ids;
        for (const auto& [tid, trig] : thread_trigger_)
            if (trig == c.i(0)) ids.push_back(tid);
        for (std::uint32_t id : ids) vm_.kill(id);
        return Value{};
    });
    vm.bind("TriggerExecute", [this](NativeCall& c) {
        TriggerObj* t = trigger(c.i(0));
        if (!t || t->function < 0) return Value{};
        ++t->exec_count;
        log("execute", t->function_name);
        if (c.b(2)) {
            c.call_function(t->function, {Value::of_bool(c.b(1)), Value::of_bool(true)}, c.i(0), true);
        } else {
            const std::uint32_t id = vm_.spawn(t->function, {Value::of_bool(c.b(1)), Value::of_bool(true)},
                                               EventContext{}, c.i(0));
            static const bool defer_old = [] {
                const char* e = std::getenv("OMC_TRIGGER_EXECUTE_DEFER_OLD");
                return e && *e && *e != '0';
            }();
            if (!defer_old) vm_.run_thread_now(id);
        }
        return Value{};
    });
    vm.bind("TriggerEvaluate", [this](NativeCall& c) {
        TriggerObj* t = trigger(c.i(0));
        if (!t || t->function < 0) return Value::of_bool(false);
        ++t->eval_count;
        Value r;
        vm_.run_now(t->function, {Value::of_bool(true), Value::of_bool(false)}, &r);
        return Value::of_bool(r.i != 0);
    });
    vm.bind("TriggerQueueEnter", [this](NativeCall& c) {
        const std::uint32_t self = c.th.id;
        Thread* owner = queue_owner_ ? vm_.thread(queue_owner_) : nullptr;
        const bool owner_live = owner && owner->state != ThreadState::Done && owner->state != ThreadState::Failed;
        if (queue_owner_ == self || (!owner_live && queue_.empty() && !queue_paused_)) {
            queue_owner_ = self;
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
        if (queue_owner_ != c.th.id) return Value{};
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
    vm.bind("TriggerQueueIsEmpty", [this](NativeCall&) {
        Thread* owner = queue_owner_ ? vm_.thread(queue_owner_) : nullptr;
        const bool owner_live = owner && owner->state != ThreadState::Done && owner->state != ThreadState::Failed;
        return Value::of_bool(!owner_live && queue_.empty());
    });
    vm.bind("Wait", [](NativeCall& c) {
        c.wait_ticks(seconds_to_ticks(c.i(0)));
        return Value{};
    });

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
        t->due_tick = vm_.now() + std::max<std::int64_t>(1, seconds_to_ticks(c.i(1)));
        last_timer_ = c.i(0);
        return Value{};
    });
    vm.bind("TimerRestart", [this](NativeCall& c) {
        TimerObj* t = vm_.as<TimerObj>(c.i(0));
        if (!t) return Value{};
        t->running = true;
        t->start_tick = vm_.now();
        t->due_tick = vm_.now() + std::max<std::int64_t>(1, std::llround(t->duration * Vm::kTicksPerSecond));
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
    vm.bind("TimerGetElapsed", [this, fx](NativeCall& c) {
        TimerObj* t = vm_.as<TimerObj>(c.i(0));
        if (!t || !t->running) return Value{};
        const std::int64_t at = t->paused_at >= 0 ? t->paused_at : vm_.now();
        return fx(double(at - t->start_tick) / Vm::kTicksPerSecond);
    });
    vm.bind("TimerGetRemaining", [this, fx](NativeCall& c) {
        TimerObj* t = vm_.as<TimerObj>(c.i(0));
        if (!t || !t->running) return Value{};
        const std::int64_t at = t->paused_at >= 0 ? t->paused_at : vm_.now();
        return fx(double(std::max<std::int64_t>(0, t->due_tick - at)) / Vm::kTicksPerSecond);
    });
    vm.bind("TimerGetDuration", [this, fx](NativeCall& c) {
        TimerObj* t = vm_.as<TimerObj>(c.i(0));
        return t ? fx(t->duration) : Value{};
    });
    vm.bind("EventTimer", [](NativeCall& c) { return Value::of_handle(c.th.ev.timer); });
    vm.bind("EventUnit", [](NativeCall& c) { return Value::of_handle(c.th.ev.unit); });
    vm.bind("EventPlayer", [](NativeCall& c) { return Value::of_int(c.th.ev.player); });
    vm.bind("GameGetMissionTime", [this, fx](NativeCall&) { return fx(double(vm_.now()) / Vm::kTicksPerSecond); });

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
    vm.bind("StringToFixed", [fx](NativeCall& c) { return fx(std::strtod(c.s(0).c_str(), nullptr)); });
    vm.bind("StringToText", [](NativeCall& c) { return c.args[0]; });
    vm.bind("StringExternal", [this](NativeCall& c) {
        auto it = external_.find(c.s(0));
        ++(it == external_.end() ? external_misses_ : external_hits_);
        return Value::of_string(it == external_.end() ? c.s(0) : it->second);
    });
    vm.bind("StringLength", [](NativeCall& c) { return Value::of_int(std::int64_t(c.s(0).size())); });
    vm.bind("BoolToInt", [](NativeCall& c) { return Value::of_int(c.b(0) ? 1 : 0); });
    auto lower = [](std::string s) {
        for (char& ch : s) ch = char(std::tolower(static_cast<unsigned char>(ch)));
        return s;
    };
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
    vm.bind("StringFind", [lower](NativeCall& c) {
        const std::string a = c.b(2) ? c.s(0) : lower(c.s(0));
        const std::string b = c.b(2) ? c.s(1) : lower(c.s(1));
        const std::size_t at = a.find(b);
        return Value::of_int(at == std::string::npos ? -1 : std::int64_t(at) + 1);
    });
    vm.bind("StringContains", [lower](NativeCall& c) {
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
    vm.bind("StringReplaceWord", [lower](NativeCall& c) {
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
    vm.bind("SquareRoot", [fx](NativeCall& c) { return fx(c.f(0) > 0 ? std::sqrt(c.f(0)) : 0.0); });
    vm.bind("Pow", [fx](NativeCall& c) { return fx(std::pow(c.f(0), c.f(1))); });
    vm.bind("Sin", [fx](NativeCall& c) { return fx(std::sin(c.f(0) * kPi / 180.0)); });
    vm.bind("Cos", [fx](NativeCall& c) { return fx(std::cos(c.f(0) * kPi / 180.0)); });
    vm.bind("ATan2", [fx](NativeCall& c) { return fx(std::atan2(c.f(0), c.f(1)) * 180.0 / kPi); });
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
        const double a = c.f(2) * kPi / 180.0;
        return Value::of_handle(make_point(p->x + c.f(1) * std::cos(a), p->y + c.f(1) * std::sin(a), p->facing, p->height));
    });
    vm.bind("PointGetX", [this, fx](NativeCall& c) {
        const PointObj* p = vm_.as<PointObj>(c.i(0));
        return p ? fx(p->x) : Value{};
    });
    vm.bind("PointGetY", [this, fx](NativeCall& c) {
        const PointObj* p = vm_.as<PointObj>(c.i(0));
        return p ? fx(p->y) : Value{};
    });
    vm.bind("PointGetFacing", [this, fx](NativeCall& c) {
        const PointObj* p = vm_.as<PointObj>(c.i(0));
        return p ? fx(p->facing) : Value{};
    });
    vm.bind("PointGetHeight", [this, fx](NativeCall& c) {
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
    vm.bind("DistanceBetweenPoints", [this, fx](NativeCall& c) {
        const PointObj* a = vm_.as<PointObj>(c.i(0));
        const PointObj* b = vm_.as<PointObj>(c.i(1));
        if (!a || !b) return Value{};
        return fx(std::hypot(a->x - b->x, a->y - b->y));
    });
    vm.bind("DistanceSquaredBetweenPoints", [this, fx](NativeCall& c) {
        const PointObj* a = vm_.as<PointObj>(c.i(0));
        const PointObj* b = vm_.as<PointObj>(c.i(1));
        if (!a || !b) return Value{};
        const double dx = a->x - b->x, dy = a->y - b->y;
        return fx(dx * dx + dy * dy);
    });
    vm.bind("AngleBetweenPoints", [this, fx](NativeCall& c) {
        const PointObj* a = vm_.as<PointObj>(c.i(0));
        const PointObj* b = vm_.as<PointObj>(c.i(1));
        if (!a || !b) return Value{};
        return fx(std::atan2(b->y - a->y, b->x - a->x) * 180.0 / kPi);
    });
    vm.bind("PointsInRange", [this](NativeCall& c) {
        const PointObj* a = vm_.as<PointObj>(c.i(0));
        const PointObj* b = vm_.as<PointObj>(c.i(1));
        if (!a || !b) return Value::of_bool(false);
        return Value::of_bool(std::hypot(a->x - b->x, a->y - b->y) <= c.f(2));
    });
    vm.bind("PointInterpolate", [this](NativeCall& c) {
        const PointObj* a = vm_.as<PointObj>(c.i(0));
        const PointObj* b = vm_.as<PointObj>(c.i(1));
        if (!a || !b) return Value{};
        const double t = c.f(2);
        return Value::of_handle(make_point(a->x + (b->x - a->x) * t, a->y + (b->y - a->y) * t));
    });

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

}
