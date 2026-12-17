#include <cstdlib>
#include "omc/app/replay.hpp"
#include "omc/platform/file.hpp"

#include <cstring>
#include <fstream>
#include <iterator>

namespace omc::app {

void apply_timed_order(sim::World& w, const TimedOrder& t) { execute_timed_order(w, t); }

bool execute_timed_order(sim::World& w, const TimedOrder& t) {
    if (t.is_action) return false;
    switch (record_kind(t)) {
        case RecordKind::Stop:
            w.stop(t.unit_id);
            return true;
        case RecordKind::Order:
            return w.issue(t.unit_id, t.order, t.queued);
        case RecordKind::Command:
            break;
    }
    const sim::Command& c = t.command;
    switch (c.kind) {
        case sim::CommandKind::Train:
            return w.queue_train(t.unit_id, c.proto, c.mineral_cost, c.gas_cost, c.build_time, c.count);
        case sim::CommandKind::TrainAt:
            return w.queue_train_at(t.unit_id, c.proto, c.mineral_cost, c.gas_cost, c.build_time, c.x, c.y,
                                    c.count);
        case sim::CommandKind::TrainLarva:
            return w.train_larva(t.unit_id, c.proto, c.build_time, c.mineral_cost, c.gas_cost);
        case sim::CommandKind::WorkerBuild:
            return w.issue_worker_build(t.unit_id, c.x, c.y, c.proto, c.mineral_cost, c.gas_cost,
                                        c.build_time, c.arrive, c.verb);
        case sim::CommandKind::Addon:
            return w.build_addon(t.unit_id, c.addon_kind, c.build_time);
        case sim::CommandKind::RallySet:
            w.set_rally(t.unit_id, c.x, c.y);
            return true;
        case sim::CommandKind::RallyClear:
            w.clear_rally(t.unit_id);
            return true;
        case sim::CommandKind::Research:
            w.begin_research(c.player, c.research_id, c.build_time);
            return true;
    }
    return false;
}

ReplayTrace replay(const OrderLog& log) {
    sim::World w(log.seed);
    for (const sim::Unit& u : log.initial_units) w.add_unit(u);

    ReplayTrace trace;
    if (log.total_ticks > 0) trace.hashes.reserve(size_t(log.total_ticks < (1 << 21) ? log.total_ticks : (1 << 21)));

    size_t oi = 0;
    for (int t = 0; t < log.total_ticks; ++t) {
        while (oi < log.orders.size() && log.orders[oi].tick == t)
            apply_timed_order(w, log.orders[oi++]);
        w.step();
        trace.hashes.push_back(w.state_hash());
    }
    return trace;
}

namespace {

void put_u8(std::vector<uint8_t>& o, uint8_t v) { o.push_back(v); }
void put_u32(std::vector<uint8_t>& o, uint32_t v) {
    o.push_back(uint8_t(v));
    o.push_back(uint8_t(v >> 8));
    o.push_back(uint8_t(v >> 16));
    o.push_back(uint8_t(v >> 24));
}
void put_i32(std::vector<uint8_t>& o, int32_t v) { put_u32(o, uint32_t(v)); }
void put_u64(std::vector<uint8_t>& o, uint64_t v) {
    for (int i = 0; i < 8; ++i) o.push_back(uint8_t(v >> (8 * i)));
}
void put_fx(std::vector<uint8_t>& o, sim::Fixed v) { put_i32(o, v.raw()); }
void put_str(std::vector<uint8_t>& o, const std::string& s) {
    put_u32(o, uint32_t(s.size()));
    o.insert(o.end(), s.begin(), s.end());
}

struct Reader {
    const uint8_t* p;
    const uint8_t* end;
    bool ok = true;
    bool avail(size_t n) {
        if (!ok || size_t(end - p) < n) { ok = false; return false; }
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
        uint64_t v = 0;
        if (!avail(8)) return 0;
        for (int i = 0; i < 8; ++i) v |= uint64_t(p[i]) << (8 * i);
        p += 8;
        return v;
    }
    sim::Fixed fx() { return sim::Fixed::from_raw(i32()); }
    std::string str() {
        uint32_t n = u32();
        if (!avail(n)) return {};
        std::string s(reinterpret_cast<const char*>(p), n);
        p += n;
        return s;
    }
};

void put_order(std::vector<uint8_t>& o, const sim::Order& r) {
    put_u32(o, uint32_t(r.type) | (r.lone ? 0x80000000u : 0u));
    put_fx(o, r.tx);
    put_fx(o, r.ty);
    put_u32(o, r.target);
    put_u32(o, r.ability);
    put_fx(o, r.px);
    put_fx(o, r.py);
}
sim::Order get_order(Reader& r) {
    sim::Order o;
    const uint32_t kind = r.u32();
    o.type = sim::OrderType(kind & 0x7FFFFFFFu);
    o.lone = (kind & 0x80000000u) != 0;
    o.tx = r.fx();
    o.ty = r.fx();
    o.target = r.u32();
    o.ability = r.u32();
    o.px = r.fx();
    o.py = r.fx();
    return o;
}

void put_unit(std::vector<uint8_t>& o, const sim::Unit& u) {
    put_u32(o, u.id);
    put_i32(o, u.player);
    put_i32(o, u.type_id);
    put_str(o, u.catalog_id);
    put_fx(o, u.x);
    put_fx(o, u.y);
    put_fx(o, u.hp);
    put_fx(o, u.hp_max);
    put_fx(o, u.shields);
    put_fx(o, u.shields_max);
    put_fx(o, u.armor);
    put_fx(o, u.shield_armor);
    put_fx(o, u.shield_regen_rate);
    put_fx(o, u.shield_regen_delay);
    put_fx(o, u.wpn_damage);
    put_fx(o, u.wpn_period);
    put_fx(o, u.wpn_range);
    put_fx(o, u.wpn_min_range);
    put_fx(o, u.wpn_damage_point);
    put_fx(o, u.wpn_projectile_speed);
    put_fx(o, u.wpn_backswing);
    put_i32(o, u.wpn_hits);
    put_u32(o, u.wpn_bonus_attr);
    put_fx(o, u.wpn_bonus_amount);
    put_u32(o, u.wpn_target_filter);
    put_fx(o, u.wpn2_damage);
    put_fx(o, u.wpn2_period);
    put_fx(o, u.wpn2_range);
    put_u32(o, u.wpn2_target_filter);
    put_u32(o, u.wpn2_bonus_attr);
    put_fx(o, u.wpn2_bonus_amount);
    put_fx(o, u.speed);
    put_fx(o, u.radius);
    put_fx(o, u.sep_radius);
    put_fx(o, u.inner_radius);
    put_fx(o, u.acquire_range);
    put_fx(o, u.sight);
    put_fx(o, u.atk_speed_mult);
    put_fx(o, u.damage_reduction);
    put_fx(o, u.cooldown);
    put_u32(o, u.target);
    put_u32(o, u.attributes);
    put_i32(o, u.target_priority);
    put_fx(o, u.energy);
    put_fx(o, u.energy_max);
    put_fx(o, u.energy_regen);
    put_fx(o, u.supply_provides);
    put_fx(o, u.supply_uses);
    put_i32(o, u.resource_left);
    put_i32(o, u.miners_max);
    put_i32(o, u.yield_amount);
    put_i32(o, u.carry_amount);
    put_fx(o, u.mine_time);
    put_u8(o, u.alive ? 1 : 0);
    put_u8(o, u.flying ? 1 : 0);
    put_u8(o, u.is_worker ? 1 : 0);
    put_u8(o, u.hold_fire ? 1 : 0);
    put_u8(o, u.detector ? 1 : 0);
    put_u8(o, u.cloaked ? 1 : 0);
    put_u8(o, u.burrowed ? 1 : 0);
    put_u8(o, u.is_gas ? 1 : 0);
    put_u8(o, u.gathers_gas ? 1 : 0);
    put_u32(o, uint32_t(u.orders.size()));
    for (const sim::Order& r : u.orders) put_order(o, r);
    put_u8(o, u.requires_creep ? 1 : 0);
    put_i32(o, u.spawner_proto);
    put_u32(o, uint32_t(u.footprint_offsets.size()));
    for (const std::pair<int16_t, int16_t>& f : u.footprint_offsets) {
        put_i32(o, f.first);
        put_i32(o, f.second);
    }
    put_u32(o, uint32_t(u.creep_check_offsets.size()));
    for (const std::pair<int16_t, int16_t>& c : u.creep_check_offsets) {
        put_i32(o, c.first);
        put_i32(o, c.second);
    }
}
sim::Unit get_unit(Reader& r, uint32_t version) {
    sim::Unit u;
    u.id = r.u32();
    u.player = r.i32();
    u.type_id = r.i32();
    u.catalog_id = r.str();
    u.x = r.fx();
    u.y = r.fx();
    u.hp = r.fx();
    u.hp_max = r.fx();
    u.shields = r.fx();
    u.shields_max = r.fx();
    u.armor = r.fx();
    u.shield_armor = r.fx();
    u.shield_regen_rate = r.fx();
    u.shield_regen_delay = r.fx();
    u.wpn_damage = r.fx();
    u.wpn_period = r.fx();
    u.wpn_range = r.fx();
    u.wpn_min_range = r.fx();
    u.wpn_damage_point = r.fx();
    u.wpn_projectile_speed = r.fx();
    u.wpn_backswing = r.fx();
    u.wpn_hits = r.i32();
    u.wpn_bonus_attr = r.u32();
    u.wpn_bonus_amount = r.fx();
    u.wpn_target_filter = r.u32();
    u.wpn2_damage = r.fx();
    u.wpn2_period = r.fx();
    u.wpn2_range = r.fx();
    u.wpn2_target_filter = r.u32();
    u.wpn2_bonus_attr = r.u32();
    u.wpn2_bonus_amount = r.fx();
    u.speed = r.fx();
    u.radius = r.fx();
    u.sep_radius = r.fx();
    u.inner_radius = r.fx();
    u.acquire_range = r.fx();
    u.sight = r.fx();
    u.atk_speed_mult = r.fx();
    u.damage_reduction = r.fx();
    u.cooldown = r.fx();
    u.target = r.u32();
    u.attributes = r.u32();
    u.target_priority = r.i32();
    u.energy = r.fx();
    u.energy_max = r.fx();
    u.energy_regen = r.fx();
    u.supply_provides = r.fx();
    u.supply_uses = r.fx();
    u.resource_left = r.i32();
    u.miners_max = r.i32();
    u.yield_amount = r.i32();
    u.carry_amount = r.i32();
    u.mine_time = r.fx();
    u.alive = r.u8() != 0;
    u.flying = r.u8() != 0;
    u.is_worker = r.u8() != 0;
    u.hold_fire = r.u8() != 0;
    u.detector = r.u8() != 0;
    u.cloaked = r.u8() != 0;
    u.burrowed = r.u8() != 0;
    u.is_gas = r.u8() != 0;
    u.gathers_gas = r.u8() != 0;
    uint32_t no = r.u32();
    for (uint32_t i = 0; i < no && r.ok; ++i) u.orders.push_back(get_order(r));
    if (version >= 3) {
        u.requires_creep = r.u8() != 0;
        u.spawner_proto = r.i32();
        uint32_t nf = r.u32();
        for (uint32_t i = 0; i < nf && r.ok; ++i) {
            const int32_t fx = r.i32();
            const int32_t fy = r.i32();
            u.footprint_offsets.push_back({int16_t(fx), int16_t(fy)});
        }
    }
    if (version >= 5) {
        uint32_t nc = r.u32();
        for (uint32_t i = 0; i < nc && r.ok; ++i) {
            const int32_t cx = r.i32();
            const int32_t cy = r.i32();
            u.creep_check_offsets.push_back({int16_t(cx), int16_t(cy)});
        }
    }
    return u;
}

void put_command(std::vector<uint8_t>& o, const sim::Command& c) {
    put_u8(o, uint8_t(c.kind));
    put_unit(o, c.proto);
    put_fx(o, c.x);
    put_fx(o, c.y);
    put_fx(o, c.build_time);
    put_fx(o, c.arrive);
    put_i32(o, c.mineral_cost);
    put_i32(o, c.gas_cost);
    put_i32(o, c.count);
    put_i32(o, c.addon_kind);
    put_u8(o, uint8_t(c.verb));
    put_str(o, c.research_id);
    put_i32(o, c.player);
}
sim::Command get_command(Reader& r, uint32_t version) {
    sim::Command c;
    c.kind = sim::CommandKind(r.u8());
    c.proto = get_unit(r, version);
    c.x = r.fx();
    c.y = r.fx();
    c.build_time = r.fx();
    c.arrive = r.fx();
    c.mineral_cost = r.i32();
    c.gas_cost = r.i32();
    c.count = r.i32();
    c.addon_kind = r.i32();
    c.verb = sim::BuildVerb(r.u8());
    c.research_id = r.str();
    if (version >= 4) c.player = r.i32();
    return c;
}

void put_session(std::vector<uint8_t>& o, const SessionIdentity& s) {
    put_u32(o, s.protocol);
    put_str(o, s.engine_version);
    put_str(o, s.commit);
    put_u8(o, s.dirty ? 1 : 0);
    put_str(o, s.diff_hash);
    put_str(o, s.install_build);
    put_u64(o, s.data_hash);
    put_u64(o, s.ruleset_hash);
    put_str(o, s.map_id);
    o.insert(o.end(), s.map_sha256.begin(), s.map_sha256.end());
    put_str(o, s.platform);
    put_u32(o, uint32_t(s.slots.size()));
    for (const SessionSlot& sl : s.slots) {
        put_str(o, sl.name);
        put_i32(o, sl.race);
        put_i32(o, sl.team);
        put_i32(o, sl.controller);
    }
    put_i32(o, s.turn_ticks);
    put_u8(o, s.network ? 1 : 0);
    put_u64(o, uint64_t(s.start_time));
    put_i32(o, s.local_slot);
}

SessionIdentity get_session(Reader& r) {
    SessionIdentity s;
    s.protocol = r.u32();
    s.engine_version = r.str();
    s.commit = r.str();
    s.dirty = r.u8() != 0;
    s.diff_hash = r.str();
    s.install_build = r.str();
    s.data_hash = r.u64();
    s.ruleset_hash = r.u64();
    s.map_id = r.str();
    for (uint8_t& b : s.map_sha256) b = r.u8();
    s.platform = r.str();
    const uint32_t n = r.u32();
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        SessionSlot sl;
        sl.name = r.str();
        sl.race = r.i32();
        sl.team = r.i32();
        sl.controller = r.i32();
        s.slots.push_back(sl);
    }
    s.turn_ticks = r.i32();
    s.network = r.u8() != 0;
    s.start_time = int64_t(r.u64());
    s.local_slot = r.i32();
    return s;
}

void put_timed(std::vector<uint8_t>& out, const TimedOrder& t, uint32_t version) {
    put_i32(out, t.tick);
    put_u32(out, t.unit_id);
    put_u8(out, t.queued ? 1 : 0);
    put_u8(out, t.is_stop ? 1 : 0);
    put_u8(out, t.is_command ? 1 : 0);
    put_order(out, t.order);
    if (version >= kOrderLogVersion) {
        put_u8(out, t.order.pay_due ? 1 : 0);
        if (t.order.pay_due) {
            put_fx(out, t.order.pay.energy);
            put_fx(out, t.order.pay.life);
            put_fx(out, t.order.pay.cooldown);
            put_i32(out, t.order.pay.charge);
            put_i32(out, t.order.pay.charge_use);
            put_u8(out, t.order.pay.wait ? 1 : 0);
        }
    }
    if (t.is_command) put_command(out, t.command);
    if (version >= kOrderLogVersionSession) put_i32(out, t.player);
}

TimedOrder get_timed(Reader& r, uint32_t version) {
    TimedOrder t;
    t.tick = r.i32();
    t.unit_id = r.u32();
    t.queued = r.u8() != 0;
    t.is_stop = r.u8() != 0;
    if (version >= 3) t.is_command = r.u8() != 0;
    t.order = get_order(r);
    if (version >= kOrderLogVersion && r.u8() != 0) {
        t.order.pay_due = true;
        t.order.pay.energy = r.fx();
        t.order.pay.life = r.fx();
        t.order.pay.cooldown = r.fx();
        t.order.pay.charge = r.i32();
        t.order.pay.charge_use = r.i32();
        t.order.pay.wait = r.u8() != 0;
    }
    if (t.is_command) t.command = get_command(r, version);
    if (version >= kOrderLogVersionSession) t.player = r.i32();
    return t;
}

}

