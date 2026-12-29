#include "wire_order.hpp"

#include <algorithm>

#include "byte_codec.hpp"

namespace omc::net {

namespace {

constexpr uint8_t kQueued = 1, kStop = 2, kCommand = 4, kPay = 8, kLone = 16, kExtras = 32, kPhase = 64, kAction = 128;
constexpr uint8_t kType = 1, kPoint = 2, kTarget = 4, kAbility = 8, kSecond = 16;
constexpr uint32_t kPlace = 1, kTime = 2, kArrive = 4, kMinerals = 8, kGas = 16, kCount = 32, kAddon = 64, kVerb = 128, kResearch = 256,
                   kPlayer = 512, kLevel = 1024, kOwner = 2048;
constexpr uint8_t kUnits = 1, kAbil = 2, kArg = 4, kLead = 16, kPage = 64, kFlags = 128;
constexpr uint8_t kActTarget = 8, kActPoint = 32;

struct Out {
    std::vector<uint8_t>& o;
    void u8(uint8_t v) { o.push_back(v); }
    void num(uint32_t v) {
        for (; v >= 0x80; v >>= 7) o.push_back(uint8_t(v | 0x80));
        o.push_back(uint8_t(v));
    }
    void sig(int32_t v) { num((uint32_t(v) << 1) ^ (v < 0 ? 0xFFFFFFFFu : 0u)); }
    void ref(uint32_t v) { num(v + 1u); }
    void fx(sim::Fixed v) { sig(v.raw()); }
    void str(const std::string& s) {
        const std::size_t n = std::min<std::size_t>(s.size(), 255);
        u8(uint8_t(n));
        o.insert(o.end(), s.begin(), s.begin() + std::ptrdiff_t(n));
    }
};

struct In : ByteReader {
    In(const uint8_t* data, std::size_t len) : ByteReader{data, data + len} {}
    uint32_t num() {
        uint32_t v = 0;
        for (int shift = 0;; shift += 7) {
            const uint8_t b = u8();
            if (!ok) return 0;
            if ((shift == 28 && b > 15) || (b == 0 && shift > 0)) {
                ok = false;
                return 0;
            }
            v |= uint32_t(b & 0x7F) << shift;
            if (b < 0x80) return v;
        }
    }
    int32_t sig() {
        const uint32_t v = num();
        return int32_t((v >> 1) ^ (v & 1 ? 0xFFFFFFFFu : 0u));
    }
    uint32_t ref() { return num() - 1u; }
    sim::Fixed fx() { return sim::Fixed::from_raw(sig()); }
    std::string str() {
        const std::size_t n = u8();
        if (!avail(n)) return {};
        std::string s(reinterpret_cast<const char*>(p), n);
        p += n;
        return s;
    }
    void want(bool present) { ok = ok && present; }
    uint32_t mask(uint32_t known) {
        const uint32_t m = num();
        want((m & ~known) == 0);
        return m;
    }
};

bool any(sim::Fixed a, sim::Fixed b) { return a.raw() != 0 || b.raw() != 0; }

uint8_t extras_of(const sim::Order& o) {
    return uint8_t((o.exact_arrival ? 1 : 0) | (o.on_point ? 2 : 0) | (o.contact ? 4 : 0) | (o.walk_in ? 8 : 0) | (o.evict ? 16 : 0) |
                   (o.approach_braked ? 32 : 0));
}

void put_action(Out& w, const app::ClientAction& a) {
    const uint8_t m = uint8_t((a.units.empty() ? 0 : kUnits) | (a.abil.empty() ? 0 : kAbil) | (a.arg.empty() ? 0 : kArg) |
                              (a.target == sim::kNoTarget ? 0 : kActTarget) | (a.lead == sim::kNoTarget ? 0 : kLead) |
                              (any(a.x, a.y) ? kActPoint : 0) | (a.page ? kPage : 0) | (a.flags ? kFlags : 0));
    w.u8(uint8_t(a.kind));
    w.num(m);
    if (m & kUnits) {
        const std::size_t n = std::min(a.units.size(), kMaxActionUnits);
        w.num(uint32_t(n));
        uint32_t last = 0;
        for (std::size_t i = 0; i < n; ++i) {
            w.sig(int32_t(a.units[i] - last));
            last = a.units[i];
        }
    }
    if (m & kAbil) w.str(a.abil);
    if (m & kArg) w.str(a.arg);
    if (m & kActTarget) w.ref(a.target);
    if (m & kLead) w.ref(a.lead);
    if (m & kActPoint) {
        w.fx(a.x);
        w.fx(a.y);
    }
    if (m & kPage) w.sig(a.page);
    if (m & kFlags) w.u8(a.flags);
}

bool get_action(In& r, app::ClientAction& a) {
    const uint8_t kind = r.u8();
    if (kind == 0 || kind > app::kActionKindLast) return false;
    a.kind = app::ActionKind(kind);
    const uint32_t m = r.mask(255);
    if (m & kUnits) {
        const uint32_t n = r.num();
        if (n == 0 || n > kMaxActionUnits) return false;
        uint32_t last = 0;
        for (uint32_t i = 0; i < n && r.ok; ++i) a.units.push_back(last += uint32_t(r.sig()));
    }
    if (m & kAbil) r.want(!(a.abil = r.str()).empty());
    if (m & kArg) r.want(!(a.arg = r.str()).empty());
    if (m & kActTarget) r.want((a.target = r.ref()) != sim::kNoTarget);
    if (m & kLead) r.want((a.lead = r.ref()) != sim::kNoTarget);
    if (m & kActPoint) {
        a.x = r.fx();
        a.y = r.fx();
        r.want(any(a.x, a.y));
    }
    if (m & kPage) r.want((a.page = r.sig()) != 0);
    if (m & kFlags) r.want((a.flags = r.u8()) != 0);
    return r.ok;
}

void put_order(Out& w, const sim::Order& o) {
    const uint8_t m = uint8_t((o.type == sim::OrderType::Idle ? 0 : kType) | (any(o.tx, o.ty) ? kPoint : 0) |
                              (o.target == sim::kNoTarget ? 0 : kTarget) | (o.ability == sim::kNoAbility ? 0 : kAbility) |
                              (any(o.px, o.py) ? kSecond : 0));
    w.u8(m);
    if (m & kType) w.u8(uint8_t(o.type));
    if (m & kPoint) {
        w.fx(o.tx);
        w.fx(o.ty);
    }
    if (m & kTarget) w.ref(o.target);
    if (m & kAbility) w.num(o.ability);
    if (m & kSecond) {
        w.fx(o.px);
        w.fx(o.py);
    }
    if (!o.pay_due) return;
    w.fx(o.pay.energy);
    w.fx(o.pay.life);
    w.fx(o.pay.cooldown);
    w.sig(o.pay.charge);
    w.sig(o.pay.charge_use);
    w.u8(o.pay.wait ? 1 : 0);
}

void get_order(In& r, sim::Order& o) {
    const uint32_t m = r.mask(kType | kPoint | kTarget | kAbility | kSecond);
    if (m & kType) {
        const uint8_t type = r.u8();
        r.want(type != uint8_t(sim::OrderType::Idle) && type <= uint8_t(sim::OrderType::Deferred));
        if (r.ok) o.type = sim::OrderType(type);
    }
    if (m & kPoint) {
        o.tx = r.fx();
        o.ty = r.fx();
        r.want(any(o.tx, o.ty));
    }
    if (m & kTarget) r.want((o.target = r.ref()) != sim::kNoTarget);
    if (m & kAbility) r.want((o.ability = r.num()) != sim::kNoAbility);
    if (m & kSecond) {
        o.px = r.fx();
        o.py = r.fx();
        r.want(any(o.px, o.py));
    }
    if (!o.pay_due) return;
    o.pay.energy = r.fx();
    o.pay.life = r.fx();
    o.pay.cooldown = r.fx();
    o.pay.charge = r.sig();
    o.pay.charge_use = r.sig();
    o.pay.wait = r.flag();
}

void put_command(Out& w, const sim::Command& c, int32_t sender) {
    const bool proto = uses_proto(c.kind);
    const uint32_t m = (any(c.x, c.y) ? kPlace : 0) | (c.build_time.raw() ? kTime : 0) | (c.arrive.raw() ? kArrive : 0) |
                       (c.mineral_cost ? kMinerals : 0) | (c.gas_cost ? kGas : 0) | (c.count != 1 ? kCount : 0) |
                       (c.addon_kind ? kAddon : 0) | (c.verb != sim::BuildVerb::Committed ? kVerb : 0) |
                       (c.research_id.empty() ? 0 : kResearch) | (c.player ? kPlayer : 0) |
                       (proto && c.proto.upgrades_folded ? kLevel : 0) | (proto && c.proto.player != sender ? kOwner : 0);
    w.u8(uint8_t(c.kind));
    w.num(m);
    if (proto) w.str(c.proto.catalog_id);
    if (m & kLevel) w.num(c.proto.upgrades_folded);
    if (m & kOwner) w.sig(c.proto.player);
    if (m & kPlace) {
        w.fx(c.x);
        w.fx(c.y);
    }
    if (m & kTime) w.fx(c.build_time);
    if (m & kArrive) w.fx(c.arrive);
    if (m & kMinerals) w.sig(c.mineral_cost);
    if (m & kGas) w.sig(c.gas_cost);
    if (m & kCount) w.sig(c.count);
    if (m & kAddon) w.sig(c.addon_kind);
    if (m & kVerb) w.u8(uint8_t(c.verb));
    if (m & kResearch) w.str(c.research_id);
    if (m & kPlayer) w.sig(c.player);
}

bool get_command(In& r, sim::Command& c, int32_t sender, const ProtoResolver& resolve) {
    const uint8_t kind = r.u8();
    if (kind > uint8_t(sim::CommandKind::Research)) return false;
    c.kind = sim::CommandKind(kind);
    const bool proto = uses_proto(c.kind);
    const uint32_t m = r.mask(proto ? 4095 : 1023);
    if (proto) {
        const std::string id = r.str();
        uint32_t level = 0;
        int32_t owner = sender;
        if (m & kLevel) r.want((level = r.num()) != 0 && level <= kMaxUpgradeLevel);
        if (m & kOwner) r.want((owner = r.sig()) != sender);
        if (!r.ok || !resolve || !resolve(id, owner, c.proto)) return false;
        c.proto.upgrades_folded = level;
    }
    if (m & kPlace) {
        c.x = r.fx();
        c.y = r.fx();
        r.want(any(c.x, c.y));
    }
    if (m & kTime) r.want((c.build_time = r.fx()).raw() != 0);
    if (m & kArrive) r.want((c.arrive = r.fx()).raw() != 0);
    if (m & kMinerals) r.want((c.mineral_cost = r.sig()) != 0);
    if (m & kGas) r.want((c.gas_cost = r.sig()) != 0);
    if (m & kCount) r.want((c.count = r.sig()) != 1);
    if (m & kAddon) r.want((c.addon_kind = r.sig()) != 0);
    if (m & kVerb) {
        const uint8_t verb = r.u8();
        r.want(verb != 0 && verb <= uint8_t(sim::BuildVerb::Morph));
        if (r.ok) c.verb = sim::BuildVerb(verb);
    }
    if (m & kResearch) r.want(!(c.research_id = r.str()).empty());
    if (m & kPlayer) r.want((c.player = r.sig()) != 0);
    return r.ok;
}

}

bool uses_proto(sim::CommandKind k) {
    return k == sim::CommandKind::Train || k == sim::CommandKind::TrainAt || k == sim::CommandKind::TrainLarva ||
           k == sim::CommandKind::WorkerBuild;
}

void encode_compact_order(const app::TimedOrder& t, std::vector<uint8_t>& out) {
    Out w{out};
    const bool plain = !t.is_action && !t.is_stop;
    const uint8_t extras = plain ? extras_of(t.order) : 0;
    const bool phase = plain && (t.order.phase != 0 || t.order.phase_left.raw() != 0);
    w.u8(t.is_action ? kAction
                     : uint8_t((t.queued ? kQueued : 0) | (t.is_stop ? kStop : 0) | (plain && t.is_command ? kCommand : 0) |
                               (plain && t.order.pay_due ? kPay : 0) | (plain && t.order.lone ? kLone : 0) | (extras ? kExtras : 0) |
                               (phase ? kPhase : 0)));
    w.ref(t.unit_id);
    w.sig(t.player);
    if (t.is_action) put_action(w, t.action);
    if (!plain) return;
    if (extras) w.u8(extras);
    if (phase) {
        w.u8(t.order.phase);
        w.fx(t.order.phase_left);
    }
    put_order(w, t.order);
    if (t.is_command) put_command(w, t.command, t.player);
}

bool decode_compact_order(const uint8_t* data, std::size_t len, const ProtoResolver& resolve, app::TimedOrder& out) {
    In r(data, len);
    app::TimedOrder t;
    const uint8_t flags = r.u8();
    if ((flags & kAction) && flags != kAction) return false;
    if ((flags & kStop) && (flags & ~(kStop | kQueued))) return false;
    t.is_action = flags & kAction;
    t.queued = flags & kQueued;
    t.is_stop = flags & kStop;
    t.is_command = flags & kCommand;
    t.order.pay_due = flags & kPay;
    t.order.lone = flags & kLone;
    t.unit_id = r.ref();
    t.player = r.sig();
    if (t.is_action) {
        if (!get_action(r, t.action)) return false;
    } else if (!t.is_stop) {
        if (flags & kExtras) {
            const uint8_t x = r.u8();
            r.want(x != 0 && x < 64);
            t.order.exact_arrival = x & 1;
            t.order.on_point = x & 2;
            t.order.contact = x & 4;
            t.order.walk_in = x & 8;
            t.order.evict = x & 16;
            t.order.approach_braked = x & 32;
        }
        if (flags & kPhase) {
            t.order.phase = r.u8();
            t.order.phase_left = r.fx();
            r.want(t.order.phase != 0 || t.order.phase_left.raw() != 0);
        }
        get_order(r, t.order);
        if (t.is_command && r.ok && !get_command(r, t.command, t.player, resolve)) return false;
    }
    if (!r.ok || r.p != r.end) return false;
    out = std::move(t);
    return true;
}

}
