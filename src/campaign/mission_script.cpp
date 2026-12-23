#include "omc/campaign/mission_script.hpp"
#include "omc/platform/file.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <functional>
#include <memory>
#include <set>

#include "omc/app/map_world.hpp"
#include "omc/casc/storage.hpp"
#include "omc/data/catalog.hpp"
#include "omc/core/xml.hpp"
#include "omc/formats/map_info.hpp"
#include "omc/formats/document_header.hpp"

namespace omc::campaign {

using script::NativeCall;
using script::Value;

namespace {

bool env_flag(const char* name) {
    const char* e = std::getenv(name);
    return e && *e && *e != '0';
}

constexpr const char* kSpeakerSourceType = "transmissionsource";
constexpr double kPi = 3.14159265358979323846;
constexpr int kPlayerAny = 16;
constexpr int kCountAlive = 1;
constexpr int kCountDead = 2;

std::string trim_slash(std::string p) {
    while (!p.empty() && (p.back() == '/' || p.back() == '\\')) p.pop_back();
    return p;
}

bool read_text(const casc::Storage& store, const std::string& name, std::string& out) {
    try {
        std::vector<std::uint8_t> b = store.read_by_name(name);
        out.assign(b.begin(), b.end());
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

}

std::vector<std::string> mission_script_roots(const casc::Storage& store, const std::string& map_prefix) {
    std::vector<std::string> deps;
    std::set<std::string> seen;
    std::function<void(const std::string&)> visit = [&](const std::string& d) {
        const std::string key = formats::normalize_dependency_path(d);
        if (key.empty() || !seen.insert(key).second) return;
        try {
            for (const std::string& inner :
                 formats::parse_document_dependencies(store.read_by_name(key + "/DocumentHeader")))
                visit(inner);
        } catch (const std::exception&) {
        }
        deps.push_back(key + "/base.sc2data");
    };
    try {
        for (const std::string& d :
             formats::parse_document_dependencies(store.read_by_name(trim_slash(map_prefix) + "/DocumentHeader")))
            visit(d);
    } catch (const std::exception&) {
    }
    std::vector<std::string> roots;
    roots.push_back(trim_slash(map_prefix));
    for (auto it = deps.rbegin(); it != deps.rend(); ++it) roots.push_back(*it);
    const std::string core = "mods/core.sc2mod/base.sc2data";
    if (std::find(roots.begin(), roots.end(), core) == roots.end()) roots.push_back(core);
    return roots;
}

std::unordered_map<std::string, std::string> parse_trigger_strings(const std::vector<std::uint8_t>& txt) {
    std::unordered_map<std::string, std::string> out;
    std::string line;
    auto flush = [&]() {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::size_t eq = line.find('=');
        if (eq != std::string::npos && eq > 0) out[line.substr(0, eq)] = line.substr(eq + 1);
        line.clear();
    };
    std::size_t i = 0;
    if (txt.size() >= 3 && txt[0] == 0xEF && txt[1] == 0xBB && txt[2] == 0xBF) i = 3;
    for (; i < txt.size(); ++i) {
        if (txt[i] == '\n') flush();
        else line.push_back(char(txt[i]));
    }
    flush();
    return out;
}

MissionScriptLoad load_mission_script(const casc::Storage& store, const std::string& map_prefix) {
    MissionScriptLoad out;
    out.roots = mission_script_roots(store, map_prefix);
    const std::string map_root = trim_slash(map_prefix);
    const std::vector<std::string>& roots = out.roots;
    script::SourceReader reader = [&](const std::string& inc, std::string& resolved, std::string& text) {
        if (inc == "MapScript.galaxy") {
            resolved = map_root + "/MapScript.galaxy";
            return read_text(store, resolved, text);
        }
        for (const std::string& r : roots) {
            resolved = r + "/" + inc;
            if (read_text(store, resolved, text)) return true;
        }
        return false;
    };
    out.bundle = script::load_bundle("MapScript.galaxy", reader);
    if (out.bundle.errors.empty()) out.compiled = script::compile(out.bundle.ordered());
    for (const std::string& r : roots) {
        std::string base = r;
        const std::size_t sl = base.rfind('/');
        if (sl != std::string::npos && base.compare(sl, std::string::npos, "/base.sc2data") == 0) base.resize(sl);
        for (const char* file : {"/enus.sc2data/LocalizedData/GameStrings.txt",
                                 "/enus.sc2data/LocalizedData/TriggerStrings.txt"}) {
            try {
                auto m = parse_trigger_strings(store.read_by_name(base + file));
                if (std::string(file).find("GameStrings") != std::string::npos) out.game_strings += m.size();
                for (auto& [k, v] : m) out.trigger_strings.emplace(k, v);
            } catch (const std::exception&) {
            }
        }
    }
    try {
        out.player_control = formats::parse_map_info(store.read_by_name(map_root + "/MapInfo")).player_control;
    } catch (const std::exception&) {
    }
    out.conversations = std::make_shared<ConversationStates>();
    std::vector<std::string> asset_roots;
    for (const std::string& r : roots) {
        std::string base = r;
        const std::size_t sl = base.rfind('/');
        if (sl != std::string::npos && base.compare(sl, std::string::npos, "/base.sc2data") == 0) base.resize(sl);
        asset_roots.push_back(base);
    }
    out.sounds = std::make_shared<SoundLengths>(store, asset_roots);
    for (auto it = roots.rbegin(); it != roots.rend(); ++it) {
        const std::string data = *it == map_root ? map_root + "/base.sc2data" : *it;
        try {
            out.conversations->add_catalog_xml(store.read_by_name(data + "/GameData/ConversationStateData.xml"));
        } catch (const std::exception&) {
        }
        try {
            out.sounds->add_catalog_xml(store.read_by_name(data + "/GameData/SoundData.xml"));
        } catch (const std::exception&) {
        }
    }
    try {
        out.regions = formats::parse_regions(store.read_by_name(map_root + "/Regions"));
    } catch (const std::exception&) {
    }
    return out;
}

void MissionScript::attach(const MissionScriptLoad& ld) {
    set_conversations(ld.conversations);
    map_from_install_ = ld.from_install;
    player_control_ = ld.player_control;
    const char* old = std::getenv("OMC_SOUND_LENGTH_OLD");
    sounds_ = ld.sounds;
    if (ld.sounds && !(old && *old && *old != '0')) {
        std::shared_ptr<SoundLengths> s = ld.sounds;
        set_sound_length([s](const std::string& sound, int index) { return s->seconds(sound, index); });
    }
}

MissionScript::MissionScript(std::shared_ptr<const script::Program> program, sim::World& world,
                             const formats::PlacedObjects& objects, std::vector<formats::MapRegion> regions,
                             std::unordered_map<std::string, std::string> strings, std::uint64_t seed)
    : rt_(std::move(program), seed), world_(world) {
    types_.resize(world_.units().size());
    std::uint32_t wid = 0;
    for (const formats::PlacedUnit& pu : objects.units) {
        if (!app::placed_unit_spawns(pu)) {
            ++placed_not_created_;
            continue;
        }
        if (wid >= world_.units().size()) break;
        placed_to_world_[pu.id] = wid;
        types_[wid] = pu.unit_type;
        if (pu.hidden) hidden_.insert(unit_handle(wid));
        ++wid;
    }
    for (const formats::PlacedCamera& c : objects.cameras) cameras_[c.id] = c;
    for (const formats::PlacedDoodad& d : objects.doodads) {
        doodads_[d.id] = d.type;
        doodad_pos_[d.id] = {d.x, d.y};
    }
    for (const formats::PlacedPoint& p : objects.points) {
        script::PointObj po;
        po.x = p.x;
        po.y = p.y;
        po.height = p.z;
        po.facing = p.rotation * 180.0 / kPi;
        points_[p.id] = po;
    }
    for (formats::MapRegion& r : regions) regions_[r.id] = std::move(r);
    if (!env_flag("OMC_SCRIPT_UNIT_EVENTS_OLD")) world_.set_event_tap(true);
    alive_.resize(world_.units().size());
    for (std::size_t i = 0; i < world_.units().size(); ++i) alive_[i] = world_.units()[i].alive ? 1 : 0;
    register_mission_objects(rt_.vm().object_types());
    rt_.set_external_strings(std::move(strings));
    rt_.set_point_lookup([this](int id, script::PointObj& out) {
        auto it = points_.find(id);
        if (it == points_.end()) return false;
        out = it->second;
        return true;
    });
    bind();
}

std::int64_t MissionScript::handle_for_placed(int placed_id) const {
    auto it = placed_to_world_.find(placed_id);
    return it == placed_to_world_.end() ? 0 : unit_handle(it->second);
}

const std::string& MissionScript::unit_type(std::int64_t handle) const {
    static const std::string kNone;
    if (handle <= 0 || std::size_t(handle - 1) >= types_.size()) return kNone;
    return types_[std::size_t(handle - 1)];
}

sim::Unit* MissionScript::unit(std::int64_t handle) {
    if (handle <= 0 || std::size_t(handle - 1) >= world_.units().size()) return nullptr;
    return &world_.unit(std::uint32_t(handle - 1));
}

std::int64_t MissionScript::new_group(std::vector<std::int64_t> units) {
    auto g = std::make_unique<script::UnitGroupObj>();
    g->units = std::move(units);
    return rt_.vm().add_object(std::move(g));
}

std::vector<MissionScript::GroupLoop>& MissionScript::thread_loops(const script::Thread& t) {
    std::vector<GroupLoop>& v = loops_[t.id];
    while (!v.empty()) {
        const GroupLoop& l = v.back();
        if (l.depth <= t.frames.size() && (l.depth == 0 || t.frames[l.depth - 1].fn == l.fn)) break;
        v.pop_back();
    }
    return v;
}

void MissionScript::note_unsupported(const std::string& what) {
    if (unsupported_.insert(what).second) rt_.log("unsupported", what);
}

bool MissionScript::start() {
    const StepGuard guard(in_step_);
    convert_placed_burrowed();
    enable_placed_larvae();
    const bool ok = rt_.start("InitMap");
    scan_deaths();
    scan_regions();
    return ok;
}

void MissionScript::scan_deaths() {
    const std::size_t n = world_.units().size();
    if (alive_.size() < n) alive_.resize(n, 0);
    if (types_.size() < n) types_.resize(n);
    for (std::size_t i = 0; i < n; ++i) {
        const bool now_alive = world_.units()[i].alive;
        if (alive_[i] && !now_alive) {
            ++deaths_seen_;
            script::EventContext ev;
            ev.unit = unit_handle(std::uint32_t(i));
            ev.player = script_player(world_.units()[i].player);
            rt_.log("unit_died", types_[i] + "#" + std::to_string(i + 1));
            const std::int64_t h = ev.unit;
            rt_.fire("UnitDied",
                     [this, h](const script::EventReg& r) {
                         if (r.args.size() < 2 || r.args[1].i == 0) return true;
                         return rt_.resolve_unitref(r.args[1].i) == h;
                     },
                     ev);
        }
        alive_[i] = now_alive ? 1 : 0;
    }
}

void MissionScript::scan_regions() {
    static const bool old = [] {
        const char* e = std::getenv("OMC_REGION_EVENTS_OLD");
        return e && *e && *e != '0';
    }();
    if (old) return;
    const std::size_t n = world_.units().size();
    for (std::size_t i = 0; i < rt_.registrations().size(); ++i) {
        if (region_state_.size() <= i) region_state_.resize(i + 1);
        {
            const std::string& e = rt_.registrations()[i].event;
            if (e != "UnitRegion" && e != "UnitRange" && e != "UnitRangePoint") continue;
        }
        const script::EventReg r = rt_.registrations()[i];
        const bool is_region = r.event == "UnitRegion";
        const bool is_range = r.event == "UnitRange";
        const bool is_point = r.event == "UnitRangePoint";
        if ((!is_region && !is_range && !is_point) || r.done || r.args.size() < 4) continue;
        const script::TriggerObj* tr = rt_.trigger(r.trigger);
        if (!tr || tr->destroyed) continue;
        const std::int64_t filter = r.args[1].i ? rt_.resolve_unitref(r.args[1].i) : 0;
        const bool want_enter = r.args.size() > (is_region ? 3u : 4u) ? r.args[is_region ? 3 : 4].i != 0 : true;
        const RegionObj* reg = is_region ? rt_.vm().as<RegionObj>(r.args[2].i) : nullptr;
        if (is_region && !reg) continue;
        double cx = 0, cy = 0, range = 0;
        std::int64_t center_unit = 0;
        if (is_range) {
            center_unit = r.args[2].i;
            sim::Unit* cu = unit(center_unit);
            if (!cu || !cu->alive) continue;
            cx = cu->x.to_double();
            cy = cu->y.to_double();
            range = r.args[3].fixed();
        } else if (is_point) {
            const script::PointObj* p = rt_.vm().as<script::PointObj>(r.args[2].i);
            if (!p) continue;
            cx = p->x;
            cy = p->y;
            range = r.args[3].fixed();
        }
        std::vector<std::int8_t>& st = region_state_[i];
        const bool baseline = st.empty();
        if (st.size() < n) st.resize(n, std::int8_t(baseline ? -1 : 0));
        for (std::size_t u = 0; u < n; ++u) {
            const sim::Unit& su = world_.units()[u];
            const std::int64_t h = unit_handle(std::uint32_t(u));
            bool inside = false;
            if (su.alive && !su.hidden && h != center_unit && (!filter || filter == h)) {
                const double x = su.x.to_double(), y = su.y.to_double();
                if (is_region) {
                    inside = reg->entire_map || reg->region.contains(float(x), float(y));
                } else {
                    const double dx = x - cx, dy = y - cy;
                    inside = dx * dx + dy * dy <= range * range;
                }
            }
            const std::int8_t before = st[u];
            st[u] = inside ? 1 : 0;
            if (before < 0 || (before == 1) == inside) continue;
            if (inside != want_enter) continue;
            script::EventContext ev;
            ev.unit = h;
            ev.player = script_player(su.player);
            ev.region = is_region ? r.args[2].i : 0;
            if (rt_.fire_registration(i, ev)) ++region_fires_;
        }
    }
}

void MissionScript::scan_unit_events() {
    if (!world_.event_tap()) return;
    const std::vector<sim::World::TapOrder> orders = world_.take_tap_orders();
    const std::vector<sim::World::HitEvent> hits = world_.take_tap_hits();
    const std::size_t n = world_.units().size();
    for (const sim::World::TapOrder& t : orders) {
        if (t.id >= n) continue;
        const sim::Unit& su = world_.units()[t.id];
        std::string abil;
        int cmd = 0;
        switch (t.order.type) {
            case sim::OrderType::Move: abil = "move"; break;
            case sim::OrderType::Patrol: abil = "move"; cmd = 1; break;
            case sim::OrderType::HoldPosition: abil = "move"; cmd = 2; break;
            case sim::OrderType::Attack:
            case sim::OrderType::AttackMove: abil = "attack"; break;
            default: break;
        }
        const std::int64_t h = unit_handle(t.id);
        auto o = std::make_unique<OrderObj>();
        o->ability = abil;
        o->cmd = cmd;
        o->kind = t.order.target != sim::kNoTarget ? 2 : 1;
        o->x = t.order.tx.to_double();
        o->y = t.order.ty.to_double();
        o->target = t.order.target != sim::kNoTarget ? unit_handle(t.order.target) : 0;
        script::EventContext ev;
        ev.unit = h;
        ev.player = script_player(su.player);
        ev.target = o->target;
        ev.order = rt_.vm().add_object(std::move(o));
        unit_event_fires_["UnitOrder"] += rt_.fire(
            "UnitOrder",
            [this, h, &abil, cmd](const script::EventReg& r) {
                if (r.args.size() > 1 && r.args[1].i != 0 && rt_.resolve_unitref(r.args[1].i) != h) return false;
                if (r.args.size() < 3 || r.args[2].i == 0) return true;
                const script::AbilCmdObj* ac = rt_.vm().as<script::AbilCmdObj>(r.args[2].i);
                if (!ac) return true;
                std::string want = ac->ability;
                for (char& ch : want) ch = char(std::tolower(static_cast<unsigned char>(ch)));
                return !abil.empty() && want == abil && ac->index == cmd;
            },
            ev);
    }
    const std::int64_t fatal_id = script_const("c_unitDamageFatal", -1);
    const std::int64_t nonfatal_id = script_const("c_unitDamageNonFatal", -1);
    for (const sim::World::HitEvent& hv : hits) {
        if (hv.target >= n || hv.attacker >= n) continue;
        const sim::Unit& tu = world_.units()[hv.target];
        const sim::Unit& au = world_.units()[hv.attacker];
        const std::int64_t th = unit_handle(hv.target), ah = unit_handle(hv.attacker);
        const bool fatal = !tu.alive;
        script::EventContext ev;
        ev.unit = th;
        ev.player = script_player(tu.player);
        ev.other_unit = ah;
        ev.source_player = script_player(au.player);
        ev.amount = hv.amount.to_double();
        ev.target = th;
        unit_event_fires_["UnitDamaged"] += rt_.fire(
            "UnitDamaged",
            [this, th, fatal, fatal_id, nonfatal_id](const script::EventReg& r) {
                if (r.args.size() > 1 && r.args[1].i != 0 && rt_.resolve_unitref(r.args[1].i) != th) return false;
                if (r.args.size() > 3) {
                    if (fatal_id >= 0 && r.args[3].i == fatal_id && !fatal) return false;
                    if (nonfatal_id >= 0 && r.args[3].i == nonfatal_id && fatal) return false;
                }
                return true;
            },
            ev);
        script::EventContext at;
        at.unit = ah;
        at.player = script_player(au.player);
        at.target = th;
        at.other_unit = ah;
        at.source_player = at.player;
        at.amount = ev.amount;
        unit_event_fires_["UnitAttacked"] += rt_.fire(
            "UnitAttacked",
            [this, ah](const script::EventReg& r) {
                return r.args.size() < 2 || r.args[1].i == 0 || rt_.resolve_unitref(r.args[1].i) == ah;
            },
            at);
    }
}

void MissionScript::scan_cargo() {
    static const bool old = env_flag("OMC_SCRIPT_CARGO_EVENT_OLD");
    if (old) return;
    const std::size_t n = world_.units().size();
    const std::size_t seen = cargo_holder_.size();
    cargo_holder_.resize(n, 0);
    for (std::size_t id = 0; id < n; ++id) {
        const sim::Unit& u = world_.units()[id];
        const std::uint32_t cur = u.alive && u.loaded && u.transport_id != sim::kNoTarget ? u.transport_id + 1 : 0;
        const std::uint32_t prev = cargo_holder_[id];
        cargo_holder_[id] = cur;
        if (id >= seen || prev == cur) continue;
        const std::int64_t ch = unit_handle(std::uint32_t(id));
        auto fire = [&](std::uint32_t holder, bool loaded) {
            if (holder >= n) return;
            const std::int64_t th = unit_handle(holder);
            script::EventContext ev;
            ev.unit = th;
            ev.player = script_player(world_.units()[holder].player);
            ev.other_unit = ch;
            ev.target = ch;
            unit_event_fires_["UnitCargo"] += rt_.fire(
                "UnitCargo",
                [this, th, loaded](const script::EventReg& r) {
                    if (r.args.size() > 1 && r.args[1].i != 0 && rt_.resolve_unitref(r.args[1].i) != th) return false;
                    return r.args.size() < 3 || (r.args[2].i != 0) == loaded;
                },
                ev);
        };
        if (prev != 0 && u.alive) fire(prev - 1, false);
        if (cur != 0) fire(cur - 1, true);
    }
}

void MissionScript::scan_handicap() {
    if (handicap_.empty()) return;
    const std::size_t n = world_.units().size();
    handicap_seen_.resize(n);
    auto scaled = [](sim::Fixed base, int pct) { return sim::Fixed::from_raw(std::int32_t(std::int64_t(base.raw()) * pct / 100)); };
    auto rescale = [](sim::Fixed cur, sim::Fixed to, sim::Fixed from) {
        if (from.raw() <= 0) return cur;
        const std::int64_t r = std::int64_t(cur.raw()) * to.raw() / from.raw();
        return sim::Fixed::from_raw(std::int32_t(cur.raw() > 0 && r < 1 ? 1 : r));
    };
    for (std::size_t id = 0; id < n; ++id) {
        sim::Unit& u = world_.unit(std::uint32_t(id));
        if (!u.alive) continue;
        HandicapSeen& s = handicap_seen_[id];
        if (!s.init || s.type_id != u.type_id) {
            s.init = true;
            s.type_id = u.type_id;
            s.base_hp = u.hp_max;
            s.base_sh = u.shields_max;
        } else {
            if (u.hp_max != s.set_hp) s.base_hp = s.base_hp + (u.hp_max - s.set_hp);
            if (u.shields_max != s.set_sh) s.base_sh = s.base_sh + (u.shields_max - s.set_sh);
        }
        const auto it = handicap_.find(u.player);
        const int pct = it == handicap_.end() ? 100 : it->second;
        const sim::Fixed hp_to = scaled(s.base_hp, pct), sh_to = scaled(s.base_sh, pct);
        if (u.hp_max != hp_to) {
            u.hp = rescale(u.hp, hp_to, u.hp_max);
            u.hp_max = hp_to;
        }
        if (u.shields_max != sh_to) {
            u.shields = rescale(u.shields, sh_to, u.shields_max);
            u.shields_max = sh_to;
        }
        if (u.hp > u.hp_max) u.hp = u.hp_max;
        if (u.shields > u.shields_max) u.shields = u.shields_max;
        s.set_hp = u.hp_max;
        s.set_sh = u.shields_max;
    }
}

void MissionScript::step_to(std::int64_t tick) {
    const StepGuard guard(in_step_);
    for (std::int64_t k = rt_.vm().now() + 1; k <= tick; ++k) {
        rt_.vm().set_now(k - 1);
        scan_deaths();
        scan_regions();
        scan_unit_events();
        scan_cargo();
        scan_autocast();
        scan_properties();
        scan_handicap();
        step_waves();
        expire_reveals();
        rt_.step_to(k);
    }
    scan_deaths();
    rt_.vm().run_ready();
    pings_.step(world_, rt_.vm().now());
}

void MissionScript::bind() {
    script::Vm& vm = rt_.vm();
    auto fx = [](double v) { return Value::of_fixed(v); };

    vm.bind("UnitFromId", [this](NativeCall& c) {
        const std::int64_t h = handle_for_placed(int(c.i(0)));
        if (!h) rt_.vm().note_error("UnitFromId: unknown placed unit " + std::to_string(c.i(0)));
        return Value::of_handle(h);
    });
    vm.bind("UnitIsAlive", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        return Value::of_bool(u && u->alive);
    });
    vm.bind("UnitGetOwner", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        return Value::of_int(u ? script_player(u->player) : 0);
    });
    vm.bind("UnitGetType", [this](NativeCall& c) { return Value::of_string(unit_type(c.i(0))); });
    vm.bind("UnitGetPosition", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        if (!u) return Value{};
        return Value::of_handle(rt_.make_point(u->x.to_double(), u->y.to_double()));
    });
    vm.bind("UnitSetOwner", [this](NativeCall& c) {
        if (sim::Unit* u = unit(c.i(0))) u->player = world_player(int(c.i(1)));
        return Value{};
    });
    vm.bind("UnitSetPosition", [this](NativeCall& c) {
        sim::Unit* u = unit(c.i(0));
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (u && p) {
            u->x = sim::Fixed::from_double(p->x);
            u->y = sim::Fixed::from_double(p->y);
        }
        return Value{};
    });
    auto kill = [this](NativeCall& c) {
        if (sim::Unit* u = unit(c.i(0))) u->alive = false;
        return Value{};
    };
    vm.bind("UnitKill", kill);
    vm.bind("UnitRemove", kill);
    vm.bind("UnitCreate", [this](NativeCall& c) {
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(4));
        const std::string type = c.s(1);
        const int player = int(c.i(3));
        std::vector<std::int64_t> made;
        for (std::int64_t k = 0; k < c.i(0) && k < 500; ++k) {
            sim::Unit u;
            u.x = sim::Fixed::from_double(p ? p->x : 0.0);
            u.y = sim::Fixed::from_double(p ? p->y : 0.0);
            u.player = world_player(player);
            u.alive = true;
            u.hp = u.hp_max = sim::Fixed::from_int(1);
            const std::uint32_t id = world_.add_unit(u);
            if (types_.size() <= id) types_.resize(id + 1);
            if (alive_.size() <= id) alive_.resize(id + 1, 0);
            types_[id] = type;
            alive_[id] = 1;
            made.push_back(unit_handle(id));
            ++created_;
        }
        rt_.log("unit_create", std::to_string(made.size()) + "x" + type + " p" + std::to_string(player));
        last_created_ = made.empty() ? 0 : made.front();
        last_created_group_ = new_group(made);
        return Value::of_handle(last_created_group_);
    });
    vm.bind("UnitLastCreated", [this](NativeCall&) { return Value::of_handle(last_created_); });
    vm.bind("UnitLastCreatedGroup", [this](NativeCall&) {
        const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(last_created_group_);
        return Value::of_handle(new_group(g ? g->units : std::vector<std::int64_t>{}));
    });

    vm.bind("RegionFromId", [this](NativeCall& c) {
        auto it = regions_.find(int(c.i(0)));
        if (it == regions_.end()) {
            rt_.vm().note_error("RegionFromId: unknown region " + std::to_string(c.i(0)));
            return Value{};
        }
        auto r = std::make_unique<RegionObj>();
        r->region = it->second;
        return Value::of_handle(rt_.vm().add_object(std::move(r)));
    });
    vm.bind("RegionEntireMap", [this](NativeCall&) {
        auto r = std::make_unique<RegionObj>();
        r->entire_map = true;
        return Value::of_handle(rt_.vm().add_object(std::move(r)));
    });
    vm.bind("RegionContainsPoint", [this](NativeCall& c) {
        const RegionObj* r = rt_.vm().as<RegionObj>(c.i(0));
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (!r || !p) return Value::of_bool(false);
        return Value::of_bool(r->entire_map || r->region.contains(float(p->x), float(p->y)));
    });
    vm.bind("RegionGetCenter", [this](NativeCall& c) {
        const RegionObj* r = rt_.vm().as<RegionObj>(c.i(0));
        float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        if (!r) return Value{};
        if (r->entire_map) {
            x1 = float(world_.nav().width());
            y1 = float(world_.nav().height());
        } else if (!r->region.bounds(x0, y0, x1, y1)) {
            return Value{};
        }
        return Value::of_handle(rt_.make_point((x0 + x1) * 0.5, (y0 + y1) * 0.5));
    });

    vm.bind("UnitFilter", [this](NativeCall& c) {
        auto f = std::make_unique<UnitFilterObj>();
        f->req[0] = std::uint32_t(c.i(0));
        f->req[1] = std::uint32_t(c.i(1));
        f->exc[0] = std::uint32_t(c.i(2));
        f->exc[1] = std::uint32_t(c.i(3));
        return Value::of_handle(rt_.vm().add_object(std::move(f)));
    });

    static const bool filter_old = env_flag("OMC_SCRIPT_FILTER_OLD");
    auto flag_of = [](const sim::Unit& u, int k) -> int {
        const bool structure = (u.attributes & sim::kAttrStructure) != 0;
        switch (k) {
            case 5: case 58: return u.flying ? 1 : 0;
            case 6: return u.flying ? 0 : 1;
            case 7: return (u.attributes & sim::kAttrLight) ? 1 : 0;
            case 8: return (u.attributes & sim::kAttrArmored) ? 1 : 0;
            case 9: return (u.attributes & sim::kAttrBiological) ? 1 : 0;
            case 11: return (u.attributes & sim::kAttrMechanical) ? 1 : 0;
            case 12: return (u.attributes & sim::kAttrPsionic) ? 1 : 0;
            case 13: return (u.attributes & sim::kAttrMassive) ? 1 : 0;
            case 14: return structure ? 1 : 0;
            case 18: return u.is_worker ? 1 : 0;
            case 21: return 0;
            case 29: return u.burrowed ? 1 : 0;
            case 30: return u.cloaked_effective() ? 1 : 0;
            case 34: return u.alive ? 0 : 1;
            case 36: return u.hidden ? 1 : 0;
            case 38: return u.invulnerable_flag ? 1 : 0;
            case 56: return structure ? 0 : 1;
            case 57: return (!structure && !u.flying) ? 1 : 0;
            default: return -1;
        }
    };
    auto passes = [flag_of](const sim::Unit& u, const UnitFilterObj* f) {
        if (!f) return true;
        for (int k = 0; k < 64; ++k) {
            const bool req = (f->req[k / 32] >> (k % 32)) & 1u, exc = (f->exc[k / 32] >> (k % 32)) & 1u;
            if (!req && !exc) continue;
            const int v = flag_of(u, k);
            if (v < 0) continue;
            if (req && v == 0) return false;
            if (exc && v == 1) return false;
        }
        return true;
    };
    auto query = [this, passes](const std::string& type, int player, std::int64_t region, int max_count,
                                const std::vector<std::int64_t>* within, std::int64_t filter = 0) {
        const RegionObj* r = rt_.vm().as<RegionObj>(region);
        const UnitFilterObj* uf = filter_old ? nullptr : rt_.vm().as<UnitFilterObj>(filter);
        std::vector<std::int64_t> out;
        auto consider = [&](std::uint32_t i) {
            const sim::Unit& u = world_.units()[i];
            if (!u.alive) return;
            if (!type.empty() && (i >= types_.size() || types_[i] != type)) return;
            if (player != kPlayerAny && script_player(u.player) != player) return;
            if (!passes(u, uf)) return;
            if (r && !r->entire_map && !r->region.contains(float(u.x.to_double()), float(u.y.to_double()))) return;
            out.push_back(unit_handle(i));
        };
        if (within) {
            for (std::int64_t h : *within)
                if (h > 0 && std::size_t(h - 1) < world_.units().size()) consider(std::uint32_t(h - 1));
        } else {
            for (std::uint32_t i = 0; i < world_.units().size(); ++i) consider(i);
        }
        if (max_count > 0 && int(out.size()) > max_count) out.resize(std::size_t(max_count));
        return out;
    };
    if (!env_flag("OMC_FILTER_MATCH_OLD"))
        vm.bind("UnitFilterMatch", [this, passes](NativeCall& c) {
            sim::Unit* u = unit(c.i(0));
            if (!u) return Value::of_bool(false);
            return Value::of_bool(passes(*u, rt_.vm().as<UnitFilterObj>(c.i(2))));
        });
    vm.bind("UnitGroup", [this, query](NativeCall& c) {
        return Value::of_handle(new_group(query(c.s(0), int(c.i(1)), c.i(2), int(c.i(4)), nullptr, c.i(3))));
    });
    if (!env_flag("OMC_SCRIPT_GROUP_ALLIANCE_OLD"))
        vm.bind("UnitGroupAlliance", [this, query](NativeCall& c) {
            const int player = int(c.i(0));
            const int alliance = int(c.i(1));
            const std::vector<std::int64_t> all = query("", kPlayerAny, c.i(2), 0, nullptr, c.i(3));
            std::vector<std::int64_t> out;
            for (std::int64_t h : all) {
                const sim::Unit* u = unit(h);
                if (!u) continue;
                const int owner = script_player(u->player);
                const bool self = owner == player;
                const bool ally = self || (owner > 0 && world_.are_allied(world_player(owner), world_player(player)));
                bool keep = false;
                switch (alliance) {
                    case 0: keep = true; break;
                    case 1: keep = ally; break;
                    case 2: keep = !ally && owner > 0; break;
                    case 3: keep = ally && !self; break;
                    case 4: keep = !self; break;
                    default: keep = false; break;
                }
                if (keep) out.push_back(h);
            }
            const int max_count = int(c.i(4));
            if (max_count > 0 && int(out.size()) > max_count) out.resize(std::size_t(max_count));
            return Value::of_handle(new_group(std::move(out)));
        });
    vm.bind("UnitGroupFilter", [this, query](NativeCall& c) {
        const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(c.i(2));
        std::vector<std::int64_t> none;
        return Value::of_handle(new_group(query(c.s(0), int(c.i(1)), 0, int(c.i(4)), g ? &g->units : &none, c.i(3))));
    });
    vm.bind("UnitGroupFilterPlayer", [this, query](NativeCall& c) {
        const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(c.i(0));
        std::vector<std::int64_t> none;
        return Value::of_handle(new_group(query("", int(c.i(1)), 0, int(c.i(2)), g ? &g->units : &none)));
    });
    vm.bind("UnitGroupFilterRegion", [this, query](NativeCall& c) {
        const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(c.i(0));
        std::vector<std::int64_t> none;
        return Value::of_handle(new_group(query("", kPlayerAny, c.i(1), int(c.i(2)), g ? &g->units : &none)));
    });
    vm.bind("UnitGroupEmpty", [this](NativeCall&) { return Value::of_handle(new_group({})); });
    vm.bind("UnitGroupCopy", [this](NativeCall& c) {
        const script::UnitGroupObj* g = rt_.vm().as<script::UnitGroupObj>(c.i(0));
        return Value::of_handle(new_group(g ? g->units : std::vector<std::int64_t>{}));
    });
    vm.bind("UnitGroupClear", [this](NativeCall& c) {
        if (auto* g = rt_.vm().as<script::UnitGroupObj>(c.i(0))) g->units.clear();
        return Value{};
    });
    vm.bind("UnitGroupAdd", [this](NativeCall& c) {
        auto* g = rt_.vm().as<script::UnitGroupObj>(c.i(0));
        if (g && c.i(1) > 0 && std::find(g->units.begin(), g->units.end(), c.i(1)) == g->units.end())
            g->units.push_back(c.i(1));
        return Value{};
    });
    vm.bind("UnitGroupAddUnitGroup", [this](NativeCall& c) {
        auto* g = rt_.vm().as<script::UnitGroupObj>(c.i(0));
        const auto* a = rt_.vm().as<script::UnitGroupObj>(c.i(1));
        if (g && a)
            for (std::int64_t h : a->units)
                if (std::find(g->units.begin(), g->units.end(), h) == g->units.end()) g->units.push_back(h);
        return Value{};
    });
    vm.bind("UnitGroupRemove", [this](NativeCall& c) {
        if (auto* g = rt_.vm().as<script::UnitGroupObj>(c.i(0)))
            g->units.erase(std::remove(g->units.begin(), g->units.end(), c.i(1)), g->units.end());
        return Value{};
    });
    vm.bind("UnitGroupHasUnit", [this](NativeCall& c) {
        const auto* g = rt_.vm().as<script::UnitGroupObj>(c.i(0));
        return Value::of_bool(g && std::find(g->units.begin(), g->units.end(), c.i(1)) != g->units.end());
    });
    auto filtered = [this](const script::UnitGroupObj* g, int count_type) {
        std::vector<std::int64_t> out;
        if (!g) return out;
        for (std::int64_t h : g->units) {
            sim::Unit* u = unit(h);
            const bool a = u && u->alive;
            if (count_type == kCountAlive && !a) continue;
            if (count_type == kCountDead && a) continue;
            out.push_back(h);
        }
        return out;
    };
    vm.bind("UnitGroupCount", [this, filtered](NativeCall& c) {
        return Value::of_int(std::int64_t(filtered(rt_.vm().as<script::UnitGroupObj>(c.i(0)), int(c.i(1))).size()));
    });
    vm.bind("UnitGroupUnit", [this](NativeCall& c) {
        const auto* g = rt_.vm().as<script::UnitGroupObj>(c.i(0));
        const std::int64_t k = c.i(1);
        if (!g || k < 1 || k > std::int64_t(g->units.size())) return Value{};
        return Value::of_handle(g->units[std::size_t(k - 1)]);
    });
    vm.bind("UnitGroupUnitFromEnd", [this](NativeCall& c) {
        const auto* g = rt_.vm().as<script::UnitGroupObj>(c.i(0));
        const std::int64_t k = c.i(1);
        if (!g || k < 1 || k > std::int64_t(g->units.size())) return Value{};
        return Value::of_handle(g->units[g->units.size() - std::size_t(k)]);
    });
    if (!env_flag("OMC_SCRIPT_GROUP_RANDOM_OLD"))
        vm.bind("UnitGroupRandomUnit", [this, filtered](NativeCall& c) {
            const std::vector<std::int64_t> pool = filtered(rt_.vm().as<script::UnitGroupObj>(c.i(0)), int(c.i(1)));
            if (pool.empty()) return Value{};
            return Value::of_handle(pool[std::size_t(rt_.random_next() % pool.size())]);
        });
    vm.bind("UnitGroupLoopBegin", [this](NativeCall& c) {
        const auto* g = rt_.vm().as<script::UnitGroupObj>(c.i(0));
        GroupLoop l;
        if (g) l.units = g->units;
        l.depth = c.th.frames.size();
        if (l.depth) l.fn = c.th.frames.back().fn;
        thread_loops(c.th).push_back(std::move(l));
        return Value{};
    });
    vm.bind("UnitGroupLoopStep", [this](NativeCall& c) {
        auto& v = thread_loops(c.th);
        if (!v.empty()) ++v.back().at;
        return Value{};
    });
    vm.bind("UnitGroupLoopDone", [this](NativeCall& c) {
        auto& v = thread_loops(c.th);
        return Value::of_bool(v.empty() || v.back().at >= v.back().units.size());
    });
    vm.bind("UnitGroupLoopCurrent", [this](NativeCall& c) {
        auto& v = thread_loops(c.th);
        if (v.empty() || v.back().at >= v.back().units.size()) return Value{};
        return Value::of_handle(v.back().units[v.back().at]);
    });
    vm.bind("UnitGroupLoopEnd", [this](NativeCall& c) {
        auto& v = thread_loops(c.th);
        if (!v.empty()) v.pop_back();
        if (v.empty()) loops_.erase(c.th.id);
        return Value{};
    });
    vm.bind("GameOver", [this](NativeCall& c) {
        game_over_player_ = int(c.i(0));
        game_over_type_ = int(c.i(1));
        rt_.log("game_over", "p" + std::to_string(c.i(0)) + " type " + std::to_string(c.i(1)));
        return Value{};
    });
    vm.bind("PlayerDifficulty", [this](NativeCall&) { return Value::of_int(difficulty_); });
    (void)fx;
    bind_presentation();
    bind_banks();
    bind_data();
    bind_world();
    bind_cinematic();
    bind_music();
}

