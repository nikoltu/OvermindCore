#include "omc/net/wire.hpp"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "omc/sim/world.hpp"
#include "wire_order.hpp"

namespace omc::net {

namespace {

struct Writer {
    std::vector<uint8_t>& o;
    void u8(uint8_t v) { o.push_back(v); }
    void u32(uint32_t v) {
        for (int i = 0; i < 4; ++i) o.push_back(uint8_t(v >> (8 * i)));
    }
    void i32(int32_t v) { u32(uint32_t(v)); }
    void u64(uint64_t v) {
        for (int i = 0; i < 8; ++i) o.push_back(uint8_t(v >> (8 * i)));
    }
    void fx(sim::Fixed v) { i32(v.raw()); }
    void str(const std::string& s) {
        u32(uint32_t(s.size()));
        o.insert(o.end(), s.begin(), s.end());
    }
    void short_str(const std::string& s) {
        const std::size_t n = s.size() < 255 ? s.size() : 255;
        u8(uint8_t(n));
        o.insert(o.end(), s.begin(), s.begin() + std::ptrdiff_t(n));
    }
    void bytes(const std::vector<uint8_t>& b) {
        u32(uint32_t(b.size()));
        o.insert(o.end(), b.begin(), b.end());
    }
};

struct Reader {
    const uint8_t* p;
    const uint8_t* end;
    bool ok = true;
    bool avail(std::size_t n) {
        if (!ok || std::size_t(end - p) < n) {
            ok = false;
            return false;
        }
        return true;
    }
    uint8_t u8() { return avail(1) ? *p++ : 0; }
    uint32_t u32() {
        if (!avail(4)) return 0;
        uint32_t v = uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24;
        p += 4;
        return v;
    }
    int32_t i32() { return int32_t(u32()); }
    uint64_t u64() {
        if (!avail(8)) return 0;
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= uint64_t(p[i]) << (8 * i);
        p += 8;
        return v;
    }
    sim::Fixed fx() { return sim::Fixed::from_raw(i32()); }
    std::string str(uint32_t limit = kMaxFrameBody) {
        const uint32_t n = u32();
        if (n > limit || !avail(n)) {
            ok = false;
            return {};
        }
        std::string s(reinterpret_cast<const char*>(p), n);
        p += n;
        return s;
    }
    std::string short_str() {
        const uint8_t n = u8();
        if (!avail(n)) return {};
        std::string s(reinterpret_cast<const char*>(p), n);
        p += n;
        return s;
    }
    std::vector<uint8_t> bytes() {
        const uint32_t n = u32();
        if (n > kMaxFrameBody || !avail(n)) {
            ok = false;
            return {};
        }
        std::vector<uint8_t> b(p, p + n);
        p += n;
        return b;
    }
};

Reader reader_of(const std::vector<uint8_t>& b) { return Reader{b.data(), b.data() + b.size()}; }

constexpr int32_t kCoordLimit = 4096;

bool coord_ok(sim::Fixed v) {
    const int64_t lim = int64_t(kCoordLimit) * sim::Fixed::kOne;
    return int64_t(v.raw()) > -lim && int64_t(v.raw()) < lim;
}

}

void encode_frame(MsgType type, const std::vector<uint8_t>& body, std::vector<uint8_t>& out) {
    Writer w{out};
    w.u8(uint8_t(type));
    w.u32(uint32_t(body.size()));
    out.insert(out.end(), body.begin(), body.end());
}

bool FrameDecoder::feed(const uint8_t* data, std::size_t len, std::vector<Frame>& out) {
    if (failed_) return false;
    std::size_t pos = 0;
    while (pos < len) {
        if (!in_body_) {
            const std::size_t n = std::min(kFrameHeader - header_fill_, len - pos);
            std::memcpy(header_ + header_fill_, data + pos, n);
            header_fill_ += n;
            pos += n;
            if (header_fill_ < kFrameHeader) break;
            const uint32_t length = uint32_t(header_[1]) | uint32_t(header_[2]) << 8 | uint32_t(header_[3]) << 16 |
                                    uint32_t(header_[4]) << 24;
            if (length > kMaxFrameBody) {
                failed_ = true;
                return false;
            }
            cur_ = Frame{};
            cur_.type = MsgType(header_[0]);
            body_len_ = length;
            header_fill_ = 0;
            if (length == 0) {
                out.push_back(std::move(cur_));
                continue;
            }
            cur_.body.reserve(length);
            in_body_ = true;
        }
        const std::size_t n = std::min(body_len_ - cur_.body.size(), len - pos);
        cur_.body.insert(cur_.body.end(), data + pos, data + pos + n);
        pos += n;
        if (cur_.body.size() == body_len_) {
            in_body_ = false;
            out.push_back(std::move(cur_));
            cur_ = Frame{};
        }
    }
    return true;
}

std::vector<uint8_t> encode_hello(const Hello& h) {
    std::vector<uint8_t> o;
    Writer w{o};
    const app::SessionIdentity& s = h.identity;
    w.u32(s.protocol);
    w.str(s.engine_version);
    w.str(s.commit);
    w.u8(s.dirty ? 1 : 0);
    w.str(s.diff_hash);
    w.str(s.install_build);
    w.u64(s.data_hash);
    w.u64(s.ruleset_hash);
    w.str(s.map_id);
    o.insert(o.end(), s.map_sha256.begin(), s.map_sha256.end());
    w.str(s.platform);
    w.short_str(h.player_name);
    return o;
}

bool decode_hello(const std::vector<uint8_t>& body, Hello& out) {
    Reader r = reader_of(body);
    Hello h;
    app::SessionIdentity& s = h.identity;
    s.protocol = r.u32();
    s.engine_version = r.str(256);
    s.commit = r.str(256);
    s.dirty = r.u8() != 0;
    s.diff_hash = r.str(256);
    s.install_build = r.str(256);
    s.data_hash = r.u64();
    s.ruleset_hash = r.u64();
    s.map_id = r.str(1024);
    for (uint8_t& b : s.map_sha256) b = r.u8();
    s.platform = r.str(256);
    h.player_name = r.short_str();
    if (!r.ok) return false;
    out = std::move(h);
    return true;
}

std::vector<uint8_t> encode_welcome(const Welcome& w0) {
    std::vector<uint8_t> o;
    Writer w{o};
    w.i32(w0.slot);
    w.i32(w0.turn_ticks);
    w.u32(w0.turn_interval_us);
    w.u64(w0.seed);
    return o;
}

bool decode_welcome(const std::vector<uint8_t>& body, Welcome& out) {
    Reader r = reader_of(body);
    Welcome w;
    w.slot = r.i32();
    w.turn_ticks = r.i32();
    w.turn_interval_us = r.u32();
    w.seed = r.u64();
    if (!r.ok) return false;
    out = w;
    return true;
}

std::vector<uint8_t> encode_reject(const std::vector<app::IdentityRefusal>& rs) {
    std::vector<uint8_t> o;
    Writer w{o};
    w.u32(uint32_t(rs.size()));
    for (const app::IdentityRefusal& r : rs) {
        w.u8(uint8_t(r.field));
        w.str(r.host_value);
        w.str(r.joiner_value);
    }
    return o;
}

bool decode_reject(const std::vector<uint8_t>& body, std::vector<app::IdentityRefusal>& out) {
    Reader r = reader_of(body);
    const uint32_t n = r.u32();
    if (n > 64) return false;
    std::vector<app::IdentityRefusal> rs;
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        app::IdentityRefusal x;
        x.field = app::IdentityField(r.u8());
        x.host_value = r.str(1024);
        x.joiner_value = r.str(1024);
        rs.push_back(std::move(x));
    }
    if (!r.ok) return false;
    out = std::move(rs);
    return true;
}

