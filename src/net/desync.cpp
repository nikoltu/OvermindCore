#include "omc/net/desync.hpp"

#include <charconv>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <system_error>

#include "omc/platform/file.hpp"
#include "omc/sim/ruleset.hpp"

namespace omc::net {

namespace {

void put_u32(std::vector<uint8_t>& o, uint32_t v) {
    for (int i = 0; i < 4; ++i) o.push_back(uint8_t(v >> (8 * i)));
}
void put_u64(std::vector<uint8_t>& o, uint64_t v) {
    for (int i = 0; i < 8; ++i) o.push_back(uint8_t(v >> (8 * i)));
}

struct Reader {
    const std::vector<uint8_t>& b;
    std::size_t at = 0;
    bool ok = true;
    uint32_t u32() {
        if (at + 4 > b.size()) {
            ok = false;
            return 0;
        }
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= uint32_t(b[at + std::size_t(i)]) << (8 * i);
        at += 4;
        return v;
    }
    uint64_t u64() {
        if (at + 8 > b.size()) {
            ok = false;
            return 0;
        }
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) v |= uint64_t(b[at + std::size_t(i)]) << (8 * i);
        at += 8;
        return v;
    }
};

constexpr uint32_t kMaxGroups = 16;
constexpr uint32_t kMaxSlots = 16;
constexpr uint32_t kMaxSections = 6000;

std::string hex64(uint64_t v) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(v));
    return buf;
}

}

std::vector<uint8_t> encode_desync(const DesyncNotice& d) {
    std::vector<uint8_t> o;
    put_u32(o, d.turn);
    put_u32(o, uint32_t(d.groups.size()));
    for (const DesyncGroup& g : d.groups) {
        put_u64(o, g.hash);
        put_u32(o, uint32_t(g.slots.size()));
        for (int32_t s : g.slots) put_u32(o, uint32_t(s));
    }
    put_u32(o, uint32_t(d.minority.size()));
    for (int32_t s : d.minority) put_u32(o, uint32_t(s));
    return o;
}

bool decode_desync(const std::vector<uint8_t>& body, DesyncNotice& out) {
    Reader r{body};
    DesyncNotice d;
    d.turn = r.u32();
    const uint32_t ng = r.u32();
    if (!r.ok || ng > kMaxGroups) return false;
    for (uint32_t i = 0; i < ng; ++i) {
        DesyncGroup g;
        g.hash = r.u64();
        const uint32_t ns = r.u32();
        if (!r.ok || ns > kMaxSlots) return false;
        for (uint32_t k = 0; k < ns; ++k) g.slots.push_back(int32_t(r.u32()));
        d.groups.push_back(std::move(g));
    }
    const uint32_t nm = r.u32();
    if (!r.ok || nm > kMaxSlots) return false;
    for (uint32_t k = 0; k < nm; ++k) d.minority.push_back(int32_t(r.u32()));
    if (!r.ok || r.at != body.size()) return false;
    out = std::move(d);
    return true;
}

std::vector<uint8_t> encode_desync_detail(const DesyncDetail& d) {
    std::vector<uint8_t> o;
    put_u32(o, d.turn);
    put_u32(o, uint32_t(d.slot));
    put_u32(o, uint32_t(d.sections.size()));
    for (const sim::HashMark& m : d.sections) {
        put_u32(o, m.section);
        put_u32(o, m.unit);
        put_u64(o, m.hash);
    }
    return o;
}

bool decode_desync_detail(const std::vector<uint8_t>& body, DesyncDetail& out) {
    Reader r{body};
    DesyncDetail d;
    d.turn = r.u32();
    d.slot = int32_t(r.u32());
    const uint32_t n = r.u32();
    if (!r.ok || n > kMaxSections) return false;
    for (uint32_t i = 0; i < n; ++i) {
        sim::HashMark m;
        m.section = r.u32();
        m.unit = r.u32();
        m.hash = r.u64();
        d.sections.push_back(m);
    }
    if (!r.ok || r.at != body.size()) return false;
    out = std::move(d);
    return true;
}

SectionDiff first_section_difference(const std::vector<sim::HashMark>& a, const std::vector<sim::HashMark>& b) {
    SectionDiff d;
    const std::size_t n = a.size() < b.size() ? a.size() : b.size();
    for (std::size_t i = 0; i < n; ++i) {
        if (a[i].section == b[i].section && a[i].unit == b[i].unit && a[i].hash == b[i].hash) continue;
        d.found = true;
        d.section = a[i].section;
        d.unit = a[i].unit == b[i].unit ? a[i].unit : (a[i].unit < b[i].unit ? a[i].unit : b[i].unit);
        return d;
    }
    if (a.size() != b.size()) {
        d.found = true;
        const sim::HashMark& m = a.size() > n ? a[n] : b[n];
        d.section = m.section;
        d.unit = m.unit;
    }
    return d;
}

