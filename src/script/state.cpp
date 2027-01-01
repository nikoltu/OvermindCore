#include "omc/script/state.hpp"

#include <algorithm>
#include <cstring>
#include <set>

#include "omc/core/sha256.hpp"
#include "omc/script/vm.hpp"

namespace omc::script {

namespace {

constexpr std::uint8_t kMagic[4] = {'O', 'M', 'C', 'S'};
constexpr std::size_t kDigestSize = 32;
constexpr std::size_t kPrefixSize = 9;
constexpr std::size_t kHeaderSize = kPrefixSize + kDigestSize;

constexpr std::uint8_t kValueNarrow = 1;
constexpr std::uint8_t kValueWide = 2;
constexpr std::uint8_t kValueText = 4;

void put_u32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    for (int k = 0; k < 4; ++k) out.push_back(std::uint8_t(v >> (8 * k)));
}

void put_text(std::vector<std::uint8_t>& out, const std::string& s) {
    put_u32(out, std::uint32_t(s.size()));
    out.insert(out.end(), s.begin(), s.end());
}

void put_ints(std::vector<std::uint8_t>& out, const std::vector<int>& v) {
    put_u32(out, std::uint32_t(v.size()));
    for (int x : v) put_u32(out, std::uint32_t(x));
}

}

ProgramHash program_hash(const Program& p) {
    std::vector<std::uint8_t> b;
    put_u32(b, std::uint32_t(p.types.size()));
    for (const TypeInfo& t : p.types) {
        b.push_back(std::uint8_t(t.kind));
        put_text(b, t.name);
        for (int v : {t.elem, t.count, t.struct_id, t.size}) put_u32(b, std::uint32_t(v));
    }
    put_u32(b, std::uint32_t(p.structs.size()));
    for (const StructInfo& s : p.structs) {
        put_text(b, s.name);
        put_u32(b, std::uint32_t(s.size));
        put_u32(b, std::uint32_t(s.fields.size()));
        for (const FieldInfo& f : s.fields) {
            put_text(b, f.name);
            put_u32(b, std::uint32_t(f.type));
            put_u32(b, std::uint32_t(f.offset));
        }
    }
    put_u32(b, std::uint32_t(p.functions.size()));
    for (const FunctionInfo& f : p.functions) {
        put_text(b, f.name);
        b.push_back(f.defined ? 1 : 0);
        put_u32(b, std::uint32_t(f.ret));
        put_ints(b, f.params);
        put_u32(b, std::uint32_t(f.frame_size));
        put_u32(b, std::uint32_t(f.code.size()));
        for (const Ins& in : f.code) {
            b.push_back(std::uint8_t(in.op));
            put_u32(b, std::uint32_t(in.a));
            put_u32(b, std::uint32_t(in.b));
        }
    }
    put_u32(b, std::uint32_t(p.natives.size()));
    for (const NativeInfo& n : p.natives) {
        put_text(b, n.name);
        put_u32(b, std::uint32_t(n.ret));
        put_ints(b, n.params);
    }
    put_u32(b, std::uint32_t(p.globals.size()));
    for (const GlobalInfo& g : p.globals) {
        put_text(b, g.name);
        put_u32(b, std::uint32_t(g.type));
        put_u32(b, std::uint32_t(g.offset));
    }
    put_u32(b, std::uint32_t(p.strings.size()));
    for (const std::string& s : p.strings) put_text(b, s);
    put_u32(b, std::uint32_t(p.global_slots));
    put_u32(b, std::uint32_t(p.init_function));
    return core::sha256(b.data(), b.size());
}

void StateWriter::u32(std::uint32_t v) { put_u32(body_, v); }

void StateWriter::u64(std::uint64_t v) {
    u32(std::uint32_t(v));
    u32(std::uint32_t(v >> 32));
}

void StateWriter::bits(double v) {
    std::uint64_t raw = 0;
    static_assert(sizeof raw == sizeof v);
    std::memcpy(&raw, &v, sizeof raw);
    u64(raw);
}

std::uint32_t StateWriter::text_id(const std::string& s) {
    const auto [it, fresh] = ids_.emplace(s, std::uint32_t(texts_.size()));
    if (fresh) texts_.push_back(&it->first);
    return it->second;
}

void StateWriter::text(const std::string& s) { u32(text_id(s)); }

void StateWriter::value(const Value& v) {
    const std::uint8_t width = v.i == 0 ? 0 : v.i == std::int32_t(v.i) ? kValueNarrow : kValueWide;
    u8(std::uint8_t(width | (v.s ? kValueText : 0)));
    if (width == kValueNarrow) i32(std::int32_t(v.i));
    if (width == kValueWide) i64(v.i);
    if (v.s) text(*v.s);
}

std::size_t StateWriter::open_block() {
    u32(0);
    return body_.size();
}