std::vector<uint8_t> encode_ping(const Ping& p) {
    std::vector<uint8_t> o;
    Writer w{o};
    w.u32(p.nonce);
    w.u64(p.time_us);
    return o;
}

bool decode_ping(const std::vector<uint8_t>& body, Ping& out) {
    Reader r = reader_of(body);
    Ping p;
    p.nonce = r.u32();
    p.time_us = r.u64();
    if (!r.ok) return false;
    out = p;
    return true;
}

std::vector<uint8_t> encode_command(const NetCommand& c) {
    std::vector<uint8_t> o;
    Writer w{o};
    w.u32(c.seq);
    w.u8(uint8_t(c.kind));
    w.bytes(c.bytes);
    return o;
}

bool decode_command(const std::vector<uint8_t>& body, int32_t slot, NetCommand& out) {
    Reader r = reader_of(body);
    NetCommand c;
    c.slot = slot;
    c.seq = r.u32();
    const uint8_t k = r.u8();
    if (k > uint8_t(kLastPeerCommand)) return false;
    c.kind = NetCommandKind(k);
    c.bytes = r.bytes();
    if (!r.ok) return false;
    out = std::move(c);
    return true;
}

std::vector<uint8_t> encode_turn(const Turn& t) {
    std::vector<uint8_t> o;
    Writer w{o};
    w.u32(t.n);
    w.i32(t.ticks);
    w.u32(uint32_t(t.cmds.size()));
    for (const NetCommand& c : t.cmds) {
        w.i32(c.slot);
        w.u32(c.seq);
        w.u8(uint8_t(c.kind));
        w.bytes(c.bytes);
    }
    return o;
}