double MissionScript::sound_seconds(std::int64_t soundlink) {
    const SoundLinkObj* l = rt_.vm().as<SoundLinkObj>(soundlink);
    if (!l || !sound_length_) return 0.0;
    const double v = sound_length_(l->sound, l->index);
    return v > 0 ? v : 0.0;
}

std::int64_t MissionScript::script_const(const std::string& name, std::int64_t fallback) {
    auto it = const_cache_.find(name);
    if (it != const_cache_.end()) return it->second;
    const script::Value* v = rt_.vm().global(name);
    const std::int64_t out = v ? v->i : fallback;
    const_cache_[name] = out;
    return out;
}

void MissionScript::sync_stance(std::int64_t a, std::int64_t b) {
    if (env_flag("OMC_SCRIPT_ALLIANCE_OLD")) return;
    const int wa = world_player(int(a)), wb = world_player(int(b));
    if (wa < 0 || wb < 0 || wa == wb) return;
    auto flag = [&](const char* id) {
        const std::int64_t k = script_const(id, -1);
        if (k < 0) return false;
        auto it = alliances_.find((a * 64 + k) * 64 + b);
        return it != alliances_.end() && it->second;
    };
    sim::World::Stance st = sim::World::Stance::Enemy;
    if (flag("c_allianceIdSeekHelp") || flag("c_allianceIdGiveHelp")) st = sim::World::Stance::Ally;
    else if (flag("c_allianceIdPassive")) st = sim::World::Stance::Passive;
    world_.set_stance(wa, wb, st);
}

