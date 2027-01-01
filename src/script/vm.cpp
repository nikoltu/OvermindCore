#include "omc/script/vm.hpp"

#include "omc/script/script_math.hpp"

#include <algorithm>
#include <cmath>

namespace omc::script {

namespace {

const std::string kEmpty;
constexpr std::int64_t kLocalBit = std::int64_t(1) << 40;

std::int64_t wrap(std::int64_t v) { return std::int32_t(std::uint32_t(std::uint64_t(v))); }

bool arithmetic(Op op, std::int64_t a, std::int64_t b, std::int64_t& r) {
    switch (op) {
        case Op::AddI:
        case Op::AddF: r = a + b; break;
        case Op::SubI:
        case Op::SubF: r = a - b; break;
        case Op::MulI: r = a * b; break;
        case Op::MulF: r = (a * b) >> 12; break;
        case Op::DivI:
        case Op::ModI:
        case Op::DivF:
        case Op::ModF:
            if (b == 0) return false;
            if (op == Op::DivI) r = a / b;
            else if (op == Op::DivF) r = (a * 4096) / b;
            else r = a % b;
            break;
        case Op::Shl: r = std::int64_t(std::uint32_t(a) << (b & 31)); break;
        case Op::Shr: r = std::int32_t(a) >> (b & 31); break;
        case Op::BAnd: r = a & b; break;
        case Op::BOr: r = a | b; break;
        case Op::BXor: r = a ^ b; break;
        case Op::EqI: r = a == b; break;
        case Op::NeI: r = a != b; break;
        case Op::LtI: r = a < b; break;
        case Op::LeI: r = a <= b; break;
        case Op::GtI: r = a > b; break;
        case Op::GeI: r = a >= b; break;
        default: break;
    }
    return true;
}

}

Value Value::of_fixed(double v) { return of_int(whole_number(v * 4096.0)); }

const std::string& Value::str() const { return s ? *s : kEmpty; }

void NativeCall::wait_ticks(std::int64_t ticks) {
    if (ticks < 1) ticks = 1;
    th.state = ThreadState::Waiting;
    th.wake_tick = vm.now_ + ticks;
    th.ai_time = false;
    th.seq = vm.next_seq_++;
    ++vm.stats_.waits;
}

void NativeCall::block() { th.state = ThreadState::Blocked; }

void NativeCall::call_function(int fn, std::vector<Value> call_args, std::int64_t trig, bool discard) {
    vm.pending_.active = true;
    vm.pending_.fn = fn;
    vm.pending_.args = std::move(call_args);
    vm.pending_.trigger = trig;
    vm.pending_.discard = discard;
}

void NativeCall::fail(const std::string& why) { vm.fail(th, why); }

std::int64_t NativeCall::trigger() const { return th.frames.empty() ? 0 : th.frames.back().trigger; }

Vm::Vm(std::shared_ptr<const Program> program) : prog_(std::move(program)) {
    natives_.resize(prog_->natives.size());
    native_since_.resize(prog_->natives.size(), kFirstRunVersion);
    guards_.resize(prog_->natives.size());
    unbound_seen_.resize(prog_->natives.size(), 0);
    globals_.resize(std::size_t(prog_->global_slots));
    for (const std::string& s : prog_->strings) strings_.push_back(std::make_shared<const std::string>(s));
}

bool Vm::bind(const std::string& native, NativeFn fn) {
    auto it = prog_->native_index.find(native);
    if (it == prog_->native_index.end()) return false;
    natives_[std::size_t(it->second)] = std::move(fn);
    native_since_[std::size_t(it->second)] = kFirstRunVersion;
    older_natives_.erase(std::size_t(it->second));
    return true;
}

bool Vm::bind_since(std::uint32_t run_version, const std::string& native, NativeFn fn) {
    const auto it = prog_->native_index.find(native);
    if (it == prog_->native_index.end()) return false;
    run_version = std::min(run_version, kNativesRunVersion);
    const std::size_t k = std::size_t(it->second);
    if (natives_[k] && native_since_[k] == kFirstRunVersion && run_version > kFirstRunVersion) older_natives_[k] = std::move(natives_[k]);
    natives_[k] = std::move(fn);
    native_since_[k] = run_version;
    return true;
}

void Vm::set_guard(const std::string& native, std::function<bool(NativeCall&)> skip) {
    const auto it = prog_->native_index.find(native);
    if (it != prog_->native_index.end()) guards_[std::size_t(it->second)] = std::move(skip);
}

Value Vm::call_native(const std::string& native, std::vector<Value> args) {
    auto it = prog_->native_index.find(native);
    const NativeFn* fn = it == prog_->native_index.end() ? nullptr : this->native(std::size_t(it->second), run_version_);
    if (!fn) return Value{};
    Thread t;
    NativeCall c{*this, t, args.data(), int(args.size()), int(it->second)};
    return (*fn)(c);
}

bool Vm::bound(const std::string& native) const {
    auto it = prog_->native_index.find(native);
    return it != prog_->native_index.end() && bool(natives_[std::size_t(it->second)]);
}

std::int64_t Vm::add_object(std::unique_ptr<Object> o) {
    const std::int64_t id = next_object_++;
    objects_.push_back({id, std::move(o)});
    return id;
}

Object* Vm::object(std::int64_t id) const {
    const auto it = std::lower_bound(objects_.begin(), objects_.end(), id,
                                     [](const Held& h, std::int64_t v) { return h.id < v; });
    return it == objects_.end() || it->id != id ? nullptr : it->object.get();
}

const Value* Vm::global(const std::string& name) const {
    const int g = prog_->find_global(name);
    if (g < 0) return nullptr;
    return &globals_[std::size_t(prog_->globals[std::size_t(g)].offset)];
}

bool Vm::set_global(const std::string& name, Value v) {
    const int g = prog_->find_global(name);
    if (g < 0) return false;
    globals_[std::size_t(prog_->globals[std::size_t(g)].offset)] = std::move(v);
    return true;
}

void Vm::note_error(const std::string& e) {
    if (stats_.errors.size() < 200) stats_.errors.push_back(e);
}

void Vm::fail(Thread& t, const std::string& why) {
    if (t.state == ThreadState::Failed) return;
    std::string where;
    if (!t.frames.empty()) {
        const Frame& f = t.frames.back();
        const FunctionInfo& fi = prog_->functions[std::size_t(f.fn)];
        const int pc = f.pc > 0 ? f.pc - 1 : 0;
        where = fi.name + ":" + std::to_string(pc < int(fi.lines.size()) ? fi.lines[std::size_t(pc)] : 0);
    }
    t.error = why + " in " + where;
    ++stats_.threads_failed;
    note_error(t.error);
    end(t, ThreadState::Failed);
}

void Vm::end(Thread& t, ThreadState state) {
    const bool first = t.live();
    t.state = state;
    if (!first || t.id == 0) return;
    t.waits_for = 0;
    if (t.begun) --begun_;
    t.begun = false;
    if (end_hook_) end_hook_(t);
    if (t.waited_by == 0) return;
    Thread* caller = thread(t.waited_by);
    if (!caller || caller->waits_for != t.id) return;
    caller->waits_for = 0;
    wake(caller->id);
}

void Vm::wait_for(Thread& caller, std::uint32_t inner) {
    Thread* t = thread(inner);
    if (!t || !t->live() || caller.id == 0 || caller.state != ThreadState::Runnable) return;
    caller.state = ThreadState::Blocked;
    caller.waits_for = inner;
    t->waited_by = caller.id;
}

void Vm::link_threads() {
    begun_ = 0;
    for (const auto& t : threads_) {
        t->begun = t->live() && (t->frames.size() > 1 || t->frames.front().pc != 0);
        begun_ += t->begun ? 1 : 0;
        if (t->waits_for == 0) continue;
        if (Thread* inner = thread(t->waits_for)) inner->waited_by = t->id;
    }
}

Thread* Vm::thread(std::uint32_t id) {
    for (auto& t : threads_)
        if (t->id == id) return t.get();
    return nullptr;
}

void Vm::wake(std::uint32_t id) {
    Thread* t = thread(id);
    if (!t || t->state != ThreadState::Blocked || t->waits_for != 0) return;
    t->state = ThreadState::Waiting;
    t->wake_tick = now_;
    t->ai_time = false;
    t->seq = next_seq_++;
}

void Vm::kill(std::uint32_t id) {
    Thread* t = thread(id);
    if (t && t->state != ThreadState::Failed) end(*t, ThreadState::Done);
}

bool Vm::unwind(std::uint32_t id, std::size_t depth) {
    Thread* t = thread(id);
    if (!t || t->state == ThreadState::Done || t->state == ThreadState::Failed) return false;
    if (depth >= t->frames.size()) return false;
    std::uint32_t next = t->waits_for;
    t->waits_for = 0;
    while (Thread* inner = next ? thread(next) : nullptr) {
        next = inner->waits_for;
        end(*inner, ThreadState::Done);
    }
    if (depth == 0) {
        ++stats_.threads_finished;
        if (done_hook_) done_hook_(*t);
        end(*t, ThreadState::Done);
        return true;
    }
    const Frame top = t->frames[depth];
    t->stack.resize(top.base);
    t->frames.resize(depth);
    if (!top.discard && prog_->functions[std::size_t(top.fn)].ret != 0) t->stack.push_back(Value{});
    t->state = ThreadState::Waiting;
    t->wake_tick = now_;
    t->ai_time = false;
    t->seq = next_seq_++;
    return true;
}

std::vector<std::string> Vm::waiting() const {
    std::vector<std::string> out;
    for (const auto& t : threads_) {
        if (!t->live() || t->frames.empty()) continue;
        const FunctionInfo& first = prog_->functions[std::size_t(t->frames.front().fn)];
        const FunctionInfo& last = prog_->functions[std::size_t(t->frames.back().fn)];
        std::string said = first.name, native;
        if (&first != &last) said += " in " + last.name;
        const std::size_t pc = std::size_t(std::max(0, t->frames.back().pc));
        if (pc > 0 && pc <= last.code.size() && last.code[pc - 1].op == Op::CallNative) native = prog_->natives[std::size_t(last.code[pc - 1].a)].name;
        if (pc > 0 && pc <= last.lines.size()) said += " line " + std::to_string(last.lines[pc - 1]);
        if (t->waits_for != 0) said += ", waits for thread " + std::to_string(t->waits_for);
        else if (!native.empty()) said += ", waits in " + native;
        if (t->state == ThreadState::Waiting) said += ", " + std::to_string(double(t->wake_tick - now_) / kTicksPerSecond) + " s left";
        out.push_back(said);
    }
    return out;
}

std::size_t Vm::live_threads() const {
    std::size_t n = 0;
    for (const auto& t : threads_)
        if (t->state != ThreadState::Done && t->state != ThreadState::Failed) ++n;
    return n;
}

void Vm::enter(Thread& t, int fn, std::size_t argc, bool discard, std::int64_t trigger) {
    const FunctionInfo& fi = prog_->functions[std::size_t(fn)];
    if (!fi.defined) {
        fail(t, "call of undefined function " + fi.name);
        return;
    }
    Frame f;
    f.fn = fn;
    f.pc = 0;
    f.base = t.stack.size() - argc;
    f.discard = discard;
    f.trigger = trigger ? trigger : (t.frames.empty() ? 0 : t.frames.back().trigger);
    const std::size_t need = f.base + std::size_t(std::max<int>(fi.frame_size, int(argc)));
    t.stack.resize(need);
    t.frames.push_back(f);
    ++stats_.script_calls;
}

std::uint32_t Vm::spawn(int fn, std::vector<Value> args, const EventContext& ev, std::int64_t trigger) {
    auto t = std::make_unique<Thread>();
    t->id = next_thread_++;
    t->seq = next_seq_++;
    t->ev = ev;
    t->wake_tick = now_;
    const std::size_t argc = args.size();
    for (Value& v : args) t->stack.push_back(std::move(v));
    enter(*t, fn, argc, false, trigger);
    ++stats_.threads_started;
    const std::uint32_t id = t->id;
    threads_.push_back(std::move(t));
    return id;
}

bool Vm::run_now(int fn, std::vector<Value> args, Value* result, const EventContext& ev) {
    const std::uint32_t id = spawn(fn, std::move(args), ev, 0);
    Thread* t = thread(id);
    if (t->state == ThreadState::Runnable) execute(*t);
    if (result) *result = t->result;
    return t->state == ThreadState::Done;
}

void Vm::run_thread_now(std::uint32_t id) {
    Thread* t = thread(id);
    if (t && t->state == ThreadState::Runnable) execute(*t);
}

void Vm::run_ready() {
    for (;;) {
        Thread* best = nullptr;
        for (auto& t : threads_) {
            const bool ready = t->state == ThreadState::Runnable ||
                               (t->state == ThreadState::Waiting && t->wake_tick <= now_);
            if (!ready) continue;
            if (!best || t->wake_tick < best->wake_tick ||
                (t->wake_tick == best->wake_tick && t->seq < best->seq))
                best = t.get();
        }
        if (!best) break;
        best->state = ThreadState::Runnable;
        execute(*best);
    }
    threads_.erase(std::remove_if(threads_.begin(), threads_.end(),
                                  [](const std::unique_ptr<Thread>& t) {
                                      return t->state == ThreadState::Done || t->state == ThreadState::Failed;
                                  }),
                   threads_.end());
}

void Vm::advance_to(std::int64_t tick) {
    if (tick > now_) now_ = tick;
    run_ready();
}

Value& Vm::slot(Thread& t, std::int64_t addr) {
    if (addr & kLocalBit) return t.stack[std::size_t(addr & (kLocalBit - 1))];
    return globals_[std::size_t(addr)];
}

void Vm::run_native(Thread& t, const Ins& in) {
    const NativeInfo& ni = prog_->natives[std::size_t(in.a)];
    const std::size_t argc = std::size_t(in.b);
    const std::size_t base = t.stack.size() - argc;
    std::vector<Value> argv(t.stack.begin() + std::ptrdiff_t(base), t.stack.end());
    t.stack.resize(base);
    Value r;
    ++stats_.native_calls;
    const NativeFn* fn = native(std::size_t(in.a), run_version_);
    if (call_hook_) {
        NativeCall seen{*this, t, argv.data(), int(argc), in.a};
        call_hook_(ni, seen, fn != nullptr);
    }
    if (fn) {
        ++stats_.implemented[ni.name];
        NativeCall nc{*this, t, argv.data(), int(argc), in.a};
        const auto& skip = guards_[std::size_t(in.a)];
        if (!skip || !skip(nc)) r = (*fn)(nc);
    } else {
        ++stats_.unimplemented[ni.name];
        if (char& seen = unbound_seen_[std::size_t(in.a)]; !seen) {
            seen = 1;
            unbound_calls_.push_back(ni.name);
        }
    }
    if (t.state == ThreadState::Failed) return;
    if (ni.ret != 0) t.stack.push_back(std::move(r));
    if (pending_.active) {
        pending_.active = false;
        const std::size_t n = pending_.args.size();
        for (Value& v : pending_.args) t.stack.push_back(std::move(v));
        pending_.args.clear();
        enter(t, pending_.fn, n, pending_.discard, pending_.trigger);
    }
}

void Vm::leave(Thread& t, bool with_value) {
    Value rv;
    if (with_value) {
        rv = std::move(t.stack.back());
        t.stack.pop_back();
    }
    const Frame done = t.frames.back();
    t.stack.resize(done.base);
    t.frames.pop_back();
    if (t.frames.empty()) {
        t.result = std::move(rv);
        ++stats_.threads_finished;
        if (done_hook_) done_hook_(t);
        end(t, ThreadState::Done);
    } else if (with_value && !done.discard) {
        t.stack.push_back(std::move(rv));
    }
}

void Vm::begin(Thread& t) {
    if (t.begun || t.id == 0 || t.state != ThreadState::Runnable) return;
    if (begin_hook_ && !begin_hook_(t)) {
        end(t, ThreadState::Done);
        return;
    }
    t.begun = true;
    ++begun_;
}

void Vm::execute(Thread& t) {
    Thread* prev = current_;
    current_ = &t;
    begin(t);
    std::uint64_t budget = 0;
    auto pop = [&t]() {
        Value v = std::move(t.stack.back());
        t.stack.pop_back();
        return v;
    };
    while (t.state == ThreadState::Runnable && !t.frames.empty()) {
        if (++budget > op_budget_) {
            fail(t, "execution took too long");
            break;
        }
        Frame& f = t.frames.back();
        const FunctionInfo& fi = prog_->functions[std::size_t(f.fn)];
        if (f.pc >= int(fi.code.size())) {
            fail(t, "fell off the end of " + fi.name);
            break;
        }
        const Ins in = fi.code[std::size_t(f.pc++)];
        ++stats_.ops;
        switch (in.op) {
            case Op::Nop: break;
            case Op::PushI: t.stack.push_back(Value::of_int(in.a)); break;
            case Op::PushS: {
                Value v;
                v.s = strings_[std::size_t(in.a)];
                t.stack.push_back(std::move(v));
                break;
            }
            case Op::PushNull: t.stack.emplace_back(); break;
            case Op::Pop: t.stack.pop_back(); break;
            case Op::Dup: t.stack.push_back(t.stack.back()); break;
            case Op::LoadG: t.stack.push_back(globals_[std::size_t(in.a)]); break;
            case Op::StoreG: globals_[std::size_t(in.a)] = pop(); break;
            case Op::LoadL:
                t.stack.push_back(t.stack[f.base + std::size_t(in.a)]);
                if (in.a == 1 && actions_hook_ && t.frames.size() == 1 && t.stack.back().i != 0) actions_hook_(t);
                break;
            case Op::StoreL: {
                Value v = pop();
                t.stack[f.base + std::size_t(in.a)] = std::move(v);
                break;
            }
            case Op::AddrG: t.stack.push_back(Value::of_handle(in.a)); break;
            case Op::AddrL: t.stack.push_back(Value::of_handle(kLocalBit | std::int64_t(f.base + std::size_t(in.a)))); break;
            case Op::Index: {
                const std::int64_t ix = pop().i;
                if (ix < 0 || ix >= in.a) {
                    fail(t, "array index " + std::to_string(ix) + " out of bounds");
                    break;
                }
                t.stack.back().i += ix * in.b;
                break;
            }
            case Op::Offset: t.stack.back().i += in.a; break;
            case Op::LoadInd: {
                const std::int64_t a = pop().i;
                t.stack.push_back(slot(t, a));
                break;
            }
            case Op::StoreInd: {
                Value v = pop();
                const std::int64_t a = pop().i;
                slot(t, a) = std::move(v);
                break;
            }
            case Op::AddI:
            case Op::SubI:
            case Op::MulI:
            case Op::DivI:
            case Op::ModI:
            case Op::AddF:
            case Op::SubF:
            case Op::MulF:
            case Op::DivF:
            case Op::ModF:
            case Op::Shl:
            case Op::Shr:
            case Op::BAnd:
            case Op::BOr:
            case Op::BXor:
            case Op::EqI:
            case Op::NeI:
            case Op::LtI:
            case Op::LeI:
            case Op::GtI:
            case Op::GeI: {
                const std::int64_t b = pop().i;
                Value& top = t.stack.back();
                const std::int64_t a = top.i;
                top.s.reset();
                std::int64_t r = 0;
                if (!arithmetic(in.op, a, b, r)) fail(t, "divide by zero");
                top.i = wrap(r);
                break;
            }
            case Op::NegI: t.stack.back().i = wrap(-t.stack.back().i); break;
            case Op::BitNot: t.stack.back().i = wrap(~t.stack.back().i); break;
            case Op::LNot: {
                Value& v = t.stack.back();
                v.i = v.i == 0 ? 1 : 0;
                v.s.reset();
                break;
            }
            case Op::Concat: {
                Value b = pop();
                Value& a = t.stack.back();
                a.s = std::make_shared<const std::string>(a.str() + b.str());
                break;
            }
            case Op::EqS:
            case Op::NeS: {
                Value b = pop();
                Value& a = t.stack.back();
                const bool eq = a.str() == b.str();
                a.s.reset();
                a.i = (in.op == Op::EqS) == eq ? 1 : 0;
                break;
            }
            case Op::I2F: t.stack.back().i = wrap(t.stack.back().i * 4096); break;
            case Op::Jmp: f.pc = in.a; break;
            case Op::Jz: {
                const std::int64_t c = pop().i;
                if (c == 0) f.pc = in.a;
                break;
            }
            case Op::JzKeep:
                if (t.stack.back().i == 0) f.pc = in.a;
                break;
            case Op::JnzKeep:
                if (t.stack.back().i != 0) f.pc = in.a;
                break;
            case Op::Call: enter(t, in.a, std::size_t(in.b), false, 0); break;
            case Op::CallInd: {
                const std::int64_t fn = pop().i;
                if (fn < 0 || fn >= std::int64_t(prog_->functions.size())) {
                    fail(t, "call through an invalid function reference");
                    break;
                }
                enter(t, int(fn), std::size_t(in.a), false, 0);
                break;
            }
            case Op::CallNative: run_native(t, in); break;
            case Op::Ret:
            case Op::RetV: leave(t, in.op == Op::RetV); break;
        }
    }
    current_ = prev;
}

}