bool decode_turn(const std::vector<uint8_t>& body, Turn& out) {
    Reader r = reader_of(body);
    Turn t;
    t.n = r.u32();
    t.ticks = r.i32();
    const uint32_t n = r.u32();
    if (n > kMaxFrameBody / 8) return false;
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        NetCommand c;
        c.slot = r.i32();
        c.seq = r.u32();
        const uint8_t k = r.u8();
        if (k > uint8_t(kLastTurnCommand)) return false;
        c.kind = NetCommandKind(k);
        c.bytes = r.bytes();
        t.cmds.push_back(std::move(c));
    }
    if (!r.ok || t.ticks < 0) return false;
    out = std::move(t);
    return true;
}

std::vector<uint8_t> encode_lag(const std::vector<SlotLag>& lag) {
    std::vector<uint8_t> o;
    Writer w{o};
    w.u8(uint8_t(std::min<std::size_t>(lag.size(), kMaxLagEntries)));
    for (std::size_t i = 0; i < lag.size() && i < kMaxLagEntries; ++i) {
        w.i32(lag[i].slot);
        w.u32(lag[i].ms);
    }
    return o;
}

bool decode_lag(const std::vector<uint8_t>& body, std::vector<SlotLag>& out) {
    Reader r = reader_of(body);
    const std::size_t n = r.u8();
    if (n > kMaxLagEntries) return false;
    std::vector<SlotLag> lag;
    for (std::size_t i = 0; i < n && r.ok; ++i) {
        SlotLag l;
        l.slot = r.i32();
        l.ms = r.u32();
        lag.push_back(l);
    }
    if (!r.ok || r.p != r.end) return false;
    out = std::move(lag);
    return true;
}

std::vector<uint8_t> encode_turn_done(const TurnDone& d) {
    std::vector<uint8_t> o;
    Writer w{o};
    w.u32(d.turn);
    w.u64(d.hash);
    return o;
}

bool decode_turn_done(const std::vector<uint8_t>& body, TurnDone& out) {
    Reader r = reader_of(body);
    TurnDone d;
    d.turn = r.u32();
    d.hash = r.u64();
    if (!r.ok) return false;
    out = d;
    return true;
}

bool wire_compact_old() {
    static const bool kOld = std::getenv("OMC_WIRE_COMPACT_OLD") != nullptr;
    return kOld || wire_order_fields_old();
}

bool wire_order_fields_old() {
    static const bool kOld = std::getenv("OMC_WIRE_ORDER_FIELDS_OLD") != nullptr;
    return kOld;
}

namespace {

uint8_t order_extras(const sim::Order& o) {
    return uint8_t((o.exact_arrival ? 1 : 0) | (o.on_point ? 2 : 0) | (o.contact ? 4 : 0) | (o.walk_in ? 8 : 0) |
                   (o.evict ? 16 : 0) | (o.approach_braked ? 32 : 0));
}

constexpr uint8_t kFlagExtras = 32;
constexpr uint8_t kFlagPhase = 64;
constexpr uint8_t kFlagAction = 128;

void encode_action(Writer& w, const app::ClientAction& a) {
    w.u8(uint8_t(a.kind));
    const std::size_t n = std::min(a.units.size(), kMaxActionUnits);
    w.u32(uint32_t(n));
    for (std::size_t i = 0; i < n; ++i) w.u32(a.units[i]);
    w.short_str(a.abil);
    w.short_str(a.arg);
    w.u32(a.target);
    w.u32(a.lead);
    w.fx(a.x);
    w.fx(a.y);
    w.i32(a.page);
    w.u8(a.flags);
}

bool decode_action(Reader& r, app::ClientAction& a) {
    const uint8_t kind = r.u8();
    if (kind == 0 || kind > app::kActionKindLast) return false;
    a.kind = app::ActionKind(kind);
    const uint32_t n = r.u32();
    if (n > kMaxActionUnits) return false;
    a.units.clear();
    for (uint32_t i = 0; i < n && r.ok; ++i) a.units.push_back(r.u32());
    a.abil = r.short_str();
    a.arg = r.short_str();
    a.target = r.u32();
    a.lead = r.u32();
    a.x = r.fx();
    a.y = r.fx();
    a.page = r.i32();
    a.flags = r.u8();
    return r.ok;
}

}