int MissionScript::game_over_outcome() const {
    if (game_over_player_ < 0) return 0;
    const script::Value* win = rt_.vm().global("c_gameOverVictory");
    if (win && game_over_type_ == win->i) return 1;
    return 2;
}

std::string MissionScript::transmission_line(const std::string& sound, const std::string& given,
                                             std::string& speaker) const {
    const char* old = std::getenv("OMC_TRANSMISSION_TEXT_OLD");
    if ((old && *old && *old != '0') || !sounds_ || sound.empty()) return given;
    if (speaker.empty()) {
        const std::string who = sounds_->attr(sound, "Speaker");
        if (!who.empty()) {
            const std::string* name = rt_.external("ConversationState/Characters/" + who);
            speaker = name ? *name : who;
        }
    }
    if (!given.empty()) return given;
    const std::string sub = sounds_->attr(sound, "Subtitle"), line = sounds_->attr(sound, "Line");
    if (sub.empty() || line.empty()) return given;
    const std::string* text = rt_.external("Conversation/" + sub + "/Line" + line);
    return text ? *text : given;
}

bool MissionScript::caption(Caption& out) const {
    const std::int64_t now = rt_.vm().now();
    for (auto it = transmissions_.rbegin(); it != transmissions_.rend(); ++it)
        if (it->start_tick <= now && now < it->end_tick && !it->text.empty()) {
            out.speaker = it->speaker;
            out.text = it->text;
            return true;
        }
    return false;
}

