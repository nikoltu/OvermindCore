#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <typeindex>
#include <vector>

#include "omc/script/program.hpp"
#include "omc/script/state.hpp"

namespace omc::script {

struct Value {
    std::int64_t i = 0;
    std::shared_ptr<const std::string> s;

    static Value of_int(std::int64_t v) {
        Value x;
        x.i = std::int32_t(v);
        return x;
    }
    static Value of_bool(bool v) { return of_int(v ? 1 : 0); }
    static Value of_fixed_raw(std::int64_t raw) { return of_int(raw); }
    static Value of_fixed(double v);
    static Value of_handle(std::int64_t id) {
        Value x;
        x.i = id;
        return x;
    }
    static Value of_string(std::string v) {
        Value x;
        x.s = std::make_shared<const std::string>(std::move(v));
        return x;
    }
    const std::string& str() const;
    double fixed() const { return double(i) / 4096.0; }
};

constexpr int kFixedOne = 4096;

struct Object {
    virtual ~Object() = default;
};

bool script_lifetime_old();
bool trigger_rules_old();
bool catalog_writes_old();

class ObjectTypes {
  public:
    struct Entry {
        std::string name;
        std::function<std::unique_ptr<Object>()> make;
        std::function<void(const Object&, StateWriter&)> save;
        std::function<bool(Object&, StateReader&)> load;
        bool transient = false;
    };

    template <typename T>
    bool add(const std::string& name, void (*save)(const T&, StateWriter&), bool (*load)(T&, StateReader&)) {
        const std::type_index type(typeid(T));
        if (name.empty() || by_name_.count(name) || by_type_.count(type)) return false;
        Entry e;
        e.name = name;
        e.transient = transient(name);
        e.make = [] { return std::unique_ptr<Object>(std::make_unique<T>()); };
        e.save = [save](const Object& o, StateWriter& w) { save(static_cast<const T&>(o), w); };
        e.load = [load](Object& o, StateReader& r) { return load(static_cast<T&>(o), r); };
        by_name_.emplace(name, std::move(e));
        by_type_.emplace(type, name);
        return true;
    }
    const Entry* find(const Object& o) const;
    const Entry* find(const std::string& name) const;

  private:
    static bool transient(const std::string& name);
    std::map<std::string, Entry> by_name_;
    std::map<std::type_index, std::string> by_type_;
};

struct EventContext {
    std::int64_t unit = 0;
    std::int64_t other_unit = 0;
    int player = -1;
    std::int64_t timer = 0;
    std::int64_t region = 0;
    std::int64_t target = 0;
    std::int64_t order = 0;
    double amount = 0;
    int source_player = -1;
    int property = -1;
};

enum class ThreadState : std::uint8_t { Runnable, Waiting, Blocked, Done, Failed };

struct Frame {
    int fn = 0;
    int pc = 0;
    std::size_t base = 0;
    bool discard = false;
    std::int64_t trigger = 0;
};

struct Thread {
    std::uint32_t id = 0;
    std::uint64_t seq = 0;
    std::vector<Value> stack;
    std::vector<Frame> frames;
    ThreadState state = ThreadState::Runnable;
    std::int64_t wake_tick = 0;
    EventContext ev;
    std::string error;
    Value result;
    std::uint32_t waits_for = 0;
    std::uint32_t waited_by = 0;
    bool ai_time = false;
    bool begun = false;
    bool by_event = false;
    bool listed = true;
    std::uint32_t event_batch = 0;

    bool live() const { return state != ThreadState::Done && state != ThreadState::Failed; }
};

class Vm;

struct NativeCall {
    Vm& vm;
    Thread& th;
    const Value* args = nullptr;
    int argc = 0;
    int native = 0;

    std::int64_t i(int k) const { return args[k].i; }
    bool b(int k) const { return args[k].i != 0; }
    double f(int k) const { return args[k].fixed(); }
    const std::string& s(int k) const { return args[k].str(); }
    void wait_ticks(std::int64_t ticks);
    void block();
    void call_function(int fn, std::vector<Value> call_args, std::int64_t trigger, bool discard);
    void fail(const std::string& why);
    std::int64_t trigger() const;
};

using NativeFn = std::function<Value(NativeCall&)>;

struct VmStats {
    std::uint64_t ops = 0;
    std::uint64_t native_calls = 0;
    std::uint64_t script_calls = 0;
    std::uint64_t threads_started = 0;
    std::uint64_t threads_finished = 0;
    std::uint64_t threads_failed = 0;
    std::uint64_t waits = 0;
    std::map<std::string, std::uint64_t> implemented;
    std::map<std::string, std::uint64_t> unimplemented;
    std::vector<std::string> errors;
};

class Vm {
  public:
    explicit Vm(std::shared_ptr<const Program> program);

    const Program& program() const { return *prog_; }

    bool bind(const std::string& native, NativeFn fn);
    bool bind_since(std::uint32_t run_version, const std::string& native, NativeFn fn);
    std::uint32_t run_version() const { return run_version_; }
    bool bound(std::size_t native_index) const { return bool(natives_[native_index]); }
    bool first_run_version() const { return run_version_ == kFirstRunVersion; }
    void set_run_version(std::uint32_t v) { run_version_ = v; }
    bool trigger_rules() const { return run_version_ >= kTriggerRunVersion; }
    bool catalog_writes() const { return run_version_ >= kCatalogRunVersion; }
    Value call_native(const std::string& native, std::vector<Value> args);
    bool bound(const std::string& native) const;

    std::int64_t now() const { return now_; }
    static constexpr int kTicksPerSecond = 16;