void StateWriter::close_block(std::size_t at) {
    const std::uint32_t n = std::uint32_t(body_.size() - at);
    for (std::size_t k = 0; k < 4; ++k) body_[at - 4 + k] = std::uint8_t(n >> (8 * k));
}

std::vector<std::uint8_t> StateWriter::finish(StateKind kind, const ProgramHash& program) const {
    std::vector<std::uint8_t> out(std::begin(kMagic), std::end(kMagic));
    put_u32(out, version_);
    out.push_back(std::uint8_t(kind));
    out.insert(out.end(), program.begin(), program.end());
    put_u32(out, std::uint32_t(texts_.size()));
    for (const std::string* s : texts_) put_text(out, *s);
    out.insert(out.end(), body_.begin(), body_.end());
    const core::Sha256Digest digest = core::sha256(out.data(), out.size());
    out.insert(out.end(), digest.begin(), digest.end());
    return out;
}

bool StateReader::open(const std::vector<std::uint8_t>& buffer, StateKind kind, const ProgramHash& program,
                       std::string& error) {
    ok_ = false;
    texts_.clear();
    data_ = buffer.data();
    pos_ = 0;
    end_ = 0;
    if (buffer.size() < kHeaderSize + kDigestSize) {
        error = "script state is truncated";
        return false;
    }
    if (!std::equal(std::begin(kMagic), std::end(kMagic), buffer.begin())) {
        error = "not a script state";
        return false;
    }
    end_ = buffer.size() - kDigestSize;
    ok_ = true;
    pos_ = sizeof kMagic;
    version_ = u32();
    if (version_ < kFirstRunVersion || version_ > kRunVersion) {
        error = "script state version " + std::to_string(version_) + " is not supported, expected " +
                std::to_string(kFirstRunVersion) + " to " + std::to_string(kRunVersion);
        ok_ = false;
        return false;
    }
    const core::Sha256Digest digest = core::sha256(data_, end_);
    if (!std::equal(digest.begin(), digest.end(), data_ + end_)) {
        error = "script state is damaged: checksum mismatch";
        ok_ = false;
        return false;
    }
    if (u8() != std::uint8_t(kind)) {
        error = "script state is of another kind";
        ok_ = false;
        return false;
    }
    if (!std::equal(program.begin(), program.end(), data_ + pos_)) {
        error = "script state belongs to another program";
        ok_ = false;
        return false;
    }
    pos_ += program.size();
    const std::size_t n = count(4);
    texts_.reserve(n);
    for (std::size_t k = 0; k < n && ok_; ++k) {
        const std::size_t len = count(1);
        if (!ok_) break;
        const char* first = reinterpret_cast<const char*>(data_ + pos_);
        texts_.push_back(std::make_shared<const std::string>(first, len));
        pos_ += len;
    }
    if (!ok_) error = "script state is damaged: string table";
    return ok_;
}

bool StateReader::need(std::size_t n) {
    if (ok_ && n > end_ - pos_) ok_ = false;
    return ok_;
}

std::uint8_t StateReader::u8() { return need(1) ? data_[pos_++] : std::uint8_t(0); }

std::uint32_t StateReader::u32() {
    if (!need(4)) return 0;
    std::uint32_t v = 0;
    for (int k = 0; k < 4; ++k) v |= std::uint32_t(data_[pos_++]) << (8 * k);
    return v;
}

std::uint64_t StateReader::u64() {
    const std::uint64_t lo = u32();
    return lo | std::uint64_t(u32()) << 32;
}

bool StateReader::flag() {
    const std::uint8_t v = u8();
    if (v > 1) reject();
    return v == 1;
}

double StateReader::bits() {
    const std::uint64_t raw = u64();
    double v = 0;
    std::memcpy(&v, &raw, sizeof v);
    return v;
}

std::size_t StateReader::count(std::size_t min_bytes) {
    const std::size_t n = u32();
    if (ok_ && n > (end_ - pos_) / min_bytes) reject();
    return ok_ ? n : 0;
}

std::string StateReader::text() {
    const std::uint32_t id = u32();
    if (ok_ && id >= texts_.size()) reject();
    return ok_ ? *texts_[id] : std::string();
}

Value StateReader::value() {
    Value v;
    const std::uint8_t tag = u8();
    const std::uint8_t width = tag & 3;
    if (width == 3 || tag > 7) reject();
    if (width == kValueNarrow) v.i = i32();
    if (width == kValueWide) v.i = i64();
    if (tag & kValueText) {
        const std::uint32_t id = u32();
        if (ok_ && id >= texts_.size()) reject();
        if (ok_) v.s = texts_[id];
    }
    return v;
}