uint32_t order_log_write_version(const OrderLog& log) {
    static const bool kCostOld = std::getenv("OMC_REPLAY_COST_OLD") != nullptr;
    static const bool kSessionOld = std::getenv("OMC_ORDER_LOG_SESSION_OLD") != nullptr;
    if (!kSessionOld && log.has_session) return kOrderLogVersionSession;
    if (!kCostOld && log.needs_v7_cost()) return kOrderLogVersion;
    if (log.needs_v6_header()) return kOrderLogVersionNoCost;
    return kOrderLogVersionTeamless;
}

void encode_timed_order(const TimedOrder& t, uint32_t version, std::vector<uint8_t>& out) {
    put_timed(out, t, version);
}

bool decode_timed_order(const uint8_t*& p, const uint8_t* end, uint32_t version, TimedOrder& out) {
    Reader r{p, end};
    TimedOrder t = get_timed(r, version);
    if (!r.ok) return false;
    p = r.p;
    out = std::move(t);
    return true;
}

void write_order_log(const OrderLog& log, std::vector<uint8_t>& out) {
    out.insert(out.end(), kOrderLogMagic, kOrderLogMagic + 8);
    const uint32_t version = order_log_write_version(log);
    const bool v6 = version >= kOrderLogVersionNoCost;
    put_u32(out, version);
    put_u64(out, log.seed);
    put_str(out, log.map_id);
    put_u32(out, uint32_t(log.player_races.size()));
    for (int32_t r : log.player_races) put_i32(out, r);
    if (v6) {
        put_u32(out, uint32_t(log.player_teams.size()));
        for (int32_t t : log.player_teams) put_i32(out, t);
        put_u32(out, uint32_t(log.player_controllers.size()));
        for (int32_t c : log.player_controllers) put_i32(out, c);
    }
    if (version >= kOrderLogVersionSession) put_session(out, log.session);
    put_i32(out, log.total_ticks);
    put_u32(out, uint32_t(log.initial_units.size()));
    for (const sim::Unit& u : log.initial_units) put_unit(out, u);
    put_u32(out, uint32_t(log.orders.size()));
    for (const TimedOrder& t : log.orders) put_timed(out, t, version);
}

