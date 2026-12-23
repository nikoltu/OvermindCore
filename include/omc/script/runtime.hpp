#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "omc/script/vm.hpp"

namespace omc::script {

struct PointObj : Object {
    double x = 0, y = 0, facing = 0, height = 0;
};

struct PlayerGroupObj : Object {
    std::vector<int> players;
};

struct UnitGroupObj : Object {
    std::vector<std::int64_t> units;
};

struct AbilCmdObj : Object {
    std::string ability;
    int index = 0;
};

struct UnitRefObj : Object {
    std::int64_t unit = 0;
    std::string variable;
};

struct TimerObj : Object {
    double duration = 0;
    std::int64_t start_tick = 0;
    std::int64_t paused_at = -1;
    bool periodic = false;
    bool running = false;
    std::int64_t due_tick = 0;
    double tick_scale = 1.0;
    bool real = false;
    std::int64_t raw = 0;
    std::int64_t rem = 0;
};

struct TriggerObj : Object {
    std::string function_name;
    int function = -1;
    bool enabled = true;
    bool destroyed = false;
    int exec_count = 0;
    int eval_count = 0;
};

void register_script_objects(ObjectTypes& types);

struct EventReg {
    std::int64_t trigger = 0;
    std::string event;
    std::vector<Value> args;
    std::int64_t due_tick = -1;
    bool done = false;
    std::int64_t rem = 0;
    std::string name;
};

struct TimelineEntry {
    std::int64_t tick = 0;
    std::string kind;
    std::string detail;
};

class ScriptRuntime {
  public:
    explicit ScriptRuntime(std::shared_ptr<const Program> program, std::uint64_t seed = 1);

    Vm& vm() { return vm_; }
    const Vm& vm() const { return vm_; }

    bool start(const std::string& entry = "InitMap");

    void step_to(std::int64_t tick);

    std::size_t fire(const std::string& event, const std::function<bool(const EventReg&)>& match,
                     const EventContext& ev);

    std::int64_t resolve_unitref(std::int64_t ref) const;
    bool fire_registration(std::size_t index, const EventContext& ev);
    bool unwind(std::uint32_t thread, std::size_t depth);

    const std::vector<EventReg>& registrations() const { return regs_; }
    std::vector<TimelineEntry>& timeline() { return timeline_; }
    const std::vector<TimelineEntry>& timeline() const { return timeline_; }
    void log(const std::string& kind, const std::string& detail);

    bool queue_paused() const { return queue_paused_; }
    std::size_t queue_waiting() const { return queue_.size(); }
    std::size_t triggers_created() const { return triggers_.size(); }
    TriggerObj* trigger(std::int64_t id) const { return vm_.as<TriggerObj>(id); }
    const std::vector<std::int64_t>& trigger_ids() const { return triggers_; }

    void set_external_strings(std::unordered_map<std::string, std::string> s) { external_ = std::move(s); }
    std::size_t external_hits() const { return external_hits_; }
    const std::string* external(const std::string& key) const {
        auto it = external_.find(key);
        return it == external_.end() ? nullptr : &it->second;
    }
    std::size_t external_misses() const { return external_misses_; }
    void set_point_lookup(std::function<bool(int id, PointObj&)> f) { point_lookup_ = std::move(f); }

    std::int64_t make_point(double x, double y, double facing = 0, double height = 0);

    std::uint64_t random_next();

    void set_game_speed(int index);
    void request_game_speed(int index);
    int game_speed() const { return speed_index_; }
    double speed_multiplier() const;
    int speed_request() const { return speed_request_; }
    void clear_speed_request() { speed_request_ = -1; }
    bool speed_locked() const { return speed_locked_; }
    std::int64_t time_to_ticks(std::int64_t fixed_raw, std::int64_t time_type) const;

    bool save_state(std::vector<std::uint8_t>& out, std::string& error) const;
    bool restore_state(const std::vector<std::uint8_t>& in, std::string& error);
    struct State;
    bool write_state(StateWriter& w, std::string& error) const;
    bool read_state(StateReader& r, State& s, std::string& error) const;
    void adopt(State&& s);

  private:
    void bind_core();
    std::vector<std::uint32_t> trigger_threads(std::int64_t trig) const;
    void run_trigger_thread(std::int64_t trig, const EventContext& ev, bool test_conds);
    void on_thread_done(Thread& t);
    void advance_queue();
    bool queue_owner_live();

    Vm vm_;
    std::vector<EventReg> regs_;
    std::vector<std::int64_t> triggers_;
    std::vector<std::int64_t> timers_;
    std::vector<TimelineEntry> timeline_;
    std::unordered_map<std::string, std::string> external_;
    std::size_t external_hits_ = 0;
    std::size_t external_misses_ = 0;
    std::vector<std::pair<std::string, Value>> global_table_;
    std::unordered_map<std::uint32_t, std::vector<std::pair<std::string, Value>>> local_tables_;
    std::vector<std::pair<std::string, Value>>& data_table(NativeCall& c);
    std::function<bool(int, PointObj&)> point_lookup_;
    std::unordered_map<std::uint32_t, std::int64_t> thread_trigger_;
    std::uint32_t queue_owner_ = 0;
    std::size_t queue_owner_frames_ = 0;
    bool queue_paused_ = false;
    std::deque<std::uint32_t> queue_;
    std::int64_t last_timer_ = 0;
    std::uint64_t rng_;
    bool started_ = false;
    int speed_index_ = 2;
    std::unordered_map<std::uint32_t, std::int64_t> real_waits_;
    void rescale_real_time(int old_index, int new_index);
    int speed_request_ = -1;
    bool speed_locked_ = false;
};

struct ScriptRuntime::State {
    Vm::State machine;
    std::vector<EventReg> regs;
    std::vector<std::int64_t> triggers;
    std::vector<std::int64_t> timers;
    std::vector<TimelineEntry> timeline;
    std::size_t external_hits = 0;
    std::size_t external_misses = 0;
    std::vector<std::pair<std::string, Value>> global_table;
    std::unordered_map<std::uint32_t, std::vector<std::pair<std::string, Value>>> local_tables;
    std::unordered_map<std::uint32_t, std::int64_t> thread_trigger;
    std::uint32_t queue_owner = 0;
    std::size_t queue_owner_frames = 0;
    bool queue_paused = false;
    std::deque<std::uint32_t> queue;
    std::int64_t last_timer = 0;
    std::uint64_t rng = 1;
    bool started = false;
    int speed_index = 2;
    std::unordered_map<std::uint32_t, std::int64_t> real_waits;
    int speed_request = -1;
    bool speed_locked = false;
};

}