std::vector<MissionScript::Caption> MissionScript::captions() const {
    std::vector<Caption> out;
    const std::int64_t now = rt_.vm().now();
    for (const Transmission& t : transmissions_)
        if (t.start_tick <= now && now < t.end_tick && (!t.text.empty() || t.portrait.found()))
            out.push_back({t.speaker, t.text, t.portrait, t.start_tick});
    return out;
}

SpeakerRef MissionScript::speaker_from_args(const NativeCall& c, int first, int last) const {
    SpeakerRef out;
    const script::Program& prog = rt_.vm().program();
    const std::vector<int>& params = prog.natives[std::size_t(c.native)].params;
    auto keep = [](std::string& to, const std::string& v) {
        if (to.empty()) to = v;
    };
    for (int k = first; k < last && k < c.argc && std::size_t(k) < params.size(); ++k) {
        const script::TypeInfo& t = prog.type(params[std::size_t(k)]);
        if (t.kind == script::TypeKind::String) {
            const std::string& s = c.s(k);
            if (s.empty()) continue;
            if (cat_ && cat_->find("CUnit", s)) keep(out.unit, s);
            else if (cat_ && cat_->find("CModel", s)) keep(out.model, s);
            else keep(out.animation, s);
        } else if (t.kind == script::TypeKind::Handle && t.name == "unit") {
            const std::int64_t h = c.i(k);
            if (h <= 0 || std::size_t(h - 1) >= world_.units().size()) continue;
            const std::string& now = world_.units()[std::size_t(h - 1)].catalog_id;
            keep(out.unit, now.empty() ? unit_type(h) : now);
        } else if (t.kind == script::TypeKind::Handle) {
            if (const SpeakerSourceObj* o = rt_.vm().as<SpeakerSourceObj>(c.i(k)); o && t.name == kSpeakerSourceType) {
                keep(out.unit, o->speaker.unit);
                keep(out.model, o->speaker.model);
                keep(out.animation, o->speaker.animation);
            }
        }
    }
    return out;
}

