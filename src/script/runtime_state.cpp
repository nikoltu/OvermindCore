#include <algorithm>
#include <cstdlib>

#include "omc/script/runtime.hpp"

namespace omc::script {

namespace {

using Table = std::vector<std::pair<std::string, Value>>;

template <typename Map>
std::vector<std::uint32_t> sorted_keys(const Map& m) {
    std::vector<std::uint32_t> keys;
    keys.reserve(m.size());
    for (const auto& e : m) keys.push_back(e.first);
    std::sort(keys.begin(), keys.end());
    return keys;
}

void write_table(StateWriter& w, const Table& t) {
    w.count(t.size());
    for (const auto& [name, v] : t) {
        w.text(name);
        w.value(v);
    }
}

Table read_table(StateReader& r) {
    Table t(r.count(5));
    for (auto& [name, v] : t) {
        name = r.text();
        v = r.value();
    }
    return t;
}

void write_ids(StateWriter& w, const std::vector<std::int64_t>& ids) {
    w.count(ids.size());
    for (std::int64_t id : ids) w.i64(id);
}

std::vector<std::int64_t> read_ids(StateReader& r) {
    std::vector<std::int64_t> ids(r.count(8));
    for (std::int64_t& id : ids) id = r.i64();
    return ids;
}

void write_ticks(StateWriter& w, const std::unordered_map<std::uint32_t, std::int64_t>& m) {
    w.count(m.size());
    for (std::uint32_t k : sorted_keys(m)) {
        w.u32(k);
        w.i64(m.at(k));
    }
}

std::unordered_map<std::uint32_t, std::int64_t> read_ticks(StateReader& r) {
    std::unordered_map<std::uint32_t, std::int64_t> m;
    const std::size_t n = r.count(12);
    for (std::size_t k = 0; k < n && r.ok(); ++k) {
        const std::uint32_t id = r.u32();
        m[id] = r.i64();
    }
    return m;
}

}

bool state_keeps_diaries() {
    static const bool old = std::getenv("OMC_STATE_DIARY_OLD") != nullptr;
    return old;
}

bool ScriptRuntime::write_state(StateWriter& w, std::string& error) const {
    [[maybe_unused]] const auto& [
        vm_, regs_, order_, triggers_, timers_, timeline_, external_, external_hits_, external_misses_, global_table_, local_tables_,
        point_lookup_, object_roots_, thread_trigger_, queue_owner_, queue_owner_frames_, queue_paused_, queue_, last_timer_, rng_,
        started_, speed_index_, real_waits_, nested_, last_batch_, opened_batch_, raised_tick_, raised_,
        nesting_logged_, threads_logged_, ai_paused_, ai_held_, speed_request_, speed_locked_] = *this;
    if (!vm_.write_state(w, error)) return false;
    w.count(regs_.size());
    for (const EventReg& e : regs_) {
        w.i64(e.trigger);
        w.text(e.event);
        w.count(e.args.size());
        for (const Value& v : e.args) w.value(v);
        w.i64(e.due_tick);
        w.flag(e.done);
        w.i64(e.rem);
        w.text(e.name);
    }
    write_ids(w, triggers_);
    write_ids(w, timers_);
    static const std::vector<TimelineEntry> nothing;
    const std::vector<TimelineEntry>& diary = state_keeps_diaries() ? timeline_ : nothing;
    const auto unbound = [](const TimelineEntry& e) { return e.kind == kUnboundLog; };
    w.count(diary.size() - std::size_t(std::count_if(diary.begin(), diary.end(), unbound)));
    for (const TimelineEntry& e : diary) {
        if (unbound(e)) continue;
        w.i64(e.tick);
        w.text(e.kind);
        w.text(e.detail);
    }
    w.u64(external_hits_);
    w.u64(external_misses_);
    write_table(w, global_table_);
    w.count(local_tables_.size());
    for (std::uint32_t id : sorted_keys(local_tables_)) {
        w.u32(id);
        write_table(w, local_tables_.at(id));
    }
    write_ticks(w, thread_trigger_);
    w.u32(queue_owner_);
    w.u64(queue_owner_frames_);
    w.flag(queue_paused_);
    w.count(queue_.size());
    for (std::uint32_t id : queue_) w.u32(id);
    w.i64(last_timer_);
    w.u64(rng_);
    w.flag(started_);
    w.i32(speed_index_);
    write_ticks(w, real_waits_);
    w.i32(speed_request_);
    w.flag(speed_locked_);
    if (vm_.trigger_rules()) {
        for (std::uint32_t k : order_) w.u32(k);
        w.flag(ai_paused_);
        w.i64(ai_held_);
        w.flag(nesting_logged_);
        w.flag(threads_logged_);
    }
    if (w.version() >= kCatalogRunVersion) {
        w.u32(last_batch_);
        w.u32(opened_batch_);
    }
    return true;
}

bool ScriptRuntime::read_state(StateReader& r, State& s, std::string& error) const {
    if (!vm_.read_state(r, s.machine, error)) return false;

    s.regs.resize(r.count(37));
    for (EventReg& e : s.regs) {
        e.trigger = r.i64();
        e.event = r.text();
        e.args.resize(r.count(1));
        for (Value& v : e.args) v = r.value();
        e.due_tick = r.i64();
        e.done = r.flag();
        e.rem = r.i64();
        e.name = r.text();
        const bool timed = e.event == "TimeElapsed" || e.event == "TimePeriodic";
        if (timed && e.due_tick >= 0 && e.args.size() < 2) r.reject();
    }
    s.triggers = read_ids(r);
    s.timers = read_ids(r);
    s.timeline.resize(r.count(16));
    for (TimelineEntry& e : s.timeline) {
        e.tick = r.i64();
        e.kind = r.text();
        e.detail = r.text();
    }
    s.external_hits = std::size_t(r.u64());
    s.external_misses = std::size_t(r.u64());
    s.global_table = read_table(r);
    const std::size_t locals = r.count(8);
    for (std::size_t k = 0; k < locals && r.ok(); ++k) {
        const std::uint32_t id = r.u32();
        s.local_tables[id] = read_table(r);
    }
    s.thread_trigger = read_ticks(r);
    s.queue_owner = r.u32();
    s.queue_owner_frames = std::size_t(r.u64());
    s.queue_paused = r.flag();
    s.queue.resize(r.count(4));
    for (std::uint32_t& id : s.queue) id = r.u32();
    s.last_timer = r.i64();
    s.rng = r.u64();
    s.started = r.flag();
    s.speed_index = r.i32();
    s.real_waits = read_ticks(r);
    s.speed_request = r.i32();
    s.speed_locked = r.flag();
    s.order.resize(s.regs.size());
    std::vector<char> listed(s.regs.size(), 0);
    for (std::size_t k = 0; k < s.order.size(); ++k) {
        s.order[k] = r.version() >= kTriggerRunVersion ? r.u32() : std::uint32_t(k);
        if (s.order[k] >= listed.size() || listed[s.order[k]]++) {
            r.reject();
            break;
        }
    }
    if (r.version() >= kTriggerRunVersion) {
        s.ai_paused = r.flag();
        s.ai_held = r.i64();
        if (s.ai_held < 0) r.reject();
        s.nesting_logged = r.flag();
        s.threads_logged = r.flag();
    }
    if (r.version() >= kCatalogRunVersion) {
        s.last_batch = r.u32();
        s.opened_batch = r.u32();
    }

    if (s.rng == 0 || s.speed_index < 0 || s.speed_index > 4 || s.speed_request < -1 || s.speed_request > 4) r.reject();
    const std::int64_t functions = std::int64_t(vm_.program().functions.size());
    for (const auto& h : s.machine.objects)
        if (const auto* t = dynamic_cast<const TriggerObj*>(h.object.get()); t && (t->function < -1 || t->function >= functions))
            r.reject();
    if (!r.ok()) error = "script state is damaged: runtime section";
    return r.ok();
}

void ScriptRuntime::adopt(State&& s) {
    vm_.adopt(std::move(s.machine));
    regs_ = std::move(s.regs);
    order_ = std::move(s.order);
    for (std::size_t k = 0; k < regs_.size(); ++k) regs_[k].repeat = repeats_earlier(k);
    triggers_ = std::move(s.triggers);
    timers_ = std::move(s.timers);
    timeline_ = std::move(s.timeline);
    external_hits_ = s.external_hits;
    external_misses_ = s.external_misses;
    global_table_ = std::move(s.global_table);
    local_tables_ = std::move(s.local_tables);
    thread_trigger_ = std::move(s.thread_trigger);
    queue_owner_ = s.queue_owner;
    queue_owner_frames_ = s.queue_owner_frames;
    queue_paused_ = s.queue_paused;
    queue_ = std::move(s.queue);
    last_timer_ = s.last_timer;
    rng_ = s.rng;
    started_ = s.started;
    speed_index_ = s.speed_index;
    real_waits_ = std::move(s.real_waits);
    speed_request_ = s.speed_request;
    speed_locked_ = s.speed_locked;
    ai_paused_ = s.ai_paused;
    ai_held_ = s.ai_held;
    nesting_logged_ = s.nesting_logged;
    last_batch_ = s.last_batch;
    opened_batch_ = s.opened_batch;
    raised_tick_ = -1;
    raised_.clear();
    threads_logged_ = s.threads_logged;
}

bool ScriptRuntime::save_state(std::vector<std::uint8_t>& out, std::string& error) const {
    StateWriter w;
    if (!write_state(w, error)) return false;
    out = w.finish(StateKind::Runtime, program_hash(vm_.program()));
    return true;
}

bool ScriptRuntime::restore_state(const std::vector<std::uint8_t>& in, std::string& error) {
    StateReader r;
    State s;
    if (!r.open(in, StateKind::Runtime, program_hash(vm_.program()), error) || !read_state(r, s, error)) return false;
    if (!r.at_end()) {
        error = "script state is damaged: data after the end";
        return false;
    }
    adopt(std::move(s));
    return true;
}

}