const char* hash_section_name(uint32_t section) {
    switch (section) {
    case sim::kHashSectionHeader: return "header";
    case sim::kHashSectionEffects: return "timed effects";
    case sim::kHashSectionScript: return "script state";
    case sim::kHashSectionCarriers: return "carriers and novas";
    case sim::kHashSectionResearch: return "research";
    case sim::kHashSectionUnit: return "unit";
    case sim::kHashSectionPlayers: return "players";
    case sim::kHashSectionProduction: return "production";
    case sim::kHashSectionPersistents: return "persistent effects";
    case sim::kHashSectionShots: return "shots in flight";
    case sim::kHashSectionPendingWork: return "pending work";
    case sim::kHashSectionCreep: return "creep";
    default: return "unknown";
    }
}

std::string dump_unit(const sim::World& w, uint32_t id) {
    std::ostringstream o;
    if (id >= w.units().size()) {
        o << "id " << id << " out of range" << '\n';
        return o.str();
    }
    const sim::Unit& u = w.units()[id];
    o << "id " << u.id << " type " << u.catalog_id << " player " << u.player << " alive " << int(u.alive) << '\n';
    o << "pos " << u.x.raw() << ' ' << u.y.raw() << " hp " << u.hp.raw() << " shields " << u.shields.raw() << " energy "
      << u.energy.raw() << '\n';
    o << "orders " << u.orders.size();
    for (const sim::Order& ord : u.orders)
        o << " [" << int(ord.type) << ' ' << ord.tx.raw() << ' ' << ord.ty.raw() << ' ' << ord.target << ']';
    o << '\n' << "behaviors " << u.behaviors.size();
    for (const sim::BehaviorInstance& b : u.behaviors) o << " [" << b.kind << ' ' << b.timer.raw() << ' ' << int(b.disabled) << ']';
    o << '\n';
    return o.str();
}

DesyncReport build_desync_report(const sim::World& w, const DesyncNotice& notice, int32_t slot, const HashRing* ring,
                                 const std::vector<sim::HashMark>* other_sections, const app::OrderLog* orders) {
    DesyncReport r;
    r.turn = notice.turn;
    r.tick = w.tick();
    r.slot = slot;
    r.local_hash = w.state_hash();
    r.notice = notice;
    r.sections = w.state_hash_sections();
    r.ring = ring;
    r.orders = orders;
    r.ruleset = sim::SimulationRuleset::from_environment().dump();
    if (other_sections) {
        const SectionDiff d = first_section_difference(r.sections, *other_sections);
        if (d.found && d.unit != sim::kNoTarget) r.unit_dumps.emplace_back(d.unit, dump_unit(w, d.unit));
    }
    return r;
}

bool write_desync_report(const std::string& dir, const DesyncReport& r) {
    std::error_code ec;
    const std::filesystem::path root = omc::platform::u8path(dir);
    std::filesystem::create_directories(root, ec);
    if (ec) return false;
    {
        std::ofstream f(root / "summary.txt");
        if (!f) return false;
        f << "turn " << r.turn << "\ntick " << r.tick << "\nslot " << r.slot << "\nlocal_hash " << hex64(r.local_hash) << "\n";
        for (const DesyncGroup& g : r.notice.groups) {
            f << "group " << hex64(g.hash) << " slots";
            for (int32_t s : g.slots) f << ' ' << s;
            f << '\n';
        }
        f << "minority";
        for (int32_t s : r.notice.minority) f << ' ' << s;
        f << '\n';
        if (!f) return false;
    }
    {
        std::ofstream f(root / "sections.txt");
        if (!f) return false;
        for (const sim::HashMark& m : r.sections)
            f << m.section << ' ' << m.unit << ' ' << hex64(m.hash) << ' ' << hash_section_name(m.section) << '\n';
        if (!f) return false;
    }
    {
        std::ofstream f(root / "ring.txt");
        if (!f) return false;
        if (r.ring)
            for (const auto& e : r.ring->entries()) f << e.first << ' ' << hex64(e.second) << '\n';
        if (!f) return false;
    }
    {
        std::ofstream f(root / "units.txt");
        if (!f) return false;
        for (const auto& u : r.unit_dumps) f << "unit " << u.first << '\n' << u.second << '\n';
        if (!f) return false;
    }
    {
        std::ofstream f(root / "ruleset.txt");
        if (!f) return false;
        f << (r.ruleset.empty() ? sim::SimulationRuleset::from_environment().dump() : r.ruleset);
        if (!f) return false;
    }
    if (r.orders && !app::write_order_log_file(*r.orders, (root / "orders.sc2orders").u8string())) return false;
    return true;
}

bool read_section_file(const std::string& path, std::vector<sim::HashMark>& out) {
    std::ifstream f(omc::platform::u8path(path));
    if (!f) return false;
    std::vector<sim::HashMark> marks;
    std::string line;
    while (std::getline(f, line)) {
        std::istringstream in(line);
        sim::HashMark m;
        std::string h;
        if (!(in >> m.section >> m.unit >> h)) continue;
        const char* const end = h.data() + h.size();
        const auto parsed = std::from_chars(h.data(), end, m.hash, 16);
        if (parsed.ec != std::errc() || parsed.ptr != end) continue;
        marks.push_back(m);
    }
    out = std::move(marks);
    return true;
}

}
