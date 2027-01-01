#include "omc/session/replay.hpp"
#include "omc/platform/file.hpp"
#include "omc/sim/ruleset.hpp"
#include "omc/sim/set_down.hpp"
#include "omc/sim/world.hpp"

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <system_error>

namespace omc::app {

void apply_timed_order(sim::World& w, const TimedOrder& t) { execute_timed_order(w, t); }

bool execute_timed_order(sim::World& w, const TimedOrder& t) {
    if (t.is_action || t.is_note()) return false;
    switch (record_kind(t)) {
        case RecordKind::Stop:
            w.stop(t.unit_id);
            return true;
        case RecordKind::Order:
            return w.issue(t.unit_id, t.order, t.queued, t.player_order, t.trigger_order);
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
            if (t.queued) sim::SetDown::rally(w, t.unit_id, sim::kNoTarget, c.x, c.y, true, c.addon_kind);
            else w.set_rally(t.unit_id, c.x, c.y, c.addon_kind);
            return true;
        case sim::CommandKind::RallyClear:
            w.clear_rally(t.unit_id);
            return true;
        case sim::CommandKind::Research:
            if (w.has_upgrade(c.player, c.research_id) || w.research_pending(c.player, c.research_id)) return true;
            if (c.mineral_cost != 0 || c.gas_cost != 0) {
                sim::Player& bank = w.player(c.player);
                bank.minerals -= c.mineral_cost;
                bank.gas -= c.gas_cost;
            }
            w.begin_research(c.player, c.research_id, c.build_time, c.producer, c.mineral_cost, c.gas_cost);
            return true;
    }
    return false;
}

ReplayTrace replay(const OrderLog& log, const std::function<void(sim::World&)>& prepare) {
    sim::World w(log.seed);
    static const bool kPrepareOld = std::getenv("OMC_REPLAY_PREPARE_OLD") != nullptr;
    if (prepare && !kPrepareOld) prepare(w);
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
    if ((kind & 0x7FFFFFFFu) > uint32_t(sim::OrderType::Deferred)) r.ok = false;
    o.type = sim::OrderType(r.ok ? kind & 0x7FFFFFFFu : 0u);
    o.lone = (kind & 0x80000000u) != 0;
    o.tx = r.fx();
    o.ty = r.fx();
    o.target = r.u32();
    o.ability = r.u32();
    o.px = r.fx();
    o.py = r.fx();
    return o;
}

uint8_t order_extras(const sim::Order& r) {
    return uint8_t((r.exact_arrival ? 1u : 0u) | (r.on_point ? 2u : 0u) | (r.contact ? 4u : 0u) | (r.walk_in ? 8u : 0u) |
                   (r.evict ? 16u : 0u) | (r.approach_braked ? 32u : 0u) |
                   (r.phase != 0 || r.phase_left.raw() != 0 ? 64u : 0u));
}
void put_order_extras(std::vector<uint8_t>& o, const sim::Order& r) {
    const uint8_t bits = order_extras(r);
    put_u8(o, bits);
    if (bits & 64u) {
        put_u8(o, r.phase);
        put_fx(o, r.phase_left);
    }
}
void get_order_extras(Reader& r, sim::Order& o) {
    const uint8_t bits = r.u8();
    if (bits & 128u) r.ok = false;
    o.exact_arrival = (bits & 1u) != 0;
    o.on_point = (bits & 2u) != 0;
    o.contact = (bits & 4u) != 0;
    o.walk_in = (bits & 8u) != 0;
    o.evict = (bits & 16u) != 0;
    o.approach_braked = (bits & 32u) != 0;
    if (bits & 64u) {
        o.phase = r.u8();
        o.phase_left = r.fx();
    }
}

void put_action(std::vector<uint8_t>& o, const ClientAction& a) {
    put_u8(o, uint8_t(a.kind));
    put_u32(o, uint32_t(a.units.size()));
    for (const uint32_t id : a.units) put_u32(o, id);
    put_str(o, a.abil);
    put_str(o, a.arg);
    put_u32(o, a.target);
    put_u32(o, a.lead);
    put_fx(o, a.x);
    put_fx(o, a.y);
    put_i32(o, a.page);
    put_u8(o, a.flags);
}
ClientAction get_action(Reader& r) {
    ClientAction a;
    const uint8_t kind = r.u8();
    if (kind > kActionKindLast) r.ok = false;
    a.kind = ActionKind(kind);
    const uint32_t n = r.u32();
    for (uint32_t i = 0; i < n && r.ok; ++i) a.units.push_back(r.u32());
    a.abil = r.str();
    a.arg = r.str();
    a.target = r.u32();
    a.lead = r.u32();
    a.x = r.fx();
    a.y = r.fx();
    a.page = r.i32();
    a.flags = r.u8();
    return a;
}

void put_note(std::vector<uint8_t>& o, const ReplayNote& n) {
    put_u8(o, uint8_t(n.kind));
    put_u32(o, n.unit);
    put_u32(o, n.target);
    put_u32(o, n.depot);
    put_u8(o, n.gas ? 1 : 0);
    put_i32(o, n.minerals);
    put_i32(o, n.vespene);
    put_fx(o, n.x);
    put_fx(o, n.y);
    put_str(o, n.unit_type);
    put_str(o, n.abil);
}
ReplayNote get_note(Reader& r) {
    ReplayNote n;
    const uint8_t kind = r.u8();
    if (kind == 0 || kind > kNoteKindLast) r.ok = false;
    n.kind = NoteKind(kind);
    n.unit = r.u32();
    n.target = r.u32();
    n.depot = r.u32();
    n.gas = r.u8() != 0;
    n.minerals = r.i32();
    n.vespene = r.i32();
    n.x = r.fx();
    n.y = r.fx();
    n.unit_type = r.str();
    n.abil = r.str();
    return n;
}

void put_unit(std::vector<uint8_t>& o, const sim::Unit& u, uint32_t version) {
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
    if (version >= kOrderLogVersionExact) {
        put_u32(o, u.upgrades_folded);
        put_u32(o, u.gather_target);
        put_u32(o, u.home_depot);
        for (const sim::Order& r : u.orders) put_order_extras(o, r);
    }
}
void read_unit(Reader& r, uint32_t version, sim::Unit& u) {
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
    if (version >= kOrderLogVersionExact) {
        u.upgrades_folded = r.u32();
        u.gather_target = r.u32();
        u.home_depot = r.u32();
        for (sim::Order& q : u.orders) get_order_extras(r, q);
    }
}
sim::Unit get_unit(Reader& r, uint32_t version) {
    sim::Unit u;
    read_unit(r, version, u);
    return u;
}

void put_command(std::vector<uint8_t>& o, const sim::Command& c, uint32_t version) {
    put_u8(o, uint8_t(c.kind));
    put_unit(o, c.proto, version);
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
    if (version >= kOrderLogVersionExact) put_u32(o, c.producer);
}
sim::Command get_command(Reader& r, uint32_t version) {
    sim::Command c;
    const uint8_t kind = r.u8();
    if (kind > uint8_t(sim::CommandKind::Research)) r.ok = false;
    c.kind = sim::CommandKind(kind);
    c.proto = get_unit(r, version);
    c.x = r.fx();
    c.y = r.fx();
    c.build_time = r.fx();
    c.arrive = r.fx();
    c.mineral_cost = r.i32();
    c.gas_cost = r.i32();
    c.count = r.i32();
    c.addon_kind = r.i32();
    const uint8_t verb = r.u8();
    if (verb > uint8_t(sim::BuildVerb::Morph)) r.ok = false;
    c.verb = sim::BuildVerb(verb);
    c.research_id = r.str();
    if (version >= 4) c.player = r.i32();
    if (version >= kOrderLogVersionExact) c.producer = r.u32();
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

void put_ids(std::vector<uint8_t>& o, const std::vector<uint32_t>& ids) {
    put_u32(o, uint32_t(ids.size()));
    for (uint32_t id : ids) put_u32(o, id);
}

std::vector<uint32_t> get_ids(Reader& r) {
    std::vector<uint32_t> ids;
    const uint32_t n = r.u32();
    for (uint32_t i = 0; i < n && r.ok; ++i) ids.push_back(r.u32());
    return ids;
}

void put_mission(std::vector<uint8_t>& o, const MissionRecord& m) {
    put_str(o, m.campaign);
    put_str(o, m.mission);
    put_u8(o, m.campaign_active ? 1 : 0);
    put_i32(o, m.difficulty);
    put_u32(o, uint32_t(m.banks.size()));
    for (const auto& [file, text] : m.banks) {
        put_str(o, file);
        put_str(o, text);
    }
    put_u32(o, uint32_t(m.samples.size()));
    for (const MissionSample& s : m.samples) {
        put_i32(o, s.tick);
        put_i32(o, s.speed);
        put_ids(o, s.selection);
    }
    put_u32(o, m.unit_count);
    put_u8(o, m.has_script_hash ? 1 : 0);
    put_u64(o, m.script_hash);
    put_i32(o, m.speed);
    put_ids(o, m.selection);
    put_fx(o, m.view_x);
    put_fx(o, m.view_y);
}

MissionRecord get_mission(Reader& r) {
    MissionRecord m;
    m.campaign = r.str();
    m.mission = r.str();
    m.campaign_active = r.u8() != 0;
    m.difficulty = r.i32();
    const uint32_t banks = r.u32();
    for (uint32_t i = 0; i < banks && r.ok; ++i) {
        std::string file = r.str();
        m.banks.emplace_back(std::move(file), r.str());
    }
    const uint32_t samples = r.u32();
    for (uint32_t i = 0; i < samples && r.ok; ++i) {
        MissionSample s;
        s.tick = r.i32();
        s.speed = r.i32();
        s.selection = get_ids(r);
        if (!m.samples.empty() && s.tick < m.samples.back().tick) r.ok = false;
        m.samples.push_back(std::move(s));
    }
    m.unit_count = r.u32();
    m.has_script_hash = r.u8() != 0;
    m.script_hash = r.u64();
    m.speed = r.i32();
    m.selection = get_ids(r);
    m.view_x = r.fx();
    m.view_y = r.fx();
    return m;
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
    if (t.is_command) put_command(out, t.command, version);
    if (version >= kOrderLogVersionSession) put_i32(out, t.player);
    if (version >= kOrderLogVersionExact) {
        put_u8(out, uint8_t(t.phase));
        put_u8(out, uint8_t((t.player_order ? 1u : 0u) | (t.trigger_order ? 2u : 0u) |
                            (t.scripted ? 4u : 0u)));
        put_order_extras(out, t.order);
        put_str(out, t.cast_abil);
        put_u8(out, t.is_action ? 1 : t.is_note() ? 2 : 0);
        if (t.is_action) put_action(out, t.action);
        else if (t.is_note()) put_note(out, t.note);
    }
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
    if (version >= kOrderLogVersionExact) {
        const uint8_t phase = r.u8();
        if (phase > kReplayPhaseLast) r.ok = false;
        t.phase = ReplayPhase(phase);
        const uint8_t issuer = r.u8();
        if (issuer > 7) r.ok = false;
        t.player_order = (issuer & 1u) != 0;
        t.trigger_order = (issuer & 2u) != 0;
        t.scripted = (issuer & 4u) != 0;
        get_order_extras(r, t.order);
        t.cast_abil = r.str();
        const uint8_t body = r.u8();
        if (body > 2) r.ok = false;
        t.is_action = body == 1;
        if (body == 1) t.action = get_action(r);
        if (body == 2) t.note = get_note(r);
    }
    return t;
}

}

void overlay_recorded_unit(const sim::Unit& recorded, sim::Unit& base) {
    std::vector<uint8_t> buf;
    put_unit(buf, recorded, kOrderLogVersionExact);
    base.orders.clear();
    base.footprint_offsets.clear();
    base.creep_check_offsets.clear();
    Reader r{buf.data(), buf.data() + buf.size()};
    read_unit(r, kOrderLogVersionExact, base);
}

bool recorded_unit_equal(const sim::Unit& a, const sim::Unit& b) {
    std::vector<uint8_t> x, y;
    put_unit(x, a, kOrderLogVersionExact);
    put_unit(y, b, kOrderLogVersionExact);
    return x == y;
}

uint64_t order_log_checksum(const uint8_t* p, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

namespace {

constexpr uint8_t kPartMission = 1;
constexpr uint8_t kPartColours = 2;
constexpr uint8_t kPartRevision = 4;
constexpr uint8_t kPartScriptSpeed = 8;
constexpr uint8_t kPartSpeeds = 16;
constexpr uint8_t kPartScriptRun = 32;
constexpr uint8_t kPartPlayers = 64;
constexpr uint8_t kPartMissionMore = 128;
constexpr uint32_t kMoreRoomRules = 1;
constexpr uint32_t kMoreAttach = 2;
constexpr uint32_t kMorePage = 4;
constexpr uint32_t kMoreKnown = kMoreRoomRules | kMoreAttach | kMorePage;
constexpr uint8_t kPartsKnown = kPartMissionMore | kPartPlayers | kPartScriptRun | kPartMission | kPartColours | kPartRevision | kPartScriptSpeed | kPartSpeeds;
constexpr int32_t kSpeedLast = 4;

bool revision_old() {
    static const bool old = std::getenv("OMC_REPLAY_REVISION_OLD") != nullptr;
    return old;
}

uint32_t more_of(const MissionRecord& m) { return (m.room_rules ? kMoreRoomRules : 0) | (m.attach_answers.empty() ? 0 : kMoreAttach) | (m.page ? kMorePage : 0); }

uint8_t parts_of(const OrderLog& log) {
    uint8_t parts = 0;
    if (log.has_mission) parts |= kPartMission;
    if (log.has_mission && log.mission.script_speed) parts |= kPartScriptSpeed;
    if (log.has_mission && log.mission.script_version > script::kFirstRunVersion) parts |= kPartScriptRun;
    if (log.has_mission && more_of(log.mission)) parts |= kPartMissionMore;
    if (log.has_colours()) parts |= kPartColours;
    if (!log.speeds.empty()) parts |= kPartSpeeds;
    if (log.recorder_seat >= 0 || !log.player_names.empty()) parts |= kPartPlayers;
    if (log.sim_revision != 0 && !revision_old()) parts |= kPartRevision;
    return parts;
}

}

uint32_t order_log_write_version(const OrderLog& log) {
    static const bool kCostOld = std::getenv("OMC_REPLAY_COST_OLD") != nullptr;
    static const bool kSessionOld = std::getenv("OMC_ORDER_LOG_SESSION_OLD") != nullptr;
    if (parts_of(log) & ~kPartMission) return kOrderLogVersionParts;
    if (log.has_mission) return kOrderLogVersionMission;
    if (log.needs_v9_exact()) return kOrderLogVersionExact;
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
    const size_t begin = out.size();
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
    if (version >= kOrderLogVersionExact) {
        put_u8(out, log.any_start_pair || log.needs_v6_header() ? 1 : 0);
        put_u8(out, log.has_session ? 1 : 0);
        put_i32(out, log.exact_from);
        put_u8(out, log.has_difficulty ? 1 : 0);
        put_i32(out, log.ai_difficulty);
        put_u32(out, uint32_t(log.slot_difficulty.size()));
        for (int32_t d : log.slot_difficulty) put_i32(out, d);
        put_u8(out, log.has_state_hash ? 1 : 0);
        put_u64(out, log.state_hash);
    }
    if (version >= kOrderLogVersionExact ? log.has_session : version >= kOrderLogVersionSession)
        put_session(out, log.session);
    if (version >= kOrderLogVersionParts) {
        const uint8_t parts = parts_of(log);
        put_u8(out, parts);
        if (parts & kPartColours) {
            put_u32(out, uint32_t(log.player_colours.size()));
            for (int32_t colour : log.player_colours) put_i32(out, colour);
        }
        if (parts & kPartRevision) put_u32(out, log.sim_revision);
        if (parts & kPartSpeeds) {
            put_u32(out, uint32_t(log.speeds.size()));
            for (const SpeedChange& s : log.speeds) {
                put_i32(out, s.tick);
                put_u8(out, uint8_t(s.speed));
            }
        }
        if (parts & kPartScriptRun) put_u32(out, log.mission.script_version);
        if (parts & kPartPlayers) {
            put_i32(out, log.recorder_seat);
            put_u32(out, uint32_t(log.player_names.size()));
            for (const std::string& name : log.player_names) put_str(out, name);
        }
    }
    if (version >= kOrderLogVersionMission && log.has_mission) put_mission(out, log.mission);
    if (version >= kOrderLogVersionParts && (parts_of(log) & kPartMissionMore)) {
        put_u32(out, more_of(log.mission));
        if (!log.mission.attach_answers.empty()) put_u32(out, uint32_t(log.mission.attach_answers.size()));
        for (const AttachAnswer& a : log.mission.attach_answers) {
            put_u32(out, a.unit);
            put_u8(out, a.found ? 1 : 0);
            put_fx(out, a.x);
            put_fx(out, a.y);
            put_fx(out, a.z);
        }
        if (const auto& p = log.mission.page) {
            for (const std::string* s : {&p->image, &p->title, &p->subtitle, &p->summary, &p->text, &p->help}) put_str(out, *s);
            for (const int32_t v : {p->scale, p->anchor, p->x, p->y, p->w, p->h}) put_i32(out, v);
        }
    }
    put_i32(out, log.total_ticks);
    put_u32(out, uint32_t(log.initial_units.size()));
    for (const sim::Unit& u : log.initial_units) put_unit(out, u, version);
    put_u32(out, uint32_t(log.orders.size()));
    for (const TimedOrder& t : log.orders) put_timed(out, t, version);
    if (version >= kOrderLogVersionExact) put_u64(out, order_log_checksum(out.data() + begin, out.size() - begin));
    if (version >= kOrderLogVersionExact && log.state) out.insert(out.end(), log.state->begin(), log.state->end());
}

const char* log_read_text(LogRead r) {
    switch (r) {
        case LogRead::Ok: return "";
        case LogRead::CannotOpen: return "The file cannot be opened.";
        case LogRead::NotALog: return "The file is not a recording.";
        case LogRead::NewerVersion: return "The file was made by a newer version.";
        case LogRead::Damaged: break;
    }
    return "The file is damaged.";
}

uint32_t replay_rules_revision(const OrderLog& log) {
    return revision_old() ? sim::kSimulationRevision : std::min(log.sim_revision, sim::kSimulationRevision);
}

const char* replay_revision_warning(const OrderLog& log) {
    if (revision_old() || log.sim_revision == sim::kSimulationRevision) return nullptr;
    return "This replay was recorded by another version of the engine and may play differently.";
}

namespace {

LogRead read_head(Reader& r, uint32_t version, OrderLog& log) {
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
    bool session = version >= kOrderLogVersionSession;
    if (version >= kOrderLogVersionExact) {
        log.any_start_pair = r.u8() != 0;
        session = r.u8() != 0;
        log.exact_from = r.i32();
        log.has_difficulty = r.u8() != 0;
        log.ai_difficulty = r.i32();
        const uint32_t nd = r.u32();
        for (uint32_t i = 0; i < nd && r.ok; ++i) log.slot_difficulty.push_back(r.i32());
        log.has_state_hash = r.u8() != 0;
        log.state_hash = r.u64();
    }
    if (session) {
        log.has_session = true;
        log.session = get_session(r);
    }
    uint8_t parts = version == kOrderLogVersionMission ? kPartMission : 0;
    uint32_t script_run = script::kFirstRunVersion;
    if (version >= kOrderLogVersionParts) {
        parts = r.u8();
        if ((parts & ~kPartsKnown) || (!(parts & kPartMission) && (parts & (kPartScriptSpeed | kPartScriptRun | kPartMissionMore)))) return LogRead::Damaged;
        const uint32_t n = parts & kPartColours ? r.u32() : 0;
        for (uint32_t i = 0; i < n && r.ok; ++i) {
            log.player_colours.push_back(r.i32());
            if (i >= kMaxLogPlayer || log.player_colours.back() < -1 || log.player_colours.back() >= kMaxLogPlayer) return LogRead::Damaged;
        }
        if (parts & kPartRevision) log.sim_revision = r.u32();
        const uint32_t changes = parts & kPartSpeeds ? r.u32() : 0;
        for (uint32_t i = 0; i < changes && r.ok; ++i) {
            SpeedChange s;
            s.tick = r.i32();
            s.speed = r.u8();
            if (s.tick < (log.speeds.empty() ? 0 : log.speeds.back().tick) || s.speed > kSpeedLast) r.ok = false;
            else log.speeds.push_back(s);
        }
        if (parts & kPartScriptRun) {
            script_run = r.u32();
            if (r.ok && script_run > script::kRunVersion) return LogRead::NewerVersion;
            if (script_run <= script::kFirstRunVersion) return LogRead::Damaged;
        }
        if (parts & kPartPlayers) {
            log.recorder_seat = r.i32();
            const uint32_t names = r.u32();
            if (log.recorder_seat < -1 || log.recorder_seat >= kMaxLogPlayer || names > uint32_t(kMaxLogPlayer)) return LogRead::Damaged;
            for (uint32_t i = 0; i < names && r.ok; ++i) log.player_names.push_back(r.str());
        }
    }
    if (parts & kPartMission) {
        log.has_mission = true;
        log.mission = get_mission(r);
        if (parts & kPartScriptRun) log.mission.script_version = script_run;
        log.mission.script_speed = (parts & kPartScriptSpeed) != 0;
        if (parts & kPartMissionMore) {
            const uint32_t more = r.u32();
            if (r.ok && (more & ~kMoreKnown)) return LogRead::NewerVersion;
            log.mission.room_rules = (more & kMoreRoomRules) != 0;
            const uint32_t answers = more & kMoreAttach ? r.u32() : 0;
            for (uint32_t i = 0; i < answers && r.ok; ++i) {
                AttachAnswer a;
                a.unit = r.u32();
                a.found = r.u8() != 0;
                a.x = r.fx();
                a.y = r.fx();
                a.z = r.fx();
                log.mission.attach_answers.push_back(a);
            }
            if (more & kMorePage) {
                LoadingNote& p = log.mission.page.emplace();
                for (std::string* s : {&p.image, &p.title, &p.subtitle, &p.summary, &p.text, &p.help}) *s = r.str();
                for (int32_t* v : {&p.scale, &p.anchor, &p.x, &p.y, &p.w, &p.h}) *v = r.i32();
            }
        }
    }
    log.total_ticks = r.i32();
    return LogRead::Ok;
}

}

LogRead check_order_log(const uint8_t* data, size_t len, OrderLog& out) {
    if (len < 12 || std::memcmp(data, kOrderLogMagic, 8) != 0) return LogRead::NotALog;
    Reader r{data + 8, data + len};
    uint32_t version = r.u32();
    if (version > kOrderLogVersionParts) return LogRead::NewerVersion;
    if (version < 1) return LogRead::Damaged;
    bool whole = true;
    if (version >= kOrderLogVersionExact) {
        if (len < 20) return LogRead::Damaged;
        Reader tail{data + len - 8, data + len};
        whole = tail.u64() == order_log_checksum(data, len - 8);
        if (whole) r.end -= 8;
    }
    OrderLog log;
    if (const LogRead head = read_head(r, version, log); head != LogRead::Ok) return whole ? head : LogRead::Damaged;
    uint32_t nu = r.u32();
    for (uint32_t i = 0; i < nu && r.ok; ++i) log.initial_units.push_back(get_unit(r, version));
    uint32_t no = r.u32();
    for (uint32_t i = 0; i < no && r.ok; ++i) log.orders.push_back(get_timed(r, version));
    if (!r.ok || log.total_ticks < 0) return LogRead::Damaged;
    for (const TimedOrder& t : log.orders)
        if (t.player >= kMaxLogPlayer || t.command.player >= kMaxLogPlayer) return LogRead::Damaged;
    if (!whole) {
        const size_t at = size_t(r.p - data);
        if (r.u64() != order_log_checksum(data, at) || !r.ok) return LogRead::Damaged;
        log.state = std::make_shared<const std::vector<uint8_t>>(r.p, r.end);
        r.p = r.end;
    }
    if (version >= kOrderLogVersionExact) {
        if (r.p != r.end || log.exact_from < -1) return LogRead::Damaged;
        int last = 0;
        for (const TimedOrder& t : log.orders) {
            if (t.tick < last || t.tick > log.total_ticks) return LogRead::Damaged;
            last = t.tick;
        }
    }
    out = std::move(log);
    return LogRead::Ok;
}

bool read_order_log(const uint8_t* data, size_t len, OrderLog& out) { return check_order_log(data, len, out) == LogRead::Ok; }

bool write_order_log_file(const OrderLog& log, const std::string& path) {
    std::vector<uint8_t> buf;
    write_order_log(log, buf);
    static const bool unflushed = std::getenv("OMC_SAVE_FLUSH_OLD") != nullptr;
    if (!unflushed) return platform::replace_file(omc::platform::u8path(path), std::string(buf.begin(), buf.end()));
    const std::filesystem::path target = omc::platform::u8path(path), part = omc::platform::u8path(path + ".tmp");
    std::error_code ec;
    bool ok = false;
    {
        std::ofstream os(part, std::ios::binary | std::ios::trunc);
        if (!os) return false;
        os.write(reinterpret_cast<const char*>(buf.data()), std::streamsize(buf.size()));
        os.flush();
        ok = os.good();
        os.close();
        ok = ok && !os.fail();
    }
    if (ok) {
        std::filesystem::rename(part, target, ec);
        ok = !ec;
    }
    if (!ok) std::filesystem::remove(part, ec);
    return ok;
}

LogRead check_order_log_file(const std::string& path, OrderLog& out) {
    std::ifstream is(omc::platform::u8path(path), std::ios::binary);
    if (!is) return LogRead::CannotOpen;
    std::vector<uint8_t> buf((std::istreambuf_iterator<char>(is)), std::istreambuf_iterator<char>());
    return check_order_log(buf.data(), buf.size(), out);
}

LogRead check_order_log_head_file(const std::string& path, OrderLog& out) {
    if (std::getenv("OMC_RECORDINGS_HEAD_OLD")) return check_order_log_file(path, out);
    std::ifstream is(omc::platform::u8path(path), std::ios::binary);
    if (!is) return LogRead::CannotOpen;
    std::vector<uint8_t> buf;
    for (size_t want = 16384;; want *= 4) {
        const size_t had = buf.size();
        buf.resize(want);
        is.read(reinterpret_cast<char*>(buf.data() + had), std::streamsize(want - had));
        buf.resize(had + size_t(is.gcount()));
        if (buf.size() < 12 || std::memcmp(buf.data(), kOrderLogMagic, 8) != 0) return LogRead::NotALog;
        Reader r{buf.data() + 8, buf.data() + buf.size()};
        const uint32_t version = r.u32();
        if (version > kOrderLogVersionParts) return LogRead::NewerVersion;
        OrderLog log;
        const LogRead head = version < 1 ? LogRead::Damaged : read_head(r, version, log);
        if (head != LogRead::Ok) return head;
        if (r.ok) {
            if (log.total_ticks < 0) return LogRead::Damaged;
            out = std::move(log);
            return LogRead::Ok;
        }
        if (buf.size() < want) return LogRead::Damaged;
    }
}

bool read_order_log_file(const std::string& path, OrderLog& out) { return check_order_log_file(path, out) == LogRead::Ok; }

}