    std::uint32_t spawn(int fn, std::vector<Value> args, const EventContext& ev, std::int64_t trigger);
    void run_ready();
    void advance_to(std::int64_t tick);
    void set_now(std::int64_t tick) {
        if (tick > now_) now_ = tick;
    }
    void kill(std::uint32_t id);
    bool unwind(std::uint32_t id, std::size_t depth);
    bool run_now(int fn, std::vector<Value> args, Value* result = nullptr, const EventContext& ev = EventContext{});
    void run_thread_now(std::uint32_t id);
    void wait_for(Thread& caller, std::uint32_t inner);

    Thread* current() { return current_; }
    Thread* thread(std::uint32_t id);
    void wake(std::uint32_t id);
    std::size_t live_threads() const;
    std::vector<std::string> waiting() const;
    std::size_t begun_threads() const { return begun_; }

    Value& global_slot(int offset) { return globals_[std::size_t(offset)]; }
    const Value* global(const std::string& name) const;
    bool set_global(const std::string& name, Value v);

    std::int64_t add_object(std::unique_ptr<Object> o);
    Object* object(std::int64_t id) const;
    template <typename T>
    T* as(std::int64_t id) const {
        return dynamic_cast<T*>(object(id));
    }
    std::size_t object_count() const { return objects_.size(); }
    std::size_t release_unreachable(const std::vector<std::int64_t>& extra_roots);

    void set_op_budget(std::uint64_t ops) { op_budget_ = ops; }
    const std::vector<std::string>& unbound_calls() const { return unbound_calls_; }
    VmStats& stats() { return stats_; }
    const VmStats& stats() const { return stats_; }
    void note_error(const std::string& e);
    void set_call_hook(std::function<void(const NativeInfo&, NativeCall&, bool)> h) { call_hook_ = std::move(h); }
    const Value& global_at(std::size_t offset) const { return globals_[offset]; }
    void set_done_hook(std::function<void(Thread&)> h) { done_hook_ = std::move(h); }
    void set_begin_hook(std::function<bool(Thread&)> h) { begin_hook_ = std::move(h); }
    void set_end_hook(std::function<void(Thread&)> h) { end_hook_ = std::move(h); }
    void set_guard(const std::string& native, std::function<bool(NativeCall&)> skip);
    void set_actions_hook(std::function<void(Thread&)> h) { actions_hook_ = std::move(h); }

    ObjectTypes& object_types() { return object_types_; }
    bool save_state(std::vector<std::uint8_t>& out, std::string& error) const;
    bool restore_state(const std::vector<std::uint8_t>& in, std::string& error);

  private:
    friend struct NativeCall;
    friend class ScriptRuntime;
    struct State;
    struct Held {
        std::int64_t id = 0;
        std::unique_ptr<Object> object;
    };
    bool write_state(StateWriter& w, std::string& error) const;
    bool read_state(StateReader& r, State& s, std::string& error) const;
    void adopt(State&& s);
    bool write_objects(StateWriter& w, std::string& error) const;
    bool read_objects(StateReader& r, State& s, std::string& error) const;
    void execute(Thread& t);
    void run_native(Thread& t, const Ins& in);
    void leave(Thread& t, bool with_value);
    void fail(Thread& t, const std::string& why);
    void end(Thread& t, ThreadState state);
    void link_threads();
    void begin(Thread& t);
    Value& slot(Thread& t, std::int64_t addr);
    void enter(Thread& t, int fn, std::size_t argc, bool discard, std::int64_t trigger);

    std::shared_ptr<const Program> prog_;
    const NativeFn* native(std::size_t k, std::uint32_t run_version) const {
        if (native_since_[k] <= run_version) return natives_[k] ? &natives_[k] : nullptr;
        const auto it = older_natives_.find(k);
        return it == older_natives_.end() ? nullptr : &it->second;
    }
    std::vector<NativeFn> natives_;
    std::vector<std::uint32_t> native_since_;
    std::vector<std::function<bool(NativeCall&)>> guards_;
    std::map<std::size_t, NativeFn> older_natives_;
    std::uint32_t run_version_ = script_lifetime_old() ? kFirstRunVersion : trigger_rules_old() ? kNativesRunVersion : catalog_writes_old() ? kTriggerRunVersion : kRunVersion;
    std::vector<Value> globals_;
    std::vector<std::shared_ptr<const std::string>> strings_;
    std::vector<Held> objects_;
    std::int64_t next_object_ = 1;
    std::vector<std::unique_ptr<Thread>> threads_;
    std::uint32_t next_thread_ = 1;
    std::size_t begun_ = 0;
    std::uint64_t next_seq_ = 1;
    std::int64_t now_ = 0;
    std::uint64_t op_budget_ = 2000000;
    Thread* current_ = nullptr;
    VmStats stats_;
    std::vector<std::string> unbound_calls_;
    std::vector<char> unbound_seen_;
    std::function<void(const NativeInfo&, NativeCall&, bool)> call_hook_;
    std::function<void(Thread&)> done_hook_;
    std::function<bool(Thread&)> begin_hook_;
    std::function<void(Thread&)> end_hook_;
    std::function<void(Thread&)> actions_hook_;
    struct PendingCall {
        bool active = false;
        int fn = 0;
        std::vector<Value> args;
        std::int64_t trigger = 0;
        bool discard = true;
    } pending_;
    ObjectTypes object_types_;

    struct State {
        std::uint32_t run_version = kRunVersion;
        std::vector<Value> globals;
        std::vector<Held> objects;
        std::int64_t next_object = 1;
        std::vector<std::unique_ptr<Thread>> threads;
        std::uint32_t next_thread = 1;
        std::uint64_t next_seq = 1;
        std::int64_t now = 0;
        std::uint64_t op_budget = 0;
        VmStats stats;
        PendingCall pending;
    };
};

}