namespace {

void write_values(StateWriter& w, const std::vector<Value>& values) {
    w.count(values.size());
    for (const Value& v : values) w.value(v);
}

std::vector<Value> read_values(StateReader& r) {
    std::vector<Value> out(r.count(1));
    for (Value& v : out) v = r.value();
    return out;
}

void write_event(StateWriter& w, const EventContext& ev) {
    w.i64(ev.unit);
    w.i64(ev.other_unit);
    w.i32(ev.player);
    w.i64(ev.timer);
    w.i64(ev.region);
    w.i64(ev.target);
    w.i64(ev.order);
    w.bits(ev.amount);
    w.i32(ev.source_player);
    w.i32(ev.property);
}

EventContext read_event(StateReader& r) {
    EventContext ev;
    ev.unit = r.i64();
    ev.other_unit = r.i64();
    ev.player = r.i32();
    ev.timer = r.i64();
    ev.region = r.i64();
    ev.target = r.i64();
    ev.order = r.i64();
    ev.amount = r.bits();
    ev.source_player = r.i32();
    ev.property = r.i32();
    return ev;
}

void write_counts(StateWriter& w, const std::map<std::string, std::uint64_t>& counts) {
    w.count(counts.size());
    for (const auto& [name, n] : counts) {
        w.text(name);
        w.u64(n);
    }
}

std::map<std::string, std::uint64_t> read_counts(StateReader& r) {
    std::map<std::string, std::uint64_t> out;
    const std::size_t n = r.count(12);
    for (std::size_t k = 0; k < n && r.ok(); ++k) {
        const std::string name = r.text();
        out[name] = r.u64();
    }
    return out;
}

void write_stats(StateWriter& w, const VmStats& s) {
    for (std::uint64_t v : {s.ops, s.native_calls, s.script_calls, s.threads_started, s.threads_finished,
                            s.threads_failed, s.waits})
        w.u64(v);
    write_counts(w, s.implemented);
    write_counts(w, s.unimplemented);
    w.count(s.errors.size());
    for (const std::string& e : s.errors) w.text(e);
}

VmStats read_stats(StateReader& r) {
    VmStats s;
    for (std::uint64_t* v : {&s.ops, &s.native_calls, &s.script_calls, &s.threads_started, &s.threads_finished,
                             &s.threads_failed, &s.waits})
        *v = r.u64();
    s.implemented = read_counts(r);
    s.unimplemented = read_counts(r);
    s.errors.resize(r.count(4));
    for (std::string& e : s.errors) e = r.text();
    return s;
}

void write_thread(StateWriter& w, const Thread& t) {
    w.u32(t.id);
    w.u64(t.seq);
    w.u8(std::uint8_t(t.state));
    w.i64(t.wake_tick);
    write_event(w, t.ev);
    w.text(t.error);
    w.value(t.result);
    write_values(w, t.stack);
    w.count(t.frames.size());
    for (const Frame& f : t.frames) {
        w.i32(f.fn);
        w.i32(f.pc);
        w.u64(f.base);
        w.flag(f.discard);
        w.i64(f.trigger);
    }
    if (w.version() >= kTriggerRunVersion) {
        w.u32(t.waits_for);
        w.flag(t.ai_time);
    }
    if (w.version() >= kCatalogRunVersion) {
        w.flag(t.by_event);
        w.flag(t.listed);
        w.u32(t.event_batch);
    }
}

bool frames_fit(const Thread& t, const Program& p) {
    std::uint64_t floor = 0;
    for (const Frame& f : t.frames) {
        if (f.fn < 0 || std::size_t(f.fn) >= p.functions.size()) return false;
        const FunctionInfo& fi = p.functions[std::size_t(f.fn)];
        if (!fi.defined || f.pc < 0 || std::size_t(f.pc) > fi.code.size()) return false;
        if (f.base < floor || f.base > t.stack.size()) return false;
        floor = f.base + std::uint64_t(fi.frame_size);
        if (floor > t.stack.size()) return false;
    }
    return true;
}

std::unique_ptr<Thread> read_thread(StateReader& r, const Program& p) {
    auto t = std::make_unique<Thread>();
    t->id = r.u32();
    t->seq = r.u64();
    const std::uint8_t state = r.u8();
    if (state > std::uint8_t(ThreadState::Failed)) r.reject();
    t->state = ThreadState(state);
    t->wake_tick = r.i64();
    t->ev = read_event(r);
    t->error = r.text();
    t->result = r.value();
    t->stack = read_values(r);
    t->frames.resize(r.count(25));
    for (Frame& f : t->frames) {
        f.fn = r.i32();
        f.pc = r.i32();
        f.base = std::size_t(r.u64());
        f.discard = r.flag();
        f.trigger = r.i64();
    }
    if (r.version() >= kTriggerRunVersion) {
        t->waits_for = r.u32();
        t->ai_time = r.flag();
    }
    if (r.version() >= kCatalogRunVersion) {
        t->by_event = r.flag();
        t->listed = r.flag();
        t->event_batch = r.u32();
    }
    const bool live = t->state != ThreadState::Done && t->state != ThreadState::Failed;
    if (r.ok() && ((live && t->frames.empty()) || !frames_fit(*t, p))) r.reject();
    return t;
}

}