SpeakerRef MissionScript::conversation_speaker(const std::string& character) const {
    SpeakerRef out;
    const ConversationIndex* x = conv_ ? conv_->index("Characters|" + character) : nullptr;
    if (!x) return out;
    for (const auto& [id, model] : x->model)
        if (!model.empty() && (out.model.empty() || id == "Portrait")) out.model = model;
    return out;
}

std::size_t MissionScript::transmissions_with_text() const {
    std::size_t n = 0;
    for (const Transmission& t : transmissions_) n += t.text.empty() ? 0 : 1;
    return n;
}

std::vector<std::string> MissionScript::overlay_lines() const {
    std::vector<std::string> out;
    for (int pass = 0; pass < 2; ++pass)
        for (const Objective& o : objectives_) {
            if (o.destroyed || !o.shown || o.state <= 0 || o.name.empty() || o.primary != (pass == 0)) continue;
            const char* mark = o.state == 2 ? "[x] " : o.state == 3 ? "[-] " : "[ ] ";
            out.push_back(std::string(mark) + (o.primary ? "" : "Bonus: ") + o.name);
        }
    return out;
}

void MissionScript::bind_presentation() {
    script::Vm& vm = rt_.vm();
    auto ticks = [](double seconds) {
        return seconds <= 0 ? std::int64_t(0) : std::int64_t(std::ceil(seconds * script::Vm::kTicksPerSecond));
    };

    vm.bind("SoundLink", [this](NativeCall& c) {
        auto l = std::make_unique<SoundLinkObj>();
        l->sound = c.s(0);
        l->index = int(c.i(1));
        return Value::of_handle(rt_.vm().add_object(std::move(l)));
    });
    vm.bind("SoundLengthSync", [this](NativeCall& c) { return Value::of_fixed(sound_seconds(c.i(0))); });
    vm.bind("TransmissionSendForPlayer", [this, ticks](NativeCall& c) {
        const double len = sound_seconds(c.i(5));
        const double d = c.f(8);
        double total = len;
        switch (c.i(9)) {
            case 1: total = len + d; break;
            case 2: total = len - d; break;
            case 3: total = d; break;
            default: break;
        }
        const std::int64_t n = ticks(total);
        const SoundLinkObj* l = rt_.vm().as<SoundLinkObj>(c.i(5));
        Transmission tr;
        tr.start_tick = rt_.vm().now();
        tr.end_tick = tr.start_tick + n;
        tr.speaker = c.s(6);
        tr.text = transmission_line(l ? l->sound : std::string(), c.s(7), tr.speaker);
        tr.portrait = speaker_from_args(c, 0, 5);
        if (!tr.portrait.found() && l && sounds_) {
            const SpeakerRef who = conversation_speaker(sounds_->attr(l->sound, "Speaker"));
            tr.portrait.unit = who.unit;
            tr.portrait.model = who.model;
        }
        transmissions_.push_back(std::move(tr));
        rt_.log("transmission", (l ? l->sound : std::string("-")) + " " + std::to_string(n) + " ticks: " + c.s(7));
        if (c.b(10) && n > 0) c.wait_ticks(n);
        return Value::of_int(std::int64_t(transmissions_.size()));
    });
    for (const script::NativeInfo& n : vm.program().natives) {
        const script::TypeInfo& ret = vm.program().type(n.ret);
        if (ret.kind != script::TypeKind::Handle || ret.name != kSpeakerSourceType || vm.bound(n.name)) continue;
        vm.bind(n.name, [this](NativeCall& c) {
            auto o = std::make_unique<SpeakerSourceObj>();
            o->speaker = speaker_from_args(c, 0, c.argc);
            return Value::of_handle(rt_.vm().add_object(std::move(o)));
        });
    }
    vm.bind("TransmissionLastSent", [this](NativeCall&) { return Value::of_int(std::int64_t(transmissions_.size())); });
    vm.bind("TransmissionWait", [this, ticks](NativeCall& c) {
        const std::int64_t id = c.i(0);
        if (id < 1 || id > std::int64_t(transmissions_.size())) return Value{};
        const std::int64_t until = transmissions_[std::size_t(id - 1)].end_tick + ticks(c.f(1));
        if (until > rt_.vm().now()) c.wait_ticks(until - rt_.vm().now());
        return Value{};
    });
    auto fade = [this, ticks](const char* what) {
        return [this, ticks, what](NativeCall& c) {
            const std::int64_t n = ticks(c.f(1));
            rt_.log(what, std::string(c.b(0) ? "in " : "out ") + std::to_string(n) + " ticks");
            if (c.b(c.argc - 1) && n > 0) c.wait_ticks(n);
            return Value{};
        };
    };
    vm.bind("CinematicFade", fade("fade"));
    vm.bind("CinematicOverlay", fade("overlay"));
    vm.bind("CinematicMode", [this](NativeCall& c) {
        rt_.log("cinematic", c.b(1) ? "on" : "off");
        return Value{};
    });
    vm.bind("CameraInfoFromId", [this](NativeCall& c) {
        auto it = cameras_.find(int(c.i(0)));
        if (it == cameras_.end()) {
            rt_.vm().note_error("CameraInfoFromId: unknown camera " + std::to_string(c.i(0)));
            return Value{};
        }
        auto o = std::make_unique<CameraInfoObj>();
        o->camera = it->second;
        return Value::of_handle(rt_.vm().add_object(std::move(o)));
    });
    vm.bind("CameraApplyInfo", [this](NativeCall& c) {
        const CameraInfoObj* o = rt_.vm().as<CameraInfoObj>(c.i(1));
        rt_.log("camera", o ? o->camera.name : std::string("-"));
        if (o && c.i(0) == 1 && !env_flag("OMC_SCRIPT_CAMERA_OLD")) {
            const bool aimed = o->camera.target_x != 0.0f || o->camera.target_y != 0.0f;
            camera_.x = aimed ? o->camera.target_x : o->camera.x;
            camera_.y = aimed ? o->camera.target_y : o->camera.y;
            ++camera_.seq;
        }
        return Value{};
    });
    vm.bind("CameraPan", [this](NativeCall& c) {
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(1));
        if (p && c.i(0) == 1 && !env_flag("OMC_SCRIPT_CAMERA_OLD")) {
            camera_.x = p->x;
            camera_.y = p->y;
            ++camera_.seq;
        }
        return Value{};
    });
    vm.bind("DoodadFromId", [this](NativeCall& c) {
        auto it = doodads_.find(int(c.i(0)));
        if (it == doodads_.end()) {
            rt_.vm().note_error("DoodadFromId: unknown doodad " + std::to_string(c.i(0)));
            return Value{};
        }
        auto o = std::make_unique<DoodadObj>();
        o->placed_id = it->first;
        o->type = it->second;
        return Value::of_handle(rt_.vm().add_object(std::move(o)));
    });

    auto obj = [this](std::int64_t id) -> Objective* {
        if (id < 1 || id > std::int64_t(objectives_.size())) return nullptr;
        return &objectives_[std::size_t(id - 1)];
    };
    auto create = [this](NativeCall& c) {
        Objective o;
        o.name = c.s(0);
        o.description = c.s(1);
        o.state = int(c.i(2));
        o.primary = c.b(3);
        objectives_.push_back(o);
        rt_.log("objective", "create " + o.name + " state " + std::to_string(o.state));
        return Value::of_int(std::int64_t(objectives_.size()));
    };
    vm.bind("ObjectiveCreate", create);
    vm.bind("ObjectiveCreateForPlayers", create);
    vm.bind("ObjectiveLastCreated", [this](NativeCall&) { return Value::of_int(std::int64_t(objectives_.size())); });
    vm.bind("ObjectiveDestroy", [obj](NativeCall& c) {
        if (Objective* o = obj(c.i(0))) o->destroyed = true;
        return Value{};
    });
    vm.bind("ObjectiveShow", [obj](NativeCall& c) {
        if (Objective* o = obj(c.i(0))) o->shown = c.b(2);
        return Value{};
    });
    vm.bind("ObjectiveVisible", [obj](NativeCall& c) {
        Objective* o = obj(c.i(0));
        return Value::of_bool(o && o->shown && !o->destroyed);
    });
    vm.bind("ObjectiveSetState", [this, obj](NativeCall& c) {
        if (Objective* o = obj(c.i(0))) {
            o->state = int(c.i(1));
            rt_.log("objective", "state " + o->name + " " + std::to_string(o->state));
        }
        return Value{};
    });
    vm.bind("ObjectiveGetState", [obj](NativeCall& c) {
        Objective* o = obj(c.i(0));
        return Value::of_int(o ? o->state : 0);
    });
    vm.bind("ObjectiveSetName", [obj](NativeCall& c) {
        if (Objective* o = obj(c.i(0))) o->name = c.s(1);
        return Value{};
    });
    vm.bind("ObjectiveGetName", [obj](NativeCall& c) {
        Objective* o = obj(c.i(0));
        return o ? Value::of_string(o->name) : Value{};
    });
    vm.bind("ObjectiveSetDescription", [obj](NativeCall& c) {
        if (Objective* o = obj(c.i(0))) o->description = c.s(1);
        return Value{};
    });
    vm.bind("ObjectiveSetPrimary", [obj](NativeCall& c) {
        if (Objective* o = obj(c.i(0))) o->primary = c.b(1);
        return Value{};
    });
    vm.bind("ObjectiveGetPrimary", [obj](NativeCall& c) {
        Objective* o = obj(c.i(0));
        return Value::of_bool(o && o->primary);
    });
}