void encode_wire_order(const app::TimedOrder& t, std::vector<uint8_t>& out) {
    if (!wire_compact_old()) return encode_compact_order(t, out);
    Writer w{out};
    if (t.is_action) {
        w.u8(kFlagAction);
        w.u32(t.unit_id);
        w.i32(t.player);
        encode_action(w, t.action);
        return;
    }
    const bool fields = !wire_order_fields_old() && !t.is_stop;
    const uint8_t extras = fields ? order_extras(t.order) : 0;
    const bool phase = fields && (t.order.phase != 0 || t.order.phase_left.raw() != 0);
    const uint8_t flags = uint8_t((t.queued ? 1 : 0) | (t.is_stop ? 2 : 0) | (t.is_command ? 4 : 0) |
                                  (t.order.pay_due ? 8 : 0) | (t.order.lone ? 16 : 0) |
                                  (extras ? kFlagExtras : 0) | (phase ? kFlagPhase : 0));
    w.u8(flags);
    w.u32(t.unit_id);
    w.i32(t.player);
    if (t.is_stop) return;
    if (extras) w.u8(extras);
    if (phase) {
        w.u8(t.order.phase);
        w.fx(t.order.phase_left);
    }
    w.u32(uint32_t(t.order.type));
    w.fx(t.order.tx);
    w.fx(t.order.ty);
    w.u32(t.order.target);
    w.u32(t.order.ability);
    w.fx(t.order.px);
    w.fx(t.order.py);
    if (t.order.pay_due) {
        w.fx(t.order.pay.energy);
        w.fx(t.order.pay.life);
        w.fx(t.order.pay.cooldown);
        w.i32(t.order.pay.charge);
        w.i32(t.order.pay.charge_use);
        w.u8(t.order.pay.wait ? 1 : 0);
    }
    if (!t.is_command) return;
    const sim::Command& c = t.command;
    w.u8(uint8_t(c.kind));
    if (uses_proto(c.kind)) {
        w.short_str(c.proto.catalog_id);
        w.i32(c.proto.player);
    }
    w.fx(c.x);
    w.fx(c.y);
    w.fx(c.build_time);
    w.fx(c.arrive);
    w.i32(c.mineral_cost);
    w.i32(c.gas_cost);
    w.i32(c.count);
    w.i32(c.addon_kind);
    w.u8(uint8_t(c.verb));
    w.short_str(c.research_id);
    w.i32(c.player);
}