bool read_order_log(const uint8_t* data, size_t len, OrderLog& out) {
    if (len < 12 || std::memcmp(data, kOrderLogMagic, 8) != 0) return false;
    Reader r{data + 8, data + len};
    uint32_t version = r.u32();
    if (version < 1 || version > kOrderLogVersionSession) return false;
    OrderLog log;
    log.seed = r.u64();
    if (version >= 2) {
        log.map_id = r.str();
        uint32_t nr = r.u32();
        for (uint32_t i = 0; i < nr && r.ok; ++i) log.player_races.push_back(r.i32());
    }
    log.any_start_pair = version >= 6;
    if (version >= 6) {
        uint32_t nt = r.u32();
        for (uint32_t i = 0; i < nt && r.ok; ++i) log.player_teams.push_back(r.i32());
        uint32_t nc = r.u32();
        for (uint32_t i = 0; i < nc && r.ok; ++i) log.player_controllers.push_back(r.i32());
    }
    if (version >= kOrderLogVersionSession) {
        log.has_session = true;
        log.session = get_session(r);
    }
    log.total_ticks = r.i32();
    uint32_t nu = r.u32();
    for (uint32_t i = 0; i < nu && r.ok; ++i) log.initial_units.push_back(get_unit(r, version));
    uint32_t no = r.u32();
    for (uint32_t i = 0; i < no && r.ok; ++i) log.orders.push_back(get_timed(r, version));
    if (!r.ok) return false;
    out = std::move(log);
    return true;
}

bool write_order_log_file(const OrderLog& log, const std::string& path) {
    std::vector<uint8_t> buf;
    write_order_log(log, buf);
    std::ofstream os(omc::platform::u8path(path), std::ios::binary);
    if (!os) return false;
    os.write(reinterpret_cast<const char*>(buf.data()), std::streamsize(buf.size()));
    return bool(os);
}

bool read_order_log_file(const std::string& path, OrderLog& out) {
    std::ifstream is(omc::platform::u8path(path), std::ios::binary);
    if (!is) return false;
    std::vector<uint8_t> buf((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
    return read_order_log(buf.data(), buf.size(), out);
}

}