std::vector<std::pair<std::string, BankStoreValue>>* BankStore::section(const std::string& n, bool create) {
    for (auto& [name, keys] : sections)
        if (name == n) return &keys;
    if (!create) return nullptr;
    sections.emplace_back(n, std::vector<std::pair<std::string, BankStoreValue>>{});
    return &sections.back().second;
}

BankStoreValue* BankStore::value(const std::string& sec, const std::string& key, bool create) {
    auto* keys = section(sec, create);
    if (!keys) return nullptr;
    for (auto& [k, v] : *keys)
        if (k == key) return &v;
    if (!create) return nullptr;
    keys->emplace_back(key, BankStoreValue{});
    return &keys->back().second;
}

namespace {

std::string xml_escape(const std::string& s) {
    std::string o;
    for (char ch : s) {
        switch (ch) {
            case '&': o += "&amp;"; break;
            case '<': o += "&lt;"; break;
            case '>': o += "&gt;"; break;
            case '"': o += "&quot;"; break;
            default: o.push_back(ch);
        }
    }
    return o;
}

bool write_replacing(const std::string& path, const std::string& text) {
    const std::filesystem::path tmp = omc::platform::u8path(path + ".tmp");
    std::error_code ec;
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f) return false;
        f.write(text.data(), std::streamsize(text.size()));
        f.close();
        if (!f) {
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
    std::filesystem::rename(tmp, omc::platform::u8path(path), ec);
    if (!ec) return true;
    std::error_code ignored;
    std::filesystem::remove(tmp, ignored);
    return false;
}

}