bool Vm::write_state(StateWriter& w, std::string& error) const {
    [[maybe_unused]] const auto& [
        prog_, natives_, native_since_, guards_, older_natives_, run_version_, globals_, strings_, objects_, next_object_, threads_,
        next_thread_, begun_, next_seq_, now_, op_budget_, current_, stats_, unbound_calls_, unbound_seen_, call_hook_, done_hook_,
        begin_hook_, end_hook_, actions_hook_, pending_, object_types_] = *this;
    if (current_) {
        error = "script state cannot be saved while a script thread is running";
        return false;
    }
    w.set_version(run_version_);
    w.count(natives_.size());
    for (std::size_t k = 0; k < natives_.size(); ++k) w.flag(native(k, run_version_) != nullptr);
    w.i64(now_);
    w.u32(next_thread_);
    w.u64(next_seq_);
    w.u64(op_budget_);
    write_values(w, globals_);
    if (!write_objects(w, error)) return false;
    w.count(threads_.size());
    for (const auto& t : threads_) write_thread(w, *t);
    w.flag(pending_.active);
    if (pending_.active) {
        w.i32(pending_.fn);
        write_values(w, pending_.args);
        w.i64(pending_.trigger);
        w.flag(pending_.discard);
    }
    write_stats(w, stats_);
    return true;
}

bool Vm::read_state(StateReader& r, State& s, std::string& error) const {
    if (current_) {
        error = "script state cannot be restored while a script thread is running";
        return false;
    }
    s.run_version = r.version();
    if (r.count(1) != natives_.size()) r.reject();
    for (std::size_t k = 0; k < natives_.size() && r.ok(); ++k) {
        const bool was_bound = r.flag();
        if (r.ok() && was_bound != (native(k, s.run_version) != nullptr)) {
            error = "script state needs the native " + prog_->natives[k].name + (was_bound ? " bound" : " unbound");
            return false;
        }
    }
    s.now = r.i64();
    s.next_thread = r.u32();
    s.next_seq = r.u64();
    s.op_budget = r.u64();
    s.globals = read_values(r);
    if (s.globals.size() != globals_.size()) r.reject();
    if (r.ok() && !read_objects(r, s, error)) return false;
    const std::size_t threads = r.count(1);
    std::set<std::uint32_t> ids;
    for (std::size_t k = 0; k < threads && r.ok(); ++k) {
        s.threads.push_back(read_thread(r, *prog_));
        const Thread& t = *s.threads.back();
        if (t.id == 0 || t.id >= s.next_thread || t.seq >= s.next_seq || !ids.insert(t.id).second) r.reject();
    }
    for (const auto& t : s.threads)
        if (t->waits_for != 0 && (t->state != ThreadState::Blocked || t->waits_for <= t->id || !ids.count(t->waits_for))) r.reject();
    s.pending.active = r.flag();
    if (s.pending.active) {
        s.pending.fn = r.i32();
        s.pending.args = read_values(r);
        s.pending.trigger = r.i64();
        s.pending.discard = r.flag();
        if (s.pending.fn < 0 || std::size_t(s.pending.fn) >= prog_->functions.size()) r.reject();
    }
    s.stats = read_stats(r);
    if (!r.ok()) error = "script state is damaged: machine section";
    return r.ok();
}

void Vm::adopt(State&& s) {
    run_version_ = s.run_version;
    globals_ = std::move(s.globals);
    objects_ = std::move(s.objects);
    next_object_ = s.next_object;
    threads_ = std::move(s.threads);
    link_threads();
    next_thread_ = s.next_thread;
    next_seq_ = s.next_seq;
    now_ = s.now;
    op_budget_ = s.op_budget;
    stats_ = std::move(s.stats);
    pending_ = std::move(s.pending);
}

bool Vm::save_state(std::vector<std::uint8_t>& out, std::string& error) const {
    StateWriter w;
    if (!write_state(w, error)) return false;
    out = w.finish(StateKind::Machine, program_hash(*prog_));
    return true;
}

bool Vm::restore_state(const std::vector<std::uint8_t>& in, std::string& error) {
    StateReader r;
    State s;
    if (!r.open(in, StateKind::Machine, program_hash(*prog_), error) || !read_state(r, s, error)) return false;
    if (!r.at_end()) {
        error = "script state is damaged: data after the end";
        return false;
    }
    adopt(std::move(s));
    return true;
}

}