bool decode_wire_order(const uint8_t* data, std::size_t len, const ProtoResolver& resolve, app::TimedOrder& out) {
    if (!wire_compact_old()) return decode_compact_order(data, len, resolve, out);
    Reader r{data, data + len};
    app::TimedOrder t;
    const uint8_t flags = r.u8();
    if (flags & kFlagAction) {
        if (flags != kFlagAction) return false;
        t.is_action = true;
        t.unit_id = r.u32();
        t.player = r.i32();
        if (!decode_action(r, t.action)) return false;
        if (!r.ok || r.p != r.end) return false;
        out = std::move(t);
        return true;
    }
    if ((flags & 2) && (flags & (kFlagExtras | kFlagPhase))) return false;
    t.queued = flags & 1;
    t.is_stop = flags & 2;
    t.is_command = flags & 4;
    t.unit_id = r.u32();
    t.player = r.i32();
    if (!t.is_stop) {
        if (flags & kFlagExtras) {
            const uint8_t x = r.u8();
            if (x == 0 || (x & ~uint8_t(63))) return false;
            t.order.exact_arrival = x & 1;
            t.order.on_point = x & 2;
            t.order.contact = x & 4;
            t.order.walk_in = x & 8;
            t.order.evict = x & 16;
            t.order.approach_braked = x & 32;
        }
        if (flags & kFlagPhase) {
            t.order.phase = r.u8();
            t.order.phase_left = r.fx();
        }
        const uint32_t type = r.u32();
        if (type > uint32_t(sim::OrderType::Deferred)) return false;
        t.order.type = sim::OrderType(type);
        t.order.lone = (flags & 16) != 0;
        t.order.tx = r.fx();
        t.order.ty = r.fx();
        t.order.target = r.u32();
        t.order.ability = r.u32();
        t.order.px = r.fx();
        t.order.py = r.fx();
        if (flags & 8) {
            t.order.pay_due = true;
            t.order.pay.energy = r.fx();
            t.order.pay.life = r.fx();
            t.order.pay.cooldown = r.fx();
            t.order.pay.charge = r.i32();
            t.order.pay.charge_use = r.i32();
            t.order.pay.wait = r.u8() != 0;
        }
        if (t.is_command) {
            sim::Command& c = t.command;
            const uint8_t kind = r.u8();
            if (kind > uint8_t(sim::CommandKind::Research)) return false;
            c.kind = sim::CommandKind(kind);
            if (uses_proto(c.kind)) {
                const std::string id = r.short_str();
                const int32_t owner = r.i32();
                if (!r.ok || !resolve || !resolve(id, owner, c.proto)) return false;
            }
            c.x = r.fx();
            c.y = r.fx();
            c.build_time = r.fx();
            c.arrive = r.fx();
            c.mineral_cost = r.i32();
            c.gas_cost = r.i32();
            c.count = r.i32();
            c.addon_kind = r.i32();
            const uint8_t verb = r.u8();
            if (verb > uint8_t(sim::BuildVerb::Morph)) return false;
            c.verb = sim::BuildVerb(verb);
            c.research_id = r.short_str();
            c.player = r.i32();
        }
    }
    if (!r.ok || r.p != r.end) return false;
    out = std::move(t);
    return true;
}

bool command_proto_matches(const app::TimedOrder& received, const ProtoResolver& resolve) {
    if (!received.is_command || !uses_proto(received.command.kind)) return true;
    if (!resolve) return false;
    app::TimedOrder rebuilt = received;
    rebuilt.command.proto = sim::Unit{};
    if (!resolve(received.command.proto.catalog_id, received.command.proto.player, rebuilt.command.proto))
        return false;
    std::vector<uint8_t> a, b;
    app::encode_timed_order(received, app::kOrderLogVersionSession, a);
    app::encode_timed_order(rebuilt, app::kOrderLogVersionSession, b);
    return a == b;
}

bool wire_order_well_formed(const app::TimedOrder& t, int32_t slot) {
    if (t.player != slot) return false;
    if (t.is_action) {
        const app::ClientAction& a = t.action;
        if (uint8_t(a.kind) == 0 || uint8_t(a.kind) > app::kActionKindLast) return false;
        if (a.units.size() > kMaxActionUnits || !coord_ok(a.x) || !coord_ok(a.y)) return false;
        if (a.page < -64 || a.page > 64) return false;
        return true;
    }
    if (t.is_stop) return true;
    if (!coord_ok(t.order.tx) || !coord_ok(t.order.ty) || !coord_ok(t.order.px) || !coord_ok(t.order.py))
        return false;
    if (!t.is_command) return true;
    const sim::Command& c = t.command;
    if (!coord_ok(c.x) || !coord_ok(c.y)) return false;
    if (c.player != slot && c.kind == sim::CommandKind::Research) return false;
    if (uses_proto(c.kind) && c.proto.player != slot) return false;
    if (c.count < 0 || c.count > 64 || c.mineral_cost < 0 || c.gas_cost < 0) return false;
    const int64_t n = c.count > 1 ? c.count : 1;
    if (c.mineral_cost * n > INT32_MAX || c.gas_cost * n > INT32_MAX) return false;
    return true;
}

bool order_owned(const sim::World& w, const app::TimedOrder& t, int32_t slot) {
    if (t.player != slot) return false;
    if (t.is_action) {
        for (const uint32_t id : t.action.units)
            if (id >= w.units().size() || w.units()[id].player != slot) return false;
        return true;
    }
    if (t.is_command && t.command.kind == sim::CommandKind::Research) return t.command.player == slot;
    const std::vector<sim::Unit>& units = w.units();
    if (t.unit_id >= units.size()) return false;
    const sim::Unit& u = units[t.unit_id];
    return u.alive && u.player == slot;
}

}