std::string BankStore::to_xml() const {
    std::string o = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<Bank version=\"1\">\n";
    for (const auto& [sec, keys] : sections) {
        o += "    <Section name=\"" + xml_escape(sec) + "\">\n";
        for (const auto& [k, v] : keys) {
            o += "        <Key name=\"" + xml_escape(k) + "\">\n            <Value ";
            char buf[96];
            switch (v.type) {
                case BankStoreValue::Type::Int: o += "int=\"" + std::to_string(v.i) + "\""; break;
                case BankStoreValue::Type::Fixed:
                    std::snprintf(buf, sizeof buf, "fixed=\"%.12g\"", double(v.i) / script::kFixedOne);
                    o += buf;
                    break;
                case BankStoreValue::Type::Flag: o += std::string("flag=\"") + (v.i ? "1" : "0") + "\""; break;
                case BankStoreValue::Type::String: o += "string=\"" + xml_escape(v.s) + "\""; break;
                case BankStoreValue::Type::Text: o += "text=\"" + xml_escape(v.s) + "\""; break;
                case BankStoreValue::Type::Point:
                    std::snprintf(buf, sizeof buf, "point=\"%.17g,%.17g\"", v.x, v.y);
                    o += buf;
                    break;
            }
            o += "/>\n        </Key>\n";
        }
        o += "    </Section>\n";
    }
    o += "</Bank>\n";
    return o;
}

bool BankStore::from_xml(const std::string& xml) {
    core::XmlNode root;
    try {
        root = core::xml_parse(xml);
    } catch (const std::exception&) {
        return false;
    }
    const core::XmlNode* b = root.name == "Bank" ? &root : nullptr;
    if (!b)
        for (const auto& ch : root.children)
            if (ch.name == "Bank") b = &ch;
    if (!b) return false;
    sections.clear();
    for (const core::XmlNode* sec : b->elements("Section")) {
        auto* keys = section(sec->attr_or("name", ""), true);
        for (const core::XmlNode* k : sec->elements("Key")) {
            BankStoreValue v;
            for (const core::XmlNode* val : k->elements("Value")) {
                if (const std::string* a = val->attr("int")) {
                    v.type = BankStoreValue::Type::Int;
                    v.i = std::strtoll(a->c_str(), nullptr, 10);
                } else if (const std::string* a2 = val->attr("fixed")) {
                    v.type = BankStoreValue::Type::Fixed;
                    v.i = std::llround(std::strtod(a2->c_str(), nullptr) * script::kFixedOne);
                } else if (const std::string* a3 = val->attr("flag")) {
                    v.type = BankStoreValue::Type::Flag;
                    v.i = *a3 == "1" ? 1 : 0;
                } else if (const std::string* a4 = val->attr("string")) {
                    v.type = BankStoreValue::Type::String;
                    v.s = *a4;
                } else if (const std::string* a5 = val->attr("text")) {
                    v.type = BankStoreValue::Type::Text;
                    v.s = *a5;
                } else if (const std::string* a6 = val->attr("point")) {
                    v.type = BankStoreValue::Type::Point;
                    std::sscanf(a6->c_str(), "%lf,%lf", &v.x, &v.y);
                }
            }
            keys->emplace_back(k->attr_or("name", ""), v);
        }
    }
    return true;
}

BankStore* MissionScript::bank(const std::string& name, int player) {
    auto it = banks_.find(name + "#" + std::to_string(player));
    return it == banks_.end() ? nullptr : &it->second;
}

bool MissionScript::read_bank(const std::string& name, int player, std::string& xml) {
    if (!bank_files_ && bank_dir_.empty()) return false;
    if (!bank_files_old() && !bank_name_allowed(name)) {
        rt_.log("bank_error", "name refused " + name);
        return false;
    }
    const std::string file = bank_file_name(name, player);
    if (bank_files_) {
        const BankFile* b = find_bank_file(*bank_files_, file);
        if (b) xml = b->text;
        return b != nullptr;
    }
    std::ifstream f(omc::platform::u8path(bank_dir_ + "/" + file), std::ios::binary);
    if (!f) return false;
    xml.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return !f.bad();
}

void MissionScript::write_bank(const BankStore& b) {
    if (bank_files_old()) {
        if (bank_writes_ && !bank_dir_.empty() && !write_replacing(bank_dir_ + "/" + bank_file_name(b.name, b.player), b.to_xml()))
            rt_.log("bank_error", "not written " + b.name);
        return;
    }
    if (!bank_name_allowed(b.name)) {
        rt_.log("bank_error", "name refused " + b.name);
        return;
    }
    if (bank_dir_.empty()) return;
    const std::string file = bank_file_name(b.name, b.player), text = b.to_xml();
    if (!bank_writes_) {
        rerun_banks_[file] = text;
        return;
    }
    if (bank_rerun_ && !banks_compared_.count(file)) {
        std::vector<std::string> known;
        if (const BankFile* start = bank_files_ ? find_bank_file(*bank_files_, file) : nullptr) known.push_back(start->text);
        if (const auto it = rerun_banks_.find(file); it != rerun_banks_.end()) known.push_back(it->second);
        if (!keep_newer_bank(bank_dir_, file, known)) {
            ++bank_write_failures_;
            return;
        }
        banks_compared_.insert(file);
    }
    if (!write_bank_file(bank_dir_, file, text)) ++bank_write_failures_;
}

void MissionScript::bind_banks() {
    script::Vm& vm = rt_.vm();
    auto store = [this](std::int64_t h) -> BankStore* {
        const BankObj* b = rt_.vm().as<BankObj>(h);
        if (!b) return nullptr;
        auto it = banks_.find(b->key);
        return it == banks_.end() ? nullptr : &it->second;
    };
    vm.bind("BankLoad", [this](NativeCall& c) {
        const std::string key = c.s(0) + "#" + std::to_string(c.i(1));
        auto it = banks_.find(key);
        if (it == banks_.end()) {
            BankStore b;
            b.name = c.s(0);
            b.player = int(c.i(1));
            std::string xml;
            if (read_bank(b.name, b.player, xml)) {
                b.exists = b.from_xml(xml);
                if (!b.exists) {
                    b.sections.clear();
                    rt_.log("bank_error", "unreadable " + key);
                }
            }
            it = banks_.emplace(key, std::move(b)).first;
        }
        auto o = std::make_unique<BankObj>();
        o->key = key;
        last_bank_ = rt_.vm().add_object(std::move(o));
        rt_.log("bank", "load " + key);
        return Value::of_handle(last_bank_);
    });
    vm.bind("BankLastCreated", [this](NativeCall&) { return Value::of_handle(last_bank_); });
    vm.bind("BankExists", [this](NativeCall& c) {
        if (BankStore* b = bank(c.s(0), int(c.i(1)))) return Value::of_bool(b->exists);
        std::string xml;
        return Value::of_bool(read_bank(c.s(0), int(c.i(1)), xml));
    });
    vm.bind("BankName", [store](NativeCall& c) {
        BankStore* b = store(c.i(0));
        return b ? Value::of_string(b->name) : Value{};
    });
    vm.bind("BankPlayer", [store](NativeCall& c) {
        BankStore* b = store(c.i(0));
        return Value::of_int(b ? b->player : 0);
    });
    vm.bind("BankSave", [this, store](NativeCall& c) {
        BankStore* b = store(c.i(0));
        if (!b) return Value{};
        b->exists = true;
        rt_.log("bank", "save " + b->name);
        write_bank(*b);
        return Value{};
    });
    vm.bind("BankRemove", [store](NativeCall& c) {
        if (BankStore* b = store(c.i(0))) {
            b->sections.clear();
            b->exists = false;
        }
        return Value{};
    });
    vm.bind("BankVerify", [](NativeCall&) { return Value::of_bool(true); });
    vm.bind("BankWait", [](NativeCall&) { return Value{}; });
    vm.bind("BankOptionSet", [](NativeCall&) { return Value{}; });
    vm.bind("BankSectionCount", [store](NativeCall& c) {
        BankStore* b = store(c.i(0));
        return Value::of_int(b ? std::int64_t(b->sections.size()) : 0);
    });
    vm.bind("BankSectionExists", [store](NativeCall& c) {
        BankStore* b = store(c.i(0));
        return Value::of_bool(b && b->section(c.s(1), false));
    });
    vm.bind("BankSectionCreate", [store](NativeCall& c) {
        if (BankStore* b = store(c.i(0))) b->section(c.s(1), true);
        return Value{};
    });
    vm.bind("BankSectionName", [store](NativeCall& c) {
        BankStore* b = store(c.i(0));
        const std::int64_t k = c.i(1);
        if (!b || k < 1 || k > std::int64_t(b->sections.size())) return Value{};
        return Value::of_string(b->sections[std::size_t(k - 1)].first);
    });
    vm.bind("BankSectionRemove", [store](NativeCall& c) {
        if (BankStore* b = store(c.i(0)))
            for (std::size_t k = 0; k < b->sections.size(); ++k)
                if (b->sections[k].first == c.s(1)) {
                    b->sections.erase(b->sections.begin() + std::ptrdiff_t(k));
                    break;
                }
        return Value{};
    });
    vm.bind("BankKeyCount", [store](NativeCall& c) {
        BankStore* b = store(c.i(0));
        auto* keys = b ? b->section(c.s(1), false) : nullptr;
        return Value::of_int(keys ? std::int64_t(keys->size()) : 0);
    });
    vm.bind("BankKeyName", [store](NativeCall& c) {
        BankStore* b = store(c.i(0));
        auto* keys = b ? b->section(c.s(1), false) : nullptr;
        const std::int64_t k = c.i(2);
        if (!keys || k < 1 || k > std::int64_t(keys->size())) return Value{};
        return Value::of_string((*keys)[std::size_t(k - 1)].first);
    });
    vm.bind("BankKeyExists", [store](NativeCall& c) {
        BankStore* b = store(c.i(0));
        return Value::of_bool(b && b->value(c.s(1), c.s(2), false));
    });
    vm.bind("BankKeyRemove", [store](NativeCall& c) {
        BankStore* b = store(c.i(0));
        auto* keys = b ? b->section(c.s(1), false) : nullptr;
        if (keys)
            for (std::size_t k = 0; k < keys->size(); ++k)
                if ((*keys)[k].first == c.s(2)) {
                    keys->erase(keys->begin() + std::ptrdiff_t(k));
                    break;
                }
        return Value{};
    });
    auto setter = [store](BankStoreValue::Type type) {
        return [store, type](NativeCall& c) {
            BankStore* b = store(c.i(0));
            if (!b) return Value{};
            BankStoreValue* v = b->value(c.s(1), c.s(2), true);
            v->type = type;
            v->i = c.i(3);
            v->s = c.s(3);
            return Value{};
        };
    };
    vm.bind("BankValueSetFromInt", setter(BankStoreValue::Type::Int));
    vm.bind("BankValueSetFromFixed", setter(BankStoreValue::Type::Fixed));
    vm.bind("BankValueSetFromFlag", setter(BankStoreValue::Type::Flag));
    vm.bind("BankValueSetFromString", setter(BankStoreValue::Type::String));
    vm.bind("BankValueSetFromText", setter(BankStoreValue::Type::Text));
    vm.bind("BankValueSetFromPoint", [this, store](NativeCall& c) {
        BankStore* b = store(c.i(0));
        const script::PointObj* p = rt_.vm().as<script::PointObj>(c.i(3));
        if (!b || !p) return Value{};
        BankStoreValue* v = b->value(c.s(1), c.s(2), true);
        v->type = BankStoreValue::Type::Point;
        v->x = p->x;
        v->y = p->y;
        return Value{};
    });
    auto getter = [store](bool want_string) {
        return [store, want_string](NativeCall& c) {
            BankStore* b = store(c.i(0));
            BankStoreValue* v = b ? b->value(c.s(1), c.s(2), false) : nullptr;
            if (!v) return Value{};
            return want_string ? Value::of_string(v->s) : Value::of_int(v->i);
        };
    };
    vm.bind("BankValueGetAsInt", getter(false));
    vm.bind("BankValueGetAsFixed", getter(false));
    vm.bind("BankValueGetAsFlag", getter(false));
    vm.bind("BankValueGetAsString", getter(true));
    vm.bind("BankValueGetAsText", getter(true));
    vm.bind("BankValueGetAsPoint", [this, store](NativeCall& c) {
        BankStore* b = store(c.i(0));
        BankStoreValue* v = b ? b->value(c.s(1), c.s(2), false) : nullptr;
        if (!v || v->type != BankStoreValue::Type::Point) return Value{};
        return Value::of_handle(rt_.make_point(v->x, v->y));
    });
}

}
